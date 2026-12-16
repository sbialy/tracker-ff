#ifndef LIBS_NEWDISPLAY_TABLEGRID_H_
#define LIBS_NEWDISPLAY_TABLEGRID_H_

// The Table page of the instrument editor (core/interface/instrumentEditor/TablePage.cpp, Table lite core/source/tables.h): a header
// with the four table fields and 16 rows of eight cells (N, V, then FX 1, 2 and 3 as a name cell and a value cell each). The page formats every text, the control only draws: glyphs as
// VERTEX2II / CELL + VERTEX2F words, about 400 display list words with every cell filled.
#include "displayControls.h"

// The FX picker: columns of kTablePickRows filled down, 5 columns (gapfill-tblpick: the 4th column of 11 was full, a 12th row would not
// fit under the 423 px content area, so the send effect FX start a 5th column) = 55 slots, 51 FX and a blank one
constexpr int kTablePickRows = 11;   // 4 columns of it held 44 entries (gapfill-g8, 10 in g1, 9 before)
constexpr int kTablePickCols = 5;
constexpr int kTablePickMax = kTablePickRows * kTablePickCols;

// plain data (no initialisers): it lives in SDRAM, which a static constructor must not touch
struct table_grid_data_t
{
    char head[4][16];       // the four header fields: Table, Tic, Len, Mode
    char rowTime[10];       // the row time at the current BPM ("62ms"), "" = none, drawn dim right of the header
    char cell[16][8][10];   // per row: N, V, FX 1 name ("V Vol"), its value, FX 2 name, value, FX 3 name, value ("" = empty, drawn as dots)
    uint8_t rows;           // rows played (Len): the rows after it are dimmed
    uint8_t place;          // 0..3 a header field has the cursor, 4 the grid
    uint8_t row;            // the cursor row
    uint8_t col;            // the cursor column 0..7
    uint8_t selA, selB;     // the selected rows (Copy and Clear), selA <= selB
    uint8_t bound;          // 0: the instrument has no table (the grid shows a hint)
    int8_t playing;         // the row a track plays now, -1 none
    // the FX picker (held Fx key): every FX a row takes at once, kTablePickCols columns of kTablePickRows, filled down. 0 entries = no picker
    uint8_t pickN;
    uint8_t pickSel;        // the entry the cursor is on
    const char* pickName[kTablePickMax];   // the short names (flash strings)
    char pickLetter[kTablePickMax];    // the pattern editor's letter of each FX
    char pickLong[32];      // the long name of the selected entry, the title line
    char pickHint[16];      // the row the pick is for
};


// The Track Settings overview of the Master cycle (synth-open/plug_ui.cpp trackUi*): 16 track rows by 8 setting columns, the second style of
// the same control (style kTrackGridStyle) so the grid helpers are shared. Plain data, drawn as given (the page formats every text).
constexpr uint32_t kTrackGridStyle = 1u << 20;   // a style bit of its own: bit 0 is controlStyleShow, which every shown Table grid has
enum : uint8_t { kTgText, kTgDim, kTgGreen, kTgRed };   // the tint of a cell
struct track_grid_data_t
{
    char head[8][8];        // the column heads (F1..F8)
    char cell[16][8][11];   // per row and column, "" = empty (dots)
    char name[16][9];       // the row label
    uint8_t tint[16][8];    // kTgText.. per cell
    uint8_t vol[16];        // the Vol bar 0..100, 255 none
    int8_t amt[16];         // the Amount bar -50..50, 127 none
    uint8_t row;            // the highlighted track 0..15
    uint8_t col;            // the cell frame column 0..7, 8 = view mode (no frame, the row only)
    char ctx[56];           // the read only header line (scale, root, tuning, transpose, duck depth), "" = none
    // the Track EQ menu (synth-open/track_ui.cpp): a table of 3 band rows (name, cell, head, tint, ctx) by the columns Bank, Type, Freq, Gain and Q, drawn instead of the
    // grid. row is the band, col the parameter (8 = none)
    uint8_t menu;           // 0 the grid, 1 the menu
};

class cTableGrid : public cDisplayControl
{
  public:
    cTableGrid(strControlProperties* properties = nullptr);
    virtual ~cTableGrid() {}

    virtual void update();
    virtual void update2();   // stage 2: the FX picker panel (its own coprocessor list, see tableGrid.cpp)
    virtual void update3() {}
    virtual void update4() {}

    virtual void setStyle(uint32_t style) { this->style = style; }
    virtual void setText(const char*) {}
    virtual void setValue(int value) { this->value = value; }
    virtual void setColors(const uint32_t* colors) { this->colors = colors; }
    virtual void setData(void* data)
    {
        if (style & kTrackGridStyle) t = (track_grid_data_t*)data;
        else d = (table_grid_data_t*)data;
    }

  private:
    table_grid_data_t* d = nullptr;
    track_grid_data_t* t = nullptr;
    void tracks(int from, int to, bool shapes);   // the Track Settings style: shapes (stage 1) or the glyphs of rows from..to
    void eqMenu();                                // the Track EQ menu in place of the grid (stage 1 draws all of it)
    int lastCell = -1;
    int lastHandle = -1;

    void w(uint32_t word);
    void pick();
    void rect(int x0, int y0, int x1, int y1);
    void glyphs(int x, int y, int font, const char* s, int align);   // align 0 left, 1 centre; y is the top
    int textWidth(int font, const char* s) const;
};

#endif
