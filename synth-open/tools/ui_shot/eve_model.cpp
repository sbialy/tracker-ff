// FT812 model, see eve_model.h. Host only.
#include <array>
#include "eve_model.h"

#include "FT81x.h"   // CMD_* ids and the format constants of the firmware's own FT812 library

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <zlib.h>

#undef RECTS
#undef LINES
#undef BITMAPS
#undef LINE_STRIP

namespace
{
enum Prim { kBitmaps = 1, kPoints = 2, kLines = 3, kLineStrip = 4, kEdgeStripR = 5, kEdgeStripL = 6, kEdgeStripA = 7, kEdgeStripB = 8, kRects = 9 };
enum Fmt { fARGB1555 = 0, fL1 = 1, fL4 = 2, fL8 = 3, fRGB332 = 4, fARGB2 = 5, fARGB4 = 6, fRGB565 = 7, fPALETTED = 8, fL2 = 17 };
constexpr uint32_t kGradientMarker = 0x3E000000u;   // private DL word: 4 payload words follow (not a chip opcode)

inline int sx(uint32_t v, int bits)
{
    const uint32_t m = 1u << (bits - 1);
    v &= (1u << bits) - 1;
    return int((v ^ m)) - int(m);
}

float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

// DL command encoders (the chip's own bit layouts)
inline uint32_t dBegin(uint32_t p) { return (31u << 24) | p; }
inline uint32_t dEnd() { return 33u << 24; }
inline uint32_t dSave() { return 34u << 24; }
inline uint32_t dRestore() { return 35u << 24; }
inline uint32_t dVfmt(uint32_t f) { return (39u << 24) | f; }
inline uint32_t dHandle(uint32_t h) { return (5u << 24) | h; }
inline uint32_t dCell(uint32_t c) { return (6u << 24) | c; }
inline uint32_t dV2F(int x, int y) { return (1u << 30) | ((uint32_t(x) & 32767u) << 15) | (uint32_t(y) & 32767u); }
}   // namespace

EveModel::EveModel() : ramg_(kRamG, 0), frame_(kW * kH, 0xFF000000u), work_(kW * kH, 0xFF000000u)
{
    for (auto& u : undo_) { u.old.reserve(kUndoBytes); u.cur.reserve(kUndoBytes); }
    dl_.reserve(kDlWords);
    chipDl_[0].assign(kDlWords, 0);
    chipDl_[1].assign(kDlWords, 0);
    pendDl_.reserve(kDlWords);   // the lazy raster's copy of a list never allocates later
    verts_.reserve(8);
}

void EveModel::getImgProps(uint32_t& addr, uint32_t& w, uint32_t& h)
{
    addr = props_[0];
    w = props_[1];
    h = props_[2];
}

void EveModel::writeDataRAMG(const uint8_t* d, uint32_t n, uint32_t dst)
{
    HostFaultSuspend keep;
    if (dst + n > kRamG) { errors_++; log_ += "writeDataRAMG out of range\n"; return; }
    ramgWillWrite(dst, n);   // a pending list reads its bitmaps from RAM_G as it is now
    memcpy(&ramg_[dst], d, n);
}

namespace
{
// the model's ROM font table (display.cpp fontMetrics reads the pointer at 0x2FFFFC, then 148 B per font 16..31): zero metrics
constexpr uint32_t kRomFontPtr = 0x2FFFFC, kRomFontTable = 0x2E0000;
}

void EveModel::readDataRAMG(uint8_t* d, uint32_t n, uint32_t src)
{
    if (src == kRomFontPtr && n == 4) { const uint32_t t = kRomFontTable; memcpy(d, &t, 4); return; }
    if (src >= kRomFontTable && src < kRomFontTable + 16 * 148)
    {
        // ROM fonts are not in the host build: the metrics of the first custom font stand in (as textRun does on the coprocessor
        // path), and bitmapAt draws a ROM handle with that font's bitmap. Zero metrics drew ROM text (cSimpleText) blank
        stats.romTextCalls++;
        memset(d, 0, n);
        uint32_t p = 0;
        if (romSubstitute(&p) > 0) { const uint32_t k = n < 148 ? n : 148; if (p + k <= kRamG) memcpy(d, &ramg_[p], k); }
        return;
    }
    if (src + n > kRamG) { memset(d, 0, n); return; }
    memcpy(d, &ramg_[src], n);
}

// MCU display lists (display.cpp continueUpload): words go to the back buffer at a byte offset
void EveModel::writeDisplayList(uint32_t offset, const uint32_t* words, uint32_t count)
{
    HostFaultSuspend keep;
    const uint32_t at = offset / 4;
    if (at + count > uint32_t(kDlWords)) { errors_++; log_ += "writeDisplayList past RAM_DL\n"; count = at < uint32_t(kDlWords) ? uint32_t(kDlWords) - at : 0; }
    for (uint32_t i = 0; i < count; i++) chipDl_[back_][at + i] = words[i];
}

// REG_DLSWAP: the back buffer is shown (rendered now, the model has no frame wait), up to its DISPLAY word
void EveModel::swapDisplayList()
{
    HostFaultSuspend keep;
    const std::vector<uint32_t>& b = chipDl_[back_];
    dl_.clear();
    for (int i = 0; i < kDlWords; i++) { dl_.push_back(b[size_t(i)]); if (b[size_t(i)] == 0) break; }
    swapRendered();
}

// a swap of whatever list dl_ holds: stats, the debug dump, the render, and the two buffers trade places
void EveModel::swapRendered()
{
    if (dl_.empty() || dl_.back() != 0) emit(0);
    if (const char* dp = getenv("UISHOT_EVE_DL"))
    {   // debug: every frame's display list as hex words appended to the file (one frame header line, one word per line)
        if (FILE* f = fopen(dp, "a")) { fprintf(f, "# frame %zu words\n", dl_.size()); for (uint32_t w : dl_) fprintf(f, "%08x\n", w); fclose(f); }
    }
    stats.frameWords = uint32_t(dl_.size());
    if (stats.frameWords > stats.frameWordsMax) stats.frameWordsMax = stats.frameWords;
    render();
    back_ ^= 1;
}

// Device limit: the MK66 writes a list in one SPI burst at RAM_CMD + offset, the address wraps inside the 4 KB ring and REG_CMD_WRITE
// moves by (bytes mod 4096), so a list of more than 1,023 words overwrites its own start and the coprocessor runs only the last
// (words mod 1024) slots of the ring. Counted as a model error. UISHOT_CMDFIFO=off runs the whole list (still an error)
void EveModel::endCoProList()
{
    HostFaultSuspend keep;
    static const bool off = getenv("UISHOT_CMDFIFO") && !strcmp(getenv("UISHOT_CMDFIFO"), "off");
    const size_t start = listStart_ <= in_.size() ? listStart_ : in_.size();
    const size_t n = in_.size() - start;
    if (n > stats.cmdListWordsMax) stats.cmdListWordsMax = uint32_t(n);
    if (n > 1023)
    {
        stats.cmdFifoOverflow++;
        errors_++;   // a model error: ui_shot exits 1, so every sim is a gate for it
        char b[96];
        snprintf(b, sizeof b, "command list of %zu bytes over the 4,092 B FIFO\n", n * 4);
        log_ += b;
        if (!off)
        {
            const size_t keepWords = n % 1024;
            std::vector<uint32_t> ring(keepWords);
            for (size_t i = 0; i < keepWords; i++) ring[i] = in_[start + i + 1024 * ((n - 1 - i) / 1024)];
            in_.resize(start);
            in_.insert(in_.end(), ring.begin(), ring.end());
        }
    }
    listStart_ = in_.size();
    run();
}

