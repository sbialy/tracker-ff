// The Track Settings overview (FEATURE_PLUG_HOST): the 4th stop of the Master button cycle (plug_ui_nav.h). 16 track rows by 8 setting columns drawn
// by the Table page grid control in its second style (core/libs/NewDisplay/tableGrid.cpp), F1..F8 pick the column, Up and Down the track, the encoder
// (Mini: + and -) changes the value through the setter the setting already has, Delete puts the default back. A second press of F1 mutes the track,
// of F5 swaps the mode and the chord track of the Follow column, of F7 opens the Track EQ menu of the track (below).
// The Track EQ menu keeps the key model of the page: a table of the three bands of the selected track (rows) by the EQ parameters (columns F1 Bank,
// F2 Type, F3 Freq, F4 Gain, F5 Q). An F-key picks the parameter, Up and Down pick the band (as they pick the track on the overview), Left and Right
// move the column, the encoder (Mini: + and -) edits the cell, Delete puts the default back, F7 (Back) returns to the overview. It is drawn by the same
// grid control in its menu mode (tableGrid.cpp eqMenu), so it costs no control of the pool.
// The page sits on top of the Master values screen, as the Inserts page (plug_ui.cpp): switchToMaster and the other screens close it.
#ifdef FEATURE_PLUG_HOST

#include "track_ui.h"
#include "plug_ui.h"
#include "plug_host.h"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "core/interface.h"
#pragma GCC diagnostic pop
#include "fileManager.h"
#include "masterParams/masterParams.h"
#include "mtAudioEngine.h"
#include "mtSequencer.h"
#include "stereoPairs.h"
#include "scales.h"
#include "mtTuning.h"
#include "mtFollowChord.h"
#include "mtTranspose.h"
#include "track_eq.h"
#include "tableGridControl.h"
#include "fx_auto_mute.h"
#include "cr_section_macros.h"
#include "configEditor/configMenuActions.h"
#include "patternEditor/patternEditor.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint8_t grooveRowValue(uint8_t t);        // configMenu_groove.inc
void grooveRowStep(uint8_t t, int d);

// the page state, with external linkage for the host sim's poke actions (synth-open/tools/ui_shot/host_poke.cpp), no code
namespace trackui
{
uint8_t s_row = 0, s_col = 8;                      // the track row and the column, 8 = view mode (no cell frame)
hControl s_grid = -1;                              // the grid control, -1 when the control pool was full
__NOINIT(EXTERNAL_RAM) track_grid_data_t s_data;   // 1.7 KB in SDRAM, written whole by fillRow() before it is drawn
}   // namespace trackui
using trackui::s_col;
using trackui::s_grid;
using trackui::s_data;
using trackui::s_row;

