#pragma once
// std::span ABI shim for the closed libPolySynth.a (Tracker+ and Mini, PLATFORM_IMX).
//
// The lib is built with GCC 10.3, whose dynamic-extent std::span is laid out {size, ptr}. GCC 11 and later lay it out {ptr, size}
// (libstdc++ <span>, the two members swapped). Fixed-extent spans (AudioBufferRef, std::span<float, 128>) are a bare pointer in both
// and need nothing. In a firmware build of Tracker+ or Mini (PLATFORM_IMX, ARM EABI, GCC 12.3, the only compiler) every dynamic span that crosses the lib
// boundary goes through these helpers: libSpan() builds one the lib reads, fromLibSpan() reads one the lib built. Host builds (the simulator) have no such boundary
// and the call-site macros at the end of this file expand to the plain code. Boundary audit: build/poly-imx-gcc12-study/REPORT.md.
//
// Crossings (all of them, from synth/include/PolySynth): Synth::setup (2 spans in), Synth::renderAudioBuffer per part (aux span in),
// FileSystem::write/read (span out to FileSystemAdapter), InstrumentVoice::renderVoiceAudio auxOutBuffer (out to our voices, which
// never read it), SampleStore::loadSample and Sample::data (no SampleStore of ours, never called by the firmware).
#include <cstddef>
#include <span>
#include <type_traits>

#if defined(PLATFORM_IMX) && defined(__ARM_EABI__) && defined(__GNUC__) && !defined(__clang__)
#if __GNUC__ < 11
#error "the std::span shim for libPolySynth.a (GCC 10.3 ABI) is written for the 12.3 layout: an IMX firmware build needs GCC 11 or newer"
#endif
#define POLYSYNTH_SPAN_SWAP 1
#endif

namespace polysynth::abi
{
#if defined(POLYSYNTH_SPAN_SWAP)
// A span over container c (std::array, std::vector) the GCC 10.3 lib reads as (ptr, size): our layout is {ptr, size}, the lib's {size, ptr}, so store the two swapped
template <class C> inline auto libSpan(C& c)
{
    using T = std::remove_pointer_t<decltype(c.data())>;
    return std::span<T>(reinterpret_cast<T*>(c.size()), reinterpret_cast<size_t>(c.data()));
}
// A span the lib passed us: data() holds the size and size() the pointer
template <class T> inline std::span<T> fromLibSpan(std::span<T> s)
{
    return std::span<T>(reinterpret_cast<T*>(s.size()), reinterpret_cast<size_t>(s.data()));
}
#endif
} // namespace polysynth::abi

// Call-site macros. Without the swap they leave NO code behind: POLYSYNTH_LIBSPAN(c) is the bare expression c the call site had before the shim and
// POLYSYNTH_FROM_LIBSPAN(s) is empty, so the preprocessed 10.3 source is the original and the object code is byte identical (a helper
// function, even an identity one, changed Synth::init and PolySynth::update by 4 B each on 10.3, REPORT.md sections 13 and 20).
#if defined(POLYSYNTH_SPAN_SWAP)
#define POLYSYNTH_LIBSPAN(c) polysynth::abi::libSpan(c)
#define POLYSYNTH_FROM_LIBSPAN(s) (s) = polysynth::abi::fromLibSpan(s);
#else
#define POLYSYNTH_LIBSPAN(c) c
#define POLYSYNTH_FROM_LIBSPAN(s)
#endif