void EveModel::WriteData32(uint32_t w)
{
    HostFaultSuspend keep;
    in_.push_back(w);
}

uint8_t EveModel::sendString(const char* s, uint32_t length)
{
    HostFaultSuspend keep;
    // like the firmware's API_SendString: a length past the end of the string is clamped to it
    // A null string is read from address 0 on the MCU (readable flash: the vector table starts with the stack pointer 0x20030000, its first byte is 0, an empty text), here it is the empty string
    if (!s) s = "";
    const uint32_t have = uint32_t(strlen(s));
    if (!length || length > have) length = have;
    const uint32_t padded = (length + 1 + 3) & ~3u;
    std::vector<uint8_t> b(padded, 0);
    memcpy(b.data(), s, length);
    for (uint32_t i = 0; i < padded; i += 4)
    {
        uint32_t w;
        memcpy(&w, &b[i], 4);
        in_.push_back(w);
    }
    return uint8_t(padded);
}

void EveModel::writeDataToCMD(const uint8_t*, uint32_t) {}   // image data for CMD_LOADIMAGE: not decoded

// ------------------------------------------------------------------------------------------------------------------
// coprocessor
// ------------------------------------------------------------------------------------------------------------------
void EveModel::emit(uint32_t w)
{
    if (dl_.size() >= size_t(kDlWords)) { stats.dlOverflow++; return; }
    dl_.push_back(w);
}

static int nargs(uint32_t id)
{
    switch (0xFFFFFF00u | id)
    {
        case CMD_DLSTART: case CMD_SWAP: case CMD_LOADIDENTITY: case CMD_SETMATRIX: case CMD_STOP: case CMD_COLDSTART: return 0;
        case CMD_BGCOLOR: case CMD_FGCOLOR: case CMD_GRADCOLOR: case CMD_SNAPSHOT: case CMD_ROTATE: case CMD_SETBASE: case CMD_INFLATE:
        case CMD_INTERRUPT: case CMD_GETPTR: case CMD_SETROTATE: case CMD_SETSCRATCH: return 1;
        case CMD_APPEND: case CMD_MEMZERO: case CMD_TRANSLATE: case CMD_SCALE: case CMD_LOADIMAGE: case CMD_SETFONT: case CMD_MEMWRITE:
        case CMD_REGREAD: case CMD_SPINNER: case CMD_MEDIAFIFO: case CMD_ROMFONT: return 2;
        case CMD_MEMCPY: case CMD_MEMSET: case CMD_GETPROPS: case CMD_SETFONT2: case CMD_SETBITMAP: case CMD_NUMBER: case CMD_MEMCRC: return 3;
        case CMD_GRADIENT: case CMD_SNAPSHOT2: case CMD_SLIDER: return 4;
        default: return -1;
    }
}

void EveModel::run()
{
    HostFaultSuspend keep;
    while (inPos_ < in_.size())
    {
        const uint32_t w = in_[inPos_];
        if ((w >> 8) != 0xFFFFFFu)
        {
            if (nPending_) { /* never */ }
            emit(w);
            inPos_++;
            continue;
        }
        const uint32_t id = w & 0xFF;
        stats.cmd[id]++;
        int n = nargs(id);
        size_t need = 0;
        if (w == CMD_TEXT)
        {
            // two words, then the string up to and including the word that holds the terminating zero byte
            if (inPos_ + 3 > in_.size()) break;
            size_t k = inPos_ + 3;
            bool done = false;
            while (k < in_.size())
            {
                const uint32_t sw = in_[k++];
                if (!(sw & 0xFF) || !(sw & 0xFF00) || !(sw & 0xFF0000) || !(sw & 0xFF000000)) { done = true; break; }
            }
            if (!done) break;
            need = k - inPos_ - 1;
        }
        else
        {
            if (n < 0) { errors_++; char b[64]; snprintf(b, sizeof b, "unknown coprocessor command %08X\n", w); log_ += b; inPos_++; continue; }
            need = size_t(n);
        }
        if (inPos_ + 1 + need > in_.size()) break;
        inPos_++;
        exec(w);
    }
    if (inPos_ == in_.size()) { in_.clear(); inPos_ = 0; }
}

static uint32_t arg(const std::vector<uint32_t>& v, size_t& p) { return v[p++]; }

