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

// ---------------------------------------------------------------------------
// Golden Axe II title menu (all addresses verified by tracing the running
// ROM; see the header comment in game_mods.h). The menu text lives on plane
// B ($E000, 64-cell rows): "1P PLAY" row 20, "2P PLAY" row 22, "OPTIONS"
// row 24, copyright row 26. The cursor is a plane-B arrow tile at column 16
// (tile $2A, drawn by the $EC38 stream routine) whose index sits in the
// byte at $FF07BB; $FF0789 bit 1 selects the three-item variant (with
// "2P PLAY") over the two-item one. The confirm dispatch at $C3F6 compares
// the cursor against the OPTIONS index held in D3.
// ---------------------------------------------------------------------------
constexpr u32 kGa2Cursor = 0xFF07BB;
constexpr u32 kGa2ModeFlag = 0xFF0789;     // bit 1: three-item menu variant
constexpr u32 kGa2PadHeld = 0xFF0773;      // 01 U, 02 D, 04 L, 08 R, 10 B, 20 C, 40 A, 80 Start
constexpr u32 kGa2PadButtons = 0xFF0774;   // high nibble polled by the confirm dispatch
constexpr u32 kGa2SatRam = 0xFF2734;       // work-RAM copy of the sprite table
constexpr u32 kGa2MenuTick = 0xC816;       // state $0C per-frame routine (BSR $D36E)
constexpr u32 kGa2MenuTickDone = 0xC820;   // JMP $44, the normal exit of that routine
constexpr u32 kGa2CursorUpdate = 0xD3FE;   // cursor update sub (D3 = item count, return $D3AE from $D36E)
constexpr u32 kGa2ArrowStore = 0xD3AE;     // MOVE.B D2,1(A1) after the update (D2 = new cursor)
constexpr u32 kGa2ConfirmCheck = 0xC3CA;   // MOVE.B $FF0774,D1 in the dispatch loop
constexpr u32 kGa2DispatchCmp = 0xC3E8;    // MOVEQ #2,D3 reached only in menu state $0C
constexpr u32 kGa2DispatchLoop = 0xC3D6;   // BSR $C3A0, continue the menu wait loop
constexpr u32 kGa2PlaneA = 0xC000;
constexpr u32 kGa2PlaneB = 0xE000;
constexpr u32 kGa2SatBase = 0xBC00;
constexpr u32 kGa2ExtrasRow = 26;
constexpr u32 kGa2ExtrasCol = 17;
constexpr u32 kGa2ArrowAddr = kGa2PlaneB + kGa2ExtrasRow * 128 + 16 * 2;

struct Ga2ModState {
    ExtrasMenu menu;
    bool active = false;
    int selected = 0;
    int scroll = 0;
    u8 prevHeld = 0;
    bool labelDrawn = false;
    u16 labelSaved[8] = {};
    std::vector<u8> savedPlaneB;
    std::vector<u8> savedPlaneA;
    std::array<u16, kSatEntries> satRamSavedY{};
    std::array<u16, kSatEntries> satVramSavedY{};
};

// Cursor index of the added EXTRAS entry: one past OPTIONS in whichever
// menu variant (three-item or two-item) is currently built.
u32 ga2ExtrasIndex(M68KState& s) { return (s.bus->read8(kGa2ModeFlag) & 2) ? 3 : 2; }

int ga2DoneIndex(const Ga2ModState& st) { return st.menu.itemCount ? st.menu.itemCount() : 0; }

// The GA2 font uploads glyphs for digits, '.', ',', '!', A-Z (with 'O'
// sharing the '0' glyph) and a few symbols in tiles 1..43. Characters
// without a glyph draw blank.
int ga2TileForChar(char c) {
    if (c >= '0' && c <= '9') return 1 + (c - '0');
    if (c == '.') return 11;
    if (c == ',') return 12;
    if (c == '!') return 13;
    if (c >= 'A' && c <= 'Z') {
        if (c == 'O') return 1;
        int i = c - 'A';
        if (i > 14) --i;
        return 14 + i;
    }
    if (c == '\'') return 39;
    if (c == '~') return 40;
    if (c == '#') return 41;
    if (c == '>') return 42;
    return 0;
}

void ga2PokeCell(M68KState& s, u32 addr, u16 cell) {
    Vdp& vdp = s.bus->vdp();
    vdp.pokeVram(addr, static_cast<u8>(cell >> 8));
    vdp.pokeVram(addr + 1, static_cast<u8>(cell & 0xFF));
}

void ga2DrawText(M68KState& s, int row, int col, const char* text) {
    u32 addr = kGa2PlaneB + static_cast<u32>(row) * 128 + static_cast<u32>(col) * 2;
    for (; *text; ++text, addr += 2) {
        const int tile = ga2TileForChar(*text);
        ga2PokeCell(s, addr, static_cast<u16>(0xC000 | tile));
    }
}

// Draws "EXTRAS" below OPTIONS (row 26, left of the copyright line). The
// cursor arrow cell on that row is kept in sync here; when the cursor
// actually moves onto EXTRAS the arrow hook below redraws the whole
// column, because the game's own arrow streams do not know row 26. The
// original cells are remembered so the label can be removed again when
// the menu state is left (submenu/options/game screens reuse row 26).
void ga2DrawLabel(M68KState& s, Ga2ModState& st) {
    Vdp& vdp = s.bus->vdp();
    const u32 first = kGa2ArrowAddr;
    if (!st.labelDrawn) {
        for (u32 i = 0; i < 8; ++i) {
            const u32 addr = first + i * 2;
            st.labelSaved[i] = static_cast<u16>((vdp.peekVram(addr) << 8) | vdp.peekVram(addr + 1));
        }
        st.labelDrawn = true;
    }
    ga2DrawText(s, kGa2ExtrasRow, kGa2ExtrasCol, "EXTRAS");
    const u16 cell = (s.bus->read8(kGa2Cursor) == ga2ExtrasIndex(s)) ? 0xC02A : 0xC000;
    ga2PokeCell(s, first, cell);
}

void ga2ClearLabel(M68KState& s, Ga2ModState& st) {
    if (!st.labelDrawn) return;
    for (u32 i = 0; i < 8; ++i) ga2PokeCell(s, kGa2ArrowAddr + i * 2, st.labelSaved[i]);
    st.labelDrawn = false;
}

void ga2HideSprites(M68KState& s, const Ga2ModState& st) {
    (void)st;
    for (int i = 0; i < kSatEntries; ++i) {
        write16(s, kGa2SatRam + static_cast<u32>(i) * 8, 0);
        ga2PokeCell(s, kGa2SatBase + static_cast<u32>(i) * 8, 0);
    }
}

void ga2DrawScreen(M68KState& s, Ga2ModState& st) {
    Vdp& vdp = s.bus->vdp();
    // From row 0: the title TM glyph sits on plane B at row 2 and would
    // otherwise show through above the page.
    for (int row = 0; row < kScreenFirstRow + kScreenRows; ++row) {
        u32 addr = kGa2PlaneB + static_cast<u32>(row) * 128;
        for (int col = 0; col < 64; ++col, addr += 2) {
            vdp.pokeVram(addr, 0xC0);
            vdp.pokeVram(addr + 1, 0x00);
        }
    }

    ga2DrawText(s, 3, 14, "EXTRAS");
    const int total = ga2DoneIndex(st) + 1;
    if (st.selected < st.scroll) st.scroll = st.selected;
    if (st.selected >= st.scroll + kVisibleItems) st.scroll = st.selected - kVisibleItems + 1;
    if (st.scroll < 0) st.scroll = 0;
    {
        char info[32];
        std::snprintf(info, sizeof info, "%d OF %d", st.scroll + 1,
                      std::min(st.scroll + kVisibleItems, total));
        ga2DrawText(s, 5, 24, info);
    }

    for (int k = 0; k < kVisibleItems; ++k) {
        const int i = st.scroll + k;
        if (i >= ga2DoneIndex(st) || i >= kMaxItems) break;
        const int row = kListFirstRow + k * kRowStep;
        const ExtrasMenuItem it = st.menu.item ? st.menu.item(i) : ExtrasMenuItem{};
        char label[48];
        std::snprintf(label, sizeof label, "%c %-16s", i == st.selected ? '>' : ' ',
                      it.label.c_str());
        ga2DrawText(s, row, 4, label);
        ga2DrawText(s, row, 26, it.value.c_str());
    }

    char done[48];
    std::snprintf(done, sizeof done, "%c %-16s",
                  st.selected == ga2DoneIndex(st) ? '>' : ' ', "DONE");
    ga2DrawText(s, kDoneRow, 4, done);
    ga2DrawText(s, kHintRow, 2, "UP DN SELECT LT RT CHG A OK B BACK");
}

