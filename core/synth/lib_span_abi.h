#pragma once
// std::span ABI shim for the closed libPolySynth.a (Tracker+ and Mini, PLATFORM_IMX).
//
// The lib is built with GCC 10.3, whose dynamic-extent std::span is laid out {size, ptr}. GCC 11 and later lay it out {ptr, size}
// (libstdc++ <span>, the two members swapped). Fixed-extent spans (AudioBufferRef, std::span<float, 128>) are a bare pointer in both
// and need nothing. With IMX_GCC12 defined (make plus/mini IMX_GCC12=1, a GCC 12.3 build) every dynamic span that crosses the lib
// boundary goes through these helpers: libSpan() builds one the lib reads, fromLibSpan() reads one the lib built. Without the knob the call-site
// macros at the end of this file expand to the original code, so the GCC 10.3 build is unchanged. Boundary audit: build/poly-imx-gcc12-study/REPORT.md.
//
// Crossings (all of them, from synth/include/PolySynth): Synth::setup (2 spans in), Synth::renderAudioBuffer per part (aux span in),
// FileSystem::write/read (span out to FileSystemAdapter), InstrumentVoice::renderVoiceAudio auxOutBuffer (out to our voices, which
// never read it), SampleStore::loadSample and Sample::data (no SampleStore of ours, never called by the firmware).
#include <cstddef>
#include <span>
#include <type_traits>

#if defined(PLATFORM_IMX) && defined(__ARM_EABI__) && defined(__GNUC__) && !defined(__clang__)
#if __GNUC__ >= 11 && !defined(IMX_GCC12)
#error "libPolySynth.a is GCC 10.3 ABI: a GCC 11+ IMX build needs IMX_GCC12=1 (std::span shim) or the 10.3 container toolchain"
#endif
#if __GNUC__ < 11 && defined(IMX_GCC12)
#error "IMX_GCC12=1 swaps std::span for a GCC 11+ build, this compiler already has the GCC 10 layout"
#endif
#endif

namespace polysynth::abi
{
#if defined(IMX_GCC12)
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

// Call-site macros. Knob off they leave NO code behind: POLYSYNTH_LIBSPAN(c) is the bare expression c the call site had before the shim and
// POLYSYNTH_FROM_LIBSPAN(s) is empty, so the preprocessed 10.3 source is the original and the object code is byte identical (a helper
// function, even an identity one, changed Synth::init and PolySynth::update by 4 B each on 10.3, REPORT.md sections 13 and 20).
#if defined(IMX_GCC12)
#define POLYSYNTH_LIBSPAN(c) polysynth::abi::libSpan(c)
#define POLYSYNTH_FROM_LIBSPAN(s) (s) = polysynth::abi::fromLibSpan(s);
#else
#define POLYSYNTH_LIBSPAN(c) c
#define POLYSYNTH_FROM_LIBSPAN(s)
#endif