void EveModel::exec(uint32_t id)
{
    auto A = [&]() { return in_[inPos_++]; };
    switch (id)
    {
        case CMD_DLSTART: dl_.clear(); break;
        case CMD_SWAP:
            // the coprocessor built its list in the back buffer: it is the shown one after the swap
            for (size_t i = 0; i < dl_.size() && i < size_t(kDlWords); i++) chipDl_[back_][i] = dl_[i];
            swapRendered();
            break;
        case CMD_SETBASE: base_ = int(A()); break;
        case CMD_LOADIDENTITY: { int32_t i[6] = {65536, 0, 0, 0, 65536, 0}; memcpy(m_, i, sizeof m_); break; }
        case CMD_TRANSLATE:
        {
            const int64_t tx = int32_t(A()), ty = int32_t(A());
            m_[2] = int32_t(((int64_t)m_[0] * tx + (int64_t)m_[1] * ty) / 65536 + m_[2]);
            m_[5] = int32_t(((int64_t)m_[3] * tx + (int64_t)m_[4] * ty) / 65536 + m_[5]);
            break;
        }
        case CMD_SCALE:
        {
            const int64_t a = int32_t(A()), b = int32_t(A());
            m_[0] = int32_t((int64_t)m_[0] * a / 65536); m_[3] = int32_t((int64_t)m_[3] * a / 65536);
            m_[1] = int32_t((int64_t)m_[1] * b / 65536); m_[4] = int32_t((int64_t)m_[4] * b / 65536);
            break;
        }
        case CMD_ROTATE:
        {
            const double ang = double(int32_t(A())) * 2.0 * M_PI / 65536.0;
            double c = cos(ang);
            const double s = sin(ang);
            // measured on a unit (Song headers, 270 degrees): the chip's cosine of a quarter turn is not 0 but one 16.16 unit above it, so the translated matrix
            // comes out a hair low (C 15.996 instead of 16, F -1/256 after SETMATRIX floors it) and the bitmap lands one pixel up and one left of the exact maths
            if (fabs(c) < 1e-6) c = 1.0 / 65536.0;
            const double a0 = m_[0], b0 = m_[1], d0 = m_[3], e0 = m_[4];
            // the matrix maps screen to bitmap and the angle turns the bitmap clockwise on screen, so the factor is [cos sin; -sin cos] (measured on a unit:
            // the Song column headers, a 270 degree turn, read from the bottom up)
            m_[0] = int32_t(lround(a0 * c - b0 * s)); m_[1] = int32_t(lround(a0 * s + b0 * c));
            m_[3] = int32_t(lround(d0 * c - e0 * s)); m_[4] = int32_t(lround(d0 * s + e0 * c));
            break;
        }
        case CMD_SETMATRIX:
        {
            const int32_t v[6] = {m_[0] >> 8, m_[1] >> 8, m_[2] >> 8, m_[3] >> 8, m_[4] >> 8, m_[5] >> 8};
            emit((21u << 24) | (uint32_t(v[0]) & 0x1FFFF)); emit((22u << 24) | (uint32_t(v[1]) & 0x1FFFF));
            emit((23u << 24) | (uint32_t(v[2]) & 0xFFFFFF)); emit((24u << 24) | (uint32_t(v[3]) & 0x1FFFF));
            emit((25u << 24) | (uint32_t(v[4]) & 0x1FFFF)); emit((26u << 24) | (uint32_t(v[5]) & 0xFFFFFF));
            break;
        }
        case CMD_APPEND:
        {
            const uint32_t ptr = A(), num = A();
            for (uint32_t i = 0; i + 4 <= num; i += 4)
            {
                uint32_t w = 0;
                if (ptr + i + 4 <= kRamG) memcpy(&w, &ramg_[ptr + i], 4);
                emit(w);
            }
            break;
        }
        case CMD_MEMCPY:
        {
            const uint32_t dst = A(), src = A(), num = A();
            if (src >= kRamDl && dst >= 150000u && dst < 150000u + 80u * 8192u)
            {   // a control's display list stored into its slot: stage 0 starts at the slot base, later stages follow it
                const uint32_t off = (dst - 150000u) % 8192u;
                if (off == 0) stats.curSlot = int((dst - 150000u) / 8192u);
                if (stats.curSlot >= 0)
                {
                    const uint32_t end = dst + num - (150000u + uint32_t(stats.curSlot) * 8192u);
                    stats.slotBytes[stats.curSlot] = end;
                    if (end > stats.slotBytesMax[stats.curSlot]) stats.slotBytesMax[stats.curSlot] = end;
                }
            }
            std::vector<uint8_t> tmp(num, 0);
            if (src >= kRamDl) { for (uint32_t i = 0; i < num; i++) { const size_t wi = (src - kRamDl + i) / 4; tmp[i] = wi < dl_.size() ? uint8_t(dl_[wi] >> (8 * ((src - kRamDl + i) & 3))) : 0; } }
            else if (src + num <= kRamG) memcpy(tmp.data(), &ramg_[src], num);
            if (dst < kRamG && dst + num <= kRamG) { ramgWillWrite(dst, num); memcpy(&ramg_[dst], tmp.data(), num); }
            else { errors_++; log_ += "MEMCPY out of RAM_G\n"; }
            break;
        }
        case CMD_MEMZERO: { const uint32_t p = A(), n = A(); if (p + n <= kRamG) { ramgWillWrite(p, n); memset(&ramg_[p], 0, n); } break; }
        case CMD_MEMSET: { const uint32_t p = A(), v = A(), n = A(); if (p + n <= kRamG) { ramgWillWrite(p, n); memset(&ramg_[p], int(v & 0xFF), n); } break; }
        case CMD_SETFONT2:
        {
            // the chip rewrites the handle's BITMAP_SOURCE to the address of glyph 0 (the glyph of 'first' minus first cells), so a cell
            // number is the character code, as the firmware's own glyph loops (cTracker::String2Bitmaps) use it. Applied when the display
            // list runs, in order with the BITMAP_* words around it (private DL word 0x3D)
            const uint32_t f = A(), p = A(), fc = A();
            if (f < 32) { font_[f].ptr = p; font_[f].first = fc; font_[f].set = true; emit(0x3D000000u | (f << 8) | (fc & 0xFF)); }
            break;
        }
        case CMD_SETFONT: { const uint32_t f = A(), p = A(); if (f < 32) { font_[f].ptr = p; font_[f].first = 32; font_[f].set = true; } break; }
        case CMD_SETBITMAP:
        {
            const uint32_t src = A(), fw = A(), h = A();
            const uint32_t fmt = fw & 0xFFFF, w = fw >> 16;
            uint32_t stride;
            switch (fmt)
            {
                case fL1: stride = (w + 7) / 8; break;
                case fL2: stride = (w + 3) / 4; break;
                case fL4: stride = (w + 1) / 2; break;
                case fL8: case fRGB332: case fARGB2: case fPALETTED: case 14: case 15: case 16: stride = w; break;
                default: stride = w * 2; break;
            }
            emit((1u << 24) | (src & 0x3FFFFF));
            emit((7u << 24) | ((fmt & 31) << 19) | ((stride & 1023) << 9) | (h & 511));
            emit((40u << 24) | (((stride >> 10) & 3) << 2) | ((h >> 9) & 3));
            emit((8u << 24) | (0u << 20) | (0u << 19) | (0u << 18) | ((w & 511) << 9) | (h & 511));
            emit((41u << 24) | (((w >> 9) & 3) << 2) | ((h >> 9) & 3));
            break;
        }
        case CMD_GETPROPS: props_[0] = A(); props_[1] = A(); props_[2] = A(); props_[0] = props_[1] = props_[2] = 0; break;
        case CMD_GRADIENT:
        {
            const uint32_t p0 = A(), c0 = A(), p1 = A(), c1 = A();
            emit(kGradientMarker);
            emit(p0); emit(c0); emit(p1); emit(c1);
            break;
        }
        case CMD_TEXT:
        {
            const uint32_t xy = A(), fo = A();
            std::string s;
            for (;;)
            {
                const uint32_t w = A();
                bool end = false;
                for (int b = 0; b < 4; b++) { const char c = char(w >> (8 * b)); if (!c) { end = true; break; } s += c; }
                if (end) break;
            }
            textRun(int16_t(xy & 0xFFFF), int16_t(xy >> 16), int16_t(fo & 0xFFFF), fo >> 16, s);
            break;
        }
        case CMD_NUMBER:
        {
            const uint32_t xy = A(), fo = A(), nn = A();
            const uint32_t opt = fo >> 16;
            const bool sgn = opt & 256;
            const int width = int(opt & 0xFF);   // options below 256 hold the field width
            char buf[40];
            std::string digits;
            uint64_t v;
            bool neg = false;
            if (sgn && int32_t(nn) < 0) { neg = true; v = uint64_t(-(int64_t)int32_t(nn)); } else v = sgn ? uint64_t(int32_t(nn)) : uint64_t(nn);
            do { const int d = int(v % uint32_t(base_)); digits.insert(digits.begin(), char(d < 10 ? '0' + d : 'A' + d - 10)); v /= uint32_t(base_); } while (v);
            while (int(digits.size()) < width) digits.insert(digits.begin(), '0');
            if (neg) digits.insert(digits.begin(), '-');
            (void)buf;
            textRun(int16_t(xy & 0xFFFF), int16_t(xy >> 16), int16_t(fo & 0xFFFF), opt & ~0xFFu & ~256u, digits);
            break;
        }
        case CMD_BGCOLOR: case CMD_FGCOLOR: case CMD_GRADCOLOR: case CMD_SNAPSHOT: case CMD_INFLATE: case CMD_INTERRUPT: case CMD_GETPTR:
        case CMD_SETROTATE: case CMD_SETSCRATCH: A(); break;
        case CMD_LOADIMAGE: case CMD_MEMWRITE: case CMD_REGREAD: case CMD_SPINNER: case CMD_MEDIAFIFO: case CMD_ROMFONT: A(); A(); break;
        case CMD_SNAPSHOT2:
        {
            // ARGB8 snapshot of the last CMD_SWAP into RAM_G. The firmware (cDisplay::doScreenShot) asks for x = 0, y = 0 or 240, a
            // width of 1600 and 240 rows and then reads 3200 bytes per row, so rows are 800 pixels at 4 bytes here, whatever w says.
            const uint32_t fmt = A(), ptr = A(), xy = A(), wh = A();
            const int y0 = int(int16_t(xy >> 16)), rows = int(int16_t(wh >> 16));
            settle();   // the frame is read (and RAM_G is written after it)
            if (fmt != 0x20) { errors_++; log_ += "SNAPSHOT2: only ARGB8 is modelled\n"; break; }
            for (int r = 0; r < rows; r++)
            {
                const int y = y0 + r;
                if (y < 0 || y >= kH || ptr + uint32_t(r + 1) * kW * 4 > kRamG) continue;
                memcpy(&ramg_[ptr + uint32_t(r) * kW * 4], &frame_[size_t(y) * kW], size_t(kW) * 4);
            }
            break;
        }
        case CMD_SLIDER: A(); A(); A(); A(); break;
        case CMD_MEMCRC: A(); A(); A(); break;
        case CMD_STOP: case CMD_COLDSTART: break;
        default: errors_++; break;
    }
}

