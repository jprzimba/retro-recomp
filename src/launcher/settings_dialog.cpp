#include "launcher/settings_dialog.h"
#include "common/log.h"
#include "common/paths.h"
#include "common/sony_pad.h"
#include "renderer/input_device.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <xinput.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <iterator>
#include <string>
#include <vector>

#ifndef EM_SETBKGNDCOLOR
	#define EM_SETBKGNDCOLOR (WM_USER + 67)
#endif

namespace RetroRecomp {
	namespace {

		u16 xinputButtonsWithTriggers(const XINPUT_STATE &xi);

		std::string u(const std::wstring &s) {
			return toUtf8(s);
		}

		constexpr UINT_PTR kCaptureTimer = 1;
		constexpr int kBindingButtonBase = 1000;
		constexpr int kPlayerComboId = 20;

		struct SettingsDialog {
			PresentationSettings* settings = nullptr;
			EditableControllerBindings* bindings = nullptr;
			HWND hwnd = nullptr;
			HWND pageButtons[2] {};
			HWND resolution = nullptr;
			HWND volume = nullptr;
			HWND musicVolume = nullptr;
			HWND sfxVolume = nullptr;
			HWND antiAliasing = nullptr;
			HWND graphicsProfile = nullptr;
			HWND dlssMode = nullptr;
			HWND windowMode = nullptr;
			HWND vsync = nullptr;
			HWND integerScale = nullptr;
			HWND wideScreen = nullptr;
			HWND fillWindow = nullptr;
			HWND fps = nullptr;
			HWND audio = nullptr;
			HWND highQualityAudio = nullptr;
			HWND bassBoost = nullptr;
			HWND sixButton = nullptr;
			HWND snesFixGroup = nullptr;
			HWND applySfa2Patches = nullptr;
			HWND debugLog = nullptr;
			HWND playerCombo = nullptr;
			HWND platformNote = nullptr;
			HWND bindButtons[kControllerActionCapacity][kControllerDeviceCount] {};
			HWND actionLabels[kControllerActionCapacity] {};
			std::vector<HWND> pageControls[2];
			int page = 0;
			int currentPlayer = 0;
			ControllerDevice captureDevice = ControllerDevice::Keyboard;
			int captureAction = -1;
			int capturePlayer = 0;
			u16 captureBaselineX = 0;
			u32 captureBaselineSony = 0;
			bool navInitialized = false;
			u32 prevNav = 0;
			u8 navRepeat[4] {};
			HFONT font = nullptr;
			bool hasBindings = false;
			bool showSfa2Patches = false;
			bool ok = false;
		};

		// Controller navigation bits for the modal Extras dialog. Directions move
		// focus, Confirm activates the focused control, shoulders switch pages.
		enum NavBit : u32 {
			NavUp = 1u << 0,
			NavDown = 1u << 1,
			NavLeft = 1u << 2,
			NavRight = 1u << 3,
			NavConfirm = 1u << 4,
			NavSecondary = 1u << 5,
			NavPrevPage = 1u << 6,
			NavNextPage = 1u << 7,
			NavStart = 1u << 8,
			NavBackMenu = 1u << 9,
			NavBack = 1u << 10,
		};

		HBRUSH g_settingsBackground = nullptr;
		HBRUSH g_settingsEditBackground = nullptr;

		std::wstring maskNames(u32 mask, const std::pair<u32, const wchar_t*>* table, size_t count) {
			if (mask == 0) {
				return L"\u2014";
			}
			std::wstring out;
			u32 known = 0;
			for (size_t i = 0; i < count; ++i) {
				if (mask & table[i].first) {
					known |= table[i].first;
					if (!out.empty()) {
						out += L" + ";
					}
					out += table[i].second;
				}
			}
			if (const u32 rest = mask & ~known) {
				if (!out.empty()) {
					out += L" + ";
				}
				wchar_t buf[16];
				swprintf_s(buf, L"0x%04X", rest);
				out += buf;
			}
			return out;
		}

		std::wstring keyName(int vk) {
			if (vk == 0) {
				return L"\u2014";
			}
			switch (vk) {
				case VK_UP:
					return L"Up Arrow";
				case VK_DOWN:
					return L"Down Arrow";
				case VK_LEFT:
					return L"Left Arrow";
				case VK_RIGHT:
					return L"Right Arrow";
				case VK_RETURN:
					return L"Enter";
				case VK_SPACE:
					return L"Space";
				case VK_ESCAPE:
					return L"Esc";
				case VK_BACK:
					return L"Backspace";
				case VK_DELETE:
					return L"Delete";
				case VK_SHIFT:
					return L"Shift";
				case VK_CONTROL:
					return L"Ctrl";
				case VK_MENU:
					return L"Alt";
				case VK_TAB:
					return L"Tab";
				case VK_HOME:
					return L"Home";
				case VK_END:
					return L"End";
				case VK_PRIOR:
					return L"PgUp";
				case VK_NEXT:
					return L"PgDn";
				case VK_OEM_1:
					return L";";
				case VK_OEM_PLUS:
					return L"=";
				case VK_OEM_COMMA:
					return L",";
				case VK_OEM_MINUS:
					return L"-";
				case VK_OEM_PERIOD:
					return L".";
				case VK_OEM_2:
					return L"/";
				case VK_OEM_3:
					return L"`";
				case VK_OEM_4:
					return L"[";
				case VK_OEM_5:
					return L"\\";
				case VK_OEM_6:
					return L"]";
				case VK_OEM_7:
					return L"'";
				default:
					break;
			}
			if (vk >= '0' && vk <= '9') {
				return std::wstring(1, static_cast<wchar_t>(vk));
			}
			if (vk >= 'A' && vk <= 'Z') {
				return std::wstring(1, static_cast<wchar_t>(vk));
			}
			if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) {
				return L"Num " + std::to_wstring(vk - VK_NUMPAD0);
			}
			if (vk >= VK_F1 && vk <= VK_F12) {
				return L"F" + std::to_wstring(vk - VK_F1 + 1);
			}
			wchar_t buf[64] {};
			const UINT scan = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
			if (scan && GetKeyNameTextW(static_cast<LONG>(scan) << 16, buf, 64) > 0) {
				return buf;
			}
			return L"VK " + std::to_wstring(vk);
		}

