#if defined(FEATURE_PLUG_HOST)   // ff_config.h FEATURE_TABLES (Table lite), spelled out: this file includes no FF header first
// The Table page grid (tableGridControl.h). Every word of the display list is written here, glyphs as in partsTable.cpp.
#include "DisplayList.h"
#include "FT812.h"
#include "display.h"
#include "displayControls.h"
#include "tableGridControl.h"

namespace
{
// layout (800 x 480, content y 29-423): the header line, then 16 rows of 22 px
constexpr int kHeadY = 34, kRowY = 76, kRowPitch = 21, kRowH = 19;
constexpr int kNumX = 70;                                    // right edge of the row numbers
constexpr int kColX[8] = { 90, 160, 240, 345, 400, 505, 560, 665 };   // left edges of N, V, FX 1 name, value, FX 2, value, FX 3, value
constexpr int kColW[8] = { 70, 80, 105, 55, 105, 55, 105, 95 };
constexpr int kHeadX[4] = { 90, 250, 410, 570 };
constexpr int kHeadW = 150;
constexpr int kFontText = 2, kFontSmall = 4;   // Regular 14, Regular 12
constexpr uint32_t kGreen = 0x30CB3F;   // the playing row marker: a status colour, the same in every theme
// The colours come from the active theme (the list colour sets: the page is a list of rows) and are read at every update, so a theme
// change shows at the next draw. With the built-in dark theme: bg 0A0A0A, dim 5B5B5B, text FFFFFF, cursor box FFFFFF with the background colour as its text
struct Pal
{
    uint32_t bg, dim, text, white, sel, red;
};
// a colour a third of the way from a to b, per channel: the dim text is the theme's text colour faded into its own background, so it stays
// readable on a dark, a light and a custom theme alike (the list sets' own dim entry is dark grey on the Whiteout background)
uint32_t fade(uint32_t a, uint32_t b)
{
    uint32_t o = 0;
    for (int sh = 0; sh < 24; sh += 8) o |= (((((a >> sh) & 0xFF) * 2 + ((b >> sh) & 0xFF)) / 3) & 0xFF) << sh;
    return o;
}
Pal pal()
{
    const Theme& t = display.getTheme();
    const uint32_t bg = t.inactiveListColors[3] & 0xFFFFFF, text = t.inactiveListColors[1] & 0xFFFFFF;
    return { bg, fade(bg, text), text, t.activeListColors[1], t.inactiveListColors[0], t.activeLabelsColors[2] };
}
const char* const kColName[8] = { "N", "V mult", "FX1", "Val", "FX2", "Val", "FX3", "Val" };
}   // namespace

cTableGrid::cTableGrid(strControlProperties* properties)
  : cDisplayControl(controlIdTableGrid, 2)
{
    autoRefresh = false;
    colors = nullptr;
    colorsCount = 0;
    if (properties == nullptr)
    {
        posX = posY = 0;
        width = height = 0;
        style = 0;
        value = 0;
        text = nullptr;
        return;
    }
    posX = properties->x;
    posY = properties->y;
    width = properties->w;
    height = properties->h;
    style = properties->style;
    value = properties->value;
    text = properties->text;
}

// The words are display-list words. cDisplay::buildControl captures every control into an MCU display list (DisplayList.h), so they go
// to the open capture: written to the chip's command FIFO they would miss the control's list and the grid would stay blank.
void cTableGrid::w(uint32_t word)
{
    displayList::put(word);
}

void cTableGrid::rect(int x0, int y0, int x1, int y1)
{
    w(VERTEX2F(x0, y0));
    w(VERTEX2F(x1, y1));
}

int cTableGrid::textWidth(int font, const char* s) const
{
    int x = 0;
    for (; *s; s++) x += fonts[font].data[(uint8_t)*s & 127];
    return x;
}