void ga2EnterScreen(M68KState& s, Ga2ModState& st) {
    Vdp& vdp = s.bus->vdp();
    st.savedPlaneB.resize(0x1000);
    for (u32 i = 0; i < 0x1000; ++i) st.savedPlaneB[i] = vdp.peekVram(kGa2PlaneB + i);
    st.savedPlaneA.resize(0x1000);
    for (u32 i = 0; i < 0x1000; ++i) st.savedPlaneA[i] = vdp.peekVram(kGa2PlaneA + i);
    for (u32 i = 0; i < 0x1000; i += 2) ga2PokeCell(s, kGa2PlaneA + i, 0xC000);
    for (int i = 0; i < kSatEntries; ++i) {
        st.satRamSavedY[static_cast<size_t>(i)] =
            read16(s, kGa2SatRam + static_cast<u32>(i) * 8);
        const u32 va = kGa2SatBase + static_cast<u32>(i) * 8;
        st.satVramSavedY[static_cast<size_t>(i)] =
            static_cast<u16>((vdp.peekVram(va) << 8) | vdp.peekVram(va + 1));
    }
    ga2HideSprites(s, st);
    st.active = true;
    st.selected = 0;
    st.scroll = 0;
    st.prevHeld = s.bus->read8(kGa2PadHeld);
    ga2DrawScreen(s, st);
}

void ga2LeaveScreen(M68KState& s, Ga2ModState& st) {
    Vdp& vdp = s.bus->vdp();
    for (u32 i = 0; i < st.savedPlaneB.size(); ++i) vdp.pokeVram(kGa2PlaneB + i, st.savedPlaneB[i]);
    st.savedPlaneB.clear();
    for (u32 i = 0; i < st.savedPlaneA.size(); ++i) vdp.pokeVram(kGa2PlaneA + i, st.savedPlaneA[i]);
    st.savedPlaneA.clear();
    for (int i = 0; i < kSatEntries; ++i)
        write16(s, kGa2SatRam + static_cast<u32>(i) * 8, st.satRamSavedY[static_cast<size_t>(i)]);
    // The sprite builder only runs at scene setup, so during the menu the
    // VRAM sprite table is never recopied from RAM: the hidden Y words
    // have to be restored in VRAM as well or the logo sprites stay gone.
    for (int i = 0; i < kSatEntries; ++i)
        ga2PokeCell(s, kGa2SatBase + static_cast<u32>(i) * 8, st.satVramSavedY[static_cast<size_t>(i)]);
    st.active = false;
    s.bus->write8(kGa2Cursor, static_cast<u8>(ga2ExtrasIndex(s) - 1));
}

// Runs once per emulated frame while the EXTRAS page is open (from the
// state-$0C menu tick hook, which then skips the game's own menu update).
void ga2HandleInput(M68KState& s, Ga2ModState& st) {
    const u8 held = s.bus->read8(kGa2PadHeld);
    const u8 edge = static_cast<u8>(held & ~st.prevHeld);
    st.prevHeld = held;
    if (!edge) return;

    const int total = ga2DoneIndex(st) + 1;
    bool dirty = true;
    if (edge & 0x02) st.selected = (st.selected + 1) % total;        // Down
    if (edge & 0x01) st.selected = (st.selected + total - 1) % total; // Up
    if (st.selected == ga2DoneIndex(st)) {
        if (edge & 0x40 || edge & 0x80) { // A or Start confirms DONE
            ga2LeaveScreen(s, st);
            return;
        }
    } else {
        if ((edge & 0x04) && st.menu.adjust) st.menu.adjust(st.selected, -1); // Left
        if ((edge & 0x08) && st.menu.adjust) st.menu.adjust(st.selected, 1);  // Right
        if ((edge & 0x40) && st.menu.adjust) st.menu.adjust(st.selected, 1);  // A cycles
    }
    if (edge & 0x10) { // B: back to the menu
        ga2LeaveScreen(s, st);
        return;
    }
    if (dirty) ga2DrawScreen(s, st);
}

// ---------------------------------------------------------------------------
// Golden Axe I title menu (addresses verified by tracing both the US .bin
// and the JP .smd dumps; the code is identical). The mode menu is state $08
// at $39E6: cursor byte $FFC1A1 (0 ARCADE, 1 BEGINNER, 2 THE DUEL,
// 3 OPTIONS) wrapped with ANDI #3, confirm dispatch through a jump table
// at $3A2A. Menu text is plane-A tiles from the font at tile $300
// (space $300, digits $301-$30A, A-Z $30B-$324). The cursor is sprite
// entry 18 of the $A800 sprite table (RAM copy at $FFCB00).
// ---------------------------------------------------------------------------
constexpr u32 kGa1Cursor = 0xFFC1A1;
constexpr u32 kGa1Pad = 0xFFC177;          // edge byte: 01 U, 02 D, 04 L, 08 R, 10 B, 20 C, 40 A, 80 Start
constexpr u32 kGa1MenuTick = 0x39E6;       // state $08 routine entry
constexpr u32 kGa1MenuNext = 0x3A14;       // attract timer decrement, after the cursor move
constexpr u32 kGa1MenuExit = 0x3A24;       // JMP $B638, the routine's normal exit
constexpr u32 kGa1Dispatch = 0x3A2A;       // confirm-button dispatch (cursor jump table)
constexpr u32 kGa1PlaneA = 0xC000;
constexpr u32 kGa1PlaneB = 0xE000;
constexpr u32 kGa1SatBase = 0xA800;
constexpr u32 kGa1SatRam = 0xFFCB00;
constexpr u32 kGa1ExtrasRow = 23;
constexpr u32 kGa1ExtrasCol = 12;
constexpr int kGa1MenuItems = 5;           // ARCADE, BEGINNER, THE DUEL, OPTIONS, EXTRAS

struct Ga1ModState {
    ExtrasMenu menu;
    bool active = false;
    int selected = 0;
    int scroll = 0;
    u8 prevHeld = 0;
    bool labelDrawn = false;
    u16 labelSaved[6] = {};
    std::vector<u8> savedPlaneA;
    std::vector<u8> savedPlaneB;
    std::array<u16, kSatEntries> satRamSavedY{};
    std::array<u16, kSatEntries> satVramSavedY{};
};

int ga1TileForChar(char c) {
    if (c >= '0' && c <= '9') return 0x301 + (c - '0');
    if (c >= 'A' && c <= 'Z') return 0x30B + (c - 'A');
    if (c == '.') return 0x327;
    if (c == ',') return 0x329;
    if (c == '!') return 0x326;
    if (c == '?') return 0x325;
    if (c == '-') return 0x32D;
    if (c == '\'') return 0x32C;
    if (c == '>') return 0x32B;
    return 0x300;
}

void ga1PokeCell(M68KState& s, u32 addr, u16 cell) {
    Vdp& vdp = s.bus->vdp();
    vdp.pokeVram(addr, static_cast<u8>(cell >> 8));
    vdp.pokeVram(addr + 1, static_cast<u8>(cell & 0xFF));
}

