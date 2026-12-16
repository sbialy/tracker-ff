#ifndef EXPORTER_MTAUDIOEXPORT_H_
#define EXPORTER_MTAUDIOEXPORT_H_

#include "AudioStream.h"
#include "Platform.h"
#include "elapsedMillis.h"
#include "wavHeaderReader.h"

enum enExportType
{
    exportSong = 0,
    exportSongStems,
    exportPattern,
    exportPatternStems,

    exportPatternSelection,

    exportTypesCount
};

const uint8_t numOfAudioBlocksInPacket = 70; // ile blokow w buforze na 1 stem

class mtAudioExport
{

  public:
    enum exportStatus
    {
        statusIdle,
        statusRender,

        statusRawToWavs_init,
        statusRawToWavs_startWav,
        statusRawToWavs_update,
        statusRawToWavs_finish,
    };

    void init(FileSystem* fileSystem);
    void update();

    void start(const char* path, uint8_t mode);
    void cancel();

    uint8_t getStatus();
    uint8_t getProgress();
    void setOnLastStep();
    void endNow(); // an end the sequencer forces (Stop FX, a missing next pattern): no further repeat

    // Render options (File > Export > Options, G13): the song is rendered repeatCount times in one pass with the tail of each pass running over
    // into the next, and a bypassed send is out of the render (its return into the master and its stem are silent)
    static constexpr uint8_t kRepeatMax = 8;
    static constexpr uint8_t kBypassDelay = 1;
    static constexpr uint8_t kBypassReverb = 2;
    static constexpr uint8_t kBypassModFx = 4;
    uint8_t repeatCount = 1;
    uint8_t bypassMask = 0;
    uint32_t getRenderLength();

    enum enStem
    {
        stem_tracks_start,
        stem_track_1 = stem_tracks_start,
        stem_track_2,
        stem_track_3,
        stem_track_4,
        stem_track_5,
        stem_track_6,
        stem_track_7,
        stem_track_8,

#ifdef FEATURE_SYNTH
        stem_synth_1,
        stem_synth_2,
        stem_synth_3,
#endif

        stem_reverb,
        stem_delay,

        stem_master,

        stem_totalCount,
    };

  private:
    FileSystem* fileSystem = nullptr;

    elapsedMillis totalExportTimer = 0;

    uint16_t stemSelectionMask = 0b0000011111111111;

    uint32_t bytesWrittenInStem[stem_totalCount];
    uint16_t bufferedBlocks[stem_totalCount] = { 0 };

    uint8_t maxStemInCurrentExport = 0;
    uint16_t pairedStemMask = 0;   // bit n: the stem of track n+1 is the follower of a linked stereo pair (stereoPairs.h), its audio is in the leader's file, no file of its own

    bool isPairedStem(int stemIdx) const { return stemIdx < 16 && ((pairedStemMask >> stemIdx) & 1); }

    uint32_t seqTimerPeriod = 0;
    uint32_t seqTimerLastExecutionTime = 0;
    float seqTimerRemainder = 0.0;

    bool lastSequenceStep = false;
    uint8_t repeatTotal = 1;
    uint8_t repeatLeft = 0;
    enExportType selectedMode = exportPattern;

    uint16_t songLength = 1;

    uint16_t maxBlocksForStem = numOfAudioBlocksInPacket;

    uint32_t multipacketsInRawTotal = 0; // ile multipaczek zrzucone do SD
    uint32_t lastMultipacketBlocksCount = 0;

    int consecutiveEmptyBuffers = 0;
    int fxTimeBuffers;
    int buffersAfterStop;

    bool renderFinished = false;

    static constexpr float kAudioSampleRate = 44100.0f;

    static constexpr int kMaxExportTimeAfterStopSequenceSec = 60;
    static constexpr int kMaxBuffersAfterStop =
      (kMaxExportTimeAfterStopSequenceSec * kAudioSampleRate) / AUDIO_BLOCK_SAMPLES;

    void updateRender();
    void rawToWavs_init();
    void rawToWavs_startWav();
    void rawToWavs_update();
    void rawToWavs_finish();
    void handleStem(uint8_t stemIdx);
    void handleError(uint16_t);

    bool isStemActive(int stemIdx);
    bool exportOnlyMaster();

    void saveMasterBufferToSD(uint8_t);
    void saveRawStemsBufferToSD(uint8_t closeFile);

    bool isBufferSilent(const int16_t* buffer);

    void setSendReturns(float g);
    void setExternalSettings();
    void callBackExternalSettings();

    void finishRender();
    void runSequence();

    float getRawToWavProgress();

    struct strRawToWav
    {
        uint8_t stemIndex = 0;

        uint32_t currentMultipacket = 0;
        uint32_t totalPacketProcessed = 0;

    } raw;

    exportStatus status;
};

extern mtAudioExport exporter;

#endif /* EXPORTER_MTAUDIOEXPORT_H_ */
