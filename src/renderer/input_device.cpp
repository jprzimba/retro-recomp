#include "renderer/input_device.h"
#include "common/sony_pad.h"
#include <cwchar>
#include <string>
#include <unordered_map>
#include <vector>
#include <xinput.h>

namespace RetroRecomp {

namespace {
// Latest parsed Sony pad states (game thread only: WM_INPUT and polling
// both run there), the pad type of each seen HID device handle, and the
// player slot each device was assigned to in first-seen order (first
// Sony pad = Player 1, second = Player 2; further pads are ignored).
SonyPadState g_sony[2];
bool g_sonyConnected[2] = {};
std::unordered_map<HANDLE, SonyPadType> g_sonyDevices;
std::unordered_map<HANDLE, int> g_sonySlots;
int g_nextSonySlot = 0;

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

// Shared action-indexed input polling for both platforms. Both action enums
// put Up/Down/Left/Right at indices 0..3, so analog stick directions set
// those bits identically; callers convert the action mask to their pad bit
// layout afterwards.
template <typename Bindings, int Count>
std::array<u16, 2> pollActionMasks(bool windowActive,
                                   const std::array<Bindings, 2>& bindings,
                                   bool& screenshot, bool& reset, bool& settings) {
    std::array<u16, 2> masks{0, 0};
    auto down = [](int vk) { return vk != 0 && (GetAsyncKeyState(vk) & 0x8000) != 0; };
    if (down(VK_F12)) screenshot = true;
    if (down(VK_F5)) reset = true;
    if (windowActive) {
        for (int p = 0; p < 2; ++p) {
            u16 b = 0;
            for (int i = 0; i < Count; ++i)
                if (down(bindings[p].keyboardVk[i])) b = static_cast<u16>(b | (1u << i));
            masks[p] = b;
        }
    }
    // XInput pads in connection order: the first connected pad drives
    // Player 1, the second Player 2 (a lone pad on user index 2 still
    // counts as the first connected pad).
    int slot = 0;
    for (DWORD user = 0; user < XUSER_MAX_COUNT && slot < 2; ++user) {
        XINPUT_STATE xi{};
        if (XInputGetState(user, &xi) != ERROR_SUCCESS) continue;
        const Bindings& pb = bindings[slot];
        u16 b = masks[slot];
        for (int i = 0; i < Count; ++i)
            if (pb.xinputMask[i] && (xi.Gamepad.wButtons & pb.xinputMask[i]) != 0)
                b = static_cast<u16>(b | (1u << i));
        // Left stick as a d-pad, with the standard XInput deadzone.
        if (xi.Gamepad.sThumbLX < -XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) b |= (1u << 2); // Left
        if (xi.Gamepad.sThumbLX > XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) b |= (1u << 3);  // Right
        if (xi.Gamepad.sThumbLY < -XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) b |= (1u << 1); // Down
        if (xi.Gamepad.sThumbLY > XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) b |= (1u << 0);  // Up
        // Back+Start opens the in-game Extras panel; do not also send Start to
        // the emulated pad on that frame.
        if ((xi.Gamepad.wButtons & (XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START)) ==
            (XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START)) {
            settings = true;
            b = 0;
        }
        masks[slot] = b;
        ++slot;
    }
    for (int p = 0; p < 2; ++p) {
        if (!g_sonyConnected[p]) continue;
        if (sonySettingsChord(g_sony[p].abstract)) {
            // Share+Options: the Extras gesture, like Xbox Back+Start.
            settings = true;
            masks[p] = 0;
        } else {
            const Bindings& pb = bindings[p];
            u16 b = masks[p];
            for (int i = 0; i < Count; ++i)
                if (pb.sonyMask[i] && (g_sony[p].abstract & pb.sonyMask[i]) != 0)
                    b = static_cast<u16>(b | (1u << i));
            masks[p] = b;
        }
    }
    return masks;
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
    auto sit = g_sonySlots.find(raw->header.hDevice);
    if (sit == g_sonySlots.end()) {
        if (g_nextSonySlot >= 2) return; // only two player slots exist
        sit = g_sonySlots.emplace(raw->header.hDevice, g_nextSonySlot++).first;
    }
    const SonyPadState parsed = parseSonyReport(it->second, raw->data.hid.bRawData, raw->data.hid.dwSizeHid);
    if (parsed.valid) {
        g_sony[sit->second] = parsed;
        g_sonyConnected[sit->second] = true;
    }
}

u32 pollSonyAbstract(int player) {
    if (player < 0 || player > 1) return 0;
    return g_sonyConnected[player] ? g_sony[player].abstract : 0;
}

GameInputResult pollGameInput(bool windowActive, const std::array<InputBindings, 2>& bindings) {
    GameInputResult r;
    const std::array<u16, 2> masks = pollActionMasks<InputBindings, PA_Count>(
        windowActive, bindings, r.screenshot, r.reset, r.settings);
    // Mega Drive PadAction index equals the Controllers::Button bit index.
    r.state.port1 = masks[0];
    r.state.port2 = masks[1];
    return r;
}

SnesInputResult pollSnesInput(bool windowActive,
                              const std::array<snes::SnesInputBindings, 2>& bindings) {
    SnesInputResult r;
    const std::array<u16, 2> masks = pollActionMasks<snes::SnesInputBindings, snes::kSnesActionCount>(
        windowActive, bindings, r.screenshot, r.reset, r.settings);
    r.pad1 = snes::snesPadMaskFromActions(masks[0]);
    r.pad2 = snes::snesPadMaskFromActions(masks[1]);
    return r;
}

} // namespace RetroRecomp