void ga1DrawText(M68KState& s, int row, int col, const char* text) {
    u32 addr = kGa1PlaneA + static_cast<u32>(row) * 128 + static_cast<u32>(col) * 2;
    for (; *text; ++text, addr += 2)
        ga1PokeCell(s, addr, static_cast<u16>(ga1TileForChar(*text)));
}

void ga1DrawLabel(M68KState& s, Ga1ModState& st) {
    Vdp& vdp = s.bus->vdp();
    const u32 first = kGa1PlaneA + kGa1ExtrasRow * 128 + kGa1ExtrasCol * 2;
    if (!st.labelDrawn) {
        for (u32 i = 0; i < 6; ++i) {
            const u32 addr = first + i * 2;
            st.labelSaved[i] = static_cast<u16>((vdp.peekVram(addr) << 8) | vdp.peekVram(addr + 1));
        }
        st.labelDrawn = true;
    }
    ga1DrawText(s, kGa1ExtrasRow, kGa1ExtrasCol, "EXTRAS");
}

void ga1ClearLabel(M68KState& s, Ga1ModState& st) {
    if (!st.labelDrawn) return;
    const u32 first = kGa1PlaneA + kGa1ExtrasRow * 128 + kGa1ExtrasCol * 2;
    for (u32 i = 0; i < 6; ++i) ga1PokeCell(s, first + i * 2, st.labelSaved[i]);
    st.labelDrawn = false;
}

void ga1HideSprites(M68KState& s) {
    for (int i = 0; i < kSatEntries; ++i) {
        write16(s, kGa1SatRam + static_cast<u32>(i) * 8, 0);
        ga1PokeCell(s, kGa1SatBase + static_cast<u32>(i) * 8, 0);
    }
}

int ga1DoneIndex(const Ga1ModState& st) { return st.menu.itemCount ? st.menu.itemCount() : 0; }

void ga1DrawScreen(M68KState& s, Ga1ModState& st) {
    for (int row = kScreenFirstRow; row < kScreenFirstRow + kScreenRows; ++row) {
        u32 addr = kGa1PlaneA + static_cast<u32>(row) * 128;
        for (int col = 0; col < 64; ++col, addr += 2) ga1PokeCell(s, addr, 0x0300);
    }

    ga1DrawText(s, 3, 13, "EXTRAS");
    const int total = ga1DoneIndex(st) + 1;
    if (st.selected < st.scroll) st.scroll = st.selected;
    if (st.selected >= st.scroll + kVisibleItems) st.scroll = st.selected - kVisibleItems + 1;
    if (st.scroll < 0) st.scroll = 0;
    {
        char info[32];
        std::snprintf(info, sizeof info, "%d-%d OF %d", st.scroll + 1,
                      std::min(st.scroll + kVisibleItems, total), total);
        ga1DrawText(s, 5, 22, info);
    }

    for (int k = 0; k < kVisibleItems; ++k) {
        const int i = st.scroll + k;
        if (i >= ga1DoneIndex(st) || i >= kMaxItems) break;
        const int row = kListFirstRow + k * kRowStep;
        const ExtrasMenuItem it = st.menu.item ? st.menu.item(i) : ExtrasMenuItem{};
        char label[48];
        std::snprintf(label, sizeof label, "%c %-16s", i == st.selected ? '>' : ' ',
                      it.label.c_str());
        ga1DrawText(s, row, 2, label);
        ga1DrawText(s, row, 20, it.value.c_str());
    }

    char done[48];
    std::snprintf(done, sizeof done, "%c %-16s",
                  st.selected == ga1DoneIndex(st) ? '>' : ' ', "DONE");
    ga1DrawText(s, kDoneRow, 2, done);
    ga1DrawText(s, kHintRow, 2, "UP DN SEL LT RT A OK B BACK");
}

void ga1EnterScreen(M68KState& s, Ga1ModState& st) {
    Vdp& vdp = s.bus->vdp();
    st.savedPlaneA.resize(kScreenBytes);
    for (u32 i = 0; i < kScreenBytes; ++i) st.savedPlaneA[i] = vdp.peekVram(kScreenBase + i);
    st.savedPlaneB.resize(0x2000);
    for (u32 i = 0; i < 0x2000; ++i) st.savedPlaneB[i] = vdp.peekVram(kGa1PlaneB + i);
    for (u32 i = 0; i < 0x2000; i += 2) ga1PokeCell(s, kGa1PlaneB + i, 0x0300);
    for (int i = 0; i < kSatEntries; ++i) {
        st.satRamSavedY[static_cast<size_t>(i)] =
            read16(s, kGa1SatRam + static_cast<u32>(i) * 8);
        const u32 va = kGa1SatBase + static_cast<u32>(i) * 8;
        st.satVramSavedY[static_cast<size_t>(i)] =
            static_cast<u16>((vdp.peekVram(va) << 8) | vdp.peekVram(va + 1));
    }
    ga1HideSprites(s);
    st.active = true;
    st.selected = 0;
    st.scroll = 0;
    st.prevHeld = s.bus->read8(kGa1Pad);
    ga1DrawScreen(s, st);
}

void ga1LeaveScreen(M68KState& s, Ga1ModState& st) {
    Vdp& vdp = s.bus->vdp();
    for (u32 i = 0; i < st.savedPlaneA.size(); ++i) vdp.pokeVram(kScreenBase + i, st.savedPlaneA[i]);
    st.savedPlaneA.clear();
    for (u32 i = 0; i < st.savedPlaneB.size(); ++i) vdp.pokeVram(kGa1PlaneB + i, st.savedPlaneB[i]);
    st.savedPlaneB.clear();
    for (int i = 0; i < kSatEntries; ++i) {
        write16(s, kGa1SatRam + static_cast<u32>(i) * 8, st.satRamSavedY[static_cast<size_t>(i)]);
        ga1PokeCell(s, kGa1SatBase + static_cast<u32>(i) * 8, st.satVramSavedY[static_cast<size_t>(i)]);
    }
    st.active = false;
    s.bus->write8(kGa1Cursor, 3); // back to OPTIONS
}

void ga1HandleInput(M68KState& s, Ga1ModState& st) {
    const u8 held = s.bus->read8(kGa1Pad);
    const u8 edge = static_cast<u8>(held & ~st.prevHeld);
    st.prevHeld = held;
    if (!edge) return;

    const int total = ga1DoneIndex(st) + 1;
    if (edge & 0x02) st.selected = (st.selected + 1) % total;
    if (edge & 0x01) st.selected = (st.selected + total - 1) % total;
    if (st.selected == ga1DoneIndex(st)) {
        if (edge & 0x40 || edge & 0x80) {
            ga1LeaveScreen(s, st);
            return;
        }
    } else {
        if ((edge & 0x04) && st.menu.adjust) st.menu.adjust(st.selected, -1);
        if ((edge & 0x08) && st.menu.adjust) st.menu.adjust(st.selected, 1);
        if ((edge & 0x40) && st.menu.adjust) st.menu.adjust(st.selected, 1);
    }
    if (edge & 0x10) {
        ga1LeaveScreen(s, st);
        return;
    }
    ga1DrawScreen(s, st);
}