// character advance of font handle 'font' (metric block widths), the glyph cell and the font height; 0 width when absent
uint32_t EveModel::fontWidth(int font, int ch, int* height, int* cellOut)
{
    if (font < 0 || font >= 32 || !font_[font].set) return 0;
    const uint32_t p = font_[font].ptr;
    if (p + 148 > kRamG) return 0;
    if (height) *height = int(ramg_[p + 140]);
    ch &= 127;
    if (cellOut) *cellOut = ch;
    return ramg_[p + uint32_t(ch)];
}

// ROM fonts (16..31) are not in the host build: text on a handle without CMD_SETFONT2 uses custom font 1, the closest in size
// to ROM font 28/29, and is counted in stats.romTextCalls (the report says which screens do it)
void EveModel::textRun(int x, int y, int font, int options, const std::string& s)
{
    int use = font;
    if (use < 0 || use >= 32 || !font_[use].set)
    {
        stats.romTextCalls++;
        use = -1;
        for (int i = 1; i < 32; i++) if (font_[i].set) { use = i; break; }
        if (use < 0) return;
    }
    int h = 0, cell = 0;
    int total = 0;
    for (char c : s) total += int(fontWidth(use, (unsigned char)c, &h, &cell));
    int px = x;
    int py = y;
    if (options & 2048) px -= total;            // OPT_RIGHTX
    else if (options & 512) px -= total / 2;    // OPT_CENTERX
    if (options & 1024) py -= h / 2;            // OPT_CENTERY
    emit(dSave());
    emit(dVfmt(0));
    emit(dBegin(kBitmaps));
    for (char c : s)
    {
        const uint32_t adv = fontWidth(use, (unsigned char)c, &h, &cell);
        if (adv)
        {
            emit(dHandle(uint32_t(use)));
            emit(dCell(uint32_t(cell)));
            emit(dV2F(px, py));
        }
        px += int(adv);
    }
    emit(dEnd());
    emit(dRestore());
}

// ------------------------------------------------------------------------------------------------------------------
// display list rasteriser
// ------------------------------------------------------------------------------------------------------------------
void EveModel::render()
{
    swaps_++;
    // the frame starts with the default graphics context. The bitmap handle table survives (the firmware sets the font
    // handles once, in the display list of loadFont); SAVE_CONTEXT and RESTORE_CONTEXT save and restore it with the context
    // the list runs for its state now (handle table, opcode counters), the pixels are drawn when the frame is read (rasterPending)
    memcpy(pendBmp_, bmp_, sizeof bmp_);
    pendDl_.assign(dl_.begin(), dl_.end());
    pend_ = true;
    undoN_ = 0;
    undoBytes_ = 0;
    g_ = Gfx();
    sp_ = 0;
    verts_.clear();
    rasterOn_ = false;
    draw(dl_.data(), dl_.size());
    rasterOn_ = true;
    flushPrim();
}

void EveModel::ramgWillWrite(uint32_t dst, uint32_t n)
{
    if (!pend_ || n == 0) return;
    // keep the bytes this write replaces for the pending list (bounded: a big write or a long run of them draws the list first)
    if (undoN_ >= kUndoMax || undoBytes_ + n > kUndoBytes || size_t(dst) + n > ramg_.size()) { settle(); return; }
    Undo& u = undo_[undoN_++];
    u.dst = dst;
    u.old.assign(ramg_.begin() + dst, ramg_.begin() + dst + n);
    u.cur.resize(n);
    undoBytes_ += n;
}

void EveModel::rasterPending()
{
    HostFaultSuspend keep;
    pend_ = false;
    Bitmap post[32];
    memcpy(post, bmp_, sizeof post);
    const Stats counted = stats;   // the list was counted when it was swapped, the pixel pass must not count it again
    const Gfx gKeep = g_;          // the state pass left the context where the list ended: so does the pixel pass
    const int spKeep = sp_;
    Gfx stackKeep[4];
    memcpy(static_cast<void*>(stackKeep), static_cast<const void*>(stack_), sizeof stack_);
    Bitmap bstackKeep[4][32];
    memcpy(bstackKeep, bstack_, sizeof bstack_);
    // RAM_G as it was at the swap: the bytes written since come out of the log (newest first), and go back after the pass
    for (size_t i = 0; i < undoN_; i++) memcpy(undo_[i].cur.data(), &ramg_[undo_[i].dst], undo_[i].cur.size());
    for (size_t i = undoN_; i-- > 0;) memcpy(&ramg_[undo_[i].dst], undo_[i].old.data(), undo_[i].old.size());
    memcpy(bmp_, pendBmp_, sizeof bmp_);
    g_ = Gfx();
    sp_ = 0;
    verts_.clear();
    // a new frame renders on top of nothing: clear to the DL's own CLEAR
    for (auto& p : work_) p = 0xFF000000u;
    draw(pendDl_.data(), pendDl_.size());
    flushPrim();
    frame_ = work_;
    for (size_t i = 0; i < undoN_; i++) memcpy(&ramg_[undo_[i].dst], undo_[i].cur.data(), undo_[i].cur.size());
    undoN_ = 0;
    undoBytes_ = 0;
    stats = counted;
    memcpy(bmp_, post, sizeof bmp_);
    g_ = gKeep;
    sp_ = spKeep;
    memcpy(static_cast<void*>(stack_), static_cast<const void*>(stackKeep), sizeof stack_);
    memcpy(bstack_, bstackKeep, sizeof bstack_);
}

