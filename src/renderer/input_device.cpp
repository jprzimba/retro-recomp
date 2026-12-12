#include "renderer/input_device.h"
#include "hardware/controllers/controllers.h"
#include "runtime/sony_pad.h"
#include <cwchar>
#include <string>
#include <unordered_map>
#include <vector>
#include <xinput.h>

namespace md {

namespace {
// Latest parsed Sony pad state (game thread only: WM_INPUT and polling
// both run there) and the pad type of each seen HID device handle.
SonyPadState g_sony;
bool g_sonyConnected = false;
std::unordered_map<HANDLE, SonyPadType> g_sonyDevices;

// Sony VID 0x054C; DualSense/DualSense Edge PIDs, everything else
// (DualShock 4 revisions) parses with the DualShock layout.
SonyPadType sonyTypeForDevice(HANDLE device) {
    UINT size = 0;
    if (GetRawInputDeviceInfoW(device, RIDI_DEVICENAME, nullptr, &size) != 0 || size == 0)
        return SonyPadType::DualShock4;
    std::vector<wchar_t> name(size);
    if (GetRawInputDeviceInfoW(device, RIDI_DEVICENAME, name.data(), &size) == static_cast<UINT>(-1))
        return SonyPadType::DualShock4;
    const std::wstring path(name.data(), size > 0 ? size - 1 : 0);
    auto hexField = [&path](const wchar_t* tag) -> unsigned {
        const size_t at = path.find(tag);
        if (at == std::wstring::npos) return 0;
        return static_cast<unsigned>(std::wcstoul(path.c_str() + at + 4, nullptr, 16));
    };
    if (hexField(L"VID_") != 0x054C) return SonyPadType::DualShock4;
    const unsigned pid = hexField(L"PID_");
    return (pid == 0x0CE6 || pid == 0x0DF2) ? SonyPadType::DualSense : SonyPadType::DualShock4;
}

bool isSonyDevice(HANDLE device) {
    UINT size = 0;
    if (GetRawInputDeviceInfoW(device, RIDI_DEVICENAME, nullptr, &size) != 0 || size == 0)
        return false;
    std::vector<wchar_t> name(size);
    if (GetRawInputDeviceInfoW(device, RIDI_DEVICENAME, name.data(), &size) == static_cast<UINT>(-1))
        return false;
    const std::wstring path(name.data(), size > 0 ? size - 1 : 0);
    const size_t at = path.find(L"VID_");
    return at != std::wstring::npos &&
           std::wcstoul(path.c_str() + at + 4, nullptr, 16) == 0x054C;
}
} // namespace

void registerSonyRawInput(HWND hwnd) {
    // Gamepad (usage 5) and joystick (usage 4) collections, delivered
    // even when unfocused; RIDEV_INPUTSINK without NOLEGACY keeps the
    // keyboard path untouched. Failure is non-fatal (no Sony pad is
    // obligatory), so callers do not check the result.
    RAWINPUTDEVICE devices[2] = {};
    devices[0].usUsagePage = 0x01;
    devices[0].usUsage = 0x05;
    devices[0].dwFlags = RIDEV_INPUTSINK;
    devices[0].hwndTarget = hwnd;
    devices[1] = devices[0];
    devices[1].usUsage = 0x04;
    RegisterRawInputDevices(devices, 2, sizeof(RAWINPUTDEVICE));
}

void handleSonyRawInput(LPARAM lParam) {
    const HRAWINPUT rawInput = reinterpret_cast<HRAWINPUT>(lParam);
    UINT size = 0;
    if (GetRawInputData(rawInput, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER)) != 0 || size == 0)
        return;
    std::vector<u8> buffer(size);
    if (GetRawInputData(rawInput, RID_INPUT, buffer.data(), &size, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1))
        return;
    const auto* raw = reinterpret_cast<const RAWINPUT*>(buffer.data());
    if (raw->header.dwType != RIM_TYPEHID) return;
    if (!isSonyDevice(raw->header.hDevice)) return;
    auto it = g_sonyDevices.find(raw->header.hDevice);
    if (it == g_sonyDevices.end())
        it = g_sonyDevices.emplace(raw->header.hDevice, sonyTypeForDevice(raw->header.hDevice)).first;
    const SonyPadState parsed = parseSonyReport(it->second, raw->data.hid.bRawData, raw->data.hid.dwSizeHid);
    if (parsed.valid) {
        g_sony = parsed;
        g_sonyConnected = true;
    }
}

GameInputResult pollGameInput(bool windowActive) {
    GameInputResult r;
    auto down = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    if (down(VK_F12)) r.screenshot = true;
    if (down(VK_F5)) r.reset = true;
    if (windowActive) {
        u16 b = 0;
        if (down(VK_UP)) b |= Controllers::Up;
        if (down(VK_DOWN)) b |= Controllers::Down;
        if (down(VK_LEFT)) b |= Controllers::Left;
        if (down(VK_RIGHT)) b |= Controllers::Right;
        if (down('Z')) b |= Controllers::A;
        if (down('X')) b |= Controllers::B;
        if (down('C')) b |= Controllers::C;
        if (down(VK_RETURN)) b |= Controllers::Start;
        r.state.port1 = b;
    }
    XINPUT_STATE xi{};
    if (XInputGetState(0, &xi) == ERROR_SUCCESS) {
        u16 b = r.state.port1;
        if (xi.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_UP) b |= Controllers::Up;
        if (xi.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_DOWN) b |= Controllers::Down;
        if (xi.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) b |= Controllers::Left;
        if (xi.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) b |= Controllers::Right;
        if (xi.Gamepad.wButtons & XINPUT_GAMEPAD_A) b |= Controllers::A;
        if (xi.Gamepad.wButtons & XINPUT_GAMEPAD_B) b |= Controllers::B;
        if (xi.Gamepad.wButtons & XINPUT_GAMEPAD_X) b |= Controllers::C;
        if (xi.Gamepad.wButtons & XINPUT_GAMEPAD_START) b |= Controllers::Start;
        if (xi.Gamepad.wButtons & XINPUT_GAMEPAD_BACK) b |= Controllers::Start;
        // Left stick as a d-pad, with the standard XInput deadzone.
        if (xi.Gamepad.sThumbLX < -XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) b |= Controllers::Left;
        if (xi.Gamepad.sThumbLX > XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) b |= Controllers::Right;
        if (xi.Gamepad.sThumbLY < -XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) b |= Controllers::Down;
        if (xi.Gamepad.sThumbLY > XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) b |= Controllers::Up;
        // Back+Start opens the in-game Extras panel; do not also send Start to
        // the emulated pad on that frame.
        if ((xi.Gamepad.wButtons & (XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START)) ==
            (XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START)) {
            r.settings = true;
            b = 0;
        }
        r.state.port1 = b;
    }
    if (g_sonyConnected) {
        if (g_sony.settingsChord) {
            // Share+Options: the Extras gesture, like Xbox Back+Start.
            r.settings = true;
            r.state.port1 = 0;
        } else {
            r.state.port1 = static_cast<u16>(r.state.port1 | g_sony.buttons);
        }
    }
    return r;
}

} // namespace md
