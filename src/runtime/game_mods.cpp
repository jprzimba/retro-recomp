#include "runtime/game_mods.h"
#include "runtime/machine.h"
#include "hardware/memory/bus.h"
#include "hardware/vdp/vdp.h"
#include "recompiler/m68k/state.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>
#include <vector>

namespace md {

namespace {
// Shinobi III title-menu addresses (68k side, all verified by tracing the
// running ROM; see the header comment in game_mods.h).
constexpr u32 kStateVariable = 0xFF0032;  // 0x0C intro, 0x10 menu, 0x14 Start dispatch
constexpr u32 kMenuCursor = 0xFF00FA;     // 0 = GAME START, 1 = OPTIONS, 2 = EXTRAS
constexpr u32 kMenuDeltaV = 0xFFF4E6;     // signed vertical D-pad delta
constexpr u32 kMenuDeltaH = 0xFFF4E8;     // signed horizontal D-pad delta
constexpr u32 kButtonEdge = 0xFFF4E1;     // pressed edges: 10 B, 20 C, 40 A, 80 Start
constexpr u32 kCursorUpdate = 0x79E6;     // entry of the game's two-item cursor logic
constexpr u32 kCursorDone = 0x7A18;       // RTS after writing the cursor sprite
constexpr u32 kMenuScreen = 0x79AE;       // interactive menu state routine (state $10)
constexpr u32 kStartDispatch = 0x7A26;    // Start-dispatch state routine (state $14)
constexpr u32 kMenuReturn = 0x78C2;       // RTS of the title state routine
constexpr u32 kTitleTick = 0x7954;        // intro/attract state routine (state $0C)
constexpr u32 kMainLoopWait = 0x0512;     // vblank wait loop, runs before every frame
constexpr u32 kMainRoutine = 0xFF002A;    // pointer called every frame by the main loop
constexpr u32 kFrameCounter = 0xFF0022;
constexpr u32 kSatCursor = 0xFFF500;      // sprite table entry 0 (cursor)
constexpr u32 kFontTable = 0x48E2;        // ASCII -> tile index
constexpr u32 kFontTileBase = 0x8000;     // VRAM tile base used by the title text
constexpr u32 kExtrasVram = 0xCA86;       // plane A row 21 column 3 (below OPTIONS)
constexpr u16 kCursorY = 0x109;           // SAT Y word of the first entry
constexpr u16 kCursorLine = 16;           // pixels between menu entries
constexpr int kMenuItems = 3;
constexpr int kSatEntries = 80;

// In-game EXTRAS page: plane A rows 3..27 are saved when it opens.
constexpr int kScreenFirstRow = 3;
constexpr int kScreenRows = 25;
constexpr u32 kScreenBase = 0xC000 + kScreenFirstRow * 128;
constexpr u32 kScreenBytes = kScreenRows * 128;
// Layout: one blank row between entries; the list scrolls when it does not fit.
constexpr int kListFirstRow = 8;
constexpr int kRowStep = 2;
constexpr int kVisibleItems = 8;
constexpr int kDoneRow = 24;
constexpr int kHintRow = 26;
constexpr int kMaxItems = 64;

u16 read16(M68KState& s, u32 address) { return s.bus->read16(address); }
void write16(M68KState& s, u32 address, u16 value) { s.bus->write16(address, value); }

struct ModState {
    ExtrasMenu menu;
    bool active = false;
    bool dirty = true;
    int selected = 0;
    int scroll = 0;
    bool labelDrawn = false;
    u16 labelSaved[7] = {};
    u32 savedMainRoutine = 0;
    std::array<u16, kSatEntries> savedSatY{};
    u32 lastFrame = 0;
    std::vector<u8> screenSaved;
    std::vector<u8> planeBSaved;
    std::vector<u8> satSaved;
};

void drawText(M68KState& s, int row, int col, const char* text) {
    Vdp& vdp = s.bus->vdp();
    u32 addr = 0xC000 + static_cast<u32>(row) * 128 + static_cast<u32>(col) * 2;
    for (; *text; ++text, addr += 2) {
        const u8 tile = s.bus->read8(kFontTable + static_cast<u8>(*text));
        vdp.pokeVram(addr, 0x80);
        vdp.pokeVram(addr + 1, tile);
    }
}

// Draws " EXTRAS" with the game's font at the row below OPTIONS, remembering
// the original cells so the label can be removed when the menu goes away.
void drawExtrasLabel(M68KState& s, ModState& st) {
    static constexpr char kText[] = " EXTRAS";
    Vdp& vdp = s.bus->vdp();
    if (!st.labelDrawn) {
        for (u32 i = 0; i < 7; ++i) {
            const u32 addr = kExtrasVram + i * 2;
            st.labelSaved[i] = static_cast<u16>((vdp.peekVram(addr) << 8) | vdp.peekVram(addr + 1));
        }
        st.labelDrawn = true;
    }
    drawText(s, 21, 3, kText);
}

void clearExtrasLabel(M68KState& s, ModState& st) {
    if (!st.labelDrawn) return;
    Vdp& vdp = s.bus->vdp();
    for (u32 i = 0; i < 7; ++i) {
        const u32 addr = kExtrasVram + i * 2;
        vdp.pokeVram(addr, static_cast<u8>(st.labelSaved[i] >> 8));
        vdp.pokeVram(addr + 1, static_cast<u8>(st.labelSaved[i] & 0xFF));
    }
    st.labelDrawn = false;
}

// The list has one extra entry at the end: DONE.
int doneIndex(const ModState& st) { return st.menu.itemCount ? st.menu.itemCount() : 0; }

void drawScreen(M68KState& s, ModState& st) {
    Vdp& vdp = s.bus->vdp();
    // Clear the page area first: the title menu text lives on the same plane and
    // would otherwise show through between the list rows.
    for (int row = kScreenFirstRow; row < kScreenFirstRow + kScreenRows; ++row) {
        u32 addr = 0xC000 + static_cast<u32>(row) * 128;
        for (int col = 0; col < 64; ++col, addr += 2) {
            vdp.pokeVram(addr, 0x80);
            vdp.pokeVram(addr + 1, 0x2E);
        }
    }

    drawText(s, 3, 14, "EXTRAS");
    const int total = doneIndex(st) + 1;
    if (st.selected < st.scroll) st.scroll = st.selected;
    if (st.selected >= st.scroll + kVisibleItems) st.scroll = st.selected - kVisibleItems + 1;
    if (st.scroll < 0) st.scroll = 0;
    {
        char info[32];
        std::snprintf(info, sizeof info, "%d-%d OF %d",
                      st.scroll + 1,
                      std::min(st.scroll + kVisibleItems, total), total);
        drawText(s, 5, 24, info);
    }

    for (int k = 0; k < kVisibleItems; ++k) {
        const int i = st.scroll + k;
        if (i >= doneIndex(st) || i >= kMaxItems) break;
        const int row = kListFirstRow + k * kRowStep;
        const ExtrasMenuItem it = st.menu.item ? st.menu.item(i) : ExtrasMenuItem{};
        char label[48];
        std::snprintf(label, sizeof label, "%c %-16s", i == st.selected ? '>' : ' ',
                      it.label.c_str());
        drawText(s, row, 4, label);
        drawText(s, row, 26, it.value.c_str());
    }

    // DONE is always visible, even when the list is scrolled.
    char done[48];
    std::snprintf(done, sizeof done, "%c %-16s",
                  st.selected == doneIndex(st) ? '>' : ' ', "DONE");
    drawText(s, kDoneRow, 4, done);
    drawText(s, kHintRow, 4, "UP/DOWN SELECT  LEFT/RIGHT CHANGE  A OK  B BACK");
}

void enterScreen(M68KState& s, ModState& st) {
    Vdp& vdp = s.bus->vdp();
    st.screenSaved.resize(kScreenBytes);
    for (u32 i = 0; i < kScreenBytes; ++i) st.screenSaved[i] = vdp.peekVram(kScreenBase + i);
    // Blank plane B and the sprite table so the title artwork does not show
    // through the page. Bases follow this game's VDP setup: plane B $E000,
    // sprite attribute table $BC00.
    st.planeBSaved.resize(0x1000);
    for (u32 i = 0; i < 0x1000; ++i) st.planeBSaved[i] = vdp.peekVram(0xE000 + i);
    st.satSaved.resize(kSatEntries * 8);
    for (u32 i = 0; i < kSatEntries * 8; ++i) st.satSaved[i] = vdp.peekVram(0xBC00 + i);
    for (u32 i = 0; i < 0x1000; i += 2) {
        vdp.pokeVram(0xE000 + i, 0x80);
        vdp.pokeVram(0xE000 + i + 1, 0x2E);
    }
    for (u32 i = 0; i < kSatEntries * 8; i += 8) {
        vdp.pokeVram(0xBC00 + i, 0x00);
        vdp.pokeVram(0xBC00 + i + 1, 0x00);
    }
    // Park the game's main routine on a ROM RTS so the title logic cannot
    // redraw the menu over the page while it is open.
    st.savedMainRoutine = s.bus->read32(kMainRoutine);
    s.bus->write32(kMainRoutine, kMenuReturn);
    // Hide every sprite (the title logo and ninja would show through).
    for (int i = 0; i < kSatEntries; ++i) {
        const u32 addr = kSatCursor + static_cast<u32>(i) * 8;
        st.savedSatY[static_cast<size_t>(i)] = read16(s, addr);
        write16(s, addr, 0);
    }
    st.active = true;
    st.dirty = true;
    st.selected = 0;
    st.scroll = 0;
    st.lastFrame = read16(s, kFrameCounter);
    drawScreen(s, st);
}

void leaveScreen(M68KState& s, ModState& st) {
    Vdp& vdp = s.bus->vdp();
    for (u32 i = 0; i < st.screenSaved.size(); ++i) vdp.pokeVram(kScreenBase + i, st.screenSaved[i]);
    st.screenSaved.clear();
    for (u32 i = 0; i < st.planeBSaved.size(); ++i) vdp.pokeVram(0xE000 + i, st.planeBSaved[i]);
    st.planeBSaved.clear();
    for (u32 i = 0; i < st.satSaved.size(); ++i) vdp.pokeVram(0xBC00 + i, st.satSaved[i]);
    st.satSaved.clear();
    for (int i = 0; i < kSatEntries; ++i)
        write16(s, kSatCursor + static_cast<u32>(i) * 8, st.savedSatY[static_cast<size_t>(i)]);
    s.bus->write32(kMainRoutine, st.savedMainRoutine);
    st.active = false;
    write16(s, kMenuCursor, 1);
    write16(s, kStateVariable, 0x10);
}

// Runs once per emulated frame while the EXTRAS page is open.
void handleScreenInput(M68KState& s, ModState& st) {
    const s16 dv = static_cast<s16>(read16(s, kMenuDeltaV));
    const s16 dh = static_cast<s16>(read16(s, kMenuDeltaH));
    const u8 edge = s.bus->read8(kButtonEdge);
    // Consume the input so the title menu behind the page cannot react to it.
    write16(s, kMenuDeltaV, 0);
    write16(s, kMenuDeltaH, 0);
    s.bus->write8(kButtonEdge, 0);

    const int total = doneIndex(st) + 1;
    if (total > 0) {
        if (dv != 0) {
            st.selected = (st.selected + (dv > 0 ? 1 : total - 1)) % total;
            st.dirty = true;
        }
        const bool confirm = (edge & 0x40) || (edge & 0x80); // A or Start
        if (st.selected == doneIndex(st)) {
            if (confirm) {
                leaveScreen(s, st);
                return;
            }
        } else {
            const int step = dh != 0 ? (dh > 0 ? 1 : -1) : 0;
            if (step != 0 && st.menu.adjust) {
                st.menu.adjust(st.selected, step);
                st.dirty = true;
            }
            if ((edge & 0x40) && st.menu.adjust) { // A cycles the value
                st.menu.adjust(st.selected, 1);
                st.dirty = true;
            }
        }
    }
    if (edge & 0x10) { // B: back to the menu
        leaveScreen(s, st);
        return;
    }
    if (st.dirty) {
        st.dirty = false;
        drawScreen(s, st);
    }
}

void placeCursor(M68KState& s, int entry) {
    write16(s, kSatCursor + 0, static_cast<u16>(kCursorY + kCursorLine * entry));
    write16(s, kSatCursor + 2, 0x0401);
    write16(s, kSatCursor + 4, 0x8068);
    write16(s, kSatCursor + 6, 0x0098);
}
} // namespace

void installExtrasMod(Machine& machine, ExtrasMenu menu) {
    auto state = std::make_shared<ModState>();
    state->menu = std::move(menu);

    // The interactive menu (state $10) draws the OPTIONS text every frame; the
    // EXTRAS label belongs right below it. The intro/attract routine (state
    // $0C) shows PRESS START at the same place, so it removes the label.
    machine.setHook(kMenuScreen, [state](M68KState& s) {
        if (!state->active) drawExtrasLabel(s, *state);
    });
    machine.setHook(kTitleTick, [state](M68KState& s) {
        if (!state->active) clearExtrasLabel(s, *state);
    });

    // Extend the cursor from two entries to three. The game computes
    // cursor + delta and wraps with ANDI #1; we compute the wrap ourselves and
    // jump straight to the sprite write.
    machine.setHook(kCursorUpdate, [state](M68KState& s) {
        const int old = read16(s, kMenuCursor);
        const int delta = static_cast<s16>(read16(s, kMenuDeltaV)) +
                          static_cast<s16>(read16(s, kMenuDeltaH));
        int entry = (old + delta) % kMenuItems;
        if (entry < 0) entry += kMenuItems;
        write16(s, kMenuCursor, static_cast<u16>(entry));
        placeCursor(s, entry);
        s.pc = kCursorDone;
    });

    // Third entry selected: open the EXTRAS page instead of the game's two-way
    // dispatch.
    machine.setHook(kStartDispatch, [state](M68KState& s) {
        if (state->active) return;
        if (read16(s, kMenuCursor) != 2) return;
        enterScreen(s, *state);
        s.pc = kMenuReturn;
    });

    // While the page is open the game's main routine is parked, so the page is
    // driven from the main-loop wait: one input step per emulated frame.
    machine.setHook(kMainLoopWait, [state](M68KState& s) {
        if (!state->active) return;
        const u32 frame = read16(s, kFrameCounter);
        if (frame == state->lastFrame) return;
        state->lastFrame = frame;
        handleScreenInput(s, *state);
    });
}

} // namespace md