namespace
{
cMasterParams* const MP = &masterParams;

constexpr int kTracks = 16;
constexpr int kSampleTracks = 8;
constexpr uint8_t kView = 8;   // s_col: no cell frame

bool s_active = false;
bool s_lastUp = false;   // the page was the last Master page (initDisplayControls closes the page at every module start, this one stays)
bool s_followSrc = false;   // the Follow column edits the chord track, not the mode
bool s_menu = false;        // the Track EQ menu is open on the track row s_row
uint8_t s_eband = 0;        // its band row 0..2
uint8_t s_ecol = kView;     // its parameter column 0 Bank, 1 Type, 2 Freq, 3 Gain, 4 Q, kView none
__NOINIT(EXTERNAL_RAM) char s_full[8][20];

const char* const kHead[8] = {"Vol", "Snap", "Groove", "Swing", "Follow", "Pair", "EQ", "Duck"};
const char* const kSnapFull[kSnapModeCount] = {"Off", "Nearest", "Down", "Up"};
const char* const kSnapShort[kSnapModeCount] = {"", "Near", "Down", "Up"};
const char* const kGrvShort[7] = {"", "Trip", "Push", "Drag", "Skip", "Humnz", "Cust"};
const char* const kGrvFull[7] = {"Off", "Triplet", "Push", "Drag", "Skip", "Humanize", "Custom"};
const char* const kFollowShort[followchord::kModeCount] = {"", "Snap", "Trns", "T+S"};

inline int base(int row) { return row < kSampleTracks ? stereopairs::base(row) : row; }

void markChanged() { newFileManager.setProjectStructChanged(); }

void put(char* dst, size_t n, const char* src)
{
    snprintf(dst, n, "%s", src);
}

// ---- the cells of one row
void fillRow(int r)
{
    track_grid_data_t& g = s_data;
    for (int c = 0; c < 8; c++)
    {
        g.cell[r][c][0] = 0;
        g.tint[r][c] = kTgText;
    }
    g.vol[r] = 255;
    g.amt[r] = 127;
    const int b = base(r);
    if (r < kSampleTracks)
        snprintf(g.name[r], sizeof(g.name[r]), "%.8s", mtProject.values.TrackNames[r]);
    else
        snprintf(g.name[r], sizeof(g.name[r]), "%.8s", mtProject.values.midiTrackNames[r - kSampleTracks][0] ? mtProject.values.midiTrackNames[r - kSampleTracks] : "MIDI");
    if (r >= kSampleTracks && !mtProject.values.midiTrackNames[r - kSampleTracks][0]) snprintf(g.name[r], sizeof(g.name[r]), "MIDI %d", r - kSampleTracks + 1);
    // Vol
    if (r < kSampleTracks)
    {
        if (mtProject.values.trackMute[b])
        {
            put(g.cell[r][0], sizeof(g.cell[r][0]), "Mute");
            g.tint[r][0] = kTgRed;
        }
        else
            snprintf(g.cell[r][0], sizeof(g.cell[r][0]), "%.1f", double(MP->calcLevelDecybelValue(mtProject.values.trackVolume[b])));
        g.vol[r] = mtProject.values.trackVolume[b];
    }
    else
    {
        put(g.cell[r][0], sizeof(g.cell[r][0]), "n/a");
        g.tint[r][0] = kTgDim;
    }
    // Snap
    if (tuning::snapLocked())
        g.tint[r][1] = kTgDim;
    else
        put(g.cell[r][1], sizeof(g.cell[r][1]), kSnapShort[scaleSnapMode[r] < kSnapModeCount ? scaleSnapMode[r] : 0]);
    // Groove preset and swing (the column is trackGroove: + delays the odd steps, - pulls recorded micromoves to the grid)
    const uint8_t gv = grooveRowValue(uint8_t(r));
    put(g.cell[r][2], sizeof(g.cell[r][2]), kGrvShort[gv < 7 ? gv : 0]);
    const int amt = sequencer.getTrackGroove(uint8_t(r));
    if (amt) snprintf(g.cell[r][3], sizeof(g.cell[r][3]), "%s%d%%", amt > 0 ? "Sw" : "Ti", amt > 0 ? amt : -amt);   // the cell holds 5 characters before the bar
    g.amt[r] = amt ? int8_t(amt) : int8_t(127);   // no bar for a Swing of 0
    // Follow
    if (followchord::setting.mode[r] != followchord::kOff && followchord::setting.mode[r] < followchord::kModeCount)
        snprintf(g.cell[r][4], sizeof(g.cell[r][4]), "%d %s", followchord::setting.source[r] + 1, kFollowShort[followchord::setting.mode[r]]);
    // Pair (the Tracker+ and Mini have no stereo pairs) and EQ and Duck (the 8 sample tracks)
#ifndef PLATFORM_IMX
    if (r < kSampleTracks && stereopairs::pairLinked(r >> 1))
    {
        snprintf(g.cell[r][5], sizeof(g.cell[r][5]), "=%d", (r ^ 1) + 1);
        g.tint[r][5] = kTgGreen;
    }
    else if (r >= kSampleTracks)
    {
        put(g.cell[r][5], sizeof(g.cell[r][5]), "n/a");
        g.tint[r][5] = kTgDim;
    }
#else
    put(g.cell[r][5], sizeof(g.cell[r][5]), "n/a");
    g.tint[r][5] = kTgDim;
#endif
    if (r < kSampleTracks)
    {
        const uint8_t pick = trackeq::g_pick[b];
        if (pick)
            snprintf(g.cell[r][6], sizeof(g.cell[r][6]), "B%d", pick);
        else if (const int n = trackeq::activeBands(trackeq::editParams(b)))
            snprintf(g.cell[r][6], sizeof(g.cell[r][6]), "%d bd", n);
#ifdef FEATURE_SEND_DUCK
        if (engine.getSendDuck().source == r + 1)
        {
            put(g.cell[r][7], sizeof(g.cell[r][7]), "Src");
            g.tint[r][7] = kTgGreen;
        }
#else
        put(g.cell[r][7], sizeof(g.cell[r][7]), "n/a");
        g.tint[r][7] = kTgDim;
#endif
    }
    else
    {
        put(g.cell[r][6], sizeof(g.cell[r][6]), "n/a");
        put(g.cell[r][7], sizeof(g.cell[r][7]), "n/a");
        g.tint[r][6] = g.tint[r][7] = kTgDim;
    }
}

// the full value of the cell under the cursor, for the soft key
const char* fullText(int r, int c)
{
    static char t[20];
    const track_grid_data_t& g = s_data;
    switch (c)
    {
        case 0:
            if (r < kSampleTracks && !mtProject.values.trackMute[base(r)])
            {
                snprintf(t, sizeof(t), "%s dB", g.cell[r][0]);
                return t;
            }
            break;
        case 1:
            if (tuning::snapLocked()) return "Off (tuned)";
            return kSnapFull[scaleSnapMode[r] < kSnapModeCount ? scaleSnapMode[r] : 0];
        case 2: return kGrvFull[grooveRowValue(uint8_t(r)) < 7 ? grooveRowValue(uint8_t(r)) : 0];
        case 3:
        {
            const int a = sequencer.getTrackGroove(uint8_t(r));
            if (!a) return "Off";
            snprintf(t, sizeof(t), "%s %d%%", a > 0 ? "Swing" : "Tight", a > 0 ? a : -a);
            return t;
        }
        case 4:
            if (followchord::setting.mode[r] == followchord::kOff) return "Off";
            snprintf(t, sizeof(t), "%s %d", s_followSrc ? "Track" : followchord::modeName(followchord::setting.mode[r]), s_followSrc ? followchord::setting.source[r] + 1 : 0);
            if (!s_followSrc) snprintf(t, sizeof(t), "%s", followchord::modeName(followchord::setting.mode[r]));
            return t;
#ifdef FEATURE_SEND_DUCK
        case 7:
            if (r < kSampleTracks && engine.getSendDuck().source == r + 1)
            {
                snprintf(t, sizeof(t), "Src %d%%", int(engine.getSendDuck().depth));
                return t;
            }
            break;
#endif
        default: break;
    }
    return g.cell[r][c][0] ? g.cell[r][c] : "Off";
}

void showLabels()
{
    for (int i = 0; i < 8; i++)
    {
        display.setControlText(MP->label[i], kHead[i]);
        if (i == s_col)
        {
            snprintf(s_full[i], sizeof(s_full[i]), "%s", fullText(s_row, i));
            display.setControlText2(MP->label[i], s_full[i]);
        }
        else
            display.setControlText2(MP->label[i], " ");
        display.refreshControl(MP->label[i]);
    }
    display.setControlHide(MP->frameControl);   // the cell frame of the grid and the value under the soft key mark the column
    display.refreshControl(MP->frameControl);
}

// the header strip: what plays the scale and the project wide settings the columns lean on, 55 characters at most
void fillContext()
{
    char* c = s_data.ctx;
    const size_t n = sizeof(s_data.ctx);
    const uint8_t sc = mtProject.values.padBoardScale, rt = mtProject.values.padBoardRootNote;
    int len = snprintf(c, n, "%s %s", sc < 39 ? scaleNames[sc] : "?", rt < 37 ? allNotes[12 + rt] : "?");
    if (tuning::cfg.file) len += snprintf(c + len, n - len, "  Scala");
    else if (!tuning::isDefault()) len += snprintf(c + len, n - len, "  %d EDO", int(tuning::cfg.n));
    if (tsp::project) len += snprintf(c + len, n - len, "  Tsp %+d", int(tsp::project));
#ifdef FEATURE_SEND_DUCK
    // the Duck column only picks the source, the depth and the rest are on Master > Limiter (F4) > Send Duck (F6)
    if (engine.getSendDuck().source) snprintf(c + len, n - len, "  Duck %d%% - Limiter F6", int(engine.getSendDuck().depth));
    else snprintf(c + len, n - len, "  Duck off - Limiter F6");
#endif
}

void refresh(bool all)
{
    if (all)
    {
        for (int r = 0; r < kTracks; r++) fillRow(r);
        fillContext();
    }
    else
        fillRow(s_row);
    s_data.row = s_row;
    s_data.col = s_col;
    display.refreshControl(s_grid);
    showLabels();
    display.synchronizeRefresh();
}

// ---- the edits, one per column
void setVolume(int r, int d, bool toDefault)
{
    if (r >= kSampleTracks) return;
    const int b = base(r);
    int v = toDefault ? DEFAULT_TRACK_VOLUME : int(mtProject.values.trackVolume[b]) + d;
    v = v < TRACK_VOLUME_MIN ? TRACK_VOLUME_MIN : (v > TRACK_VOLUME_MAX ? TRACK_VOLUME_MAX : v);
    mtProject.values.trackVolume[b] = uint8_t(v);
    if (toDefault) mtProject.values.trackMute[b] = 0;
    stereopairs::mirror(mtProject.values.trackVolume);
    stereopairs::mirror(mtProject.values.trackMute);
    engine.refreshTrackVolume();
    if (toDefault)
        for (int i = 0; i < kSampleTracks; i++) engine.muteTrack(uint8_t(i), mtProject.values.trackMute[i]);
    markChanged();
}

void toggleMute(int r)
{
    if (r >= kSampleTracks || fxAutoMuteActive()) return;   // the USB 8+3 auto mute owns the flags
    const int b = base(r);
    mtProject.values.trackMute[b] = !mtProject.values.trackMute[b];
    MP->soloTrack = -1;
    stereopairs::mirror(mtProject.values.trackMute);
    for (int i = 0; i < kSampleTracks; i++) engine.muteTrack(uint8_t(i), mtProject.values.trackMute[i]);
    markChanged();
}

void setSnap(int r, int d, bool toDefault)
{
    if (tuning::snapLocked()) return;   // a Scala file locks the snap
    int v = toDefault ? 0 : int(scaleSnapMode[r]) + d;
    scaleSnapMode[r] = uint8_t(v < 0 ? 0 : (v >= kSnapModeCount ? kSnapModeCount - 1 : v));
    setScaleSnap();
}

void setAmount(int r, int d, bool toDefault)
{
    const int now = sequencer.getTrackGroove(uint8_t(r));
    int v = toDefault ? 0 : now + d;
    v = v < -Sequencer::kGrooveMax ? -Sequencer::kGrooveMax : (v > Sequencer::kGrooveMax ? Sequencer::kGrooveMax : v);
    sequencer.setTrackGroove(uint8_t(r), v);
    if (v != now) markChanged();
}

void stepFollow(int r, int d, bool toDefault)
{
    using namespace followchord;
    if (toDefault)
    {
        for (int i = 0; i < kModeCount && setting.mode[r] != kOff; i++) cycleMode(uint8_t(r));
        return;
    }
    const int n = d > 0 ? 1 : (s_followSrc ? kTracks - 1 : kModeCount - 1);   // a step back is the cycle less one
    for (int i = 0; i < n; i++)
        if (s_followSrc && setting.mode[r] != kOff) cycleSource(uint8_t(r));
        else cycleMode(uint8_t(r));
}

void setPair(int r, int d, bool toDefault)
{
#ifndef PLATFORM_IMX
    if (r >= kSampleTracks) return;
    for (int k = 0; k < 4; k++) projPair[k] = stereopairs::pairLinked(k);
    projPair[r >> 1] = (!toDefault && d > 0) ? 1 : 0;
    applyProjPair();   // refuses while a song plays (a popup), and says what a fresh link hides
#else
    (void)r; (void)d; (void)toDefault;
#endif
}

void setEq(int r, int d, bool toDefault)
{
    if (r >= kSampleTracks) return;
    const int b = base(r);
    int v = toDefault ? 0 : int(trackeq::g_pick[b]) + d;
    v = v < 0 ? 0 : (v > trackeq::kBanks ? trackeq::kBanks : v);
    trackeq::setPick(b, uint8_t(v));
    markChanged();
}

void setDuck(int r, int d, bool toDefault)
{
#ifdef FEATURE_SEND_DUCK
    if (r >= kSampleTracks) return;
    DuckParams p = engine.getSendDuck();
    if (toDefault || d < 0)
    {   // this track stops being the source, another source stays
        if (p.source != r + 1) return;
        p.source = 0;
    }
    else
        p.source = uint8_t(r + 1);
    plug::duckSet(p);
#else
    (void)r; (void)d; (void)toDefault;
#endif
}

// ---- the Track EQ menu (track_eq.h). Row 0 is the EQ bank, rows 1..12 the type, freq, gain and Q of band 1, 2, 3. A value is shown as the project holds it and
// stepped through a list (frequency 20 Hz to 20 kHz in 33 steps, Q 0.3 to 10 in 10, gain -12 to +12 dB in 1 dB steps, the 7 band types)
constexpr int kEqRows = 13;   // the list rows eqPut knows: the bank, then type, freq, gain and Q of 3 bands
constexpr int kEqHzCount = 33, kEqQCount = 10;
const uint16_t kEqHz[kEqHzCount] = {20,   25,   32,   40,   50,   63,   80,   100,  125,  160,  200,   250,   315,   400,   500,   630,   800,
                                    1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12000, 14000, 16000, 18000, 20000};
const uint8_t kEqQx10[kEqQCount] = {3, 5, 7, 10, 14, 20, 30, 50, 70, 100};
const char* const kEqType[trackeq::kTypes] = {"Low cut", "Low shelf", "Bell", "Band pass", "High shelf", "High cut", "All pass"};
const char* const kEqKind[4] = {"type", "freq", "gain", "Q"};

inline int eqCount(int row)
{
    if (row == 0) return trackeq::kBanks + 1;
    const int k = (row - 1) & 3;
    return k == 0 ? int(trackeq::kTypes) : (k == 1 ? kEqHzCount : (k == 2 ? 2 * trackeq::kGainMax + 1 : kEqQCount));
}

int nearestOf(const uint16_t* tab, int n, int v)
{
    int best = 0;
    for (int i = 1; i < n; i++)
        if (abs(int(tab[i]) - v) < abs(int(tab[best]) - v)) best = i;
    return best;
}

// the list position of a row now
int eqPos(int t, int row)
{
    if (row == 0) return trackeq::g_pick[t];
    const trackeq::Params& p = trackeq::editParams(t);
    const int b = (row - 1) >> 2;
    switch ((row - 1) & 3)
    {
        case 0: return p.type[b] < trackeq::kTypes ? p.type[b] : int(trackeq::kBell);
        case 1: return nearestOf(kEqHz, kEqHzCount, p.freq[b]);
        case 2: return p.gain[b] + trackeq::kGainMax;
        default:
        {
            int best = 0;
            for (int i = 1; i < kEqQCount; i++)
                if (abs(int(kEqQx10[i]) - int(p.q[b])) < abs(int(kEqQx10[best]) - int(p.q[b]))) best = i;
            return best;
        }
    }
}

// set a row to a list position. A band that was off and would be on past the cap (trackeq::kMaxActive bands on) is refused with a notice and stays as it was
bool eqPut(int t, int row, int pos)
{
    const int n = eqCount(row);
    pos = pos < 0 ? 0 : (pos >= n ? n - 1 : pos);
    if (row == 0)
    {
        if (trackeq::g_pick[t] == pos) return true;
        trackeq::setPick(t, uint8_t(pos));
        markChanged();
        return true;
    }
    const trackeq::Params old = trackeq::editParams(t);   // its own EQ or the bank it picks
    trackeq::Params p = old;
    const int b = (row - 1) >> 2;
    switch ((row - 1) & 3)
    {
        case 0: p.type[b] = uint8_t(pos); break;
        case 1: p.freq[b] = kEqHz[pos]; break;
        case 2: p.gain[b] = int8_t(pos - trackeq::kGainMax); break;
        default: p.q[b] = kEqQx10[pos]; break;
    }
    if (trackeq::activeBands(p) > trackeq::kMaxActive && !trackeq::bandOn(old, b) && trackeq::bandOn(p, b))
    {
        mtPopups.showInfoNotice("Track EQ", TRACKEQ_MAX_ACTIVE_TEXT " bands per track at most");
        return false;
    }
    trackeq::setEditParams(t, p);
    markChanged();
    return true;
}

// the text of a row from the project's own numbers (a loaded frequency that is not on the list shows as it is)
void eqText(int t, int row, char* dst, size_t n)
{
    if (row == 0)
    {
        if (trackeq::g_pick[t]) snprintf(dst, n, "Bank %d", trackeq::g_pick[t]);
        else snprintf(dst, n, "Own");
        return;
    }
    const trackeq::Params& p = trackeq::editParams(t);
    const int b = (row - 1) >> 2;
    switch ((row - 1) & 3)
    {
        case 0: snprintf(dst, n, "%s", kEqType[p.type[b] < trackeq::kTypes ? p.type[b] : int(trackeq::kBell)]); break;
        case 1:
        {
            const int hz = p.freq[b], k = hz / 1000, f = hz % 1000;
            if (hz < 1000) snprintf(dst, n, "%d Hz", hz);
            else if (!f) snprintf(dst, n, "%d kHz", k);
            else if (f % 100 == 0) snprintf(dst, n, "%d.%d kHz", k, f / 100);
            else snprintf(dst, n, "%d.%02d kHz", k, f / 10);
            break;
        }
        case 2: snprintf(dst, n, p.gain[b] ? "%+d dB" : "%d dB", int(p.gain[b])); break;
        default: snprintf(dst, n, "%d.%d", p.q[b] / 10, p.q[b] % 10); break;
    }
}

constexpr int kEqCols = 5;   // the F-keys F1..F5 of the menu
const char* const kEqHead[kEqCols] = {"Bank", "Type", "Freq", "Gain", "Q"};

// the list row (eqPut, eqPos) of a menu cell: the bank, or a parameter of a band
inline int eqRow(int band, int col)
{
    return col == 0 ? 0 : 1 + 4 * band + (col - 1);
}

void menuFill()
{
    track_grid_data_t& g = s_data;
    const int t = base(s_row);
    g.menu = 1;
    g.row = s_eband;
    g.col = s_ecol;
    for (int c = 0; c < 8; c++) snprintf(g.head[c], sizeof(g.head[c]), "%s", c < kEqCols ? kEqHead[c] : "");
    const trackeq::Params& p = trackeq::editParams(t);
    for (int b = 0; b < trackeq::kBands; b++)
    {
        snprintf(g.name[b], sizeof(g.name[b]), "Band %d", b + 1);
        for (int c = 0; c < 8; c++)
        {
            g.cell[b][c][0] = 0;
            g.tint[b][c] = (c > 0 && !trackeq::bandOn(p, b)) ? kTgDim : kTgText;   // a band that is off reads dim (the Bank is no band's own)
            if (c < kEqCols) eqText(t, eqRow(b, c), g.cell[b][c], sizeof(g.cell[b][c]));
        }
    }
    snprintf(g.ctx, sizeof(g.ctx), "%s  -  %d of %d bands on", trackeq::g_pick[t] ? g.cell[0][0] : "Own EQ", trackeq::activeBands(p), int(trackeq::kMaxActive));
}

void menuTitle()
{
    static char title[32];
    snprintf(title, sizeof(title), "Track EQ - %s", s_data.name[s_row]);
    MP->titleBar->setTitle(title);
}

// the F-key labels name the parameters, the one under the cursor carries its value (as showLabels of the overview), F7 is Back
void menuShow()
{
    menuFill();
    display.refreshControl(s_grid);
    for (int i = 0; i < 8; i++)
    {
        display.setControlText(MP->label[i], i < kEqCols ? kEqHead[i] : (i == 6 ? "Back" : " "));
        if (i == s_ecol)
        {
            snprintf(s_full[i], sizeof(s_full[i]), "%s", s_data.cell[s_eband][i]);
            display.setControlText2(MP->label[i], s_full[i]);
        }
        else
            display.setControlText2(MP->label[i], " ");
        display.refreshControl(MP->label[i]);
    }
    display.synchronizeRefresh();
}

void menuBack();
void menuKey(int c)
{
    s_ecol = uint8_t(c);
    menuShow();
}
void mbtn0() { menuKey(0); }
void mbtn1() { menuKey(1); }
void mbtn2() { menuKey(2); }
void mbtn3() { menuKey(3); }
void mbtn4() { menuKey(4); }
void menuKeys()
{
    MP->ip->clearButtonsRange(interfaceButton0, interfaceButton7);
    MP->ip->setButtonObj(interfaceButton0, buttonPress, mbtn0);
    MP->ip->setButtonObj(interfaceButton1, buttonPress, mbtn1);
    MP->ip->setButtonObj(interfaceButton2, buttonPress, mbtn2);
    MP->ip->setButtonObj(interfaceButton3, buttonPress, mbtn3);
    MP->ip->setButtonObj(interfaceButton4, buttonPress, mbtn4);
    MP->ip->setButtonObj(interfaceButton6, buttonPress, menuBack);   // F7 opened the menu on the overview, F7 closes it
}

void change(int d, bool toDefault)
{
    if (s_col >= 8) return;
    switch (s_col)
    {
        case 0: setVolume(s_row, d, toDefault); break;
        case 1: setSnap(s_row, d, toDefault); break;
        case 2: if (toDefault) grooveRowStep(uint8_t(s_row), -7); else grooveRowStep(uint8_t(s_row), d); break;
        case 3: setAmount(s_row, d, toDefault); break;
        case 4: stepFollow(s_row, d, toDefault); break;
        case 5: setPair(s_row, d, toDefault); break;
        case 6: setEq(s_row, d, toDefault); break;
        default: setDuck(s_row, d, toDefault); break;
    }
    refresh(true);   // a pair, a bank or a source change touches other rows
}

// the second press of a column key
void menuOpen();
void again(int c)
{
    if (c == 0) { toggleMute(s_row); refresh(true); }
    else if (c == 4) { s_followSrc = !s_followSrc; refresh(false); }
    else if (c == 6 && s_row < kSampleTracks) menuOpen();   // the Track EQ menu of this track
}

void key(int c)
{
    if (s_col == c)
        again(c);
    else
    {
        s_col = uint8_t(c);
        refresh(false);
    }
}
void btn0() { key(0); }
void btn1() { key(1); }
void btn2() { key(2); }
void btn3() { key(3); }
void btn4() { key(4); }
void btn5() { key(5); }
void btn6() { key(6); }
void btn7() { key(7); }

void gridKeys()
{
    MP->ip->clearButtonsRange(interfaceButton0, interfaceButton7);
    MP->ip->setButtonObj(interfaceButton0, buttonPress, btn0);
    MP->ip->setButtonObj(interfaceButton1, buttonPress, btn1);
    MP->ip->setButtonObj(interfaceButton2, buttonPress, btn2);
    MP->ip->setButtonObj(interfaceButton3, buttonPress, btn3);
    MP->ip->setButtonObj(interfaceButton4, buttonPress, btn4);
    MP->ip->setButtonObj(interfaceButton5, buttonPress, btn5);
    MP->ip->setButtonObj(interfaceButton6, buttonPress, btn6);
    MP->ip->setButtonObj(interfaceButton7, buttonPress, btn7);
}

void menuOpen()
{
    s_menu = true;
    s_eband = 0;
    s_ecol = kView;
    menuKeys();
    menuTitle();
    menuShow();
}

void menuBack()
{
    if (!s_menu) return;
    s_menu = false;
    s_data.menu = 0;
    gridKeys();
    MP->titleBar->setTitle(plugUiCycleTitle(3));
    refresh(true);
}
}   // namespace

