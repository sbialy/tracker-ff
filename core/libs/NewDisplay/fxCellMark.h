#ifndef _FX_CELL_MARK_H_
#define _FX_CELL_MARK_H_

// The FX type character of a pattern cell sits in a filled box, so a digit type followed by its value ("5" and 200)
// does not read as one number. Shared by the vertical and the horizontal pattern view.
// The box takes the colour the cell text would have, the glyph is punched out in the background colour (black or white
// when the two are too close, the dimmed tracks keep the background so they stay quiet).
//
// Three passes over the cells keep the display list short (the stored list of the tracker control has 8 KB): all boxes
// in one RECTS run, all type glyphs, then the rest of every cell's text. Switching between RECTS and BITMAPS for each
// cell took 11 words a cell and the full grid reached 8,088 of 8,192 bytes.

static constexpr uint32_t kNoGlyphColor = 0xFFFFFFFFu;

struct FxCell
{
    char* text;     // type character, then the value
    int16_t x;      // as given to String2Bitmaps
    int16_t y;      // the middle of the glyph
    uint32_t color; // the colour the cell text has
};

// An FX is set when the first character is its type. A "m" or "V" with three dashes is the empty column of the
// micro-move / volume view, it stays plain like the "---" of an empty FX slot.
static inline bool fxCellMarked(const char* t)
{
    if (t[0] == '-' || t[0] == 0)
    {
        return false;
    }
    return !((t[0] == 'm' || t[0] == 'V') && t[1] == '-' && t[2] == '-' && t[3] == '-');
}

static inline uint16_t fxMarkLum(uint32_t c)
{
    return (uint16_t)((((c >> 16) & 255) * 2 + ((c >> 8) & 255) * 5 + (c & 255)) >> 3);
}

static inline uint32_t fxGlyphColor(uint32_t box, uint32_t bg, bool dim)
{
    if (dim)
    {
        return bg;
    }
    const int16_t lb = fxMarkLum(box);
    const int16_t ld = lb - (int16_t)fxMarkLum(bg);
    if (ld >= 96 || ld <= -96)
    {
        return bg;
    }
    return lb >= 128 ? 0x000000u : 0xFFFFFFu;
}

// advance of the type character as String2Bitmaps steps it
static inline uint8_t fxMarkAdvance(const uint8_t* fontData, const char* t)
{
    if ((t[0] == '-' && t[1] == '-') || (t[1] == '-' && t[2] == '-'))
    {
        return 11;
    }
    return fontData[(uint8_t)t[0]];
}

// a function reference, so the colour logic of a column is compiled once and not once for every pass
struct FxVisit
{
    void* ctx;
    void (*fn)(void*, const FxCell&);
    void operator()(const FxCell& c) const { fn(ctx, c); }
};
template <class F>
static inline FxVisit fxVisit(F& f)
{
    return FxVisit{&f, [](void* p, const FxCell& c) { (*static_cast<F*>(p))(c); }};
}

// each(visit): calls visit(FxCell) for every cell of the column, in drawing order
// text(cell, length, colour, skipFirst): String2Bitmaps of the cell with that colour, skipFirst leaves out the type character
template <class Each, class Text>
static inline void fxCellPasses(Each each, const strFont* font, uint32_t bg, uint32_t dimColor, uint32_t& lastFontColor, int8_t length, Text text)
{
    const int16_t fh = font->height;
    uint32_t last = kNoGlyphColor;
    bool open = false;
    auto boxes = [&](const FxCell& c) {
        if (!fxCellMarked(c.text))
        {
            return;
        }
        if (!open)
        {
            API_LINE_WIDTH(16); // below 16 the model (and the chip) draw a rect at that fraction of its alpha
            API_BEGIN(RECTS);
            open = true;
        }
        if (c.color != last)
        {
            API_COLOR(c.color);
            last = c.color;
        }
        API_VERTEX2F(c.x - 1, c.y - fh / 2 + 2);
        API_VERTEX2F(c.x + fxMarkAdvance(font->data, c.text) - 2, c.y + fh / 2 - 3);
    };
    each(fxVisit(boxes));
    if (open)
    {
        API_END();
        lastFontColor = kNoGlyphColor;
    }
    API_BEGIN(BITMAPS);
    if (open)
    {
        auto glyphs = [&](const FxCell& c) {
            if (fxCellMarked(c.text))
            {
                text(c, 1, fxGlyphColor(c.color, bg, c.color == dimColor), false);
            }
        };
        each(fxVisit(glyphs));
    }
    auto rest = [&](const FxCell& c) { text(c, length, c.color, open && fxCellMarked(c.text)); };
    each(fxVisit(rest));
    API_END();
}

#endif