// ---------------------------------------------------------------------------
// Golden Axe III title menu (addresses verified by tracing the running ROM).
// The menu tick at $14FBE runs once per frame in the title-menu state:
// it reads the pad edge byte at $FFF081 (01 U, 02 D, 04 L, 08 R, 10 B,
// 20 C, 40 A, 80 Start), moves the cursor word at $FFF160 (1P PLAY, 2P PLAY,
// VS MODE, OPTIONS) by the D-pad delta at $15010 with the index-1 skip
// active unless the mode byte at $FFF089 is $0D, wraps with ANDI #3 at
// $15028, draws the arrow (tile $10 at column 15 of the item row) and
// dispatches confirms at $14FE6 (cursor 3 = OPTIONS). Menu text is
// plane-A tiles whose tile index is the ASCII code itself (cell
// $E000|code): rows 17/19/21/23, text at column 16. The sprite table
// copy in RAM is at $FFF900 (VRAM $B800).
// ---------------------------------------------------------------------------
constexpr u32 kGa3CursorWord = 0xFFF160;
constexpr u8 kGa3ModeDefault = 0x0D;         // $FFF089 value that keeps index 1
constexpr u32 kGa3ModeByte = 0xFFF089;
constexpr u32 kGa3PadEdge = 0xFFF081;        // edge byte: 01 U, 02 D, 04 L, 08 R, 10 B, 20 C, 40 A, 80 Start
constexpr u32 kGa3MenuTick = 0x14FBE;        // per-frame menu routine entry
constexpr u32 kGa3MenuTickRts = 0x14FE4;     // its no-button RTS exit
constexpr u32 kGa3CursorAdd = 0x15010;       // ADD.W D1,$F160 (D1 = -1/+1)
constexpr u32 kGa3CursorWrap = 0x15028;      // ANDI.W #3,$F160
constexpr u32 kGa3AfterWrap = 0x1502E;       // arrow clear/draw follows
constexpr u32 kGa3Dispatch = 0x14FE6;        // confirm dispatch entry
constexpr u32 kGa3PlaneA = 0xC000;
constexpr u32 kGa3PlaneB = 0xE000;
constexpr u32 kGa3SatBase = 0xB800;
constexpr u32 kGa3SatRam = 0xFFF900;
constexpr int kGa3ExtrasRow = 25;
constexpr int kGa3ExtrasCol = 16;
constexpr u32 kGa3ArrowAddr = kGa3PlaneA + kGa3ExtrasRow * 128 + 15 * 2;
constexpr int kGa3MenuItems = 5;             // 1P PLAY, 2P PLAY, VS MODE, OPTIONS, EXTRAS

struct Ga3ModState {
    ExtrasMenu menu;
    bool active = false;
    int selected = 0;
    int scroll = 0;
    bool labelDrawn = false;
    u16 labelSaved[8] = {};
    std::vector<u8> savedPlaneA;
    std::vector<u8> savedPlaneB;
    std::array<u16, kSatEntries> satRamSavedY{};
    std::array<u16, kSatEntries> satVramSavedY{};
};

int ga3TileForChar(char c) {
    // The GA3 title font uploads glyphs at tile = ASCII code. '>' has no
    // glyph there (the tile is blank); the menu's own arrow tile $10 is
    // used as the selection marker instead.
    if (c == '>') return 0x10;
    if (c >= 0x20 && c <= 0x7A) return static_cast<u8>(c);
    return 0x20;
}

void ga3PokeCell(M68KState& s, u32 addr, u16 cell) {
    Vdp& vdp = s.bus->vdp();
    vdp.pokeVram(addr, static_cast<u8>(cell >> 8));
    vdp.pokeVram(addr + 1, static_cast<u8>(cell & 0xFF));
}

void ga3DrawText(M68KState& s, int row, int col, const char* text) {
    u32 addr = kGa3PlaneA + static_cast<u32>(row) * 128 + static_cast<u32>(col) * 2;
    for (; *text; ++text, addr += 2)
        ga3PokeCell(s, addr, static_cast<u16>(0xE000 | ga3TileForChar(*text)));
}

// Draws "EXTRAS" below OPTIONS (row 25) and keeps the arrow cell at
// column 15 of that row in sync with the cursor. The game's own arrow
// clear loop only covers rows 17..23, so the mod clears row 25 itself
// (in the wrap hook) when the cursor moves away.
void ga3DrawLabel(M68KState& s, Ga3ModState& st) {
    Vdp& vdp = s.bus->vdp();
    if (!st.labelDrawn) {
        for (u32 i = 0; i < 8; ++i) {
            const u32 addr = kGa3ArrowAddr + i * 2;
            st.labelSaved[i] = static_cast<u16>((vdp.peekVram(addr) << 8) | vdp.peekVram(addr + 1));
        }
        st.labelDrawn = true;
    }
    ga3DrawText(s, kGa3ExtrasRow, kGa3ExtrasCol, "EXTRAS");
    const u16 cell = (read16(s, kGa3CursorWord) == kGa3MenuItems - 1) ? 0xA010 : st.labelSaved[0];
    ga3PokeCell(s, kGa3ArrowAddr, cell);
}

void ga3ClearLabel(M68KState& s, Ga3ModState& st) {
    if (!st.labelDrawn) return;
    for (u32 i = 0; i < 8; ++i) ga3PokeCell(s, kGa3ArrowAddr + i * 2, st.labelSaved[i]);
    st.labelDrawn = false;
}

void ga3HideSprites(M68KState& s) {
    for (int i = 0; i < kSatEntries; ++i) {
        write16(s, kGa3SatRam + static_cast<u32>(i) * 8, 0);
        ga3PokeCell(s, kGa3SatBase + static_cast<u32>(i) * 8, 0);
    }
}

int ga3DoneIndex(const Ga3ModState& st) { return st.menu.itemCount ? st.menu.itemCount() : 0; }

void ga3DrawScreen(M68KState& s, Ga3ModState& st) {
    for (int row = 2; row < 28; ++row) {
        u32 addr = kGa3PlaneA + static_cast<u32>(row) * 128;
        for (int col = 0; col < 64; ++col, addr += 2) ga3PokeCell(s, addr, 0xE020);
    }

    ga3DrawText(s, 3, 14, "EXTRAS");
    const int total = ga3DoneIndex(st) + 1;
    if (st.selected < st.scroll) st.scroll = st.selected;
    if (st.selected >= st.scroll + kVisibleItems) st.scroll = st.selected - kVisibleItems + 1;
    if (st.scroll < 0) st.scroll = 0;
    {
        char info[32];
        std::snprintf(info, sizeof info, "%d OF %d", st.scroll + 1,
                      std::min(st.scroll + kVisibleItems, total));
        ga3DrawText(s, 5, 24, info);
    }

    for (int k = 0; k < kVisibleItems; ++k) {
        const int i = st.scroll + k;
        if (i >= ga3DoneIndex(st) || i >= kMaxItems) break;
        const int row = kListFirstRow + k * kRowStep;
        const ExtrasMenuItem it = st.menu.item ? st.menu.item(i) : ExtrasMenuItem{};
        char label[48];
        std::snprintf(label, sizeof label, "%c %-16s", i == st.selected ? '>' : ' ',
                      it.label.c_str());
        ga3DrawText(s, row, 4, label);
        ga3DrawText(s, row, 26, it.value.c_str());
    }

    char done[48];
    std::snprintf(done, sizeof done, "%c %-16s",
                  st.selected == ga3DoneIndex(st) ? '>' : ' ', "DONE");
    ga3DrawText(s, kDoneRow, 4, done);
    ga3DrawText(s, kHintRow, 2, "UP DN SELECT LT RT CHG A OK B BACK");
}

void ga3EnterScreen(M68KState& s, Ga3ModState& st) {
    Vdp& vdp = s.bus->vdp();
    st.savedPlaneA.resize(0x2000);
    for (u32 i = 0; i < 0x2000; ++i) st.savedPlaneA[i] = vdp.peekVram(kGa3PlaneA + i);
    st.savedPlaneB.resize(0x2000);
    for (u32 i = 0; i < 0x2000; ++i) st.savedPlaneB[i] = vdp.peekVram(kGa3PlaneB + i);
    for (u32 i = 0; i < 0x2000; i += 2) ga3PokeCell(s, kGa3PlaneB + i, 0xE000);
    for (int i = 0; i < kSatEntries; ++i) {
        st.satRamSavedY[static_cast<size_t>(i)] =
            read16(s, kGa3SatRam + static_cast<u32>(i) * 8);
        const u32 va = kGa3SatBase + static_cast<u32>(i) * 8;
        st.satVramSavedY[static_cast<size_t>(i)] =
            static_cast<u16>((vdp.peekVram(va) << 8) | vdp.peekVram(va + 1));
    }
    ga3HideSprites(s);
    st.active = true;
    st.selected = 0;
    st.scroll = 0;
    ga3DrawScreen(s, st);
}

