// configMenu_projpage.inc: the Groove column of the Track Settings page (synth-open/track_ui.cpp, CHANGELOG T5, it was a Project Settings group of 16 rows
// until 2.1), per track Off or a built-in preset. The store is the one of project.mtff (core/source/groove_format.h: grv.G tables, track.N.grv picks), the
// column only points a track at a slot that holds the preset. The shapes are the ones the swing value of pattern page 3 (-50..+50, even steps on the grid) cannot make, and every
// one sums to 768 uSteps (16 plain steps), so a track on a preset stays in time with the other tracks.
// The row values live in SDRAM on the Tracker+ and Mini (FF_SDRAM_NOINIT, synced before use).
#include "groove_format.h"
#include "fileManager.h"

namespace grooverows
{
constexpr uint8_t kPresets = 5;
constexpr uint8_t kCustom = kPresets + 1;   // a track on a groove that is no preset: grv lines written by hand, or by a later editor
constexpr uint8_t kValues = kPresets + 2;

static const uint8_t kPreset[kPresets][grooves::kEntries] = {
    { 64, 32, 64, 32, 64, 32, 64, 32, 64, 32, 64, 32, 64, 32, 64, 32 },   // Triplet: 2 to 1 shuffle, the odd step a triplet late
    { 44, 52, 44, 52, 44, 52, 44, 52, 44, 52, 44, 52, 44, 52, 44, 52 },   // Push: the odd step plays early
    { 52, 44, 52, 44, 52, 44, 52, 44, 52, 44, 52, 44, 52, 44, 52, 44 },   // Drag: the odd step plays late
    { 64, 64, 64, 0, 64, 64, 64, 0, 64, 64, 64, 0, 64, 64, 64, 0 },       // Skip: every 4th step left out, three steps fill the beat
    { 48, 50, 46, 49, 47, 51, 45, 49, 48, 47, 50, 46, 49, 48, 47, 48 },   // Humanize: small fixed offsets over a bar, the beats stay near the grid
};
static_assert(grooves::kEntries == 16, "the presets are 16 entries");

FF_SDRAM_NOINIT static uint8_t row[grooves::kTracks];      // the row values, synced from the store when the page opens
FF_SDRAM_NOINIT static uint8_t custom[grooves::kTracks];   // the groove slot a Custom row goes back to (0: the track was never on one)
FF_SDRAM_NOINIT static uint32_t customSum[grooves::kTracks];   // the checksum of that slot's table when it was seen: another project's slot 3 is not this track's groove
FF_SDRAM_NOINIT static uint32_t customMagic;               // customMagic == kMagic: custom and customSum hold values of this run (the SDRAM keeps garbage at boot)
constexpr uint32_t kMagic = 0x6c70c57u;

static uint32_t sumOf(const uint8_t* tab)
{
    uint32_t h = 2166136261u;
    for (uint8_t i = 0; i < grooves::kEntries; i++) h = (h ^ tab[i]) * 16777619u;
    return h;
}

// the row value of track t now: Off for no groove or an empty one (plays plain), a preset whose table the slot holds, else Custom
static uint8_t valueOf(uint8_t t)
{
    const uint8_t g = grooves::store.sel[t];
    if (g == 0 || g > grooves::kGrooves || grooves::rowEmpty(grooves::store.tab[g - 1])) return 0;
    for (uint8_t p = 0; p < kPresets; p++)
        if (!memcmp(grooves::store.tab[g - 1], kPreset[p], grooves::kEntries)) return uint8_t(p + 1);
    return kCustom;
}

// the rows from the store. A track that is on a Custom groove now has it remembered (slot and checksum of the table), and the memory stays when the
// track steps to Off or a preset, so a step back to Custom restores it (every step syncs: the memory used to be wiped with the first step off Custom)
static void sync()
{
    if (customMagic != kMagic)
    {
        memset(custom, 0, sizeof(custom));
        memset(customSum, 0, sizeof(customSum));
        customMagic = kMagic;
    }
    for (uint8_t t = 0; t < grooves::kTracks; t++)
    {
        row[t] = valueOf(t);
        if (row[t] == kCustom)
        {
            custom[t] = grooves::store.sel[t];
            customSum[t] = sumOf(grooves::store.tab[custom[t] - 1]);
        }
        else if (custom[t] != 0 && (grooves::rowEmpty(grooves::store.tab[custom[t] - 1]) || sumOf(grooves::store.tab[custom[t] - 1]) != customSum[t]))
            custom[t] = 0;   // the table of the remembered slot is gone or another one (a project that was opened since)
    }
}

// the slot of preset p: a slot that already holds the same table, else the highest empty slot no track points at and no GRV step FX holds
// (a user's grv lines are never overwritten, and the low numbers a GRV step FX most likely names stay free). 0: all 16 slots in use
static uint8_t slotFor(uint8_t p)
{
    for (uint8_t g = 0; g < grooves::kGrooves; g++)
        if (!memcmp(grooves::store.tab[g], kPreset[p], grooves::kEntries)) return uint8_t(g + 1);
    for (int g = grooves::kGrooves - 1; g >= 0; g--)
    {
        if (!grooves::rowEmpty(grooves::store.tab[g])) continue;
        bool used = false;
        for (uint8_t t = 0; t < grooves::kTracks; t++) used = used || grooves::store.sel[t] == g + 1;
        // a GRV step FX latched on the empty slot plays it straight: a preset written there would start swinging that track (finding 11)
        for (uint8_t t = 0; t < kAllTracks; t++) used = used || sequencer.ptrPlayer->track[t].grvFx == g + 1;
        if (used) continue;
        // the sequencer reads the table in the audio interrupt (stepLen): written whole or not at all (finding 11)
        DISABLE_AUDIO_INTERRUPTS();
        memcpy(grooves::store.tab[g], kPreset[p], grooves::kEntries);
        FF_HOST_PREEMPT(FF_PREEMPT_GROOVE_WRITE);
        ENABLE_AUDIO_INTERRUPTS();
        return uint8_t(g + 1);
    }
    return 0;
}

// the action of every row: the rows that differ from the store apply (Off clears the pick and keeps the table, a preset points the track at its
// slot, Custom goes back to the groove the track had, remembered by sync). A row that cannot apply shows the store again
static void set()
{
    bool changed = false;
    for (uint8_t t = 0; t < grooves::kTracks; t++)
    {
        const uint8_t now = valueOf(t);
        const uint8_t v = row[t];
        if (v == now) continue;
        uint8_t g = 0;
        if (v == kCustom) g = custom[t];
        else if (v != 0) g = slotFor(uint8_t(v - 1));
        if (v != 0 && g == 0)
        {
            row[t] = now;
            continue;
        }
        grooves::store.sel[t] = g;
        changed = true;
    }
    if (changed) newFileManager.setProjectStructChanged();   // the Workspace save writes project.mtff (track.N.grv, grv.G)
}

}   // namespace grooverows

// The Track Settings overview (synth-open/track_ui.cpp) reads and steps the same rows: the value of track t (0 Off, 1..5 the presets in kTexts order,
// 6 Custom) and a step of it (a preset that finds no free slot leaves the row as it was)
uint8_t grooveRowValue(uint8_t t)
{
    return grooverows::valueOf(t);
}
void grooveRowStep(uint8_t t, int d)
{
    grooverows::sync();
    const int v = int(grooverows::row[t]) + d;
    grooverows::row[t] = uint8_t(v < 0 ? 0 : (v >= grooverows::kValues ? grooverows::kValues - 1 : v));
    grooverows::set();
}
