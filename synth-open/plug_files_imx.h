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
};
// The one entry point. a, b: numbers of the op. buf: the destination of the op (n bytes for names, n frames for waves). path: the relative path
int32_t imxFiles(uint32_t op, uint32_t a, uint32_t b, void* buf, uint32_t n, const char* path);
}   // namespace plug