// the host sim's poke actions (host_poke.cpp: eq, eqt, eqb, eqmenu): the same EQ edit the menu makes, a row as numbered above, a list position, no page
namespace trackui
{
bool eqSet(int track, int row, int pos)
{
    return track >= 0 && track < 8 && row >= 0 && row < kEqRows && eqPut(base(track), row, pos);
}
int eqGet(int track, int row)
{
    return eqPos(base(track), row);
}
bool menuOpened()
{
    return s_menu;
}
}   // namespace trackui

bool trackUiActive()
{
    return s_active;
}

bool trackUiWasUp()
{
    return s_lastUp;
}

void trackUiInitControls()
{
    s_active = false;
    strControlProperties p;
    p.style = kTrackGridStyle;
    p.x = 0;
    p.y = 29;
    p.w = 800;
    p.h = 394;
    p.value = 0;
    p.text = nullptr;
    p.colors = nullptr;
    s_grid = display.createControl<cTableGrid>(&p);   // -1 when the pool is full: the page then opens without the grid
    if (s_grid >= 0)
    {
        display.setControlData(s_grid, &s_data);
        display.setControlHide(s_grid);
    }
}

void trackUiLeave()
{
    if (!s_active) return;
    s_active = s_lastUp = s_menu = false;
    s_data.menu = 0;
    if (s_grid >= 0)
    {
        display.setControlHide(s_grid);
        display.refreshControl(s_grid);
    }
}

