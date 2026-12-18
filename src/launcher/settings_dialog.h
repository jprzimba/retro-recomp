#pragma once
#include "common/game_settings.h"
#include <windows.h>

namespace RetroRecomp {

// Modal settings/extras window shared by the launcher and the in-game host.
// Edits the supplied Settings object; returns true when the user pressed OK.
bool showSettings(HINSTANCE instance, HWND owner, PresentationSettings& settings,
                  const wchar_t* title = L"Settings");

// Owner-draw helper used by both the launcher and the settings dialog.
void drawDarkButton(const DRAWITEMSTRUCT* dis);

} // namespace RetroRecomp