void ga3LeaveScreen(M68KState& s, Ga3ModState& st) {
    Vdp& vdp = s.bus->vdp();
    for (u32 i = 0; i < st.savedPlaneA.size(); ++i) vdp.pokeVram(kGa3PlaneA + i, st.savedPlaneA[i]);
    st.savedPlaneA.clear();
    for (u32 i = 0; i < st.savedPlaneB.size(); ++i) vdp.pokeVram(kGa3PlaneB + i, st.savedPlaneB[i]);
    st.savedPlaneB.clear();
    for (int i = 0; i < kSatEntries; ++i) {
        write16(s, kGa3SatRam + static_cast<u32>(i) * 8, st.satRamSavedY[static_cast<size_t>(i)]);
        ga3PokeCell(s, kGa3SatBase + static_cast<u32>(i) * 8, st.satVramSavedY[static_cast<size_t>(i)]);
    }
    st.active = false;
    write16(s, kGa3CursorWord, 3); // back to OPTIONS
}

// Runs once per emulated frame while the EXTRAS page is open (from the
// menu tick hook, which then exits via the tick's no-button RTS). The
// pad byte at $FFF081 is already edge-latched by the game.
void ga3HandleInput(M68KState& s, Ga3ModState& st) {
    const u8 edge = s.bus->read8(kGa3PadEdge);
    if (!edge) return;

    const int total = ga3DoneIndex(st) + 1;
    if (edge & 0x02) st.selected = (st.selected + 1) % total;        // Down
    if (edge & 0x01) st.selected = (st.selected + total - 1) % total; // Up
    if (st.selected == ga3DoneIndex(st)) {
        if (edge & 0x40 || edge & 0x80) { // A or Start confirms DONE
            ga3LeaveScreen(s, st);
            return;
        }
    } else {
        if ((edge & 0x04) && st.menu.adjust) st.menu.adjust(st.selected, -1); // Left
        if ((edge & 0x08) && st.menu.adjust) st.menu.adjust(st.selected, 1);  // Right
        if ((edge & 0x40) && st.menu.adjust) st.menu.adjust(st.selected, 1);  // A cycles
    }
    if (edge & 0x10) { // B: back to the menu
        ga3LeaveScreen(s, st);
        return;
    }
    ga3DrawScreen(s, st);
}

// ---------------------------------------------------------------------------
// 3 Ninjas Kick Back title menu (addresses verified by tracing the running
// ROM). The menu state is a chain of per-item routines linked through the
// next-routine pointer at 20(A5): $92D44 (1 PLAYER), $92DAE (2 PLAYER),
// $92E0E (OPTIONS). Each routine reads the combined pad-edge byte at
// 17(A5) (bit0 Up, bit1 Down, bits6-7 A/Start), erases its cursor when
// moving (helpers $92D7A/$92DE4/$92E48 via $92BE6), draws it when idle
// ($92BC2: four tiles from the word at 6068(A5) into the plane-B shadow
// buffer at 214(A5), uploaded to VRAM $E000 every frame by the menu loop
// at $92632), and confirms through $92D5A/$92DC4 (mode word at 70(A6),
// lock byte at 5(A5)) or $92E24 (OPTIONS, into the options screen via the
// fade routine at $92CC8). Text glyphs are 8x16 (two stacked tiles) from
// the table at $93B3C (A-Z, '.', '?', '-', '!', ',', '\'', ':', 0-9) with
// the tile base word at 6(A5); menu text rows are 42/44/46 with the text
// at column 6 and the cursor at column 4. A5 points at the game state
// block ($FFFF0200 in practice). The added EXTRAS item lives on row 48;
// the mod tracks the selection itself and routes through the OPTIONS
// routine address while EXTRAS is current, intercepting at its entry.
// ---------------------------------------------------------------------------
constexpr u32 kNinjaItem0 = 0x92D44;
constexpr u32 kNinjaItem1 = 0x92DAE;
constexpr u32 kNinjaItem2 = 0x92E0E;
constexpr u32 kNinjaItem0Prev = 0x92D84;   // 1 PLAYER "previous" handler (wrap)
constexpr u32 kNinjaItem2Next = 0x92E6C;   // OPTIONS "next" handler (wrap)
constexpr u32 kNinjaItem0Done = 0x92D78;   // RTS after the item-0 cursor draw
constexpr u32 kNinjaItem1Done = 0x92DE2;   // RTS after the item-1 cursor draw
constexpr u32 kNinjaItem2Done = 0x92E46;   // RTS after the item-2 cursor draw
constexpr u32 kNinjaItem0PrevDone = 0x92D92; // RTS at the end of the prev handler
constexpr u32 kNinjaItem2NextDone = 0x92E7A; // RTS at the end of the next handler
constexpr u32 kNinjaFadeOut = 0x92CC8;     // menu fade-out (all exit paths)
constexpr u32 kNinjaFontTable = 0x93B3C;   // char -> glyph index table
constexpr int kNinjaFontTableLen = 43;     // A-Z, . ? - ! , ' :, 0-9
constexpr u32 kNinjaPlaneA = 0xE000;       // title plane A base (reg2 = $38)
constexpr u32 kNinjaSatShadowBytes = 0x200;
constexpr int kNinjaExtrasRow = 48;
constexpr int kNinjaExtrasCol = 6;
constexpr int kNinjaCursorCol = 4;
// A5-relative offsets of the state block fields the mod touches.
constexpr u32 kNinjaOffFontBase = 0x06;
constexpr u32 kNinjaOffPadEdge = 0x11;
constexpr u32 kNinjaOffP2Present = 0x12;
constexpr u32 kNinjaOffRoutine = 0x14;
constexpr u32 kNinjaOffSatShadow = 0x1160;
constexpr u32 kNinjaOffCursorTile = 0x17B4;

struct NinjaModState {
    ExtrasMenu menu;
    bool active = false;
    int current = 0; // 0 = 1 PLAYER, 1 = 2 PLAYER, 2 = OPTIONS, 3 = EXTRAS
    int selected = 0;
    int scroll = 0;
    bool labelDrawn = false;
    u16 labelSaved[12] = {};
    std::vector<u8> savedPlaneA;
    std::vector<u8> savedPlaneB;
    std::vector<u8> savedSat;
};

int ninjaGlyphIndex(M68KState& s, char c) {
    if (c == ' ') return -1;
    for (int i = 0; i < kNinjaFontTableLen; ++i)
        if (static_cast<char>(s.bus->read8(kNinjaFontTable + static_cast<u32>(i))) == c) return i;
    return -1;
}

void ninjaPokeCell(M68KState& s, u32 addr, u16 cell);
void ninjaDrawVramText(M68KState& s, int row, int col, const char* text);

// The label and the EXTRAS cursor are drawn straight into plane-A VRAM
// (row 48, right below OPTIONS at row 46): cells written into the shadow
// buffer land displaced in VRAM (the upload queue does not map the
// buffer linearly past the menu text), which stranded the label at the
// bottom border and left stale cursor copies behind. The entry hooks
// redraw both every frame while the menu is up, after the game's own
// upload for that frame has run. The original VRAM cells are remembered
// so the label can be removed again on exit.
void ninjaVramEraseCursor(M68KState& s, int row) {
    const u32 addr = kNinjaPlaneA + static_cast<u32>(row) * 64 + static_cast<u32>(kNinjaCursorCol) * 2;
    ninjaPokeCell(s, addr, 0);
    ninjaPokeCell(s, addr + 2, 0);
    ninjaPokeCell(s, addr + 64, 0);
    ninjaPokeCell(s, addr + 66, 0);
}

