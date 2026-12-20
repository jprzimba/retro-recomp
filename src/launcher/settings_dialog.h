#pragma once
#include "common/controller_bindings.h"
#include "common/game_settings.h"
#include <windows.h>

namespace RetroRecomp {

	// Modal settings/extras window shared by the launcher and the in-game host.
	// Edits the supplied Settings object; when `bindings` is non-null it also
	// shows the in-game Controls page with platform-appropriate action labels and
	// keyboard/Xbox/PlayStation remapping. Returns true when the user pressed OK.
	bool showSettings(HINSTANCE instance, HWND owner, PresentationSettings &settings, const wchar_t* title = L"Settings", EditableControllerBindings* bindings = nullptr, bool showSfa2Patches = false);

	// Owner-draw helper used by both the launcher and the settings dialog.
	void drawDarkButton(const DRAWITEMSTRUCT* dis);

} // namespace RetroRecomp