void EveModel::blend(int x, int y, float sr, float sg, float sb, float sa)
{
    if (x < 0 || y < 0 || x >= kW || y >= kH) return;
    if (x < g_.scX || y < g_.scY || x >= g_.scX + g_.scW || y >= g_.scY + g_.scH) return;
    uint32_t& d = work_[size_t(y) * kW + x];
    auto q = [](float v) { return uint32_t(v < 0 ? 0 : (v > 255 ? 255 : v + 0.5f)); };
    if (g_.colorMask != 15)
    {   // COLOR_MASK (the MCU gradient writes the ramp into the alpha channel, then blends colour only): the masked channels keep their value
        const uint32_t old = d;
        const int keep = g_.colorMask;
        g_.colorMask = 15;
        blend(x, y, sr, sg, sb, sa);
        g_.colorMask = keep;
        uint32_t m = 0;
        if (!(keep & 8)) m |= 0x00FF0000u;
        if (!(keep & 4)) m |= 0x0000FF00u;
        if (!(keep & 2)) m |= 0x000000FFu;
        if (!(keep & 1)) m |= 0xFF000000u;
        d = (d & ~m) | (old & m);
        return;
    }
    // an opaque source over SRC_ALPHA / ONE_MINUS_SRC_ALPHA (the default blend): fs is 1 and fd is 0, so the destination drops out exactly
    // (x * 1 + y * 0 is x for the finite 0..255 values here) and the alpha is 1: the same pixel without the divide and the mixes
    if (sa == 1.0f && g_.blendSrc == 2 && g_.blendDst == 4) { d = (q(255.0f) << 24) | (q(sr) << 16) | (q(sg) << 8) | q(sb); return; }
    // the destination alpha as float: the 256 values of the division by 255, once (the same quotients)
    static const std::array<float, 256> kDa = [] { std::array<float, 256> t{}; for (int i = 0; i < 256; i++) t[size_t(i)] = i / 255.0f; return t; }();
    const float da = kDa[(d >> 24) & 255], dr = float((d >> 16) & 255), dg = float((d >> 8) & 255), db = float(d & 255);
    auto fac = [&](int f) -> float {
        switch (f) { case 0: return 0; case 1: return 1; case 2: return sa; case 3: return da; case 4: return 1 - sa; case 5: return 1 - da; default: return 0; }
    };
    const float fs = fac(g_.blendSrc), fd = fac(g_.blendDst);
    // colour channels are premultiplied by the factor, the factor is the source alpha (SRC_ALPHA) or a constant
    const float nr = sr * fs + dr * fd, ng = sg * fs + dg * fd, nb = sb * fs + db * fd, na = sa * fs + da * fd;
    d = (q(na * 255.0f) << 24) | (q(nr) << 16) | (q(ng) << 8) | q(nb);
}

void EveModel::putPixel(int x, int y, float r, float g, float b, float a) { blend(x, y, r, g, b, a); }

void EveModel::rect(float x0, float y0, float x1, float y1, float rad)
{
    if (x1 < x0) std::swap(x0, x1);
    if (y1 < y0) std::swap(y0, y1);
    const int bx0 = std::max(0, int(floorf(x0 - rad - 1))), bx1 = std::min(kW - 1, int(ceilf(x1 + rad + 1)));
    const int by0 = std::max(0, int(floorf(y0 - rad - 1))), by1 = std::min(kH - 1, int(ceilf(y1 + rad + 1)));
    // measured on a unit (bench c03, c04, c09, c21: the soft button bar, LINE_WIDTH 8, colour 10 comes out as 5 over the whole bar, LINE_WIDTH 16 and 24 as 10): a
    // rect with an explicit LINE_WIDTH between 2 and 15 draws at LINE_WIDTH/16 of its alpha, also inside the box
    const float al = (g_.color[3] / 255.0f) * ((g_.lineWidth >= 2 && g_.lineWidth < 16) ? g_.lineWidth / 16.0f : 1.0f);
    // inside the box dx and dy are 0 and sqrtf(0) is 0: the coverage is one constant for every such pixel, no sqrt there (bit identical)
    const float covIn = clamp01(0.5f + rad - 0.0f);
    for (int y = by0; y <= by1; y++)
        for (int x = bx0; x <= bx1; x++)
        {
            const float cx = x + 0.5f, cy = y + 0.5f;
            const float dx = std::max(std::max(x0 - cx, cx - x1), 0.0f), dy = std::max(std::max(y0 - cy, cy - y1), 0.0f);
            const float cov = (dx == 0.0f && dy == 0.0f) ? covIn : clamp01(0.5f + rad - sqrtf(dx * dx + dy * dy));
            if (cov > 0) blend(x, y, g_.color[0], g_.color[1], g_.color[2], cov * al);
        }
}

void EveModel::capsule(float x0, float y0, float x1, float y1, float rad)
{
    const int bx0 = std::max(0, int(floorf(std::min(x0, x1) - rad - 1))), bx1 = std::min(kW - 1, int(ceilf(std::max(x0, x1) + rad + 1)));
    const int by0 = std::max(0, int(floorf(std::min(y0, y1) - rad - 1))), by1 = std::min(kH - 1, int(ceilf(std::max(y0, y1) + rad + 1)));
    const float vx = x1 - x0, vy = y1 - y0, l2 = vx * vx + vy * vy;
    const float al = g_.color[3] / 255.0f;
    for (int y = by0; y <= by1; y++)
        for (int x = bx0; x <= bx1; x++)
        {
            const float cx = x + 0.5f - x0, cy = y + 0.5f - y0;
            float t = l2 > 0 ? (cx * vx + cy * vy) / l2 : 0;
            t = clamp01(t);
            const float dx = cx - t * vx, dy = cy - t * vy;
            const float dist = sqrtf(dx * dx + dy * dy);
            float cov;
            if (rad >= 1.0f) cov = clamp01(0.5f + rad - dist);
            else
            {
                // thin lines (LINE_WIDTH 8 and below, the header rule and most separators): the chip's profile is not a box. Measured on a unit (bench c22, header rule
                // LINE_WIDTH 8 at the pixel centre, ZERO destination factor): 0.56 on the centre pixel and 0.11 on both neighbours, a 16 wide line gives 1.0 and 0.5. Between
                // them a tent of peak p and half support r2, both linear in the half width, below 0.5 the peak shrinks with it
                const float rr = std::max(rad, 0.5f);
                const float p = rad < 0.5f ? 1.12f * rad : 0.56f + (rr - 0.5f) * 0.88f;
                const float r2 = 1.256f + (rr - 0.5f) * 1.488f;
                cov = p * clamp01(1.0f - dist / r2);
            }
            if (cov > 0) blend(x, y, g_.color[0], g_.color[1], g_.color[2], cov * al);
        }
}

void EveModel::dot(float cx, float cy, float rad)
{
    const int bx0 = std::max(0, int(floorf(cx - rad - 1))), bx1 = std::min(kW - 1, int(ceilf(cx + rad + 1)));
    const int by0 = std::max(0, int(floorf(cy - rad - 1))), by1 = std::min(kH - 1, int(ceilf(cy + rad + 1)));
    const float al = g_.color[3] / 255.0f;
    for (int y = by0; y <= by1; y++)
        for (int x = bx0; x <= bx1; x++)
        {
            const float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            const float cov = clamp01(0.5f + rad - sqrtf(dx * dx + dy * dy));
            if (cov > 0) blend(x, y, g_.color[0], g_.color[1], g_.color[2], cov * al);
        }
}

