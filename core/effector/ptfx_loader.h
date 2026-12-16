#ifndef PTFX_LOADER_H_
#define PTFX_LOADER_H_

#include "tracker_plugin.h"
#include <stdint.h>

static constexpr uint32_t kPtfxCodeBufferSize    = 128 * 1024; // 128 KB executable code buffer
static constexpr uint32_t kPtfxScratchOffset     = kPtfxCodeBufferSize; // 128 KB (scratch buffer starts right after code buffer)
static constexpr uint32_t kPtfxScratchTopOffset  = 768 * 1024; // 768 KB (top of SHARED_SCRATCH_MEMORY_SIZE)
// A plug-in with a file parameter (PARAM_FILE, a .wav is decoded to the secondary sample) gets less working RAM: the decoded sample
// sits in [512 KB .. 744 KB] of the same buffer. Every CE 1.1 effect asks for 368 KB or less, an older plug-in without a file
// parameter keeps all 640 KB.
static constexpr uint32_t kPtfxScratchTopWithFile    = 512 * 1024; // 384 KB of working RAM
static constexpr uint32_t kPtfxSecondarySampleOffset = 512 * 1024; // [512 KB .. 744 KB] secondary .wav sample buffer
static constexpr uint32_t kPtfxSecondarySampleBytes  = 232 * 1024; // 232 KB (~118k int16_t samples)
static_assert(kPtfxSecondarySampleOffset + kPtfxSecondarySampleBytes <= kPtfxScratchTopOffset, "secondary sample inside the scratch buffer");
static constexpr uint8_t  kPtfxMaxParams             = 12;

class PtfxLoader
{
public:
    static uint8_t* getCodeBuffer();
    static uint32_t getMaxCodeSize();
    static void* getScratchBuffer();
    static uint32_t getMaxScratchSize();
    static const PtfxHostApi* getHostApi();
    // working RAM a plug-in with this header may ask for (see kPtfxScratchTopWithFile)
    static uint32_t getMaxScratchSizeFor(const PtfxHeader& header);
    static bool hasFileParam(const PtfxHeader& header);

    // Checks a header read from a file before any of its offsets is used. nullptr: fine. Else a short text for the user, a plug-in
    // with an unknown parameter type, an entry point outside its code, more parameters than the host has or more RAM than it can
    // give never gets loaded.
    static const char* validateHeader(const PtfxHeader& header, uint32_t fileSize);
    // why the last readHeader / loadPlugin / loadSecondaryWavFile failed (a short text, "" after a success)
    static const char* getLastError();

    // Secondary sample (the .wav of a PARAM_FILE parameter), decoded to 16 bit. false: not a usable .wav (getLastError tells why)
    static bool loadSecondaryWavFile(const char* filepath);
    static const int16_t* getSecondarySample(uint32_t* outFrames, uint8_t* outChannels);
    // paths of the file parameters and the text of the text parameters, by parameter index
    static void setSelectedFilePath(uint8_t paramIndex, const char* filepath);
    static const char* getSelectedFilePath(uint8_t paramIndex);
    static void clearSelectedFiles();

    static void syncInstructionCache(void* addr, uint32_t size);

    // Reads 472-byte PtfxHeader from a file on SD card
    static bool readHeader(const char* filepath, PtfxHeader& outHeader);

    // Loads executable binary and header, zeroes .bss, executes cache coherency, returns Thumb entry points
    static bool loadPlugin(const char* filepath,
                           PtfxHeader& outHeader,
                           PtfxInitFunc& outInit,
                           PtfxSetParamFunc& outSetParam,
                           PtfxProcessBlockFunc& outProcessBlock);
};

#endif /* PTFX_LOADER_H_ */