// inside BEGIN(BITMAPS)
void cTableGrid::glyphs(int x, int y, int font, const char* s, int align)
{
    if (align == 1) x -= textWidth(font, s) / 2;
    const int h = fonts[font].handle;
    if (lastHandle != h) { w(BITMAP_HANDLE(h)); lastHandle = h; }   // as string2Bitmaps: bind the font, do not rely on VERTEX2II alone
    for (; *s; s++)
    {
        const uint8_t c = (uint8_t)*s & 127;
        if (fonts[font].data[c] == 0)
            continue;   // an empty glyph, as string2Bitmaps skips it
        if (x >= 0 && y >= 0 && x < 512 && y < 512)
        {
            w(VERTEX2II(x, y, h, c));
            lastCell = lastHandle = -1;
        }
        else if (x >= 0 && y >= 0)
        {
            if (lastHandle != h) { w(BITMAP_HANDLE(h)); lastHandle = h; }
            if (lastCell != c) { w(CELL(c)); lastCell = c; }
            w(VERTEX2F(x, y));
        }
        x += fonts[font].data[c];
    }
}

void cTableGrid::update()
{
    lastCell = lastHandle = -1;
    if (style & kTrackGridStyle)
    {
        if (t != nullptr)
        {
            if (t->menu) eqMenu();
            else tracks(0, 8, true);
        }
        return;
    }
    if (d == nullptr) return;
    // as string2Bitmaps (displayControls.cpp): own graphics context, alpha and blend set here, not inherited from an earlier control
    w(SAVE_CONTEXT());
    w(COLOR_A(255));
    w(BLEND_FUNC(SRC_ALPHA, ONE_MINUS_SRC_ALPHA));
    // background, the selected rows, the playing row, the cursor box
    const Pal pc = pal();
    w(LINE_WIDTH(16));
    w(BEGIN(RECTS));
    w((4UL << 24) | pc.bg);
    rect(posX, posY, posX + width, posY + height);
    const int curRow = d->row & 15, curCol = d->col & 7;
    if (d->bound)
    {
        if (d->place >= 4 && d->selB > d->selA)
        {
            w((4UL << 24) | pc.sel);
            rect(kColX[0] - 6, kRowY + d->selA * kRowPitch - 1, kColX[7] + kColW[7], kRowY + d->selB * kRowPitch + kRowH);
        }
        if (d->playing >= 0 && d->playing < 16)
        {
            w((4UL << 24) | kGreen);
            const int y = kRowY + d->playing * kRowPitch;
            rect(kNumX + 6, y + 2, kNumX + 12, y + kRowH - 2);
        }
        w((4UL << 24) | pc.white);
        if (d->place < 4)
            rect(kHeadX[d->place] - 6, kHeadY - 3, kHeadX[d->place] + kHeadW - 16, kHeadY + 19);
        else
        {
            const int y = kRowY + curRow * kRowPitch;
            rect(kColX[curCol] - 6, y - 1, kColX[curCol] + kColW[curCol] - 12, y + kRowH);
        }
    }
    else if (d->place < 4)
    {
        w((4UL << 24) | pc.white);
        rect(kHeadX[d->place] - 6, kHeadY - 3, kHeadX[d->place] + kHeadW - 16, kHeadY + 19);
    }
    // the rule under the header
    w((4UL << 24) | pc.dim);
    rect(posX + 10, kHeadY + 22, posX + width - 10, kHeadY + 23);
    if (d->bound && d->rows < 16)
    {   // the end of the rows played (Len)
        w((4UL << 24) | pc.red);
        rect(kNumX - 20, kRowY + d->rows * kRowPitch - 2, kColX[7] + kColW[7], kRowY + d->rows * kRowPitch - 1);
    }
    w(END());

    w(BEGIN(BITMAPS));
    for (int f = 0; f < 4; f++)
    {
        w((4UL << 24) | ((d->place == f) ? pc.bg : (d->bound || f == 0 ? pc.text : pc.dim)));
        glyphs(kHeadX[f], kHeadY, kFontText, d->head[f], 0);
    }
    if (!d->bound)
    {
        w((4UL << 24) | pc.dim);
#ifdef TRACKER_MINI
        // the Mini has no encoder: + and - (interfaceInputs.cpp functMiniPlus1 and the rest) turn the value
        glyphs(posX + width / 2, kRowY + 7 * kRowPitch, kFontText, "No table on this instrument: F1 and + or - bind one", 1);
#else
        glyphs(posX + width / 2, kRowY + 7 * kRowPitch, kFontText, "No table on this instrument: F1 and the encoder bind one", 1);
#endif
        w(END());
        w(RESTORE_CONTEXT());
        return;
    }
    w((4UL << 24) | pc.dim);
    glyphs(kHeadX[3] + 145, kHeadY, kFontText, d->rowTime, 0);
    char b[4];
    for (int r = 0; r < 16; r++)
    {
        const int y = kRowY + r * kRowPitch + 2;
        const bool on = r < d->rows;
        b[0] = char('0' + (r + 1) / 10);
        b[1] = char('0' + (r + 1) % 10);
        b[2] = 0;
        w((4UL << 24) | (r == curRow && d->place >= 4 ? pc.white : pc.dim));
        glyphs(kNumX - textWidth(kFontText, b), y, kFontText, b, 0);
        for (int c = 0; c < 8; c++)
        {
            const char* s = d->cell[r][c];
            const bool cur = d->place >= 4 && r == curRow && c == curCol;
            w((4UL << 24) | (cur ? pc.bg : (!on ? pc.dim : (s[0] ? pc.text : pc.dim))));
            glyphs(kColX[c], y, kFontText, s[0] ? s : c == 0 ? "0" : c == 1 ? "100%" : (c >= 2 && !(c & 1)) ? "- - -" : "- -", 0);
        }
    }
    w((4UL << 24) | pc.dim);
    for (int c = 0; c < 8; c++) glyphs(kColX[c], kRowY - 16, kFontSmall, kColName[c], 0);
    w(END());
    w(RESTORE_CONTEXT());
}