void EveModel::gradient(int x0, int y0, uint32_t c0, int x1, int y1, uint32_t c1)
{
    const float vx = float(x1 - x0), vy = float(y1 - y0), l2 = vx * vx + vy * vy;
    const int xa = std::max(0, g_.scX), xb = std::min(kW, g_.scX + g_.scW), ya = std::max(0, g_.scY), yb = std::min(kH, g_.scY + g_.scH);
    const float al = g_.color[3] / 255.0f;
    for (int y = ya; y < yb; y++)
        for (int x = xa; x < xb; x++)
        {
            const float t = l2 > 0 ? clamp01(((x - x0) * vx + (y - y0) * vy) / l2) : 0;
            auto ch = [&](int sh) { return ((c0 >> sh) & 255) * (1 - t) + ((c1 >> sh) & 255) * t; };
            blend(x, y, ch(16), ch(8), ch(0), al);
        }
}

// one bitmap sample, 0..255 per channel, a = 0 outside a BORDER bitmap
static void texel(const std::vector<uint8_t>& ram, uint32_t base, uint32_t fmt, uint32_t stride, int x, int y, float out[4])
{
    const uint32_t row = base + uint32_t(y) * stride;
    auto byteAt = [&](uint32_t off) -> uint32_t {
        const uint32_t a = row + off;
        // the ROM gradient ramp of the MCU gradient (DisplayList.cpp gradient, BITMAP_SOURCE 0x200065, L8 512 x 1)
        if (a >= 0x200065u && a < 0x200065u + 512u) { const int v = int(a - 0x200065u) - 128; return uint32_t(v < 0 ? 0 : (v > 255 ? 255 : v)); }
        return a < ram.size() ? ram[a] : 0;
    };
    switch (fmt)
    {
        case fL1: { const uint32_t b = byteAt(uint32_t(x) >> 3); out[3] = ((b >> (7 - (x & 7))) & 1) * 255.0f; out[0] = out[1] = out[2] = 255; break; }
        case fL2: { const uint32_t b = byteAt(uint32_t(x) >> 2); out[3] = ((b >> (6 - 2 * (x & 3))) & 3) * 85.0f; out[0] = out[1] = out[2] = 255; break; }
        case fL4: { const uint32_t b = byteAt(uint32_t(x) >> 1); out[3] = ((b >> ((x & 1) ? 0 : 4)) & 15) * 17.0f; out[0] = out[1] = out[2] = 255; break; }
        case fL8: out[3] = float(byteAt(uint32_t(x))); out[0] = out[1] = out[2] = 255; break;
        case fARGB4: { const uint32_t v = byteAt(uint32_t(x) * 2) | (byteAt(uint32_t(x) * 2 + 1) << 8); out[3] = ((v >> 12) & 15) * 17.0f; out[0] = ((v >> 8) & 15) * 17.0f; out[1] = ((v >> 4) & 15) * 17.0f; out[2] = (v & 15) * 17.0f; break; }
        case fARGB1555: { const uint32_t v = byteAt(uint32_t(x) * 2) | (byteAt(uint32_t(x) * 2 + 1) << 8); out[3] = (v >> 15) ? 255.0f : 0; out[0] = ((v >> 10) & 31) * 255.0f / 31; out[1] = ((v >> 5) & 31) * 255.0f / 31; out[2] = (v & 31) * 255.0f / 31; break; }
        case fRGB565: { const uint32_t v = byteAt(uint32_t(x) * 2) | (byteAt(uint32_t(x) * 2 + 1) << 8); out[3] = 255; out[0] = ((v >> 11) & 31) * 255.0f / 31; out[1] = ((v >> 5) & 63) * 255.0f / 63; out[2] = (v & 31) * 255.0f / 31; break; }
        case fRGB332: { const uint32_t v = byteAt(uint32_t(x)); out[3] = 255; out[0] = ((v >> 5) & 7) * 255.0f / 7; out[1] = ((v >> 2) & 7) * 255.0f / 7; out[2] = (v & 3) * 255.0f / 3; break; }
        case fARGB2: { const uint32_t v = byteAt(uint32_t(x)); out[3] = ((v >> 6) & 3) * 85.0f; out[0] = ((v >> 4) & 3) * 85.0f; out[1] = ((v >> 2) & 3) * 85.0f; out[2] = (v & 3) * 85.0f; break; }
        default: out[0] = out[1] = out[2] = 128; out[3] = 255; break;   // palettes: not modelled, flat grey
    }
}

// The stand-in for a ROM font: the lowest custom font handle (1..15). Fonts are bound by display list words (display.cpp bindFonts,
// no CMD_SETFONT2 on the MCU path), so the metric block is found in RAM_G: 148 B before the glyph of the font's first character,
// its format, stride and height (offsets 128, 132, 140) equal to the handle's. *metrics gets the block's address
int EveModel::romSubstitute(uint32_t* metrics) const
{
    auto le = [this](uint32_t a) { return uint32_t(ramg_[a]) | (uint32_t(ramg_[a + 1]) << 8) | (uint32_t(ramg_[a + 2]) << 16) | (uint32_t(ramg_[a + 3]) << 24); };
    for (int h = 1; h < 16; h++)
    {
        const Bitmap& b = bmp_[h];
        if (b.stride == 0 || b.height == 0) continue;
        const uint32_t cell = b.stride * b.height;
        for (uint32_t first = 0; first < 128; first++)
        {
            const uint32_t at = b.source + first * cell;
            if (at < 148 || at > kRamG) continue;
            const uint32_t m = at - 148;
            if (le(m + 128) == b.format && le(m + 132) == b.stride && le(m + 140) == b.height)
            {
                if (metrics) *metrics = m;
                return h;
            }
        }
    }
    return -1;
}