		std::wstring xboxMaskName(u16 mask) {
			static constexpr std::pair<u32, const wchar_t*> kNames[] = {
				{ 0x0001, L"D-Up" }, { 0x0002, L"D-Down" }, { 0x0004, L"D-Left" }, { 0x0008, L"D-Right" }, { 0x0010, L"Start" }, { 0x0020, L"Back" }, { 0x0040, L"LS" }, { 0x0080, L"RS" }, { 0x0100, L"LB" }, { 0x0200, L"RB" }, { 0x0400, L"LT" }, { 0x0800, L"RT" }, { 0x1000, L"A" }, { 0x2000, L"B" }, { 0x4000, L"X" }, { 0x8000, L"Y" }
			};
			return maskNames(mask, kNames, std::size(kNames));
		}

		std::wstring sonyMaskName(u32 mask) {
			static constexpr std::pair<u32, const wchar_t*> kNames[] = {
				{ SonyDpadUp, L"D-Up" }, { SonyDpadDown, L"D-Down" }, { SonyDpadLeft, L"D-Left" }, { SonyDpadRight, L"D-Right" }, { SonyCross, L"Cross" }, { SonyCircle, L"Circle" }, { SonySquare, L"Square" }, { SonyTriangle, L"Triangle" }, { SonyL1, L"L1" }, { SonyR1, L"R1" }, { SonyL2, L"L2" }, { SonyR2, L"R2" }, { SonyShare, L"Share" }, { SonyOptions, L"Options" }, { SonyPs, L"PS" }, { SonyTouchpad, L"Touchpad" }, { SonyL3, L"L3" }, { SonyR3, L"R3" }, { SonyMute, L"Mute" }
			};
			return maskNames(mask, kNames, std::size(kNames));
		}

		bool assignedXboxState(int player, XINPUT_STATE &out) {
			int slot = 0;
			for (DWORD user = 0; user < XUSER_MAX_COUNT; ++user) {
				XINPUT_STATE xi {};
				if (XInputGetState(user, &xi) != ERROR_SUCCESS) {
					continue;
				}
				if (slot++ == player) {
					out = xi;
					return true;
				}
			}
			return false;
		}

		std::wstring bindingText(const SettingsDialog &dlg, int action, ControllerDevice device) {
			if (!dlg.bindings) {
				return L"";
			}
			if (dlg.captureAction == action && dlg.capturePlayer == dlg.currentPlayer && dlg.captureDevice == device) {
				switch (device) {
					case ControllerDevice::Keyboard:
						return L"Press a key...";
					case ControllerDevice::Xbox:
						return L"Press Xbox button...";
					case ControllerDevice::PlayStation:
						return L"Press PS button...";
				}
			}
			const auto &b = *dlg.bindings;
			switch (device) {
				case ControllerDevice::Keyboard:
					return keyName(b.keyboardVk[dlg.currentPlayer][action]);
				case ControllerDevice::Xbox:
					return xboxMaskName(b.xinputMask[dlg.currentPlayer][action]);
				case ControllerDevice::PlayStation:
					return sonyMaskName(b.sonyMask[dlg.currentPlayer][action]);
			}
			return L"";
		}

		void updateBindingButtons(SettingsDialog &dlg) {
			if (!dlg.bindings) {
				return;
			}
			for (int action = 0; action < kControllerActionCapacity; ++action) {
				for (int device = 0; device < kControllerDeviceCount; ++device) {
					HWND button = dlg.bindButtons[action][device];
					if (!button) {
						continue;
					}
					const std::wstring text = bindingText(dlg, action, static_cast<ControllerDevice>(device));
					SetWindowTextW(button, text.c_str());
					InvalidateRect(button, nullptr, TRUE);
				}
			}
		}

		void finishCapture(SettingsDialog &dlg) {
			dlg.captureAction = -1;
			dlg.captureDevice = ControllerDevice::Keyboard;
			updateBindingButtons(dlg);
		}

		void startCapture(SettingsDialog &dlg, ControllerDevice device, int action) {
			if (!dlg.bindings || action < 0 || action >= kControllerActionCapacity) {
				return;
			}
			dlg.captureDevice = device;
			dlg.captureAction = action;
			dlg.capturePlayer = dlg.currentPlayer;
			dlg.captureBaselineX = 0;
			dlg.captureBaselineSony = 0;
			if (device == ControllerDevice::Xbox) {
				XINPUT_STATE xi {};
				if (assignedXboxState(dlg.capturePlayer, xi)) {
					dlg.captureBaselineX = xinputButtonsWithTriggers(xi);
				}
			} else if (device == ControllerDevice::PlayStation) {
				dlg.captureBaselineSony = pollSonyAbstract(dlg.capturePlayer);
			}
			SetFocus(dlg.hwnd);
			updateBindingButtons(dlg);
		}

		void pollCapturePads(SettingsDialog &dlg) {
			if (!dlg.bindings || dlg.captureAction < 0) {
				return;
			}
			const int player = dlg.capturePlayer;
			const int action = dlg.captureAction;
			if (dlg.captureDevice == ControllerDevice::Xbox) {
				XINPUT_STATE xi {};
				if (!assignedXboxState(player, xi)) {
					return;
				}
				const u16 diff = static_cast<u16>(xinputButtonsWithTriggers(xi) & ~dlg.captureBaselineX);
				if (diff) {
					dlg.bindings->xinputMask[player][action] = diff;
					finishCapture(dlg);
				}
			} else if (dlg.captureDevice == ControllerDevice::PlayStation) {
				const u32 diff = pollSonyAbstract(player) & ~dlg.captureBaselineSony;
				if (diff) {
					dlg.bindings->sonyMask[player][action] = diff;
					finishCapture(dlg);
				}
			}
		}