// The Track Settings overview. Rows 76 + r x 21 as the Table page, a label column and 8 setting columns. Stage 1 draws the shapes and the
// first 8 rows, stage 2 the last 8 rows (each stage is one coprocessor list, as the FX picker below)
namespace
{
constexpr int kTNameX = 44, kTNumX = 36;
constexpr int kTColX[8] = { 150, 245, 322, 410, 510, 626, 696, 746 };
constexpr int kTColW[8] = { 90, 70, 80, 95, 110, 66, 46, 50 };
}   // namespace

void cTableGrid::tracks(int from, int to, bool shapes)
{
    w(SAVE_CONTEXT());
    w(COLOR_A(255));
    w(BLEND_FUNC(SRC_ALPHA, ONE_MINUS_SRC_ALPHA));
    const Pal pc = pal();
    const int curRow = t->row & 15;
    const bool edit = t->col < 8;
    if (shapes)
    {
        w(LINE_WIDTH(16));
        w(BEGIN(RECTS));
        w((4UL << 24) | pc.bg);
        rect(posX, posY, posX + width, posY + height);
        w((4UL << 24) | pc.sel);
        rect(kTNumX - 20, kRowY + curRow * kRowPitch - 1, kTColX[7] + kTColW[7], kRowY + curRow * kRowPitch + kRowH);
        if (edit)
        {
            w((4UL << 24) | pc.white);
            rect(kTColX[t->col] - 6, kRowY + curRow * kRowPitch - 1, kTColX[t->col] + kTColW[t->col] - 12, kRowY + curRow * kRowPitch + kRowH);
        }
        w((4UL << 24) | pc.dim);
        rect(posX + 10, kHeadY + 42, posX + width - 10, kHeadY + 43);
        for (int r = 0; r < 16; r++)
        {   // the Vol level bar (20 px) and the Amount bar (centre tick, +- 6 px)
            const int y = kRowY + r * kRowPitch + 6;
            if (t->vol[r] <= 100)
            {
                w((4UL << 24) | pc.dim);
                rect(kTColX[0] + 52, y, kTColX[0] + 72, y + 8);
                w((4UL << 24) | (t->tint[r][0] == kTgRed ? pc.dim : pc.text));
                rect(kTColX[0] + 52, y, kTColX[0] + 52 + t->vol[r] / 5, y + 8);
            }
            if (t->amt[r] != 127)
            {
                const int cx = kTColX[3] + 68;
                w((4UL << 24) | pc.dim);
                rect(cx - 7, y, cx + 7, y + 8);
                w((4UL << 24) | pc.text);
                const int a = t->amt[r] * 6 / 50;
                rect(a < 0 ? cx + a : cx, y, a < 0 ? cx : cx + a, y + 8);
                rect(cx - 1, y - 2, cx, y + 10);
            }
        }
        w(END());
    }
    w(BEGIN(BITMAPS));
    if (shapes)
    {
        w((4UL << 24) | pc.text);
        glyphs(kTNameX - 28, kHeadY, kFontText, t->ctx, 0);
        w((4UL << 24) | pc.dim);
        for (int c = 0; c < 8; c++) glyphs(kTColX[c], kRowY - 16, kFontSmall, t->head[c], 0);
        glyphs(kTNumX - 28, kRowY - 16, kFontSmall, "Track", 0);
    }
    char b[4];
    for (int r = from; r < to; r++)
    {
        const int y = kRowY + r * kRowPitch + 2;
        b[0] = char('0' + (r + 1) / 10);
        b[1] = char('0' + (r + 1) % 10);
        b[2] = 0;
        w((4UL << 24) | pc.dim);
        glyphs(kTNumX - textWidth(kFontText, b), y, kFontText, b, 0);
        w((4UL << 24) | (r == curRow ? pc.white : pc.text));
        glyphs(kTNameX, y, kFontText, t->name[r], 0);
        for (int c = 0; c < 8; c++)
        {
            const char* s = t->cell[r][c];
            const bool cur = edit && r == curRow && c == t->col;
            uint32_t col = t->tint[r][c] == kTgGreen ? kGreen : (t->tint[r][c] == kTgRed ? pc.red : (t->tint[r][c] == kTgDim || !s[0] ? pc.dim : pc.text));
            w((4UL << 24) | (cur ? pc.bg : col));
            glyphs(kTColX[c], y, kFontText, s[0] ? s : "- -", 0);
        }
    }
    w(END());
    w(RESTORE_CONTEXT());
}