void trackUiOpen(bool keepCursor)
{
    s_active = s_lastUp = true;
    if (!keepCursor)
    {
        s_col = kView;
        s_followSrc = false;
        const int t = cPatternEditor::trackerPattern.actualTrack;   // opens on the track the Pattern editor cursor is on
        if (t >= 0 && t < 16) s_row = uint8_t(t);
    }
    MP->ip->clearButton(interfaceButtonShift);
    s_menu = false;
    s_data.menu = 0;
    gridKeys();
    display.setControlHide(MP->delayPingpongEnableList);
    display.setControlHide(MP->delaySyncEnableList);
    display.setControlHide(MP->delaySyncRateList);
    display.setControlHide(MP->limiterSidechainList);
    display.setControlHide(MP->saturationList);
    MP->titleBar->show();
    MP->titleBar->setTitle(plugUiCycleTitle(3));
    MP->resizeToDefaultMaster();
    MP->resizeBarControl(cMasterParams::displayMode::masterValues);
    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlValue(MP->label[i], 1);
        display.setControlStyle2(MP->label[i], controlStyleCenterX | controlStyleCenterY | controlStyleFont2);
        display.setControlShow(MP->label[i]);
        display.setControlHide(MP->barControl[i]);
        display.refreshControl(MP->barControl[i]);
        display.setControlHide(MP->trackNameLabel[i]);
        display.refreshControl(MP->trackNameLabel[i]);
        display.setControlHide(MP->trackVolumeBar[i]);
        display.refreshControl(MP->trackVolumeBar[i]);
    }
    for (int i = 0; i < 3; i++) display.setControlHide(MP->blankSpaceCover[i]);
    display.refreshControl(MP->bgLabel);
    display.setControlValue(MP->bgLabel, 255);
    for (int c = 0; c < 8; c++) snprintf(s_data.head[c], sizeof(s_data.head[c]), "%s", kHead[c]);
    if (s_grid >= 0) display.setControlShow(s_grid);
    refresh(true);
}

