#include "renderer/input_device.h"
#include "common/generic_pad.h"
#include "common/log.h"
#include "common/sony_pad.h"
#include <cwchar>
#include <string>
#include <unordered_map>
#include <vector>
#include <xinput.h>
#ifndef DIRECTINPUT_VERSION
	#define DIRECTINPUT_VERSION 0x0800
#endif
#include <dinput.h>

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

		// Generic HID/DirectInput gamepads (third-party PlayStation-style pads and
		// other DirectInput controllers that are not Sony VID/PID DS4/DualSense
		// devices handled by Raw Input). They are exposed through the same abstract
		// PlayStation-style button mask so the existing PlayStation remapping column
		// and capture path work unchanged.
		struct GenericPad {
			IDirectInputDevice8W* device = nullptr;
			bool connected = false;
			bool reported = false;
			LONG xMin = -1000, xMax = 1000;
			LONG yMin = -1000, yMax = 1000;
			u32 abstract = 0;
			u32 stickDirs = 0;
		};
		GenericPad g_generic[2];
		int g_genericCount = 0;
		IDirectInput8W* g_dinput = nullptr;
		HWND g_inputHwnd = nullptr;

		void releaseGenericPads() {
			for (int i = 0; i < 2; ++i) {
				if (g_generic[i].device) {
					g_generic[i].device->Unacquire();
					g_generic[i].device->Release();
				}
				g_generic[i] = GenericPad {};
			}
			g_genericCount = 0;
			if (g_dinput) {
				g_dinput->Release();
				g_dinput = nullptr;
			}
		}

		int normalizeGenericAxis(LONG value, LONG lo, LONG hi) {
			if (hi <= lo) {
				return 0;
			}
			const long long span = static_cast<long long>(hi) - lo;
			long long n = (static_cast<long long>(value) - lo) * 2000 / span - 1000;
			if (n < -1000) {
				n = -1000;
			}
			if (n > 1000) {
				n = 1000;
			}
			return static_cast<int>(n);
		}

		void setAxisRange(IDirectInputDevice8W* device, DWORD obj) {
			DIPROPRANGE range {};
			range.diph.dwSize = sizeof(DIPROPRANGE);
			range.diph.dwHeaderSize = sizeof(DIPROPHEADER);
			range.diph.dwObj = obj;
			range.diph.dwHow = DIPH_BYOFFSET;
			range.lMin = -1000;
			range.lMax = 1000;
			device->SetProperty(DIPROP_RANGE, &range.diph);
		}

		void readAxisRange(IDirectInputDevice8W* device, DWORD obj, LONG &lo, LONG &hi) {
			lo = -1000;
			hi = 1000;
			DIPROPRANGE range {};
			range.diph.dwSize = sizeof(DIPROPRANGE);
			range.diph.dwHeaderSize = sizeof(DIPROPHEADER);
			range.diph.dwObj = obj;
			range.diph.dwHow = DIPH_BYOFFSET;
			if (SUCCEEDED(device->GetProperty(DIPROP_RANGE, &range.diph)) && range.lMax > range.lMin) {
				lo = range.lMin;
				hi = range.lMax;
			}
		}

		bool isKnownSonyVidPid(unsigned vid, unsigned pid) {
			if (vid != 0x054C) {
				return false;
			}
			// DualShock 4 revisions and DualSense/DualSense Edge are parsed
			// directly from their Raw Input reports; other 054C PIDs (including
			// third-party clones) go through the generic DirectInput path.
			return pid == 0x05C4 || pid == 0x09CC || pid == 0x0CE6 || pid == 0x0DF2;
		}

		BOOL CALLBACK enumGenericPadCallback(LPCDIDEVICEINSTANCEW instance, LPVOID) {
			if (!g_dinput || g_genericCount >= 2) {
				return DIENUM_STOP;
			}
			IDirectInputDevice8W* device = nullptr;
			if (FAILED(g_dinput->CreateDevice(instance->guidInstance, &device, nullptr)) || !device) {
				return DIENUM_CONTINUE;
			}
			DIPROPDWORD vidpid {};
			vidpid.diph.dwSize = sizeof(DIPROPDWORD);
			vidpid.diph.dwHeaderSize = sizeof(DIPROPHEADER);
			vidpid.diph.dwObj = 0;
			vidpid.diph.dwHow = DIPH_DEVICE;
			DWORD vp = 0;
			if (SUCCEEDED(device->GetProperty(DIPROP_VIDPID, &vidpid.diph))) {
				vp = vidpid.dwData;
			}
			// DIPROP_VIDPID packs the vendor ID in the low word and product ID in the
			// high word (confirmed by Windows device paths, e.g. 0C12:0E16).
			const unsigned vid = vp & 0xFFFF;
			const unsigned pid = (vp >> 16) & 0xFFFF;
			if (isKnownSonyVidPid(vid, pid)) {
				device->Release();
				return DIENUM_CONTINUE;
			}
			if (!g_inputHwnd || FAILED(device->SetDataFormat(&c_dfDIJoystick2)) || FAILED(device->SetCooperativeLevel(g_inputHwnd, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE))) {
				device->Release();
				return DIENUM_CONTINUE;
			}
			setAxisRange(device, DIJOFS_X);
			setAxisRange(device, DIJOFS_Y);
			GenericPad pad;
			pad.device = device;
			readAxisRange(device, DIJOFS_X, pad.xMin, pad.xMax);
			readAxisRange(device, DIJOFS_Y, pad.yMin, pad.yMax);
			const HRESULT acquire = device->Acquire();
			char name[256] {};
			WideCharToMultiByte(CP_UTF8, 0, instance->tszProductName, -1, name, sizeof(name), nullptr, nullptr);
			char msg[384] {};
			std::snprintf(msg, sizeof(msg), "Input: DirectInput generic gamepad '%s' (VID %04X PID %04X) X %ld..%ld Y %ld..%ld acquire=0x%08lX", name, vid, pid, pad.xMin, pad.xMax, pad.yMin, pad.yMax, static_cast<unsigned long>(acquire));
			Log::instance().write(LogLevel::Info, msg);
			g_generic[g_genericCount++] = pad;
			return DIENUM_CONTINUE;
		}

		void pollGenericPads() {
			for (int i = 0; i < g_genericCount; ++i) {
				GenericPad &pad = g_generic[i];
				if (!pad.device) {
					pad.connected = false;
					pad.abstract = 0;
					continue;
				}
				DIJOYSTATE2 state {};
				HRESULT hr = pad.device->GetDeviceState(sizeof(state), &state);
				if (FAILED(hr)) {
					hr = pad.device->Acquire();
					if (SUCCEEDED(hr)) {
						hr = pad.device->GetDeviceState(sizeof(state), &state);
					}
				}
				if (FAILED(hr)) {
					pad.connected = false;
					pad.abstract = 0;
					continue;
				}
				if (!pad.reported) {
					pad.reported = true;
					logInfo("Input: generic gamepad slot %d is delivering state", i);
				}
				GenericGamepadState generic;
				for (int b = 0; b < 32; ++b) {
					if (state.rgbButtons[b] & 0x80) {
						generic.buttons |= (1u << b);
					}
				}
				const DWORD pov = state.rgdwPOV[0];
				generic.pov = (pov != 0xFFFFFFFF && pov <= 35999) ? static_cast<int>(pov) : -1;
				generic.lx = normalizeGenericAxis(state.lX, pad.xMin, pad.xMax);
				generic.ly = normalizeGenericAxis(state.lY, pad.yMin, pad.yMax);
				pad.abstract = genericGamepadToSonyAbstract(generic, &pad.stickDirs);
				pad.connected = true;
			}
		}

		// Sony VID 0x054C; DualSense/DualSense Edge PIDs, everything else
		// (DualShock 4 revisions) parses with the DualShock layout.
		SonyPadType sonyTypeForDevice(HANDLE device) {
			UINT size = 0;
			if (GetRawInputDeviceInfoW(device, RIDI_DEVICENAME, nullptr, &size) != 0 || size == 0) {
				return SonyPadType::DualShock4;
			}
			std::vector<wchar_t> name(size);
			if (GetRawInputDeviceInfoW(device, RIDI_DEVICENAME, name.data(), &size) == static_cast<UINT>(-1)) {
				return SonyPadType::DualShock4;
			}
			const std::wstring path(name.data(), size > 0 ? size - 1 : 0);
			auto hexField = [&path](const wchar_t* tag) -> unsigned {
				const size_t at = path.find(tag);
				if (at == std::wstring::npos) {
					return 0;
				}
				return static_cast<unsigned>(std::wcstoul(path.c_str() + at + 4, nullptr, 16));
			};
			if (hexField(L"VID_") != 0x054C) {
				return SonyPadType::DualShock4;
			}
			const unsigned pid = hexField(L"PID_");
			return (pid == 0x0CE6 || pid == 0x0DF2) ? SonyPadType::DualSense : SonyPadType::DualShock4;
		}

		bool isSonyDevice(HANDLE device) {
			UINT size = 0;
			if (GetRawInputDeviceInfoW(device, RIDI_DEVICENAME, nullptr, &size) != 0 || size == 0) {
				return false;
			}
			std::vector<wchar_t> name(size);
			if (GetRawInputDeviceInfoW(device, RIDI_DEVICENAME, name.data(), &size) == static_cast<UINT>(-1)) {
				return false;
			}
			const std::wstring path(name.data(), size > 0 ? size - 1 : 0);
			const size_t at = path.find(L"VID_");
			return at != std::wstring::npos && std::wcstoul(path.c_str() + at + 4, nullptr, 16) == 0x054C;
		}

		// Shared action-indexed input polling for both platforms. Both action enums
		// put Up/Down/Left/Right at indices 0..3, so analog stick directions set
		// those bits identically; callers convert the action mask to their pad bit
		// layout afterwards.
		template <typename Bindings, int Count>
		std::array<u16, 2> pollActionMasks(bool windowActive, const std::array<Bindings, 2> &bindings, bool &screenshot, bool &reset, bool &settings) {
			std::array<u16, 2> masks { 0, 0 };
			auto down = [](int vk) { return vk != 0 && (GetAsyncKeyState(vk) & 0x8000) != 0; };
			if (down(VK_F12)) {
				screenshot = true;
			}
			if (down(VK_F5)) {
				reset = true;
			}
			if (windowActive) {
				for (int p = 0; p < 2; ++p) {
					u16 b = 0;
					for (int i = 0; i < Count; ++i) {
						if (down(bindings[p].keyboardVk[i])) {
							b = static_cast<u16>(b | (1u << i));
						}
					}
					masks[p] = b;
				}
			}
			// XInput pads in connection order: the first connected pad drives
			// Player 1, the second Player 2 (a lone pad on user index 2 still
			// counts as the first connected pad).
			int slot = 0;
			for (DWORD user = 0; user < XUSER_MAX_COUNT && slot < 2; ++user) {
				XINPUT_STATE xi {};
				if (XInputGetState(user, &xi) != ERROR_SUCCESS) {
					continue;
				}
				u16 xiButtons = xi.Gamepad.wButtons;
				if (xi.Gamepad.bLeftTrigger > 30) {
					xiButtons = static_cast<u16>(xiButtons | 0x0400);
				}
				if (xi.Gamepad.bRightTrigger > 30) {
					xiButtons = static_cast<u16>(xiButtons | 0x0800);
				}
				const Bindings &pb = bindings[slot];
				u16 b = masks[slot];
				for (int i = 0; i < Count; ++i) {
					if (pb.xinputMask[i] && (xiButtons & pb.xinputMask[i]) != 0) {
						b = static_cast<u16>(b | (1u << i));
					}
				}
				// Left stick as a d-pad, with the standard XInput deadzone.
				if (xi.Gamepad.sThumbLX < -XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) {
					b |= (1u << 2); // Left
				}
				if (xi.Gamepad.sThumbLX > XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) {
					b |= (1u << 3); // Right
				}
				if (xi.Gamepad.sThumbLY < -XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) {
					b |= (1u << 1); // Down
				}
				if (xi.Gamepad.sThumbLY > XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) {
					b |= (1u << 0); // Up
				}
				// Back+Start or L3+R3 opens the in-game Extras panel; do not also send
				// Start to the emulated pad on that frame.
				constexpr u16 kXiL3 = 0x0040;
				constexpr u16 kXiR3 = 0x0080;
				const bool backStart = (xi.Gamepad.wButtons & (XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START)) == (XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START);
				const bool stickChord = (xi.Gamepad.wButtons & (kXiL3 | kXiR3)) == (kXiL3 | kXiR3);
				if (backStart || stickChord) {
					settings = true;
					b = 0;
				}
				masks[slot] = b;
				++slot;
			}
			pollGenericPads();
			for (int p = 0; p < 2; ++p) {
				const bool genericConnected = p < g_genericCount && g_generic[p].connected;
				if (!g_sonyConnected[p] && !genericConnected) {
					continue;
				}
				const u32 abstract = (g_sonyConnected[p] ? g_sony[p].abstract : 0) | (genericConnected ? g_generic[p].abstract : 0);
				if (sonySettingsChord(abstract)) {
					// Share+Options or L3+R3: the Extras gesture, like Xbox
					// Back+Start / L3+R3.
					settings = true;
					masks[p] = 0;
				} else {
					const Bindings &pb = bindings[p];
					u16 b = masks[p];
					for (int i = 0; i < Count; ++i) {
						if (pb.sonyMask[i] && (abstract & pb.sonyMask[i]) != 0) {
							b = static_cast<u16>(b | (1u << i));
						}
					}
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

		// DirectInput fallback for generic HID gamepads (parallel PlayStation-
		// style pads and other non-Sony DirectInput devices).
		releaseGenericPads();
		g_inputHwnd = hwnd;
		if (SUCCEEDED(DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W, reinterpret_cast<void**>(&g_dinput), nullptr))) {
			g_dinput->EnumDevices(DI8DEVCLASS_GAMECTRL, enumGenericPadCallback, nullptr, DIEDFL_ATTACHEDONLY);
		}
	}

	void handleSonyRawInput(LPARAM lParam) {
		const HRAWINPUT rawInput = reinterpret_cast<HRAWINPUT>(lParam);
		UINT size = 0;
		if (GetRawInputData(rawInput, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER)) != 0 || size == 0) {
			return;
		}
		std::vector<u8> buffer(size);
		if (GetRawInputData(rawInput, RID_INPUT, buffer.data(), &size, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1)) {
			return;
		}
		const auto* raw = reinterpret_cast<const RAWINPUT*>(buffer.data());
		if (raw->header.dwType != RIM_TYPEHID) {
			return;
		}
		if (!isSonyDevice(raw->header.hDevice)) {
			return;
		}
		auto it = g_sonyDevices.find(raw->header.hDevice);
		if (it == g_sonyDevices.end()) {
			it = g_sonyDevices.emplace(raw->header.hDevice, sonyTypeForDevice(raw->header.hDevice)).first;
		}
		auto sit = g_sonySlots.find(raw->header.hDevice);
		if (sit == g_sonySlots.end()) {
			if (g_nextSonySlot >= 2) {
				return; // only two player slots exist
			}
			sit = g_sonySlots.emplace(raw->header.hDevice, g_nextSonySlot++).first;
		}
		const SonyPadState parsed = parseSonyReport(it->second, raw->data.hid.bRawData, raw->data.hid.dwSizeHid);
		if (parsed.valid) {
			g_sony[sit->second] = parsed;
			g_sonyConnected[sit->second] = true;
		}
	}

	u32 pollSonyAbstract(int player) {
		if (player < 0 || player > 1) {
			return 0;
		}
		pollGenericPads();
		u32 abstract = g_sonyConnected[player] ? g_sony[player].abstract : 0;
		if (player < g_genericCount && g_generic[player].connected) {
			abstract |= g_generic[player].abstract;
		}
		return abstract;
	}

	GameInputResult pollGameInput(bool windowActive, const std::array<InputBindings, 2> &bindings) {
		GameInputResult r;
		const std::array<u16, 2> masks = pollActionMasks<InputBindings, PA_Count>(
			windowActive, bindings, r.screenshot, r.reset, r.settings
		);
		// Mega Drive PadAction index equals the Controllers::Button bit index.
		r.state.port1 = masks[0];
		r.state.port2 = masks[1];
		return r;
	}

	SnesInputResult pollSnesInput(bool windowActive, const std::array<snes::SnesInputBindings, 2> &bindings) {
		SnesInputResult r;
		const std::array<u16, 2> masks = pollActionMasks<snes::SnesInputBindings, snes::kSnesActionCount>(
			windowActive, bindings, r.screenshot, r.reset, r.settings
		);
		r.pad1 = snes::snesPadMaskFromActions(masks[0]);
		r.pad2 = snes::snesPadMaskFromActions(masks[1]);
		return r;
	}

	PsxInputResult pollPsxInput(bool windowActive, const std::array<psx::PsxInputBindings, 2> &bindings) {
		PsxInputResult r;
		r.actionMasks = pollActionMasks<psx::PsxInputBindings, psx::kPsxActionCount>(
			windowActive, bindings, r.screenshot, r.reset, r.settings
		);
		return r;
	}

	SmsInputResult pollSmsInput(bool windowActive, const std::array<mastersystem::SmsInputBindings, 2> &bindings) {
		SmsInputResult r;
		r.actionMasks = pollActionMasks<mastersystem::SmsInputBindings, mastersystem::kSmsActionCount>(
			windowActive, bindings, r.screenshot, r.reset, r.settings
		);
		return r;
	}

} // namespace RetroRecomp