// The Track EQ menu, the look of the Track Settings grid: the header strip, the column heads in the small font, a row stripe, a white frame on the cell
// under the cursor, the three bands as rows of 30 px (the bands are few, the cells get room: "High shelf" and "3.15 kHz" fit with a gap). One type size
// (kFontText), the heads as on the overview. The columns are the F-keys F1..F5 (Bank, Type, Freq, Gain, Q), row = the band, col = the parameter (8 none).
// Everything in one coprocessor list (about 160 words)
namespace
{
constexpr int kEqRowPitch = 30, kEqRowH = 26;
constexpr int kEqColX[5] = { 150, 270, 420, 560, 680 };
constexpr int kEqColW[5] = { 120, 150, 140, 120, 90 };
}   // namespace

void cTableGrid::eqMenu()
{
    w(SAVE_CONTEXT());
    w(COLOR_A(255));
    w(BLEND_FUNC(SRC_ALPHA, ONE_MINUS_SRC_ALPHA));
    const Pal pc = pal();
    const int curRow = t->row < 3 ? t->row : 0;
    const bool edit = t->col < 5;
    w(LINE_WIDTH(16));
    w(BEGIN(RECTS));
    w((4UL << 24) | pc.bg);
    rect(posX, posY, posX + width, posY + height);
    w((4UL << 24) | pc.sel);
    rect(kTNumX - 20, kRowY + curRow * kEqRowPitch - 2, kEqColX[4] + kEqColW[4], kRowY + curRow * kEqRowPitch + kEqRowH);
    if (edit)
    {
        w((4UL << 24) | pc.white);
        rect(kEqColX[t->col] - 6, kRowY + curRow * kEqRowPitch - 2, kEqColX[t->col] + kEqColW[t->col] - 12, kRowY + curRow * kEqRowPitch + kEqRowH);
    }
    w((4UL << 24) | pc.dim);
    rect(posX + 10, kHeadY + 42, posX + width - 10, kHeadY + 43);
    w(END());
    w(BEGIN(BITMAPS));
    w((4UL << 24) | pc.text);
    glyphs(kTNameX - 28, kHeadY, kFontText, t->ctx, 0);
    w((4UL << 24) | pc.dim);
    for (int c = 0; c < 5; c++) glyphs(kEqColX[c], kRowY - 16, kFontSmall, t->head[c], 0);
    glyphs(kTNumX - 28, kRowY - 16, kFontSmall, "Band", 0);
    for (int r = 0; r < 3; r++)
    {
        const int y = kRowY + r * kEqRowPitch + 3;
        w((4UL << 24) | (r == curRow ? pc.white : pc.text));
        glyphs(kTNameX, y, kFontText, t->name[r], 0);
        for (int c = 0; c < 5; c++)
        {
            const bool cur = edit && r == curRow && c == t->col;
            w((4UL << 24) | (cur ? pc.bg : (t->tint[r][c] == kTgDim && r != curRow ? pc.dim : pc.text)));   // an off band reads dim unless it is the row being edited
            glyphs(kEqColX[c], y, kFontText, t->cell[r][c], 0);
        }
    }
    w(END());
    w(RESTORE_CONTEXT());
}