void EveModel::bitmapAt(int ox, int oy, int handle, int cell)
{
    int h = handle & 31;
    // a ROM font handle (16..31) the firmware never set up itself: the stand-in custom font of readDataRAMG
    if (h >= 16 && !font_[h].set && bmp_[h].stride == 0 && bmp_[h].source == 0) { const int sub = romSubstitute(nullptr); if (sub > 0) h = sub; }
    const Bitmap& b = bmp_[h];
    stats.fmt[b.format & 31]++;
    // FT81x: a BITMAP_SIZE of 0 (with BITMAP_SIZE_H 0) is 2048 pixels (the MCU gradient draws its ramp over the whole screen that way)
    const uint32_t bw = b.width ? b.width : 2048u, bh = b.bheight ? b.bheight : 2048u;
    const uint32_t cellBytes = b.stride * b.height;
    const uint32_t base = (b.source + uint32_t(cell) * cellBytes) & 0x3FFFFF;
    // transform: a b c / d e f, 8.8 (c f 16.8). The 1.15 form (p bit) is not emitted by the firmware.
    const float A = g_.xf[0] / (g_.p[0] ? 32768.0f : 256.0f), B = g_.xf[1] / (g_.p[1] ? 32768.0f : 256.0f), C = g_.xf[2] / 256.0f;
    const float D = g_.xf[3] / (g_.p[2] ? 32768.0f : 256.0f), E = g_.xf[4] / (g_.p[3] ? 32768.0f : 256.0f), F = g_.xf[5] / 256.0f;
    // pixels in one source row (stride bytes). A source column past it is transparent on the chip: the Song column headers draw 8 px wide L4 glyphs
    // (stride 4) in a 16 x 16 BITMAP_SIZE box turned by 270 degrees and the unit shows no second copy of the glyph, the model read the next row there
    int rowPx;
    switch (b.format)
    {
        case fL1: rowPx = int(b.stride) * 8; break;
        case fL2: rowPx = int(b.stride) * 4; break;
        case fL4: rowPx = int(b.stride) * 2; break;
        case fL8: case fRGB332: case fARGB2: case fPALETTED: rowPx = int(b.stride); break;
        default: rowPx = int(b.stride) / 2; break;
    }
    const float al = g_.color[3] / 255.0f;
    // only the pixels of the box that the screen and the scissor keep (a 2048 box is the whole screen)
    const int xa = std::max({0, g_.scX, ox}), xb = std::min({kW, g_.scX + g_.scW, ox + int(bw)});
    const int ya = std::max({0, g_.scY, oy}), yb = std::min({kH, g_.scY + g_.scH, oy + int(bh)});
    // a transparent texel changes the pixel only when the blend does not scale the source by its alpha (the gradient's ONE, ZERO pass)
    const bool alphaBlend = g_.blendSrc == 2;
    for (int py = ya; py < yb; py++)
        for (int px = xa; px < xb; px++)
        {
            const uint32_t dx = uint32_t(px - ox), dy = uint32_t(py - oy);
            const float fx = A * dx + B * dy + C, fy = D * dx + E * dy + F;
            int sxp = int(floorf(fx)), syp = int(floorf(fy));
            float t[4] = {0, 0, 0, 0};
            const int sw = int(b.width ? b.width : 2048u), sh = int(b.bheight ? b.bheight : 2048u);
            bool inside = sxp >= 0 && syp >= 0 && sxp < sw && syp < sh && sxp < rowPx;
            if (b.wrapx == 1) sxp = ((sxp % sw) + sw) % sw, inside = syp >= 0 && syp < sh && sxp < rowPx;
            if (b.wrapy == 1 && b.height) syp = ((syp % int(b.height)) + int(b.height)) % int(b.height), inside = inside || (sxp >= 0 && sxp < sw && sxp < rowPx);
            if (!inside || syp >= int(b.height))
            {
                if (!alphaBlend) blend(px, py, g_.color[0], g_.color[1], g_.color[2], 0);
                continue;
            }
            texel(ramg_, base, b.format, b.stride, sxp, syp, t);
            const bool alphaOnly = b.format == fL1 || b.format == fL2 || b.format == fL4 || b.format == fL8;
            const float r = alphaOnly ? g_.color[0] : t[0] * g_.color[0] / 255.0f;
            const float g = alphaOnly ? g_.color[1] : t[1] * g_.color[1] / 255.0f;
            const float bl = alphaOnly ? g_.color[2] : t[2] * g_.color[2] / 255.0f;
            const float a = (t[3] / 255.0f) * al;
            if (a > 0 || !alphaBlend) blend(px, py, r, g, bl, a);
        }
}

void EveModel::flushPrim() { verts_.clear(); }

void EveModel::vertex(int x, int y)
{
    if (!rasterOn_)
    {   // state pass: no pixel, only what bitmapAt counts
        if (g_.prim == kBitmaps) stats.fmt[bmp_[g_.handle & 31].format & 31]++;
        return;
    }
    // vertex coordinates are in 1/(1<<vfrac) pixel after the translate
    const float scale = 1.0f / float(1 << g_.vfrac);
    const float fx = (x + g_.vtx) * scale, fy = (y + g_.vty) * scale;
    // a line vertex is the CENTRE of a pixel on the chip (measured on a unit, bench c04: a LINE_WIDTH 16 line at x=0 is 255 in pixel 0 and 46 % in pixel 1, two lines 2 px apart
    // give 128 255 191 255 128), and LINE_WIDTH is the half width in 1/16 px (coverage 50 % at that distance). RECTS use the same centre and radius rule below
    const float lr = std::max(g_.lineWidth / 16.0f, 0.5f);
    const float lo = 0.5f;   // +0.5 px: an integer vertex is the pixel centre
    switch (g_.prim)
    {
        case kBitmaps: bitmapAt(int(floorf(fx)), int(floorf(fy)), g_.handle, g_.cell); break;
        case kPoints: dot(fx, fy, g_.pointSize / 16.0f); break;
        case kLines:
            verts_.push_back({x, y});
            if (verts_.size() == 2)
            {
                capsule((verts_[0].first + g_.vtx) * scale + lo, (verts_[0].second + g_.vty) * scale + lo, fx + lo, fy + lo, lr);
                verts_.clear();
            }
            break;
        case kLineStrip:
            if (!verts_.empty()) capsule((verts_.back().first + g_.vtx) * scale + lo, (verts_.back().second + g_.vty) * scale + lo, fx + lo, fy + lo, lr);
            verts_.push_back({x, y});
            break;
        case kRects:
            verts_.push_back({x, y});
            if (verts_.size() == 2)
            {
                // measured on a unit (bench c09, the white Volume bar and the slider rules): RECTS vertices are pixel centres too and the box grows by
                // LINE_WIDTH/16 on every side, so a LINE_WIDTH 16 rect spans x0 - 0.5 .. x1 + 1.5 (the old rule stopped at x1 + 0.5, one pixel short on the right
                // and bottom) and a degenerate one (y0 = y1) is the 122 255 122 rule the unit draws
                rect((verts_[0].first + g_.vtx) * scale + lo, (verts_[0].second + g_.vty) * scale + lo, fx + lo, fy + lo, lr);
                verts_.clear();
            }
            break;
        default: break;
    }
}

