// PLUG_EXT_FILES on Tracker+ and Mini (IMX port, parity R4 row 7): the card side of the wave files, behind one function.
//
// The plugin engines run inside the closed libPolySynth's voices (PlugSynthVoice.cpp, the lib's side). Their plug_ext_files table is built there
// (the files functions only work while plug_ext_synth.service runs, as on the MK66) and every call ends in plug::imxFiles. On the unit
// plug_host.cpp implements it over the card (the /Waves list of plug_files.h, one walk per session, in the SDRAM). The plus sim compiles
// PlugSynthVoice.cpp into a Cortex-M7 guest with no card: there the harness implements imxFiles as a trap the host serves with the same
// function (synth-open/tools/ui_shot/host_plusproxy.cpp).
#pragma once

#include <stdint.h>

namespace plug
{
constexpr uint32_t kWavePathBytes = 48;   // PLUG_FILES_PATH: a path of the list, NUL included
enum ImxFilesOp : uint32_t
{
    kFilesCount = 0,      // the entries of the list (0..PLUG_FILES_MAX)
    kFilesName = 1,       // a: index, buf: char[n] receives the path relative to /Waves. Its length, or < 0
    kFilesRead = 2,       // a: index, b: first frame, buf: int16_t[n] receives the frames. The frames of the whole file, or < 0
    kFilesReadPath = 3,   // path: relative to /Waves, b: first frame, buf: int16_t[n]. As kFilesRead
    kFilesNext = 4,       // path: the path before, buf: char[n] receives the next one in list order. Its length, or < 0
    kFilesAbsent = 5,     // 1 when /Waves holds no usable wave (no card, no folder, no .wav), else 0. Builds the list like the first files call
    kSampleLoad = 6,      // PLUG_EXT_SAMPLE: path (a stored path, "" or null: none) else a: index, b: first frame, buf: int16_t[n]. As kFilesRead with the
                          // PLUG_SAMPLE_FRAMES cap (a longer file gives its first frames). A failure at b 0 shows the popup (plug_files.h sampleTell)
    kSampleInfo = 7,      // the sample rate (bits 0..23) and the base note (bits 24..31) of the last kSampleLoad that read a file
    kSamplePin = 8,       // a part's pinned sample path (patch field 101), a: part | param << 8 | value << 20. b 0: buf char[n] receives the path
                          // pinned for that param and value, its length, else < 0 (a pin of the param with another value is dropped, unless a Patch
                          // FX slot drives the part: imxPinHeld). b 1: pins `path` (not while imxPinHeld). b 2, any part (a's part bits
                          // ignored): the path pinned for that param and value by the part on screen (last used instrument), else by the first part
                          // that has one, for the value text (kSampleLabel)
    kSampleQuiet = 9,     // the next kSampleLoad that fails shows no popup (a retry of a file that was not there, sample_slot.h)
    kSampleEngine = 10,   // a: the type id of an engine that loads samples (PLUG_EXT_SAMPLE): its parts' pins go into field 101 (imxSampleType)
    kFilesHas = 11,       // path: 1 when the list holds it (plug_files.h waveListHas, no card access), else 0
};
constexpr uint32_t kSampleLabel = 2;   // kSamplePin b: the value text lookup
// The pin of kSamplePin, one per synth part. Synth_auto_imx.inc saves it as field 101 (open_patchdata.h WaveRef) and sets it after a load.
// An empty path: no pin. Main thread
struct WavePin
{
    int16_t param;
    int16_t index;
    char path[kWavePathBytes];
};
WavePin* imxWavePin(int part);   // plug_host.cpp
bool imxSampleType(int typeId);  // plug_host.cpp: an engine of this type asked for a sample (kSampleEngine) this session
bool imxPinHeld(int part);       // Synth_auto_imx.inc: a Patch FX slot drives the part's values, its pin stays as the open slot has it
// The one entry point. a, b: numbers of the op. buf: the destination of the op (n bytes for names, n frames for waves). path: the relative path
int32_t imxFiles(uint32_t op, uint32_t a, uint32_t b, void* buf, uint32_t n, const char* path);
}   // namespace plug