// Stage 2, the FX picker. Each stage is one coprocessor list, written in one SPI burst into the 4 KB command FIFO (display.cpp step1).
// The grid and the panel in one list came to 1,059 words (4,236 B): over the 4,092 B the ring holds, the list wrapped over its own
// start and the unit never showed the panel (the sim did until eve_model.cpp got the FIFO limit). Apart, about 460 and 600 words
void cTableGrid::update2()
{
    lastCell = lastHandle = -1;
    if (style & kTrackGridStyle)
    {   // the second coprocessor list: the glyphs of the last 8 rows (one list holds 1,023 words)
        if (t != nullptr && !t->menu) tracks(8, 16, false);
        return;
    }
    if (d != nullptr && d->bound && d->pickN) pick();
}

// The FX picker over the grid: a panel of columns filled down, the selected entry as a white bar, its long name and a hint under it
void cTableGrid::pick()
{
    w(SAVE_CONTEXT());
    w(COLOR_A(255));
    w(BLEND_FUNC(SRC_ALPHA, ONE_MINUS_SRC_ALPHA));
    const Pal pc = pal();
    constexpr int kX0 = 16, kX1 = 784, kY0 = 58, kPitchX = 152, kPitchY = 22, kListY = kY0 + 30;   // 5 columns of 152 px (4 of 178 before), the panel 16 px from the edges: "CC A / MACRO 1" ends 18 px before the next column
    static_assert(kPitchX * kTablePickCols <= kX1 - kX0, "the picker columns fit the panel");
    const int yEnd = kListY + kTablePickRows * kPitchY;
    w(BEGIN(RECTS));
    w((4UL << 24) | pc.dim);
    rect(kX0 - 2, kY0 - 2, kX1 + 2, yEnd + 56);
    w((4UL << 24) | pc.bg);
    rect(kX0, kY0, kX1, yEnd + 54);
    const int sx = kX0 + 12 + (d->pickSel / kTablePickRows) * kPitchX, sy = kListY + (d->pickSel % kTablePickRows) * kPitchY;
    w((4UL << 24) | pc.white);
    rect(sx - 6, sy - 1, sx + kPitchX - 12, sy + kRowH);
    w(END());
    w(BEGIN(BITMAPS));
    char b[2] = { 0, 0 };
    w((4UL << 24) | pc.text);
    glyphs(kX0 + 12, kY0 + 5, kFontText, d->pickHint, 0);
    for (int i = 0; i < d->pickN; i++)
    {
        const int x = kX0 + 12 + (i / kTablePickRows) * kPitchX, y = kListY + (i % kTablePickRows) * kPitchY + 2;
        const bool sel = i == d->pickSel;
        w((4UL << 24) | (sel ? pc.bg : pc.dim));
        b[0] = d->pickLetter[i];
        glyphs(x, y, kFontText, b, 0);
        w((4UL << 24) | (sel ? pc.bg : pc.text));
        glyphs(x + 22, y, kFontText, d->pickName[i], 0);
    }
    w((4UL << 24) | pc.text);
    glyphs(kX0 + 12, yEnd + 8, kFontText, d->pickLong, 0);
    w((4UL << 24) | pc.dim);
#ifdef TRACKER_MINI
    glyphs(kX0 + 12, yEnd + 32, kFontSmall, "Arrows or + - to choose. Release the key to set. Delete: none", 0);
#else
    glyphs(kX0 + 12, yEnd + 32, kFontSmall, "Arrows, encoder or pad to choose. Release the key to set. Delete: none", 0);
#endif
    w(END());
    w(RESTORE_CONTEXT());
}
#endif