// every UI pass while the Master page is up (ffMpPlugUpdate). The first Pair link reloads the samples (applyProjPair) and the reload ends in
// fmReloadSamplesEnd, which no screen of this page reads: it stayed set, the console `idle` timed out and the link notice never showed.
// The Sample Editor and the Recorder clear it the same way
void trackUiUpdate()
{
    if (s_active && newFileManager.getStatus() == fmReloadSamplesEnd)
    {
        MP->ip->unblockAllInputs();
        newFileManager.clearStatus();
    }
}

void trackUiEncoder(int16_t value)
{
    if (s_menu)
    {
        if (s_ecol < kEqCols)
        {
            const int row = eqRow(s_eband, s_ecol), t = base(s_row);
            eqPut(t, row, eqPos(t, row) + value);
        }
        menuShow();
        return;
    }
    change(value, false);
}

void trackUiDelete()
{
    if (s_menu)
    {   // the cell's default: no bank, a Bell, the Sample Editor frequencies, 0 dB, Q 1.0
        if (s_ecol < kEqCols)
        {
            const int row = eqRow(s_eband, s_ecol), b = s_eband, k = s_ecol - 1;
            const int pos = row == 0 ? 0 : (k == 0 ? int(trackeq::kDefault.type[b]) : (k == 1 ? nearestOf(kEqHz, kEqHzCount, trackeq::kDefault.freq[b]) : (k == 2 ? int(trackeq::kGainMax) : 3)));
            eqPut(base(s_row), row, pos);
        }
        menuShow();
        return;
    }
    change(0, true);
}

void trackUiArrow(int dir)   // 0 left, 1 right, 2 up, 3 down
{
    if (s_menu)
    {   // the keys of the overview: Left and Right the column, Up and Down the row (a band here, a track there)
        if (dir == 2) s_eband = uint8_t((s_eband + trackeq::kBands - 1) % trackeq::kBands);
        else if (dir == 3) s_eband = uint8_t((s_eband + 1) % trackeq::kBands);
        else if (dir == 0) { if (s_ecol > 0 && s_ecol < kEqCols) s_ecol--; }
        else if (s_ecol == kView) s_ecol = 0;
        else if (s_ecol < kEqCols - 1) s_ecol++;
        menuShow();
        return;
    }
    if (dir == 2) s_row = uint8_t((s_row + kTracks - 1) % kTracks);
    else if (dir == 3) s_row = uint8_t((s_row + 1) % kTracks);
    else if (dir == 0) { if (s_col > 0 && s_col < 8) s_col--; }
    else if (s_col < 7) s_col = uint8_t(s_col == kView ? 0 : s_col + 1);
    refresh(false);
}

#endif   // FEATURE_PLUG_HOST