void EveModel::doDlWord(uint32_t w)
{
    const uint32_t op = w >> 24;
    if (w >> 30 == 1) { vertex(sx(w >> 15, 15), sx(w, 15)); return; }
    if (w >> 30 == 2)
    {
        // VERTEX2II: whole pixels, handle and cell inside the word
        const int x = int((w >> 21) & 511), y = int((w >> 12) & 511);
        g_.handle = int((w >> 7) & 31); g_.cell = int(w & 127);
        const int sv = g_.vfrac;
        g_.vfrac = 0;
        const int tx = g_.vtx, ty = g_.vty;
        g_.vtx = tx; g_.vty = ty;
        vertex(x, y);
        g_.vfrac = sv;
        return;
    }
    stats.dl[op & 63]++;
    switch (op)
    {
        case 0: break;   // DISPLAY
        case 1: bmp_[g_.handle & 31].source = w & 0x3FFFFF; break;
        case 2: g_.clearColor[0] = uint8_t(w >> 16); g_.clearColor[1] = uint8_t(w >> 8); g_.clearColor[2] = uint8_t(w); break;
        case 4: g_.color[0] = uint8_t(w >> 16); g_.color[1] = uint8_t(w >> 8); g_.color[2] = uint8_t(w); break;
        case 5: g_.handle = int(w & 31); break;
        case 6: g_.cell = int(w & 127); break;
        case 7: { Bitmap& b = bmp_[g_.handle & 31]; b.format = (w >> 19) & 31; b.stride = (w >> 9) & 1023; b.height = w & 511; break; }
        case 40: { Bitmap& b = bmp_[g_.handle & 31]; b.stride = (b.stride & 1023) | (((w >> 2) & 3) << 10); b.height = (b.height & 511) | ((w & 3) << 9); break; }
        case 8: { Bitmap& b = bmp_[g_.handle & 31]; b.filter = (w >> 20) & 1; b.wrapx = (w >> 19) & 1; b.wrapy = (w >> 18) & 1; b.width = (w >> 9) & 511; b.bheight = w & 511; break; }
        case 41: { Bitmap& b = bmp_[g_.handle & 31]; b.width = (b.width & 511) | (((w >> 2) & 3) << 9); b.bheight = (b.bheight & 511) | ((w & 3) << 9); break; }
        case 11: g_.blendSrc = int((w >> 3) & 7); g_.blendDst = int(w & 7); break;
        case 13: g_.pointSize = int(w & 0x1FFF); break;
        case 14: g_.lineWidth = int(w & 0xFFF); break;
        case 15: g_.clearColor[3] = uint8_t(w); break;
        case 16: g_.color[3] = uint8_t(w); break;
        // BITMAP_TRANSFORM_A..E: bit 17 is the format flag p (0 = 8.8, 1 = 1.15), the signed value is the 17 bits below it. Bit 16 is the SIGN of the
        // value, the model once took it for p, so every negative coefficient (the -256 of the 270 degree rotation of the vertical Song and Performance labels) was read as 1.15 and divided by 128
        case 21: g_.p[0] = (w >> 17) & 1; g_.xf[0] = sx(w, 17); break;
        case 22: g_.p[1] = (w >> 17) & 1; g_.xf[1] = sx(w, 17); break;
        case 23: g_.xf[2] = sx(w, 24); break;
        case 24: g_.p[2] = (w >> 17) & 1; g_.xf[3] = sx(w, 17); break;
        case 25: g_.p[3] = (w >> 17) & 1; g_.xf[4] = sx(w, 17); break;
        case 26: g_.xf[5] = sx(w, 24); break;
        case 27: g_.scX = int((w >> 11) & 2047); g_.scY = int(w & 2047); break;
        case 28: g_.scW = int((w >> 12) & 4095); g_.scH = int(w & 4095); break;
        case 31: flushPrim(); g_.prim = int(w & 15); break;
        case 33: flushPrim(); g_.prim = 0; break;
        case 34: if (sp_ < 4) { memcpy(bstack_[sp_], bmp_, sizeof bmp_); stack_[sp_++] = g_; } break;
        case 35: if (sp_ > 0) { g_ = stack_[--sp_]; memcpy(bmp_, bstack_[sp_], sizeof bmp_); } break;
        case 32: g_.colorMask = int(w & 15); break;   // COLOR_MASK
        case 38:
            if (w & 4)
            {
                const int xa = std::max(0, g_.scX), xb = std::min(kW, g_.scX + g_.scW), ya = std::max(0, g_.scY), yb = std::min(kH, g_.scY + g_.scH);
                const uint32_t c = (uint32_t(g_.clearColor[3]) << 24) | (uint32_t(g_.clearColor[0]) << 16) | (uint32_t(g_.clearColor[1]) << 8) | g_.clearColor[2];
                if (rasterOn_) for (int y = ya; y < yb; y++) for (int x = xa; x < xb; x++) work_[size_t(y) * kW + x] = c;
            }
            break;
        case 39: g_.vfrac = int(std::min<uint32_t>(w & 7, 4)); break;
        case 43: g_.vtx = sx(w, 17); break;
        case 44: g_.vty = sx(w, 17); break;
        default: break;   // TAG, ALPHA_FUNC, STENCIL_*, COLOR_MASK, CALL/JUMP/RETURN/MACRO, PALETTE_SOURCE, NOP: not modelled
    }
}

void EveModel::draw(const uint32_t* words, size_t n)
{
    for (size_t i = 0; i < n; i++)
    {
        const uint32_t w = words[i];
        if (w == kGradientMarker)
        {
            if (i + 4 < n)
            {
                const uint32_t p0 = words[i + 1], c0 = words[i + 2], p1 = words[i + 3], c1 = words[i + 4];
                if (rasterOn_) gradient(int16_t(p0 & 0xFFFF), int16_t(p0 >> 16), c0, int16_t(p1 & 0xFFFF), int16_t(p1 >> 16), c1);
            }
            i += 4;
            continue;
        }
        if ((w >> 24) == 0x3D)
        {
            Bitmap& b = bmp_[(w >> 8) & 31];
            b.source = (b.source - (w & 0xFF) * b.stride * b.height) & 0x3FFFFF;
            continue;
        }
        if (w == 0 && i + 1 == n) break;
        doDlWord(w);
    }
}

// ------------------------------------------------------------------------------------------------------------------
bool EveModel::savePng(const char* path) const
{
    settle();
    std::vector<uint8_t> raw;
    raw.reserve(size_t(kH) * (kW * 3 + 1));
    for (int y = 0; y < kH; y++)
    {
        raw.push_back(0);
        for (int x = 0; x < kW; x++)
        {
            const uint32_t p = frame_[size_t(y) * kW + x];
            raw.push_back(uint8_t(p >> 16)); raw.push_back(uint8_t(p >> 8)); raw.push_back(uint8_t(p));
        }
    }
    uLongf zl = compressBound(uLong(raw.size()));
    std::vector<uint8_t> z(zl);
    if (compress2(z.data(), &zl, raw.data(), uLong(raw.size()), 6) != Z_OK) return false;
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    auto be32 = [](uint32_t v, uint8_t* o) { o[0] = uint8_t(v >> 24); o[1] = uint8_t(v >> 16); o[2] = uint8_t(v >> 8); o[3] = uint8_t(v); };
    auto chunk = [&](const char* type, const uint8_t* d, uint32_t len) {
        uint8_t h[8]; be32(len, h); memcpy(h + 4, type, 4);
        fwrite(h, 1, 8, f);
        if (len) fwrite(d, 1, len, f);
        uLong crc = crc32(0, reinterpret_cast<const Bytef*>(type), 4);
        if (len) crc = crc32(crc, d, len);
        uint8_t c[4]; be32(uint32_t(crc), c); fwrite(c, 1, 4, f);
    };
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    fwrite(sig, 1, 8, f);
    uint8_t ihdr[13]; be32(kW, ihdr); be32(kH, ihdr + 4); ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = ihdr[11] = ihdr[12] = 0;
    chunk("IHDR", ihdr, 13);
    chunk("IDAT", z.data(), uint32_t(zl));
    chunk("IEND", nullptr, 0);
    fclose(f);
    return true;
}
