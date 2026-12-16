

#include "FT812.h"
#include <string.h>

#include "displayControls.h"
#include "log.h"

DisplayDriver* cDisplayControl::displayDriver;

uint16_t getTextWidth(const strFont* font, const char* text, uint16_t length)
{
    uint16_t width = 0;

    for (uint16_t i = 0; i < length && text[i] != 0; i++)
    {
        width += font->data[(uint8_t)text[i]];
    }

    return width;
}

uint16_t getMaxTextLengthThatFitSpecificWidth(const strFont* font,
                                              const char* text,
                                              uint16_t widthLimit)
{
    int strLen = strlen(text);
    int sumWidth = 0;
    int length = 0;

    for (uint16_t i = 0; i < strLen && text[i] != 0; i++)
    {
        sumWidth += font->data[(uint8_t)text[i]];

        if (sumWidth <= widthLimit)
        {
            length++;
        }
    }

    return length;
}

void cDisplayControl::drawGlyphs(int16_t x, int16_t y, const char* text, int32_t length)
{
    if (font == nullptr || text == nullptr || y > 479 || y < -(int16_t)font->height)
        return;

    for (int32_t i = 0; length <= 0 || i < length; i++)
    {
        const uint8_t ch = (uint8_t)text[i];
        if (ch == 0)
            break; // a text box may ask for more than is left of its last line, CMD_TEXT stopped at the terminator
        const uint8_t advance = font->data[ch];

        if (advance != 0 && ch != ' ' && x <= 799 && x >= -(int16_t)font->width)
        {
            if (x < 0 || x > 511 || y < 0)
            {
                API_CELL(ch);
                API_VERTEX2F(x, y);
            }
            else
            {
                API_VERTEX2II(x, y, font->handle, ch);
            }
        }
        x += advance;
    }
}

void cDisplayControl::drawTextLine(int16_t x, int16_t y, const char* text, int32_t length, uint16_t options)
{
    if (font == nullptr)
    {
        return;   // no font, nothing to draw with (the coprocessor path below read font->handle through the null pointer)
    }
    if (text == nullptr || (options & ~OPT_CENTERY) != 0)
    {
        API_CMD_TEXT(x, y, font->handle, options, text, length);
        return;
    }

    if (options & OPT_CENTERY)
        y -= font->data[140] / 2; // the metric block's font height, as the coprocessor centres on it

    API_SAVE_CONTEXT();
    API_BITMAP_HANDLE(font->handle);
    API_BEGIN(BITMAPS);
    drawGlyphs(x, y, text, length);
    API_END();
    API_RESTORE_CONTEXT();
}

void cDisplayControl::string2Bitmaps(int16_t x,
                                     int16_t y,
                                     const char* string,
                                     int8_t length,
                                     bool constWidth)
{
    uint8_t strPtr = 0;

    if (font == nullptr)
        return;

    API_SAVE_CONTEXT();

    API_BITMAP_HANDLE(font->handle);
    API_BEGIN(BITMAPS);

    unsigned char ch;
    for (uint8_t i = 0; i < length; i++)
    {
        ch = string[strPtr++];
        if (ch == 0)
            return;

        if (0 <= x && x <= 799 && 0 <= y && y <= 479)
        {
            if ((x > 511 || y > 511) && font->data[ch])
            {
                API_CELL(ch);
                API_VERTEX2F(x, y);
            }
            else if (font->data[ch])
            {
                API_VERTEX2II(x, y, font->handle, ch);
            }
        }
        if (constWidth)
        {
            x += font->width;
        }
        else
        {
            x += font->data[ch];
        }
    }

    API_END();

    API_RESTORE_CONTEXT();
}