		void handleCaptureKey(SettingsDialog &dlg, UINT vk) {
			if (vk == VK_ESCAPE) {
				finishCapture(dlg);
				return;
			}
			if (dlg.captureDevice != ControllerDevice::Keyboard || !dlg.bindings) {
				return;
			}
			const int player = dlg.capturePlayer;
			const int action = dlg.captureAction;
			if (vk == VK_BACK || vk == VK_DELETE) {
				dlg.bindings->keyboardVk[player][action] = 0;
				finishCapture(dlg);
				return;
			}
			// Ignore bare modifier presses so the user can hold Shift/Ctrl/Alt for
			// the next key; matching the launcher's Controls capture behaviour.
			if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN || vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_LMENU || vk == VK_RMENU) {
				return;
			}
			dlg.bindings->keyboardVk[player][action] = static_cast<int>(vk);
			finishCapture(dlg);
		}

		void showPage(SettingsDialog &dlg, int page) {
			page = std::clamp(page, 0, dlg.hasBindings ? 1 : 0);
			dlg.page = page;
			for (int i = 0; i < 2; ++i) {
				for (HWND h : dlg.pageControls[i]) {
					if (h) {
						ShowWindow(h, i == page ? SW_SHOW : SW_HIDE);
					}
				}
			}
			if (dlg.pageButtons[0]) {
				SetWindowTextW(dlg.pageButtons[0], page == 0 ? L"\u25B8 Video & Audio" : L"Video & Audio");
			}
			if (dlg.pageButtons[1]) {
				SetWindowTextW(dlg.pageButtons[1], page == 1 ? L"\u25B8 Controls" : L"Controls");
			}
			for (HWND button : dlg.pageButtons) {
				if (button) {
					InvalidateRect(button, nullptr, TRUE);
				}
			}
		}

		u16 xinputButtonsWithTriggers(const XINPUT_STATE &xi);

		std::wstring platformDescription(ControllerPlatform platform) {
			switch (platform) {
				case ControllerPlatform::Snes:
					return L"Super Nintendo controller layout: D-Pad, A, B, X, Y, L, R, Start, Select";
				case ControllerPlatform::Psx:
					return L"PlayStation controller layout: D-Pad, Triangle, Circle, Cross, Square, L1/L2/R1/R2, L3/R3, Start, Select";
				case ControllerPlatform::MegaDrive:
				default:
					return L"Mega Drive controller layout: D-Pad, A, B, C, X, Y, Z, Start, Mode";
			}
		}

		u16 xinputButtonsWithTriggers(const XINPUT_STATE &xi) {
			u16 buttons = xi.Gamepad.wButtons;
			if (xi.Gamepad.bLeftTrigger > 30) {
				buttons = static_cast<u16>(buttons | 0x0400); // virtual LT bit
			}
			if (xi.Gamepad.bRightTrigger > 30) {
				buttons = static_cast<u16>(buttons | 0x0800); // virtual RT bit
			}
			return buttons;
		}

		void readSettingsControls(SettingsDialog &dlg) {
			wchar_t buf[32] {};
			int sel = static_cast<int>(SendMessageW(dlg.resolution, CB_GETCURSEL, 0, 0));
			if (sel >= 0) {
				SendMessageW(dlg.resolution, CB_GETLBTEXT, sel, reinterpret_cast<LPARAM>(buf));
				std::string res = u(buf);
				auto x = res.find('x');
				if (x != std::string::npos) {
					dlg.settings->windowWidth = std::atoi(res.substr(0, x).c_str());
					dlg.settings->windowHeight = std::atoi(res.substr(x + 1).c_str());
				}
			}
			buf[0] = 0;
			GetWindowTextW(dlg.volume, buf, 32);
			dlg.settings->volume = std::clamp(static_cast<int>(wcstol(buf, nullptr, 10)), 0, 100) / 100.0f;
			buf[0] = 0;
			GetWindowTextW(dlg.musicVolume, buf, 32);
			dlg.settings->musicVolume = std::clamp(static_cast<int>(wcstol(buf, nullptr, 10)), 0, 100);
			buf[0] = 0;
			GetWindowTextW(dlg.sfxVolume, buf, 32);
			dlg.settings->sfxVolume = std::clamp(static_cast<int>(wcstol(buf, nullptr, 10)), 0, 100);
			int aaSel = static_cast<int>(SendMessageW(dlg.antiAliasing, CB_GETCURSEL, 0, 0));
			dlg.settings->antiAliasing = static_cast<AntiAliasing>(std::clamp(aaSel, 0, 2));
			int profileSel = static_cast<int>(SendMessageW(dlg.graphicsProfile, CB_GETCURSEL, 0, 0));
			dlg.settings->graphicsProfile = static_cast<GraphicsProfile>(std::clamp(profileSel, 0, 2));
			int dlssSel = static_cast<int>(SendMessageW(dlg.dlssMode, CB_GETCURSEL, 0, 0));
			dlg.settings->dlssMode = static_cast<DlssMode>(std::clamp(dlssSel, 0, 6));
			const WindowMode windowModes[] = { WindowMode::Borderless, WindowMode::Fullscreen,
				                               WindowMode::Window };
			int modeSel = static_cast<int>(SendMessageW(dlg.windowMode, CB_GETCURSEL, 0, 0));
			dlg.settings->windowMode = windowModes[std::clamp(modeSel, 0, 2)];
			dlg.settings->vsync = SendMessageW(dlg.vsync, BM_GETCHECK, 0, 0) == BST_CHECKED;
			dlg.settings->integerScale = SendMessageW(dlg.integerScale, BM_GETCHECK, 0, 0) == BST_CHECKED;
			dlg.settings->wideScreen = SendMessageW(dlg.wideScreen, BM_GETCHECK, 0, 0) == BST_CHECKED;
			dlg.settings->fillWindow = SendMessageW(dlg.fillWindow, BM_GETCHECK, 0, 0) == BST_CHECKED;
			dlg.settings->showFps = SendMessageW(dlg.fps, BM_GETCHECK, 0, 0) == BST_CHECKED;
			dlg.settings->audioEnabled = SendMessageW(dlg.audio, BM_GETCHECK, 0, 0) == BST_CHECKED;
			dlg.settings->highQualityAudio = SendMessageW(dlg.highQualityAudio, BM_GETCHECK, 0, 0) == BST_CHECKED;
			dlg.settings->bassBoost = SendMessageW(dlg.bassBoost, BM_GETCHECK, 0, 0) == BST_CHECKED;
			if (dlg.sixButton) {
				dlg.settings->sixButton = SendMessageW(dlg.sixButton, BM_GETCHECK, 0, 0) == BST_CHECKED;
			}
			if (dlg.applySfa2Patches) {
				dlg.settings->applySfa2Patches = SendMessageW(dlg.applySfa2Patches, BM_GETCHECK, 0, 0) == BST_CHECKED;
			}
			dlg.settings->debugLogging = SendMessageW(dlg.debugLog, BM_GETCHECK, 0, 0) == BST_CHECKED;
		}

		u32 readDialogNavPad() {
			u32 nav = 0;
			// First connected XInput pad.
			for (DWORD user = 0; user < XUSER_MAX_COUNT; ++user) {
				XINPUT_STATE xi {};
				if (XInputGetState(user, &xi) != ERROR_SUCCESS) {
					continue;
				}
				const u16 w = xi.Gamepad.wButtons;
				if ((w & XINPUT_GAMEPAD_DPAD_UP) || xi.Gamepad.sThumbLY > XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) {
					nav |= NavUp;
				}
				if ((w & XINPUT_GAMEPAD_DPAD_DOWN) || xi.Gamepad.sThumbLY < -XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) {
					nav |= NavDown;
				}
				if ((w & XINPUT_GAMEPAD_DPAD_LEFT) || xi.Gamepad.sThumbLX < -XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) {
					nav |= NavLeft;
				}
				if ((w & XINPUT_GAMEPAD_DPAD_RIGHT) || xi.Gamepad.sThumbLX > XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) {
					nav |= NavRight;
				}
				if (w & XINPUT_GAMEPAD_A) {
					nav |= NavConfirm;
				}
				if (w & XINPUT_GAMEPAD_B) {
					nav |= NavBack;
				}
				if (w & XINPUT_GAMEPAD_Y) {
					nav |= NavSecondary;
				}
				if (w & XINPUT_GAMEPAD_START) {
					nav |= NavStart;
				}
				if (w & XINPUT_GAMEPAD_BACK) {
					nav |= NavBackMenu;
				}
				if (w & XINPUT_GAMEPAD_LEFT_SHOULDER) {
					nav |= NavPrevPage;
				}
				if (w & XINPUT_GAMEPAD_RIGHT_SHOULDER) {
					nav |= NavNextPage;
				}
				break;
			}
			// Sony Raw Input and generic DirectInput pads (abstract bitmask).
			const u32 s = pollSonyAbstract(0) | pollSonyAbstract(1);
			if (s & SonyDpadUp) {
				nav |= NavUp;
			}
			if (s & SonyDpadDown) {
				nav |= NavDown;
			}
			if (s & SonyDpadLeft) {
				nav |= NavLeft;
			}
			if (s & SonyDpadRight) {
				nav |= NavRight;
			}
			// Both Cross and Circle confirm so either physical face (bottom/right)
			// works on PlayStation-style and generic DirectInput pads; Share/Back
			// cancels.
			if (s & (SonyCross | SonyCircle)) {
				nav |= NavConfirm;
			}
			if (s & (SonyTriangle | SonySquare)) {
				nav |= NavSecondary;
			}
			if (s & SonyL1) {
				nav |= NavPrevPage;
			}
			if (s & SonyR1) {
				nav |= NavNextPage;
			}
			if (s & SonyOptions) {
				nav |= NavStart;
			}
			if (s & SonyShare) {
				nav |= NavBackMenu;
			}
			return nav;
		}

		bool isVisibleTabStop(HWND h) {
			if (!h || !IsWindowVisible(h) || !IsWindowEnabled(h)) {
				return false;
			}
			return (GetWindowLongPtrW(h, GWL_STYLE) & WS_TABSTOP) != 0;
		}

		bool controlCenter(HWND h, POINT &center) {
			RECT r {};
			if (!GetWindowRect(h, &r)) {
				return false;
			}
			if (r.right <= r.left || r.bottom <= r.top) {
				return false;
			}
			center.x = (r.left + r.right) / 2;
			center.y = (r.top + r.bottom) / 2;
			return true;
		}

		void focusDialogControl(SettingsDialog &dlg, HWND target) {
			if (!target) {
				return;
			}
			HWND old = GetFocus();
			if (old == target) {
				return;
			}
			SetFocus(target);
			if (old) {
				InvalidateRect(old, nullptr, TRUE);
			}
			InvalidateRect(target, nullptr, TRUE);
			(void)dlg;
		}

		void moveDialogFocus(SettingsDialog &dlg, int direction) {
			HWND current = GetFocus();
			if (!isVisibleTabStop(current)) {
				current = dlg.resolution;
				if (!isVisibleTabStop(current)) {
					current = dlg.pageButtons[dlg.page];
				}
				focusDialogControl(dlg, current);
				return;
			}
			POINT cur {};
			if (!controlCenter(current, cur)) {
				return;
			}
			HWND best = nullptr;
			int bestScore = 0x7FFFFFFF;
			for (HWND h = GetWindow(dlg.hwnd, GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT)) {
				if (h == current || !isVisibleTabStop(h)) {
					continue;
				}
				POINT p {};
				if (!controlCenter(h, p)) {
					continue;
				}
				const int dx = p.x - cur.x;
				const int dy = p.y - cur.y;
				int primary = 0, secondary = 0;
				switch (direction) {
					case 0: // up
						if (dy >= -2) {
							continue;
						}
						primary = -dy;
						secondary = std::abs(dx);
						break;
					case 1: // down
						if (dy <= 2) {
							continue;
						}
						primary = dy;
						secondary = std::abs(dx);
						break;
					case 2: // left
						if (dx >= -2) {
							continue;
						}
						primary = -dx;
						secondary = std::abs(dy);
						break;
					default: // right
						if (dx <= 2) {
							continue;
						}
						primary = dx;
						secondary = std::abs(dy);
						break;
				}
				const int score = primary + secondary * 2;
				if (score < bestScore) {
					bestScore = score;
					best = h;
				}
			}
			if (best) {
				focusDialogControl(dlg, best);
			}
		}

		void notifyComboChanged(SettingsDialog &dlg, HWND combo) {
			const int id = static_cast<int>(GetDlgCtrlID(combo));
			SendMessageW(dlg.hwnd, WM_COMMAND, MAKEWPARAM(static_cast<WORD>(id), CBN_SELCHANGE), reinterpret_cast<LPARAM>(combo));
		}

		void adjustFocusedValue(SettingsDialog &dlg, int delta) {
			HWND focus = GetFocus();
			if (!isVisibleTabStop(focus)) {
				return;
			}
			wchar_t cls[32] {};
			GetClassNameW(focus, cls, 32);
			if (std::wcscmp(cls, L"ComboBox") == 0) {
				const int count = static_cast<int>(SendMessageW(focus, CB_GETCOUNT, 0, 0));
				if (count <= 0) {
					return;
				}
				int sel = static_cast<int>(SendMessageW(focus, CB_GETCURSEL, 0, 0));
				if (sel < 0) {
					sel = 0;
				}
				sel = (sel + (delta < 0 ? count - 1 : 1)) % count;
				SendMessageW(focus, CB_SETCURSEL, static_cast<WPARAM>(sel), 0);
				notifyComboChanged(dlg, focus);
			} else if (std::wcscmp(cls, L"Edit") == 0) {
				wchar_t buf[32] {};
				GetWindowTextW(focus, buf, 32);
				int value = std::clamp(static_cast<int>(wcstol(buf, nullptr, 10)), 0, 100);
				value = std::clamp(value + delta, 0, 100);
				swprintf_s(buf, L"%d", value);
				SetWindowTextW(focus, buf);
			}
		}

		void activateFocusedControl(SettingsDialog &dlg) {
			HWND focus = GetFocus();
			if (!isVisibleTabStop(focus)) {
				return;
			}
			wchar_t cls[32] {};
			GetClassNameW(focus, cls, 32);
			if (std::wcscmp(cls, L"Button") == 0) {
				SendMessageW(focus, BM_CLICK, 0, 0);
			} else if (std::wcscmp(cls, L"ComboBox") == 0) {
				adjustFocusedValue(dlg, 1);
			} else if (std::wcscmp(cls, L"Edit") == 0) {
				adjustFocusedValue(dlg, 5);
			}
		}

		void switchDialogPage(SettingsDialog &dlg, int delta) {
			if (!dlg.hasBindings) {
				return;
			}
			const int next = (dlg.page + (delta < 0 ? 1 : -1) + 2) % 2;
			showPage(dlg, next);
			if (dlg.pageButtons[next]) {
				focusDialogControl(dlg, dlg.pageButtons[next]);
			}
		}

		void pollDialogController(SettingsDialog &dlg) {
			const u32 nav = readDialogNavPad();
			if (!dlg.navInitialized) {
				dlg.navInitialized = true;
				dlg.prevNav = nav;
				return;
			}
			const u32 pressed = nav & ~dlg.prevNav;
			dlg.prevNav = nav;

			if (dlg.captureAction >= 0) {
				// While binding a pad button, let the capture poll consume it. For a
				// keyboard binding, a controller Back button cancels the capture.
				if (dlg.captureDevice == ControllerDevice::Keyboard && (pressed & (NavBack | NavBackMenu))) {
					finishCapture(dlg);
					return;
				}
				pollCapturePads(dlg);
				for (u8 &repeat : dlg.navRepeat) {
					repeat = 0;
				}
				return;
			}
			if (pressed & NavStart) {
				readSettingsControls(dlg);
				dlg.ok = true;
				DestroyWindow(dlg.hwnd);
				return;
			}
			if (pressed & (NavBack | NavBackMenu)) {
				DestroyWindow(dlg.hwnd);
				return;
			}
			if (pressed & NavConfirm) {
				activateFocusedControl(dlg);
				return;
			}
			if (pressed & NavSecondary) {
				adjustFocusedValue(dlg, -1);
				for (u8 &repeat : dlg.navRepeat) {
					repeat = 0;
				}
				return;
			}
			if (pressed & NavPrevPage) {
				switchDialogPage(dlg, -1);
				return;
			}
			if (pressed & NavNextPage) {
				switchDialogPage(dlg, 1);
				return;
			}
			static constexpr u32 kDirBits[4] = { NavUp, NavDown, NavLeft, NavRight };
			for (int i = 0; i < 4; ++i) {
				if (pressed & kDirBits[i]) {
					moveDialogFocus(dlg, i);
					dlg.navRepeat[i] = 0;
				} else if (nav & kDirBits[i]) {
					if (dlg.navRepeat[i] < 255) {
						++dlg.navRepeat[i];
					}
					if (dlg.navRepeat[i] >= 12 && ((dlg.navRepeat[i] - 12) % 4) == 0) {
						moveDialogFocus(dlg, i);
					}
				} else {
					dlg.navRepeat[i] = 0;
				}
			}
		}

		LRESULT CALLBACK SettingsProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
			auto* dlg = reinterpret_cast<SettingsDialog*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
			switch (msg) {
				case WM_CTLCOLORSTATIC: {
					HDC dc = reinterpret_cast<HDC>(wp);
					SetTextColor(dc, RGB(218, 224, 238));
					SetBkColor(dc, RGB(24, 27, 36));
					return reinterpret_cast<LRESULT>(g_settingsBackground);
				}
				case WM_CTLCOLOREDIT: {
					HDC dc = reinterpret_cast<HDC>(wp);
					SetTextColor(dc, RGB(218, 224, 238));
					SetBkColor(dc, RGB(12, 14, 19));
					return reinterpret_cast<LRESULT>(g_settingsEditBackground);
				}
				case WM_CTLCOLORLISTBOX: {
					HDC dc = reinterpret_cast<HDC>(wp);
					SetTextColor(dc, RGB(218, 224, 238));
					SetBkColor(dc, RGB(12, 14, 19));
					return reinterpret_cast<LRESULT>(g_settingsEditBackground);
				}
				case WM_CTLCOLORBTN: {
					HDC dc = reinterpret_cast<HDC>(wp);
					SetTextColor(dc, RGB(218, 224, 238));
					SetBkColor(dc, RGB(24, 27, 36));
					return reinterpret_cast<LRESULT>(g_settingsBackground);
				}
				case WM_DRAWITEM: {
					auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
					if (dis && dis->CtlType == ODT_BUTTON) {
						drawDarkButton(dis);
						return TRUE;
					}
					return FALSE;
				}
				case WM_TIMER:
					if (dlg && wp == kCaptureTimer) {
						pollDialogController(*dlg);
						return 0;
					}
					break;
				case WM_CREATE: {
					CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
					dlg = reinterpret_cast<SettingsDialog*>(cs->lpCreateParams);
					SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(dlg));
					dlg->hwnd = hwnd;
					dlg->hasBindings = dlg->bindings != nullptr;
					logDebug("Settings: WM_CREATE");
					dlg->font = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
					BOOL dark = TRUE;
					DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
					SetWindowTheme(hwnd, L"DarkMode_Explorer", nullptr);

					auto track = [dlg](int page, HWND h) {
						dlg->pageControls[page].push_back(h);
						return h;
					};
					auto text = [&](int page, const wchar_t* t, int x, int y, int cw, int ch) {
						HWND h = CreateWindowExW(0, L"STATIC", t, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, x, y, cw, ch, hwnd, nullptr, nullptr, nullptr);
						SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);
						return track(page, h);
					};
					auto combo = [&](int page, int x, int y, int w, int listH, int id = 0) {
						HWND h = CreateWindowExW(WS_EX_CLIENTEDGE, WC_COMBOBOXW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS | CBS_DROPDOWNLIST | WS_VSCROLL, x, y, w, listH, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
						SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);
						SetWindowTheme(h, L"DarkMode_Explorer", nullptr);
						return track(page, h);
					};

					auto pageButton = [&](int x, int w, int id) {
						HWND h = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, x, 12, w, 32, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
						SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);
						return h;
					};
					dlg->pageButtons[0] = pageButton(20, 170, 30);
					if (dlg->hasBindings) {
						dlg->pageButtons[1] = pageButton(198, 120, 31);
					}

					// ---- Video & Audio page ------------------------------------------------
					text(0, L"Resolution", 24, 60, 170, 22);
					dlg->resolution = combo(0, 200, 56, 190, 200);
					const wchar_t* modes[] = { L"960x540", L"1024x768", L"1280x720", L"1600x900", L"1920x1080" };
					for (auto* m : modes) {
						SendMessageW(dlg->resolution, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m));
					}
					char current[32];
					std::snprintf(current, sizeof current, "%dx%d", dlg->settings->windowWidth, dlg->settings->windowHeight);
					int sel = -1;
					for (int i = 0; i < 5; ++i) {
						wchar_t buf[32];
						SendMessageW(dlg->resolution, CB_GETLBTEXT, i, reinterpret_cast<LPARAM>(buf));
						if (u(buf) == current) {
							sel = i;
							break;
						}
					}
					if (sel < 0) {
						wchar_t buf[32] {};
						MultiByteToWideChar(CP_UTF8, 0, current, -1, buf, 32);
						SendMessageW(dlg->resolution, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(buf));
						sel = 5;
					}
					SendMessageW(dlg->resolution, CB_SETCURSEL, sel, 0);

					auto volEdit = [&](int y, int value) -> HWND {
						HWND h = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS | ES_NUMBER, 200, y, 80, 24, hwnd, nullptr, nullptr, nullptr);
						SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);
						SendMessageW(h, EM_SETBKGNDCOLOR, 0, RGB(12, 14, 19));
						wchar_t buf[16];
						swprintf_s(buf, L"%d", value);
						SetWindowTextW(h, buf);
						return track(0, h);
					};
					text(0, L"Master volume (0-100)", 24, 94, 170, 22);
					dlg->volume = volEdit(92, static_cast<int>(dlg->settings->volume * 100.0f));
					text(0, L"Music volume (0-100)", 24, 126, 170, 22);
					dlg->musicVolume = volEdit(124, dlg->settings->musicVolume);
					text(0, L"Effects volume (0-100)", 24, 158, 170, 22);
					dlg->sfxVolume = volEdit(156, dlg->settings->sfxVolume);

					text(0, L"Anti-aliasing", 24, 194, 170, 22);
					dlg->antiAliasing = combo(0, 200, 190, 190, 160);
					const wchar_t* aaModes[] = { L"Off (pixel sharp)", L"FXAA", L"Smooth + sharp" };
					for (auto* m : aaModes) {
						SendMessageW(dlg->antiAliasing, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m));
					}
					SendMessageW(dlg->antiAliasing, CB_SETCURSEL, static_cast<WPARAM>(dlg->settings->antiAliasing), 0);

					text(0, L"Graphics profile", 24, 228, 170, 22);
					dlg->graphicsProfile = combo(0, 200, 224, 190, 140);
					const wchar_t* graphicsProfiles[] = { L"Classic (pixel art)", L"Enhanced", L"RTX Remastered (experimental)" };
					for (auto* m : graphicsProfiles) {
						SendMessageW(dlg->graphicsProfile, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m));
					}
					SendMessageW(dlg->graphicsProfile, CB_SETCURSEL, static_cast<WPARAM>(dlg->settings->graphicsProfile), 0);

					text(0, L"Window mode", 24, 262, 170, 22);
					dlg->windowMode = combo(0, 200, 258, 190, 120);
					const wchar_t* windowModes[] = { L"Borderless", L"Fullscreen", L"Window" };
					for (auto* m : windowModes) {
						SendMessageW(dlg->windowMode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m));
					}
					const WindowMode modeOrder[] = { WindowMode::Borderless, WindowMode::Fullscreen,
						                             WindowMode::Window };
					int modeSel = 2;
					for (int i = 0; i < 3; ++i) {
						if (modeOrder[i] == dlg->settings->windowMode) {
							modeSel = i;
							break;
						}
					}
					SendMessageW(dlg->windowMode, CB_SETCURSEL, modeSel, 0);

					const ControllerPlatform platform = dlg->bindings ? dlg->bindings->platform : ControllerPlatform::MegaDrive;
					std::wstring platformText = L"Platform: ";
					platformText += platform == ControllerPlatform::Snes ? L"Super Nintendo (SNES)" : platform == ControllerPlatform::Psx ? L"Sony PlayStation (PSX)"
					                                                                                                                        : L"Sega Mega Drive";
					text(0, platformText.c_str(), 24, 298, 370, 22);

					const bool isSnesPlatform = platform == ControllerPlatform::Snes;
					const bool showSfa2Patches = isSnesPlatform && dlg->showSfa2Patches;
					if (showSfa2Patches) {
						dlg->snesFixGroup = track(0, CreateWindowExW(0, L"BUTTON", L"SNES fixes", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | BS_GROUPBOX, 24, 334, 410, 150, hwnd, nullptr, nullptr, nullptr));
						SendMessageW(dlg->snesFixGroup, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);
						SetWindowTheme(dlg->snesFixGroup, L"DarkMode_Explorer", nullptr);
					}

					auto check = [&](int x, int y, int cw, const wchar_t* t, bool v) {
						HWND h = CreateWindowExW(0, L"BUTTON", t, WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS | BS_AUTOCHECKBOX, x, y, cw, 24, hwnd, nullptr, nullptr, nullptr);
						SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);
						SendMessageW(h, BM_SETCHECK, v ? BST_CHECKED : BST_UNCHECKED, 0);
						SetWindowTheme(h, L"DarkMode_Explorer", nullptr);
						return track(0, h);
					};
					dlg->vsync = check(460, 56, 360, L"VSync", dlg->settings->vsync);
					dlg->integerScale = check(460, 84, 360, L"Integer scaling", dlg->settings->integerScale);
					dlg->wideScreen = check(460, 112, 360, L"Wide screen (16:9)", dlg->settings->wideScreen);
					dlg->fillWindow = check(460, 140, 360, L"Fill window (stretch)", dlg->settings->fillWindow);
					dlg->fps = check(460, 168, 360, L"Show FPS counter", dlg->settings->showFps);
					dlg->audio = check(460, 196, 360, L"Enable audio", dlg->settings->audioEnabled);
					const bool showSixButton = controllerPlatformShowsSixButton(platform);
					if (showSixButton) {
						dlg->sixButton = check(460, 224, 360, L"Six-button controller", dlg->settings->sixButton);
					}
					dlg->debugLog = check(460, showSixButton ? 252 : 224, 360, L"Debug logging", dlg->settings->debugLogging);
					const int audioOptY = showSixButton ? 280 : 252;
					dlg->highQualityAudio = check(460, audioOptY, 360, L"High quality audio", dlg->settings->highQualityAudio);
					dlg->bassBoost = check(460, audioOptY + 28, 360, L"Bass boost", dlg->settings->bassBoost);

					text(0, L"DLSS", 460, audioOptY + 66, 130, 22);
					dlg->dlssMode = combo(0, 600, audioOptY + 62, 200, 180);
					const wchar_t* dlssModes[] = { L"Off", L"Auto", L"Quality", L"Balanced", L"Performance", L"Ultra Performance", L"DLAA" };
					for (auto* m : dlssModes) {
						SendMessageW(dlg->dlssMode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m));
					}
					SendMessageW(dlg->dlssMode, CB_SETCURSEL, static_cast<WPARAM>(dlg->settings->dlssMode), 0);
					if (showSfa2Patches) {
						dlg->applySfa2Patches = check(40, 362, 380, L"Apply Patches", dlg->settings->applySfa2Patches);
						text(0, L"Applies Street Fighter Alpha 2 (USA) patches: shortens the pre-fight SPC700 audio upload pause and restores Sodom's name (fixes KATANA). Applying resets the game.", 40, 390, 380, 76);
						// Group boxes paint their background over overlapping siblings if
						// they sit above them in z-order; keep the frame behind its text.
						SetWindowPos(dlg->snesFixGroup, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
					}

					// ---- Controls page ------------------------------------------------------
					if (dlg->hasBindings) {
						dlg->platformNote = text(1, platformDescription(platform).c_str(), 24, 52, 560, 22);
						text(1, L"Player", 610, 52, 70, 22);
						dlg->playerCombo = combo(1, 685, 46, 150, 100, kPlayerComboId);
						SendMessageW(dlg->playerCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Player 1"));
						SendMessageW(dlg->playerCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Player 2"));
						SendMessageW(dlg->playerCombo, CB_SETCURSEL, 0, 0);

						text(1, L"ACTION", 24, 82, 160, 22);
						text(1, L"KEYBOARD", 195, 82, 170, 22);
						text(1, L"XBOX CONTROLLER", 375, 82, 210, 22);
						text(1, L"PLAYSTATION CONTROLLER", 600, 82, 245, 22);
						const wchar_t* const* labels = controllerActionLabels(platform);
						const int rowX[kControllerDeviceCount] = { 195, 375, 600 };
						const int rowW[kControllerDeviceCount] = { 170, 210, 245 };
						const int actionCount = controllerActionCount(platform);
						const int rowStep = actionCount > 12 ? 25 : 31;
						for (int action = 0; action < actionCount; ++action) {
							const int y = 104 + action * rowStep;
							dlg->actionLabels[action] = text(1, labels[action], 24, y + 3, 160, 22);
							for (int device = 0; device < kControllerDeviceCount; ++device) {
								if (!controllerDeviceShown(static_cast<ControllerDevice>(device))) {
									continue;
								}
								const int id = kBindingButtonBase + action * kControllerDeviceCount + device;
								HWND button = CreateWindowExW(
									0, L"BUTTON", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS | BS_OWNERDRAW,
									rowX[device], y, rowW[device], 26, hwnd,
									reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr
								);
								SendMessageW(button, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);
								SetWindowTheme(button, L"DarkMode_Explorer", nullptr);
								dlg->bindButtons[action][device] = track(1, button);
							}
						}
						const int footerY = 104 + actionCount * rowStep + 4;
						text(1, L"Click a binding and press a key or controller button. Esc cancels; "
						        L"Backspace/Delete clears a keyboard binding.\n"
						        L"Xbox and PlayStation controllers are always listed; the action names follow "
						        L"the game platform.\n"
						        L"Open Extras without the keyboard: Back+Start, Share+Options or L3+R3 (F2 always works).\n"
						        L"Controller: D-pad/stick move, A/Cross select, LB/RB or L1/R1 pages, Start OK, Back cancel.",
						     24, footerY, 820, 76);
					}

					const int dialogHeight = (dlg->bindings && dlg->bindings->platform == ControllerPlatform::Psx) ? 680 : 600;
					const int buttonY = dialogHeight - 38;
					HWND okBtn = CreateWindowExW(0, L"BUTTON", L"OK", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 650, buttonY, 100, 30, hwnd, reinterpret_cast<HMENU>(1), nullptr, nullptr);
					HWND cancelBtn = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 760, buttonY, 100, 30, hwnd, reinterpret_cast<HMENU>(2), nullptr, nullptr);
					SendMessageW(okBtn, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);
					SendMessageW(cancelBtn, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);

					updateBindingButtons(*dlg);
					showPage(*dlg, 0);
					SetTimer(hwnd, kCaptureTimer, 30, nullptr);
					return 0;
				}
				case WM_COMMAND:
					if (dlg && dlg->captureAction >= 0) {
						finishCapture(*dlg);
					}
					if (LOWORD(wp) == 1) {
						if (dlg) {
							readSettingsControls(*dlg);
						}
						if (dlg) {
							dlg->ok = true;
						}
						DestroyWindow(hwnd);
					} else if (LOWORD(wp) == 2) {
						DestroyWindow(hwnd);
					} else if (dlg && LOWORD(wp) == 30) {
						showPage(*dlg, 0);
					} else if (dlg && LOWORD(wp) == 31) {
						showPage(*dlg, 1);
					} else if (dlg && LOWORD(wp) == kPlayerComboId && HIWORD(wp) == CBN_SELCHANGE) {
						const int selPlayer = static_cast<int>(
							SendMessageW(dlg->playerCombo, CB_GETCURSEL, 0, 0)
						);
						dlg->currentPlayer = std::clamp(selPlayer, 0, 1);
						updateBindingButtons(*dlg);
					} else if (dlg && dlg->bindings && HIWORD(wp) == BN_CLICKED) {
						const int id = LOWORD(wp) - kBindingButtonBase;
						const int total = kControllerActionCapacity * kControllerDeviceCount;
						if (id >= 0 && id < total) {
							const int action = id / kControllerDeviceCount;
							const int device = id % kControllerDeviceCount;
							startCapture(*dlg, static_cast<ControllerDevice>(device), action);
						}
					}
					return 0;
				case WM_DESTROY:
					if (dlg) {
						KillTimer(hwnd, kCaptureTimer);
					}
					return 0;
				case WM_CLOSE:
					DestroyWindow(hwnd);
					return 0;
				default:
					return DefWindowProcW(hwnd, msg, wp, lp);
			}
			return 0;
		}

	} // namespace

	void drawDarkButton(const DRAWITEMSTRUCT* dis) {
		const bool pressed = (dis->itemState & ODS_SELECTED) != 0;
		const bool disabled = (dis->itemState & ODS_DISABLED) != 0;
		const bool focus = (dis->itemState & ODS_FOCUS) != 0;
		const bool hot = (dis->itemState & ODS_HOTLIGHT) != 0;
		COLORREF top = RGB(52, 60, 80);
		COLORREF bottom = RGB(32, 37, 52);
		COLORREF border = RGB(84, 102, 140);
		if (disabled) {
			top = RGB(44, 47, 56);
			bottom = RGB(34, 37, 45);
			border = RGB(54, 58, 68);
		} else if (pressed) {
			top = RGB(0, 105, 205);
			bottom = RGB(0, 78, 175);
			border = RGB(110, 185, 255);
		} else if (focus) {
			top = RGB(72, 108, 168);
			bottom = RGB(38, 58, 96);
			border = RGB(150, 210, 255);
		} else if (hot) {
			top = RGB(66, 76, 102);
			bottom = RGB(42, 49, 67);
			border = RGB(110, 132, 172);
		}
		const COLORREF fg = disabled ? RGB(110, 115, 128) : RGB(235, 240, 250);
		HDC dc = dis->hDC;
		const RECT rc = dis->rcItem;
		HRGN rgn = CreateRoundRectRgn(rc.left, rc.top, rc.right, rc.bottom, 7, 7);
		SelectClipRgn(dc, rgn);
		const int h = rc.bottom - rc.top;
		const int bands = 16;
		for (int i = 0; i < bands; ++i) {
			const double t = bands == 1 ? 0.0 : static_cast<double>(i) / (bands - 1);
			auto ch = [t](COLORREF a, COLORREF b) {
				return static_cast<int>(GetRValue(a) + (static_cast<int>(GetRValue(b)) - GetRValue(a)) * t + 0.5);
			};
			auto chg = [t](COLORREF a, COLORREF b) {
				return static_cast<int>(GetGValue(a) + (static_cast<int>(GetGValue(b)) - GetGValue(a)) * t + 0.5);
			};
			auto chb = [t](COLORREF a, COLORREF b) {
				return static_cast<int>(GetBValue(a) + (static_cast<int>(GetBValue(b)) - GetBValue(a)) * t + 0.5);
			};
			HBRUSH brush = CreateSolidBrush(RGB(ch(top, bottom), chg(top, bottom), chb(top, bottom)));
			const RECT band { rc.left, rc.top + h * i / bands, rc.right, rc.top + h * (i + 1) / bands };
			FillRect(dc, &band, brush);
			DeleteObject(brush);
		}
		SelectClipRgn(dc, nullptr);
		DeleteObject(rgn);
		HPEN pen = CreatePen(PS_SOLID, 1, border);
		HGDIOBJ oldPen = SelectObject(dis->hDC, pen);
		HGDIOBJ oldBrush = SelectObject(dis->hDC, GetStockObject(NULL_BRUSH));
		RoundRect(dis->hDC, rc.left, rc.top, rc.right, rc.bottom, 7, 7);
		SelectObject(dis->hDC, oldBrush);
		SelectObject(dis->hDC, oldPen);
		DeleteObject(pen);
		wchar_t text[128] {};
		GetWindowTextW(dis->hwndItem, text, 128);
		HFONT font = reinterpret_cast<HFONT>(SendMessageW(dis->hwndItem, WM_GETFONT, 0, 0));
		HGDIOBJ oldFont = font ? SelectObject(dis->hDC, font) : nullptr;
		SetBkMode(dis->hDC, TRANSPARENT);
		SetTextColor(dis->hDC, fg);
		DrawTextW(dis->hDC, text, -1, const_cast<RECT*>(&dis->rcItem), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
		if (oldFont) {
			SelectObject(dis->hDC, oldFont);
		}
	}

	bool showSettings(HINSTANCE instance, HWND owner, PresentationSettings &settings, const wchar_t* title, EditableControllerBindings* bindings, bool showSfa2Patches) {
		logDebug("Settings: opening");
		if (!g_settingsBackground) {
			g_settingsBackground = CreateSolidBrush(RGB(24, 27, 36));
		}
		if (!g_settingsEditBackground) {
			g_settingsEditBackground = CreateSolidBrush(RGB(12, 14, 19));
		}
		WNDCLASSEXW wc {};
		wc.cbSize = sizeof(wc);
		wc.lpfnWndProc = SettingsProc;
		wc.hInstance = instance;
		wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
		wc.hbrBackground = g_settingsBackground;
		wc.lpszClassName = L"MDLauncherSettings";
		RegisterClassExW(&wc);

		SettingsDialog dlg;
		dlg.settings = &settings;
		dlg.bindings = bindings;
		dlg.showSfa2Patches = showSfa2Patches;
		RECT r { 0, 0, 880, (bindings && bindings->platform == ControllerPlatform::Psx) ? 680 : 600 };
		AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE);
		HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, L"MDLauncherSettings", title, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, owner, nullptr, instance, &dlg);
		if (!hwnd) {
			return false;
		}
		logDebug("Settings: window created hwnd=%p", hwnd);
		EnableWindow(owner, FALSE);
		ShowWindow(hwnd, SW_SHOW);
		SetForegroundWindow(hwnd);
		SetFocus(dlg.resolution);
		MSG msg;
		while (IsWindow(hwnd) && GetMessageW(&msg, nullptr, 0, 0)) {
			if (msg.message == WM_QUIT) {
				break;
			}
			// While capturing a binding, keys belong to the capture (including
			// Escape to cancel and F2 as an assignable key if not intercepted).
			if (dlg.captureAction >= 0 && (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN)) {
				handleCaptureKey(dlg, static_cast<UINT>(msg.wParam));
				continue;
			}
			// F2 acts as OK: apply/save and close without requiring a mouse click.
			if ((msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN) && msg.wParam == VK_F2) {
				readSettingsControls(dlg);
				dlg.ok = true;
				DestroyWindow(hwnd);
				continue;
			}
			// Some controls (notably a dropdown-list ComboBox) claim Tab via
			// WM_GETDLGCODE, so IsDialogMessage would leave focus on them. Move the
			// focus explicitly between WS_TABSTOP controls.
			if (msg.message == WM_KEYDOWN && msg.wParam == VK_TAB) {
				HWND focus = GetFocus();
				HWND next = GetNextDlgTabItem(hwnd, focus, (GetKeyState(VK_SHIFT) & 0x8000) != 0);
				if (next && next != focus) {
					SetFocus(next);
				}
				continue;
			}
			if (IsDialogMessageW(hwnd, &msg)) {
				continue;
			}
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}
		EnableWindow(owner, TRUE);
		SetForegroundWindow(owner);
		return dlg.ok;
	}

} // namespace RetroRecomp