void ninjaDrawLabel(M68KState& s, NinjaModState& st) {
    Vdp& vdp = s.bus->vdp();
    const u32 first = kNinjaPlaneA + kNinjaExtrasRow * 64 + kNinjaExtrasCol * 2;
    if (!st.labelDrawn) {
        for (u32 i = 0; i < 6; ++i) {
            st.labelSaved[i] = static_cast<u16>((vdp.peekVram(first + i * 2) << 8) | vdp.peekVram(first + i * 2 + 1));
            st.labelSaved[6 + i] = static_cast<u16>((vdp.peekVram(first + 64 + i * 2) << 8) | vdp.peekVram(first + 64 + i * 2 + 1));
        }
        st.labelDrawn = true;
    }
    ninjaDrawVramText(s, kNinjaExtrasRow, kNinjaExtrasCol, "EXTRAS");
}

void ninjaClearLabel(M68KState& s, NinjaModState& st) {
    if (!st.labelDrawn) return;
    const u32 first = kNinjaPlaneA + kNinjaExtrasRow * 64 + kNinjaExtrasCol * 2;
    for (u32 i = 0; i < 6; ++i) {
        ninjaPokeCell(s, first + i * 2, st.labelSaved[i]);
        ninjaPokeCell(s, first + 64 + i * 2, st.labelSaved[6 + i]);
    }
    st.labelDrawn = false;
    ninjaVramEraseCursor(s, kNinjaExtrasRow);
}

void ninjaHideSprites(M68KState& s) {
    Vdp& vdp = s.bus->vdp();
    const u32 satBase = (static_cast<u32>(vdp.registers()[5] & 0x7F) << 9) & 0xFFFF;
    for (int i = 0; i < kSatEntries; ++i) {
        write16(s, s.a[5] + kNinjaOffSatShadow + static_cast<u32>(i) * 8, 0);
        // The VRAM sprite table keeps its last upload while uploads are
        // suppressed, so clear the Y words there too.
        vdp.pokeVram(satBase + static_cast<u32>(i) * 8, 0);
        vdp.pokeVram(satBase + static_cast<u32>(i) * 8 + 1, 0);
    }
}

int ninjaDoneIndex(const NinjaModState& st) { return st.menu.itemCount ? st.menu.itemCount() : 0; }

// The EXTRAS page is drawn straight into plane-A VRAM ($E000 in title
// mode, 32 columns x 64 rows with the title scroll of 224px, so VRAM row
// 28 is screen line 0). The menu loop re-uploads the shadow buffer and
// the plane-B artwork every frame, so the hook redraws the page and
// re-blanks plane B ($C000) each frame while the page is open.
constexpr u32 kNinjaPlaneB = 0xC000;
constexpr u32 kNinjaPlaneBytes = 0x1000; // 32x64 cells

void ninjaPokeCell(M68KState& s, u32 addr, u16 cell) {
    Vdp& vdp = s.bus->vdp();
    vdp.pokeVram(addr, static_cast<u8>(cell >> 8));
    vdp.pokeVram(addr + 1, static_cast<u8>(cell & 0xFF));
}

void ninjaDrawVramText(M68KState& s, int row, int col, const char* text) {
    const u16 fontBase = read16(s, s.a[5] + kNinjaOffFontBase);
    u32 addr = kNinjaPlaneA + static_cast<u32>(row) * 64 + static_cast<u32>(col) * 2;
    for (; *text; ++text, addr += 2) {
        const int idx = ninjaGlyphIndex(s, *text);
        if (idx < 0) {
            ninjaPokeCell(s, addr, 0);
            ninjaPokeCell(s, addr + 64, 0);
            continue;
        }
        const u16 tile = static_cast<u16>(0x8000 | (fontBase + idx * 2));
        ninjaPokeCell(s, addr, tile);
        ninjaPokeCell(s, addr + 64, static_cast<u16>(tile + 1));
    }
}

void ninjaVramCursor(M68KState& s, int row, int col) {
    const u32 addr = kNinjaPlaneA + static_cast<u32>(row) * 64 + static_cast<u32>(col) * 2;
    const u16 tile = read16(s, s.a[5] + kNinjaOffCursorTile);
    ninjaPokeCell(s, addr, tile);
    ninjaPokeCell(s, addr + 64, static_cast<u16>(tile + 1));
    ninjaPokeCell(s, addr + 2, static_cast<u16>(tile + 2));
    ninjaPokeCell(s, addr + 66, static_cast<u16>(tile + 3));
}

void ninjaBlankPlaneB(M68KState& s) {
    Vdp& vdp = s.bus->vdp();
    for (u32 i = 0; i < kNinjaPlaneBytes; ++i) vdp.pokeVram(kNinjaPlaneB + i, 0);
}

void ninjaDrawScreen(M68KState& s, NinjaModState& st) {
    Vdp& vdp = s.bus->vdp();
    // Clear the visible page rows (VRAM rows 28..55 = screen lines 0..215).
    for (u32 i = 28 * 64; i < 56 * 64; ++i) vdp.pokeVram(kNinjaPlaneA + i, 0);

    ninjaDrawVramText(s, 30, 12, "EXTRAS");
    const int total = ninjaDoneIndex(st) + 1;
    if (st.selected < st.scroll) st.scroll = st.selected;
    if (st.selected >= st.scroll + kVisibleItems) st.scroll = st.selected - kVisibleItems + 1;
    if (st.scroll < 0) st.scroll = 0;
    {
        char info[32];
        std::snprintf(info, sizeof info, "%d-%d OF %d",
                      st.scroll + 1,
                      std::min(st.scroll + kVisibleItems, total), total);
        ninjaDrawVramText(s, 33, 20, info);
    }

    for (int k = 0; k < kVisibleItems; ++k) {
        const int i = st.scroll + k;
        if (i >= ninjaDoneIndex(st) || i >= kMaxItems) break;
        const int row = 36 + k * kRowStep;
        const ExtrasMenuItem it = st.menu.item ? st.menu.item(i) : ExtrasMenuItem{};
        char label[48];
        std::snprintf(label, sizeof label, "%-16s", it.label.c_str());
        ninjaDrawVramText(s, row, 3, label);
        ninjaDrawVramText(s, row, 20, it.value.c_str());
        if (i == st.selected) ninjaVramCursor(s, row, 0);
    }

    {
        char done[48];
        std::snprintf(done, sizeof done, "%-16s", "DONE");
        ninjaDrawVramText(s, 52, 3, done);
        if (st.selected == ninjaDoneIndex(st)) ninjaVramCursor(s, 52, 0);
    }
    ninjaDrawVramText(s, 54, 2, "UP DN SEL LT RT A OK B BACK");
}

void ninjaEnterScreen(M68KState& s, NinjaModState& st) {
    Vdp& vdp = s.bus->vdp();
    st.savedPlaneA.resize(kNinjaPlaneBytes);
    for (u32 i = 0; i < kNinjaPlaneBytes; ++i) st.savedPlaneA[i] = vdp.peekVram(kNinjaPlaneA + i);
    st.savedPlaneB.resize(kNinjaPlaneBytes);
    for (u32 i = 0; i < kNinjaPlaneBytes; ++i) st.savedPlaneB[i] = vdp.peekVram(kNinjaPlaneB + i);
    st.savedSat.resize(kNinjaSatShadowBytes);
    for (u32 i = 0; i < kNinjaSatShadowBytes; ++i)
        st.savedSat[i] = s.bus->read8(s.a[5] + kNinjaOffSatShadow + i);
    ninjaHideSprites(s);
    st.active = true;
    st.selected = 0;
    st.scroll = 0;
    ninjaBlankPlaneB(s);
    ninjaDrawScreen(s, st);
}

void ninjaLeaveScreen(M68KState& s, NinjaModState& st) {
    Vdp& vdp = s.bus->vdp();
    for (u32 i = 0; i < st.savedPlaneA.size(); ++i) vdp.pokeVram(kNinjaPlaneA + i, st.savedPlaneA[i]);
    st.savedPlaneA.clear();
    for (u32 i = 0; i < st.savedPlaneB.size(); ++i) vdp.pokeVram(kNinjaPlaneB + i, st.savedPlaneB[i]);
    st.savedPlaneB.clear();
    for (u32 i = 0; i < st.savedSat.size(); ++i)
        s.bus->write8(s.a[5] + kNinjaOffSatShadow + i, st.savedSat[i]);
    st.savedSat.clear();
    st.active = false;
    ninjaVramEraseCursor(s, kNinjaExtrasRow);
    s.bus->write32(s.a[5] + kNinjaOffRoutine, kNinjaItem2);
    st.current = 2; // back to OPTIONS
}

// Runs once per emulated frame while the EXTRAS page is open (from the
// menu item routine hook, which then exits via that routine's draw-path
// RTS). The pad byte at 17(A5) is already edge-latched by ReadPad.
void ninjaHandleInput(M68KState& s, NinjaModState& st) {
    const u8 edge = s.bus->read8(s.a[5] + kNinjaOffPadEdge);
    if (!edge) return;

    const int total = ninjaDoneIndex(st) + 1;
    if (edge & 0x02) st.selected = (st.selected + 1) % total;        // Down
    if (edge & 0x01) st.selected = (st.selected + total - 1) % total; // Up
    if (st.selected == ninjaDoneIndex(st)) {
        if (edge & 0xC0) { // A or Start confirms DONE
            ninjaLeaveScreen(s, st);
            return;
        }
    } else {
        if ((edge & 0x04) && st.menu.adjust) st.menu.adjust(st.selected, -1); // Left
        if ((edge & 0x08) && st.menu.adjust) st.menu.adjust(st.selected, 1);  // Right
        if ((edge & 0x40) && st.menu.adjust) st.menu.adjust(st.selected, 1);  // A cycles
    }
    if (edge & 0x10) { // B: back to the menu
        ninjaLeaveScreen(s, st);
        return;
    }
    ninjaDrawScreen(s, st);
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

void installGa2ExtrasMod(Machine& machine, ExtrasMenu menu) {
    auto state = std::make_shared<Ga2ModState>();
    state->menu = std::move(menu);

    // State-$0C per-frame menu tick. While the menu is up this keeps the
    // EXTRAS label under OPTIONS; while the page is open it drives the
    // page input and skips the game's own menu update for that frame.
    machine.setHook(kGa2MenuTick, [state](M68KState& s) {
        if (!state->active) {
            ga2DrawLabel(s, *state);
            return;
        }
        ga2HandleInput(s, *state);
        if (state->active) ga2HideSprites(s, *state);
        s.pc = kGa2MenuTickDone;
    });

    // One more menu entry: the count in D3 drives the cursor wrap. The
    // update subroutine is shared with the submenu and the OPTIONS screen,
    // so only the title menu's call site (return address $D3AE) counts.
    machine.setHook(kGa2CursorUpdate, [](M68KState& s) {
        if (m68k_read32(s, s.a[7]) == kGa2ArrowStore) s.d[3] += 1;
    });

    // The game's arrow streams only cover the original entries; for the
    // added one, store the cursor, move the arrow cell to row 26 and
    // return to the caller (its return address is on the stack).
    machine.setHook(kGa2ArrowStore, [state](M68KState& s) {
        if (state->active) return;
        if ((s.d[2] & 0xFF) != ga2ExtrasIndex(s)) return;
        s.bus->write8(kGa2Cursor, static_cast<u8>(s.d[2] & 0xFF));
        ga2PokeCell(s, kGa2PlaneB + 20 * 128 + 16 * 2, 0xC000);
        ga2PokeCell(s, kGa2PlaneB + 22 * 128 + 16 * 2, 0xC000);
        ga2PokeCell(s, kGa2PlaneB + 24 * 128 + 16 * 2, 0xC000);
        ga2PokeCell(s, kGa2ArrowAddr, 0xC02A);
        s.pc = m68k_pop32(s);
    });

    // While the page is open, keep the confirm dispatch from seeing the
    // navigation buttons: the byte it polls is zeroed after the per-frame
    // work for this frame has run.
    machine.setHook(kGa2ConfirmCheck, [state](M68KState& s) {
        if (state->active) {
            s.bus->write8(kGa2PadButtons, 0);
            ga2HideSprites(s, *state);
            return;
        }
        // Outside the menu state (submenu, OPTIONS, game) the label must
        // not linger on row 26; the menu tick redraws it on re-entry.
        if (s.bus->read8(0xFF07A0) != 0x0C) ga2ClearLabel(s, *state);
    });

    // EXTRAS chosen in the dispatch: open the page and continue the menu
    // wait loop instead of switching to the game's next state.
    machine.setHook(kGa2DispatchCmp, [state](M68KState& s) {
        if (state->active) return;
        if (static_cast<u32>(s.bus->read8(kGa2Cursor)) != ga2ExtrasIndex(s)) return;
        ga2EnterScreen(s, *state);
        s.pc = kGa2DispatchLoop;
    });
}

void installGa1ExtrasMod(Machine& machine, ExtrasMenu menu) {
    auto state = std::make_shared<Ga1ModState>();
    state->menu = std::move(menu);

    // Mode-menu tick (state $08). Not active: keep the EXTRAS label under
    // OPTIONS and extend the cursor wrap from four entries to five (the
    // game's ANDI #3 would otherwise swallow the added entry). Active:
    // drive the page input for this frame and exit via the normal path.
    machine.setHook(kGa1MenuTick, [state](M68KState& s) {
        if (state->active) {
            ga1HandleInput(s, *state);
            if (state->active) ga1HideSprites(s);
            s.pc = kGa1MenuExit;
            return;
        }
        ga1DrawLabel(s, *state);
        const u8 pad = s.bus->read8(kGa1Pad);
        if (pad & 0xF0) return; // confirm dispatch below handles buttons
        const int cursor = s.bus->read8(kGa1Cursor);
        int next = cursor;
        if (pad & 0x01) next = (cursor + kGa1MenuItems - 1) % kGa1MenuItems;
        else if (pad & 0x02) next = (cursor + 1) % kGa1MenuItems;
        else return;
        s.bus->write8(kGa1Cursor, static_cast<u8>(next));
        s.d[0] = static_cast<u32>(next);
        s.pc = kGa1MenuNext;
    });

    // Confirm dispatch: EXTRAS (cursor 4) opens the page; any other entry
    // clears the label before the game's own dispatch runs.
    machine.setHook(kGa1Dispatch, [state](M68KState& s) {
        if (state->active) return;
        if (s.bus->read8(kGa1Cursor) != kGa1MenuItems - 1) {
            ga1ClearLabel(s, *state);
            return;
        }
        ga1EnterScreen(s, *state);
        s.pc = kGa1MenuExit;
    });
}

void installGa3ExtrasMod(Machine& machine, ExtrasMenu menu) {
    auto state = std::make_shared<Ga3ModState>();
    state->menu = std::move(menu);

    // Title-menu tick. Not active: keep the EXTRAS label below OPTIONS.
    // Active: drive the page input for this frame and exit via the
    // tick's no-button RTS, skipping the game's own menu update.
    machine.setHook(kGa3MenuTick, [state](M68KState& s) {
        if (!state->active) {
            ga3DrawLabel(s, *state);
            return;
        }
        ga3HandleInput(s, *state);
        if (state->active) ga3HideSprites(s);
        s.pc = kGa3MenuTickRts;
    });

    // Cursor move: mirror the game's index-1 skip (active unless the
    // mode byte at $FFF089 is $0D) but wrap over five entries instead
    // of four. The ANDI #3 wrap at $15028 is skipped inline (the JIT
    // does not re-check hooks for a redirected PC, and the ANDI would
    // clear the EXTRAS bit); the row-25 arrow cell the game's clear
    // loop does not cover is cleared here when moving off EXTRAS.
    machine.setHook(kGa3CursorAdd, [state](M68KState& s) {
        if (state->active) return;
        const int delta = static_cast<s16>(s.d[1] & 0xFFFF);
        int next = static_cast<s16>(read16(s, kGa3CursorWord)) + delta;
        if (next == 1 && s.bus->read8(kGa3ModeByte) != kGa3ModeDefault) next += delta;
        next %= kGa3MenuItems;
        if (next < 0) next += kGa3MenuItems;
        write16(s, kGa3CursorWord, static_cast<u16>(next));
        if (next != kGa3MenuItems - 1) ga3PokeCell(s, kGa3ArrowAddr, 0x0000);
        s.pc = kGa3AfterWrap;
    });

    // Cursor wrap (ANDI #3) reached by branch from the tick helper:
    // skip the ANDI (the five-entry wrap is computed in the move hook)
    // and clear the row-25 arrow cell when the cursor is not on EXTRAS.
    machine.setHook(kGa3CursorWrap, [state](M68KState& s) {
        if (state->active) return;
        if (read16(s, kGa3CursorWord) != kGa3MenuItems - 1)
            ga3PokeCell(s, kGa3ArrowAddr, 0x0000);
        s.pc = kGa3AfterWrap;
    });

    // Confirm dispatch: EXTRAS (cursor 4) opens the page and returns
    // via the tick's no-button RTS; any other entry clears the label
    // before the game's own dispatch runs.
    machine.setHook(kGa3Dispatch, [state](M68KState& s) {
        if (state->active) return;
        if (read16(s, kGa3CursorWord) != kGa3MenuItems - 1) {
            ga3ClearLabel(s, *state);
            return;
        }
        ga3EnterScreen(s, *state);
        s.pc = kGa3MenuTickRts;
    });
}

void installNinjaExtrasMod(Machine& machine, ExtrasMenu menu) {
    auto state = std::make_shared<NinjaModState>();
    state->menu = std::move(menu);

    // Menu item entries. While the page is open each entry drives the
    // page input for this frame and exits via that routine's draw-path
    // RTS. Otherwise the entry only records the current selection and
    // keeps the EXTRAS label drawn below OPTIONS.
    machine.setHook(kNinjaItem0, [state](M68KState& s) {
        if (state->active) {
            ninjaHandleInput(s, *state);
            if (state->active) {
                // Hold off the attract-mode timeout (menu idle counter at
                // 6092(A5), checked by the loop after the routine call).
                write16(s, s.a[5] + 0x17CC, 0);
                ninjaBlankPlaneB(s);
                ninjaDrawScreen(s, *state);
                ninjaHideSprites(s);
            }
            s.pc = kNinjaItem0Done;
            return;
        }
        state->current = 0;
        ninjaVramEraseCursor(s, kNinjaExtrasRow);
        ninjaDrawLabel(s, *state);
    });
    machine.setHook(kNinjaItem1, [state](M68KState& s) {
        if (state->active) {
            ninjaHandleInput(s, *state);
            if (state->active) {
                // Hold off the attract-mode timeout (menu idle counter at
                // 6092(A5), checked by the loop after the routine call).
                write16(s, s.a[5] + 0x17CC, 0);
                ninjaBlankPlaneB(s);
                ninjaDrawScreen(s, *state);
                ninjaHideSprites(s);
            }
            s.pc = kNinjaItem1Done;
            return;
        }
        state->current = 1;
        ninjaVramEraseCursor(s, kNinjaExtrasRow);
        ninjaDrawLabel(s, *state);
    });
    machine.setHook(kNinjaItem2, [state](M68KState& s) {
        if (state->active) {
            ninjaHandleInput(s, *state);
            if (state->active) {
                // Hold off the attract-mode timeout (menu idle counter at
                // 6092(A5), checked by the loop after the routine call).
                write16(s, s.a[5] + 0x17CC, 0);
                ninjaBlankPlaneB(s);
                ninjaDrawScreen(s, *state);
                ninjaHideSprites(s);
            }
            s.pc = kNinjaItem2Done;
            return;
        }
        if (state->current == 3) {
            // EXTRAS is routed through the OPTIONS routine address; the
            // game's own OPTIONS logic is replaced here while current.
            // The buffer erase for the previous item's cursor does not
            // reliably reach VRAM (the upload queue lands it elsewhere),
            // so clear the stale cursor cells in VRAM directly.
            for (int r : {42, 46}) {
                for (int i = 0; i < 2; ++i) {
                    ninjaPokeCell(s, kNinjaPlaneA + static_cast<u32>(r) * 64 + 8 + i * 2, 0);
                    ninjaPokeCell(s, kNinjaPlaneA + static_cast<u32>(r + 1) * 64 + 8 + i * 2, 0);
                }
            }
            const u32 a5 = s.a[5];
            const u8 edge = s.bus->read8(a5 + kNinjaOffPadEdge);
            ninjaDrawLabel(s, *state);
            ninjaVramCursor(s, kNinjaExtrasRow, kNinjaCursorCol);
            if (edge & 0x02) { // Down: wrap to 1 PLAYER
                ninjaVramEraseCursor(s, kNinjaExtrasRow);
                state->current = 0;
                s.bus->write32(a5 + kNinjaOffRoutine, kNinjaItem0);
            } else if (edge & 0x01) { // Up: previous item (2 PLAYER only if present)
                ninjaVramEraseCursor(s, kNinjaExtrasRow);
                if (s.bus->read8(a5 + kNinjaOffP2Present) != 0) {
                    state->current = 1;
                    s.bus->write32(a5 + kNinjaOffRoutine, kNinjaItem1);
                } else {
                    state->current = 0;
                    s.bus->write32(a5 + kNinjaOffRoutine, kNinjaItem0);
                }
            } else if (edge & 0xC0) { // A/Start: open the page
                ninjaEnterScreen(s, *state);
            }
            s.pc = kNinjaItem2Done;
            return;
        }
        state->current = 2;
        ninjaVramEraseCursor(s, kNinjaExtrasRow);
        ninjaDrawLabel(s, *state);
    });

    // Wrap from 1 PLAYER upward lands on EXTRAS instead of OPTIONS.
    machine.setHook(kNinjaItem0Prev, [state](M68KState& s) {
        if (state->active) return;
        ninjaVramEraseCursor(s, 42);
        ninjaVramCursor(s, kNinjaExtrasRow, kNinjaCursorCol);
        state->current = 3;
        s.bus->write32(s.a[5] + kNinjaOffRoutine, kNinjaItem2);
        s.pc = kNinjaItem0PrevDone;
    });

    // Wrap from OPTIONS downward lands on EXTRAS instead of 1 PLAYER.
    machine.setHook(kNinjaItem2Next, [state](M68KState& s) {
        if (state->active || state->current != 2) return;
        ninjaVramEraseCursor(s, 46);
        ninjaVramCursor(s, kNinjaExtrasRow, kNinjaCursorCol);
        state->current = 3;
        s.bus->write32(s.a[5] + kNinjaOffRoutine, kNinjaItem2);
        s.pc = kNinjaItem2NextDone;
    });

    // While the page is open, suppress the game's queued VRAM uploads:
    // they run mid-frame from the frame-update callees and would paint
    // the title artwork (plane B) and menu buffer (plane A) back over
    // the page. The queue is reset every frame by the menu loop, so
    // skipping the executor ($904B2, RTS at $9050C) loses nothing.
    machine.setHook(0x904B2, [state](M68KState& s) {
        if (state->active) s.pc = 0x9050C;
    });

    // The label must not linger once the menu is left: every exit path
    // (a confirmed entry fading out at $92CC8, or a confirm setting the
    // mode/lock bytes first) clears it here.
    machine.setHook(kNinjaFadeOut, [state](M68KState& s) {
        if (!state->active) ninjaClearLabel(s, *state);
    });
    machine.setHook(0x92D5A, [state](M68KState& s) {
        if (!state->active) ninjaClearLabel(s, *state);
    });
    machine.setHook(0x92DC4, [state](M68KState& s) {
        if (!state->active) ninjaClearLabel(s, *state);
    });
    machine.setHook(0x92E24, [state](M68KState& s) {
        if (!state->active) ninjaClearLabel(s, *state);
    });
}

} // namespace md
