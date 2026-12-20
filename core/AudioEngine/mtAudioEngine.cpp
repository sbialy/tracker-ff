#include "ff_host_seam.h"
#include "mtAudioEngine.h"
#include "tableMaps.h"
#include "Platform.h"
#include "VoiceStreamManager.h"
#include "stereoPairs.h"
#include "track_eq.h"
#include "send_fx.h"
#ifdef FEATURE_SYNTH
#include "PolySynth/sdk/SynthVoiceSDK.h"
#endif
#include "SynthVoice.h"
#include "UsbMultiTap.h"
#include "fx_auto_mute.h"
#if defined(FEATURE_SYNTH_OPEN) || defined(FEATURE_SYNTH_PATCHFX)
#include "Synth.h"
#include "open_load.h"
#include "partAuto.h"
#endif
#include "ampLogarythmicValues.h"
#include "cr_section_macros.h"
#include "metronomeBeep.h"
#include "mtMidi.h"
#include "mtMasterEnhancer.h"
#include "mtStructs.h"
#include "sampleRecorder/sampleRecorder.h"
#include "tempoSyncRateValues.h"
#include "util.h"
#include <Recorder.h>
#include <new>
#include <stdlib.h>

#include "mtAudioEngine_ff.inc"
#include "instrMods.h"

// instrMods.h: the tracking amounts and LFO variants of the sample instruments (project.mtff instr.N.mods), cleared in audioEngine::init and by every project load
__NOINIT(EXTERNAL_RAM) static instrmods::Store s_instrMods;
instrmods::Store& instrmods::store() { return s_instrMods; }
// G10 free slots: the runtime of each voice (block rate state, sums), zeroed by playerEngine::init. Trivial type, no static constructor on SDRAM
__NOINIT(EXTERNAL_RAM) static instrmods::Voice s_freeVoices[audioEngine::kVoices];
__NOINIT(EXTERNAL_RAM) static uint16_t s_trigCounts[audioEngine::kVoices];   // G11 Trig env: note ons per track, zeroed by playerEngine::init
uint16_t* instrmods::trigCounts() { return s_trigCounts; }
static_assert(audioEngine::kVoices == instrmods::kTrigTracks, "one Trig env source per voice");

static constexpr int kSdStreamBufferSize = (256 + 64) * 1024;
extern uint8_t externalRamScratchBuff[];
static_assert(kSdStreamBufferSize <= SHARED_SCRATCH_MEMORY_SIZE,
              "sdStreamBuffer exceeds shared scratch size");

playerEngine instrumentPlayer[audioEngine::kVoices];
audioEngine engine;

#ifdef AUDIO_NULL_IS_SILENCE
FxAutoMute fxAutoMute; // USB 8+3 auto mute (fx_auto_mute.h): the override on top of the project's Mute flags
#endif

// The Mixer's Mute of the delay and the reverb as the sound sees it: the project's flag (the user's, saved with the project) or the
// USB 8+3 auto mute override. Every gain and the FX gate read these, the flags themselves are never written by the override.
static inline bool fxDelayMuted()
{
    return mtProject.values.delayMute || fxAutoMuteActive();
}
static inline bool fxReverbMuted()
{
    return mtProject.values.reverbMute || fxAutoMuteActive();
}

uint8_t isBlockedInstrument[48];
uint8_t isBlockedNoteOn[48];

#ifdef FEATURE_SYNTH
const audioEngine::SynthParamBoundaries
  audioEngine::synthParamsBoundaries[SynthParam::kSynthParamsCount] = {
      { -100.0f, 100.0f },
      { 0.0f, 100.0f },
      { 0.0f, 100.0f },
      { -96.0f, 12.0f },
      { kCCMinValue, kCCMaxValue },
      { kCCMinValue, kCCMaxValue },
      { kCCMinValue, kCCMaxValue },
      { kCCMinValue, kCCMaxValue },
      { kCCMinValue, kCCMaxValue },
      { kCCMinValue, kCCMaxValue }

  };
static_assert(int(tablemaps::kParamPanning) == int(audioEngine::kPanning) && int(tablemaps::kParamDelaySend) == int(audioEngine::kDelaySend) &&
                int(tablemaps::kParamReverbSend) == int(audioEngine::kReverbSend) && int(tablemaps::kParamVolume) == int(audioEngine::kVolume) &&
                int(tablemaps::kParamMacro1) == int(audioEngine::kMacro1) && int(tablemaps::kParamMacro6) == int(audioEngine::kMacro6) &&
                int(audioEngine::kMacro6) - int(audioEngine::kMacro1) == 5,
              "tablemaps.h SynthParam numbers");
static_assert(int(tablemaps::kSourceInstrument) == int(audioEngine::kInstrument) && int(tablemaps::kSourceFx1) == int(audioEngine::kFx1) &&
                int(tablemaps::kSourceFx2) == int(audioEngine::kFx2) && int(tablemaps::kSourceFx3) == int(audioEngine::kFx3) &&
                int(tablemaps::kSourceFx4) == int(audioEngine::kFx4),
              "tablemaps.h SynthValuesSource numbers");

audioEngine::SynthValuesSource audioEngine::fxNumberToSynthValuesSource(uint8_t fxN)
{
    return SynthValuesSource(tablemaps::fxNumberToSynthValuesSource(fxN));
}

audioEngine::SynthParam audioEngine::fxIdToSynthParam(uint8_t fxId)
{
    return SynthParam(tablemaps::fxIdToSynthParam(fxId));
}

#endif

using namespace mtAudioEngineConstans;

AUDIO_COLD_OS void audioEngine::startTestSignal(float amp, float freq)
{
    testWaveform.amplitude(amp);
    testWaveform.frequency(freq);
}

void audioEngine::stopTestSignal()
{
    testWaveform.amplitude(0.0);
}
// blokowanie odswiezana delaya
void audioEngine::blockDelayRefresh()
{
    delay->blockUpdate();
}
// odblokowanie odswiezana delaya
void audioEngine::unblockDelayRefresh()
{
    delay->unblockUpdate();
}
AUDIO_CORE_RAM void audioEngine::setPassEnvelope(uint8_t state)
{
    for (uint8_t i = 0; i < 8; i++)
    {
        instrumentPlayer[i].setPassEnvelope(state);
    }
}

void audioEngine::detachUpdateTimer()
{
    // @shuler todo: remove or add flag to disable audio processing?
    // used in cFileManager::stopAudioEngine()
}
void audioEngine::attachUpdateTimer()
{
    // @shuler todo: remove or add flag to disable audio processing?
    // used in cFileManager::startAudioEngine()
}

AudioInput* audioEngine::getAudioInput()
{
    return &input;
}

AudioOutput* audioEngine::getAudioOutput()
{
    return &output;
}

ExportQueues* audioEngine::getExportQueues()
{
    return &exportQueues;
}

MixerAndFxs<audioEngine::kVoices>* audioEngine::getMixerAndFx()
{
    return &mixerAndFxs;
}

AudioPlaySdWav* audioEngine::getSdPlayer()
{
    return &playerWavFromSD;
}

AUDIO_COLD_OS audioEngine::audioEngine()
{
    for (int voiceIdx = 0; voiceIdx < kVoices; voiceIdx++)
    {
        connectVoiceToMixer(instrumentPlayer[voiceIdx].getAudioVoice(), &mixerAndFxs, voiceIdx);
        connectVoiceToOutput(instrumentPlayer[voiceIdx].getAudioVoice(), &output, voiceIdx);
        connectVoiceToExportQueue(
          instrumentPlayer[voiceIdx].getAudioVoice(), &exportQueues, voiceIdx);
    }
#ifdef FEATURE_SYNTH
    connectSynthToMixer(&mixerAndFxs, &synthVoice);
    connectSynthToExportQueue(&synthVoice, &exportQueues);
    connectSynthToOutput(&synthVoice, &output);
#endif

    connectInputToOutput(&input, &output);
    connectInputToMixer(&input, &mixerAndFxs);
    connectMixerToOutput(&mixerAndFxs, &output);
    connectMixerToExportQueue(&mixerAndFxs, &exportQueues);
    connectSpecialInputsToOutput(&output);
    connectOutputToExportQueue(&output, &exportQueues);

    for (int channel = 0; channel < AudioOutput::kChannelsCount; channel++)
    {
        dryMixRms[channel] = mixerAndFxs.getDryMixRMS((MixerAndFxChannelType)channel);
        polyverbRms[channel] = mixerAndFxs.getPolyverbRMS((MixerAndFxChannelType)channel);
        delayRms[channel] = mixerAndFxs.getDelayRMS((MixerAndFxChannelType)channel);

        finalMixer[channel] = output.getFinalMixer((AudioOutput::OutputChannels)channel);
        tracksAndFxsMixer[channel] =
          mixerAndFxs.getTracksAndSendsMixer((MixerAndFxChannelType)channel);
        limiter[channel] = output.getLimiter((AudioOutput::OutputChannels)channel);
    }

    polyverb = mixerAndFxs.getPolyverb();
    delay = mixerAndFxs.getDelay();

    prePolyverbMixer = mixerAndFxs.getPreFxMixer(MixerAndFxs<kVoices>::FxType::kReverb);
    preDelayMixer = mixerAndFxs.getPreFxMixer(MixerAndFxs<kVoices>::FxType::kDelay);
    FF_AE_SIDE_MIXERS_INIT();

    FF_AE_SEND_DUCK_CONNECT();
}

AUDIO_COLD_OS void audioEngine::beginDelay()
{
    // the same values a project load sets (setDelayFeedback takes percent)
    delay->begin(mtProject.values.delayFeedback / 100.0,
                 mtProject.values.delayTime,
                 mtProject.values.delayParams & 0b10000000,
                 mtProject.values.delayParams & 0b01000000,
                 mtProject.values.delayParams & 0b00111111,
                 mtProject.values.delayFilterFrequency);
}

AUDIO_COLD_OS void audioEngine::beginReverb()
{
    polyverb->reset();
    polyverb->setTime(mtProject.values.reverb.size);
    polyverb->setDamp(1.0f - mtProject.values.reverb.damp); // as setReverbDamp
    polyverb->SetPredelayLength(mtProject.values.reverb.predelay);
    polyverb->SetDiffusion(mtProject.values.reverb.diffusion);
    polyverb->unblockUpdate();
}

AUDIO_COLD_OS void audioEngine::init(Platform* platform, [[maybe_unused]] Synth* synth)
{
    instrmods::clear(s_instrMods);
    trackeq::init();   // the per track EQ flat before the audio runs (IMX: its state is in the external RAM with no init)
    usbStreamPlatform = platform;
    codec = platform->getCodecAudio();
    radio = platform->getRadio();
    usb = platform->getUsb();
    usbAudio = platform->getUsbAudio();

#ifdef PLATFORM_IMX
    AudioMemory(80);
#else
    AudioMemory(70);
#endif
    AudioPlayMemory::initGranularShapeLookup();
    AudioPlayMemory::initNotesLookup();
    AudioFilterStateVariable::initCutoffLookup();
#ifdef FEATURE_SYNTH
    synthVoice.init(synth);
    FF_AE_PATCH_BANK_SYNTH(synth);
#endif

    for (int i = 0; i < 8; i++)
    {
        instrumentPlayer[i].init(platform->getTimer(), preDelayMixer, prePolyverbMixer);
    }
    finalMixer[AudioOutput::OutputChannels::kLeft]->gain(AudioOutput::FinalMixInputs::kStream, 1.0);
    finalMixer[AudioOutput::OutputChannels::kRight]->gain(AudioOutput::FinalMixInputs::kStream,
                                                          1.0);

    for (uint8_t i = 1; i < 4; i++)
    {
        // todo: it looks like legacy. Should we delete it?
        finalMixer[AudioOutput::OutputChannels::kLeft]->gain(i, ampLogValues[50]);
        finalMixer[AudioOutput::OutputChannels::kRight]->gain(i, ampLogValues[50]);

        tracksAndFxsMixer[(int)MixerAndFxChannelType::kLeft]->gain(i, 1.0f);
        tracksAndFxsMixer[(int)MixerAndFxChannelType::kRight]->gain(i, 1.0f);
    }

    for (int channel = 0; channel < kVoices + kSynthParts; channel++)
    {
        mixerAndFxs.getTracksMixer(MixerAndFxChannelType::kLeft)->gain(channel, 1.0f);
        mixerAndFxs.getTracksMixer(MixerAndFxChannelType::kRight)->gain(channel, 1.0f);
    }

    finalMixer[AudioOutput::OutputChannels::kLeft]->gain(
      AudioOutput::FinalMixInputs::kNesEmulatorSound, 0.0f);
    finalMixer[AudioOutput::OutputChannels::kRight]->gain(
      AudioOutput::FinalMixInputs::kNesEmulatorSound, 0.0f);
    //	filterReverbOut.setType(filterType::lowPass);
    //	filterReverbOut.setCutoff(1.0);
    //	filterReverbOut.connect();
    beginDelay();
    connectUsbMultiTap(platform);

    AudioPlayMemory::enableHeadroom((bool)mtProject.values.isHeadroomEnabled);
    AudioPlayMemory::enableSnapToZero((bool)mtProject.values.isSnapToZeroEnabled);

    setSaturationType((SaturationType)mtProject.values.saturationType);

    codec->setMasterVolume(mtConfig.audioCodecConfig.volume / 100.0f);
    setPreviewVolume(mtConfig.general.previewVolume);
    mtConfig.audioCodecConfig.inSelect = inputSelectLineIn;
    setInputConfigOutsideRecorderInterfaceModule();

    limiter[AudioOutput::OutputChannels::kLeft]->begin();
    limiter[AudioOutput::OutputChannels::kRight]->begin();

    setLimiterSidechain(mtProject.values.limiterSidechain);
    FF_AE_SEND_DUCK_OFF(); // off until a project load says otherwise (takes the stream out of the update list)

    testWaveform.begin(0.0, 1000, WAVEFORM_SQUARE);

    //	updateTimer.begin(updateAudioEngine,4500);
    //	updateTimer.priority(255);
    attachUpdateTimer();

    beginReverb();

    masterEnhancer.setCodec(codec);
    codec->enableHardwareProcessor(true);

    masterEnhancer.fiveBandsEq.enable(mtProject.values.eqBandAdjustment);
    masterEnhancer.enable();

    setLineInOutType(mtConfig.general.lineInOutType);

    input.getGate(AudioInput::InputChannels::kLeft)->gate(GATE_DB);
    input.getGate(AudioInput::InputChannels::kRight)->gate(GATE_DB);

    sdStream.init(platform->getFileSystem(), externalRamScratchBuff, kSdStreamBufferSize);
    playerWavFromSD.setSdStream(&sdStream);
    voiceStreamManager.init(platform->getFileSystem());
}

#if defined(PLATFORM_IMX) && defined(AUDIO_FX_MUTE)
__attribute__((noinline)) AUDIO_CORE_FLASH void audioEngine::syncFxMuteFlash()
{
    mixerAndFxs.syncFxMute(fxDelayMuted(), fxReverbMuted(), fxAutoMuteActive());
}
#endif

AUDIO_CORE_RAM void audioEngine::update()
{
#if defined(AUDIO_NULL_IS_SILENCE) && !defined(PLATFORM_IMX) // Tracker+ / Mini: usbAudioStreaming() is always 0, no 8+3 mode
    // USB 8+3 auto mute (fx_auto_mute.h, MK66 only): the debounce, once per block. A change re-reads every send gain (the refresh bits are
    // served below, in this same call), the FX gate then follows the effective mute.
    if (usbStreamPlatform != nullptr &&
        fxAutoMute.tick(usbStreamPlatform->usbAudioStreaming(), AudioStream::renderMode))
    {
        refreshSendsInIrq();
    }
#endif
#ifdef AUDIO_FX_MUTE
    // the Mixer's Mute of delay and reverb, whatever path set the flags (keys, Solo, project load, new project)
#ifdef PLATFORM_IMX
    syncFxMuteFlash(); // Tracker+ / Mini: out of line in flash, SRAM_ITC room
#else
    mixerAndFxs.syncFxMute(fxDelayMuted(), fxReverbMuted(), fxAutoMuteActive());
#endif
#endif
    recorder.update();

    if (!recorder.isRecordingActive())
    {
        currentTempo = sequencer.getCurrentTempo();

        lastTempo[3] = lastTempo[2];
        lastTempo[2] = lastTempo[1];
        lastTempo[1] = lastTempo[0];
        lastTempo[0] = currentTempo;

        float currentAveTempo = (lastTempo[0] + lastTempo[1] + lastTempo[2] + lastTempo[3]) / 4.0f;

        if (abs(currentTempo - currentAveTempo) > 0.5f)
        {
            currentTempo = currentAveTempo;
        }

        if (abs(currentTempo - lastDelayRefreshTempo) > 1.0f)
        {
            lastDelayRefreshTempo = currentTempo;
            setDelayParams(mtProject.values.delayParams);
        }

        for (int i = 0; i < 8; i++)
        {
            instrumentPlayer[i].update();
        }

#ifdef FEATURE_SYNTH
        updateSynthParams();
#endif
    }
}

void audioEngine::updateSdStream()
{
    sdStream.update();
    voiceStreamManager.update();
}

AUDIO_CORE_RAM void audioEngine::updateAudioBuffers(void* left, void* right, int length)
{
    (void)length;
#ifdef PLATFORM_IMX
    output.getUsbStream()->syncActive();
#endif
    output.getStream()->setOutBuffers(left, right);
    AudioStream::update_all();
}

AUDIO_CORE_RAM void audioEngine::updateInputAudioBuffers(void* i2sData,
                                                         [[maybe_unused]] void* usbData,
                                                         int length)
{
    (void)length;

#if defined(PLATFORM_IMX) || defined(FEATURE_USB_AUDIO_IN)
    input.setInBuffers(i2sData, usbData);
#else
    input.getI2sStream()->setInBuffer(i2sData);
#endif
}

#ifndef PLATFORM_IMX
AUDIO_COLD_OS void audioEngine::connectVoiceToMixer(AudioVoice* voice, MixerAndFxs<kVoices>* mixerAndFxs, int idx)
{
    connections.push_back(new AudioConnection(
      voice->getMonoToStereo(), 0, mixerAndFxs->getTracksMixer(MixerAndFxChannelType::kLeft), idx));
    connections.push_back(
      new AudioConnection(voice->getMonoToStereo(),
                          1,
                          mixerAndFxs->getTracksMixer(MixerAndFxChannelType::kRight),
                          idx));
    connections.push_back(
      new AudioConnection(voice->getFilter(),
                          0,
                          mixerAndFxs->getPreFxMixer(MixerAndFxs<kVoices>::FxType::kReverb),
                          idx));
    connections.push_back(
      new AudioConnection(voice->getFilter(),
                          0,
                          mixerAndFxs->getPreFxMixer(MixerAndFxs<kVoices>::FxType::kDelay),
                          idx));
    mixerAndFxs->setModSend(idx, new AudioConnection(voice->getFilter(), 0, mixerAndFxs->getModMixer(), idx, false)); // m8g-modfx: FX 61
    FF_AE_SIDE_CONNECT_VOICE(voice, idx); // stereo sends: the same filter output into the side mixers
}
#else
AUDIO_COLD_OS void audioEngine::connectVoiceToMixer(AudioVoice* voice, MixerAndFxs<kVoices>* mixerAndFxs, int idx)
{
    constexpr int kInputsChannels = 2;
    connections.push_back(
      new AudioConnection(voice->getPanningAmplifier(AudioVoice::VoiceChannels::kLeft),
                          0,
                          mixerAndFxs->getTracksMixer(MixerAndFxChannelType::kLeft),
                          idx));
    connections.push_back(
      new AudioConnection(voice->getPanningAmplifier(AudioVoice::VoiceChannels::kRight),
                          0,
                          mixerAndFxs->getTracksMixer(MixerAndFxChannelType::kRight),
                          idx));

    connections.push_back(
      new AudioConnection(voice->getFilter(AudioVoice::VoiceChannels::kLeft),
                          0,
                          mixerAndFxs->getPreFxMixer(MixerAndFxs<kVoices>::FxType::kReverb),
                          idx));
    connections.push_back(
      new AudioConnection(voice->getFilterOutput(), // the right filter, or the left one while the voice mirror holds
                          AudioVoice::VoiceChannels::kRight,
                          mixerAndFxs->getPreFxMixer(MixerAndFxs<kVoices>::FxType::kReverb),
                          kVoices + kInputsChannels + idx));

    connections.push_back(
      new AudioConnection(voice->getFilter(AudioVoice::VoiceChannels::kLeft),
                          0,
                          mixerAndFxs->getPreFxMixer(MixerAndFxs<kVoices>::FxType::kDelay),
                          idx));
    connections.push_back(
      new AudioConnection(voice->getFilterOutput(), // the right filter, or the left one while the voice mirror holds
                          AudioVoice::VoiceChannels::kRight,
                          mixerAndFxs->getPreFxMixer(MixerAndFxs<kVoices>::FxType::kDelay),
                          kVoices + kInputsChannels + idx));
    // m8g-modfx: the FX 61 send, the left chain (the ModFX send is mono)
    mixerAndFxs->setModSend(
      idx, new AudioConnection(voice->getFilter(AudioVoice::VoiceChannels::kLeft), 0, mixerAndFxs->getModMixer(), idx, false));
}
#endif

AUDIO_COLD_OS void audioEngine::connectInputToMixer(AudioInput* input, MixerAndFxs<kVoices>* mixerAndFxs)
{
    constexpr int kLeftInputMixerChannel = 8;
    constexpr int kRightInputMixerChannel = 9;

    connections.push_back(
      new AudioConnection(input->getGate(AudioInput::InputChannels::kLeft),
                          0,
                          mixerAndFxs->getPreFxMixer(MixerAndFxs<kVoices>::FxType::kDelay),
                          kLeftInputMixerChannel));

    connections.push_back(
      new AudioConnection(input->getGate(AudioInput::InputChannels::kRight),
                          0,
                          mixerAndFxs->getPreFxMixer(MixerAndFxs<kVoices>::FxType::kDelay),
                          kRightInputMixerChannel));

    connections.push_back(
      new AudioConnection(input->getGate(AudioInput::InputChannels::kLeft),
                          0,
                          mixerAndFxs->getPreFxMixer(MixerAndFxs<kVoices>::FxType::kReverb),
                          kLeftInputMixerChannel));

    connections.push_back(
      new AudioConnection(input->getGate(AudioInput::InputChannels::kRight),
                          0,
                          mixerAndFxs->getPreFxMixer(MixerAndFxs<kVoices>::FxType::kReverb),
                          kRightInputMixerChannel));

    FF_AE_SIDE_CONNECT_INPUT(input);

#ifdef AUDIO_NULL_IS_SILENCE
    // the gates feed exactly these two mixer inputs each: with both muted a gate only tracks its state (effect_dynamics.h)
    input->getGate(AudioInput::InputChannels::kLeft)
      ->setSilenceWatch(mixerAndFxs->getPreFxMixer(MixerAndFxs<kVoices>::FxType::kDelay),
                        kLeftInputMixerChannel,
                        mixerAndFxs->getPreFxMixer(MixerAndFxs<kVoices>::FxType::kReverb),
                        kLeftInputMixerChannel);
    input->getGate(AudioInput::InputChannels::kRight)
      ->setSilenceWatch(mixerAndFxs->getPreFxMixer(MixerAndFxs<kVoices>::FxType::kDelay),
                        kRightInputMixerChannel,
                        mixerAndFxs->getPreFxMixer(MixerAndFxs<kVoices>::FxType::kReverb),
                        kRightInputMixerChannel);
#endif

    constexpr int kTracksAndSendsMixerInputIdx = 3;

    connections.push_back(
      new AudioConnection(input->getStereoToMono(),
                          AudioInput::InputChannels::kLeft,
                          mixerAndFxs->getTracksAndSendsMixer(MixerAndFxChannelType::kLeft),
                          kTracksAndSendsMixerInputIdx));

    connections.push_back(
      new AudioConnection(input->getStereoToMono(),
                          AudioInput::InputChannels::kRight,
                          mixerAndFxs->getTracksAndSendsMixer(MixerAndFxChannelType::kRight),
                          kTracksAndSendsMixerInputIdx));
}

#ifndef PLATFORM_IMX
AUDIO_COLD_OS void audioEngine::connectVoiceToOutput(AudioVoice* voice, AudioOutput* output, int idx)
{
    connections.push_back(
      new AudioConnection(voice->getAmplifier(), 0, output->getLimiterSidechainMux(), idx));
}
#else
AUDIO_COLD_OS void audioEngine::connectVoiceToOutput(AudioVoice* voice, AudioOutput* output, int idx)
{
    connections.push_back(
      new AudioConnection(voice->getAmplifier(AudioVoice::VoiceChannels::kLeft),
                          0,
                          output->getLimiterSidechainMux(AudioOutput::OutputChannels::kLeft),
                          idx));
    connections.push_back(
      new AudioConnection(voice->getAmplifier(AudioVoice::VoiceChannels::kRight),
                          0,
                          output->getLimiterSidechainMux(AudioOutput::OutputChannels::kRight),
                          idx));

    int leftOutAudioUsbIdx = AudioOutput::OutputChannels::kChannelsCount * idx;
    int rightOutAudioUsbIdx = leftOutAudioUsbIdx + 1;

    connections.push_back(
      new AudioConnection(voice->getPanningAmplifier(AudioVoice::VoiceChannels::kLeft),
                          0,
                          output->getUsbStream(),
                          leftOutAudioUsbIdx));
    connections.push_back(
      new AudioConnection(voice->getPanningAmplifier(AudioVoice::VoiceChannels::kRight),
                          0,
                          output->getUsbStream(),
                          rightOutAudioUsbIdx));
}
#endif

#ifndef PLATFORM_IMX
AUDIO_COLD_OS void audioEngine::connectInputToOutput(AudioInput* input, AudioOutput* output)
{
    constexpr int kLeftInputMixerChannel = 8;
    constexpr int kRightInputMixerChannel = 9;

    connections.push_back(new AudioConnection(input->getStereoToMono(),
                                              AudioInput::InputChannels::kLeft,
                                              output->getLimiterSidechainMux(),
                                              kLeftInputMixerChannel));

    connections.push_back(new AudioConnection(input->getStereoToMono(),
                                              AudioInput::InputChannels::kRight,
                                              output->getLimiterSidechainMux(),
                                              kRightInputMixerChannel));
}
#else

AUDIO_COLD_OS void audioEngine::connectInputToOutput(AudioInput* input, AudioOutput* output)
{
    constexpr int kLeftInputMixerChannel = 8;
    constexpr int kRightInputMixerChannel = 9;

    connections.push_back(
      new AudioConnection(input->getStereoToMono(),
                          AudioInput::InputChannels::kLeft,
                          output->getLimiterSidechainMux(AudioOutput::OutputChannels::kLeft),
                          kLeftInputMixerChannel));

    connections.push_back(
      new AudioConnection(input->getStereoToMono(),
                          AudioInput::InputChannels::kRight,
                          output->getLimiterSidechainMux(AudioOutput::OutputChannels::kLeft),
                          kRightInputMixerChannel));

    connections.push_back(
      new AudioConnection(input->getStereoToMono(),
                          AudioInput::InputChannels::kLeft,
                          output->getLimiterSidechainMux(AudioOutput::OutputChannels::kRight),
                          kLeftInputMixerChannel));

    connections.push_back(
      new AudioConnection(input->getStereoToMono(),
                          AudioInput::InputChannels::kRight,
                          output->getLimiterSidechainMux(AudioOutput::OutputChannels::kRight),
                          kRightInputMixerChannel));

    constexpr int kLeftUsbToOutputChannel = 2;
    constexpr int kRightUsbToOutputChannel = 3;

    connections.push_back(
      new AudioConnection(input->getUsbRecordingAmplifier(AudioInput::InputChannels::kLeft),
                          0,
                          output->getStream(),
                          kLeftUsbToOutputChannel));
    connections.push_back(
      new AudioConnection(input->getUsbRecordingAmplifier(AudioInput::InputChannels::kRight),
                          0,
                          output->getStream(),
                          kRightUsbToOutputChannel));
}
#endif

AUDIO_COLD_OS void audioEngine::connectMixerToOutput(MixerAndFxs<kVoices>* mixerAndFxs, AudioOutput* output)
{
    // m8g-modfx: the master mix goes straight to its destination as before the ModFX work. The ModFX stream outputs to the same inputs
    // are made unconnected: MixerAndFxs::enableModFx() moves the master links into the stream at the first FX 61 send
#if defined(FEATURE_PLUG_HOST)
    // through the master inserts (Dirt, then the plugin node: off, the blocks pass untouched), AudioOutput connects them
    // to the limiters
    AudioStream* masterDst[2] = { output->getMasterInsert(), output->getMasterInsert() };
    const unsigned char masterIdx[2] = { 0, 1 };
#else
    AudioStream* masterDst[2] = { output->getLimiter(AudioOutput::OutputChannels::kLeft),
                                  output->getLimiter(AudioOutput::OutputChannels::kRight) };
    const unsigned char masterIdx[2] = { 0, 0 };
#endif
    AudioConnection* master[2];
    AudioConnection* modOut[2];
    for (int ch = 0; ch < 2; ch++)
    {
        master[ch] = new AudioConnection(
          mixerAndFxs->getTracksAndSendsMixer(ch == 0 ? MixerAndFxChannelType::kLeft : MixerAndFxChannelType::kRight),
          0,
          masterDst[ch],
          masterIdx[ch]);
        connections.push_back(master[ch]);
        modOut[ch] = new AudioConnection(mixerAndFxs->getModFx(), ch, masterDst[ch], masterIdx[ch], false);
        connections.push_back(modOut[ch]);
    }
    mixerAndFxs->setModFxLinks(master[0], master[1], modOut[0], modOut[1]);

#ifdef PLATFORM_IMX
    static constexpr int kPolyverbLeftUsbStreamIdx = 16;
    static constexpr int kPolyverbRightUsbStreamIdx = 17;
    static constexpr int kDelayLeftUsbStreamIdx = 18;
    static constexpr int kDelayRightUsbStreamIdx = 19;

    connections.push_back(new AudioConnection(mixerAndFxs->getPolyverb(),
                                              AudioOutput::OutputChannels::kLeft,
                                              output->getUsbStream(),
                                              kPolyverbLeftUsbStreamIdx));
    connections.push_back(new AudioConnection(mixerAndFxs->getPolyverb(),
                                              AudioOutput::OutputChannels::kRight,
                                              output->getUsbStream(),
                                              kPolyverbRightUsbStreamIdx));
    connections.push_back(new AudioConnection(mixerAndFxs->getDelay(),
                                              AudioOutput::OutputChannels::kLeft,
                                              output->getUsbStream(),
                                              kDelayLeftUsbStreamIdx));
    connections.push_back(new AudioConnection(mixerAndFxs->getDelay(),
                                              AudioOutput::OutputChannels::kRight,
                                              output->getUsbStream(),
                                              kDelayRightUsbStreamIdx));
#endif
}
#ifdef FEATURE_SYNTH
AUDIO_COLD_OS void audioEngine::connectSynthToMixer(MixerAndFxs<kVoices>* mixerAndFxs, SynthVoice* synth)
{
    constexpr int kFirstSynthMixerChannel = MixerAndFxs<kVoices>::kFirstSynthSendInput;
    static_assert(kFirstSynthMixerChannel + kSynthParts <= MixerAndFxs<kVoices>::kSendsInputsCount,
                  "a synth send input is outside the pre fx mixers");

#ifdef AUDIO_NULL_IS_SILENCE
    synth->getPolySynth()->setSendMixers(mixerAndFxs->getPreFxMixer(MixerAndFxs<kVoices>::FxType::kDelay),
                                         mixerAndFxs->getPreFxMixer(MixerAndFxs<kVoices>::FxType::kReverb),
                                         kFirstSynthMixerChannel);
#endif

    for (int synthChannel = 0; synthChannel < kSynthParts; synthChannel++)
    {
        connections.push_back(
          new AudioConnection(synth->getPolySynth(),
                              SynthVoice::kSend1ChannelOffset + synthChannel,
                              mixerAndFxs->getPreFxMixer(MixerAndFxs<kVoices>::FxType::kDelay),
                              kFirstSynthMixerChannel + synthChannel));
        connections.push_back(
          new AudioConnection(synth->getPolySynth(),
                              SynthVoice::kSend2ChannelOffset + synthChannel,
                              mixerAndFxs->getPreFxMixer(MixerAndFxs<kVoices>::FxType::kReverb),
                              kFirstSynthMixerChannel + synthChannel));

        // synth to panningAmplifier
        connections.push_back(new AudioConnection(
          synth->getPolySynth(),
          SynthVoice::kPostFaderLeftChannelOffset + synthChannel,
          synth->getPanningAmplifier(synthChannel, SynthVoice::Channels::kLeft), //
          0));

        connections.push_back(new AudioConnection(
          synth->getPolySynth(),
          SynthVoice::kPostFaderRightChannelOffset + synthChannel,
          synth->getPanningAmplifier(synthChannel, SynthVoice::Channels::kRight),
          0));

        // synth panningAmplifier to master mixer
        connections.push_back(new AudioConnection(
          synth->getPanningAmplifier(synthChannel, SynthVoice::Channels::kLeft), //
          0,
          mixerAndFxs->getTracksMixer(MixerAndFxChannelType::kLeft),
          kVoices + synthChannel));

        connections.push_back(new AudioConnection(
          synth->getPanningAmplifier(synthChannel, SynthVoice::Channels::kRight),
          0,
          mixerAndFxs->getTracksMixer(MixerAndFxChannelType::kRight),
          kVoices + synthChannel));

        connections.push_back(
          new AudioConnection(synth->getPolySynth(), // UI shows only mono
                              SynthVoice::kPostFaderLeftChannelOffset + synthChannel,
                              mixerAndFxs->getSynthRMS(synthChannel, MixerAndFxChannelType::kLeft),
                              0));
        connections.push_back(
          new AudioConnection(synth->getPolySynth(), // UI shows only mono
                              SynthVoice::kPostFaderRightChannelOffset + synthChannel,
                              mixerAndFxs->getSynthRMS(synthChannel, MixerAndFxChannelType::kRight),
                              0));
    }
}

AUDIO_COLD_OS void audioEngine::connectSynthToExportQueue(SynthVoice* synth, ExportQueues* exportQueues)
{
    for (int synthIdx = 0; synthIdx < kSynthParts; synthIdx++)
    {
        connections.push_back(new AudioConnection(
          synth->getPanningAmplifier(synthIdx, SynthVoice::Channels::kRight),
          0,
          exportQueues->getQueue(
            ExportQueues::ExportChannels::kRight,
            (mtAudioExport::enStem)((int)mtAudioExport::stem_synth_1 + synthIdx)),
          0));

        connections.push_back(new AudioConnection(
          synth->getPanningAmplifier(synthIdx, SynthVoice::Channels::kLeft),
          0,
          exportQueues->getQueue(
            ExportQueues::ExportChannels::kLeft,
            (mtAudioExport::enStem)((int)mtAudioExport::stem_synth_1 + synthIdx)),
          0));
    }
}

void audioEngine::connectSynthToOutput([[maybe_unused]] SynthVoice* synth,
                                       [[maybe_unused]] AudioOutput* output)
{
#ifdef PLATFORM_IMX
    // The limiter sidechain mux and the USB audio stream exist only in the IMX AudioOutput.
    // On MK66 (FEATURE_SYNTH_OPEN) the synth reaches the output through connectSynthToMixer only.
    for (int synthPartIdx = 0; synthPartIdx < kSynthParts; synthPartIdx++)
    {

        static constexpr int kLimiterSidechainMuxInputOffset = 10;
        int kLimiterSidechainMuxInputIdx = kLimiterSidechainMuxInputOffset + synthPartIdx;

        connections.push_back(
          new AudioConnection(synth->getPolySynth(),
                              SynthVoice::kPostFaderLeftChannelOffset + synthPartIdx,
                              output->getLimiterSidechainMux(AudioOutput::OutputChannels::kLeft),
                              kLimiterSidechainMuxInputIdx));
        connections.push_back(
          new AudioConnection(synth->getPolySynth(),
                              SynthVoice::kPostFaderRightChannelOffset + synthPartIdx,
                              output->getLimiterSidechainMux(AudioOutput::OutputChannels::kRight),
                              kLimiterSidechainMuxInputIdx));

        static constexpr int kSynthUsbOffset = 20;
        int leftSynthUsbIdx =
          kSynthUsbOffset + AudioOutput::OutputChannels::kChannelsCount * synthPartIdx;
        int rightSynthUsbIdx = leftSynthUsbIdx + 1;

        connections.push_back(new AudioConnection(
          synth->getPanningAmplifier(synthPartIdx, SynthVoice::Channels::kLeft), //
          0,
          output->getUsbStream(),
          leftSynthUsbIdx));
        connections.push_back(new AudioConnection(
          synth->getPanningAmplifier(synthPartIdx, SynthVoice::Channels::kRight),
          0,
          output->getUsbStream(),
          rightSynthUsbIdx));
    }
#endif
}

#endif
AUDIO_COLD_OS void audioEngine::connectSpecialInputsToOutput(AudioOutput* output)
{
    for (int channel = 0; channel < AudioOutput::OutputChannels::kChannelsCount; channel++)
    {
        connections.push_back(
          new AudioConnection(&playerWavFromSD,
                              channel,
                              output->getFinalMixer((AudioOutput::OutputChannels)channel),
                              AudioOutput::FinalMixInputs::kSdCardPreview));
        connections.push_back(
          new AudioConnection(&testWaveform,
                              0,
                              output->getFinalMixer((AudioOutput::OutputChannels)channel),
                              AudioOutput::FinalMixInputs::kTestWaveform));
        connections.push_back(
          new AudioConnection(&metronomeTick,
                              0,
                              output->getFinalMixer((AudioOutput::OutputChannels)channel),
                              AudioOutput::FinalMixInputs::kMetronomeTick));
    }
}

// USB audio 8+3 mono (UsbMultiTap.h): only when this session streams it. The tap is created after every source, so it is the last
// stream of update_all and sees this block's output of each. The audio interrupt may already run (setup() starts it before
// Tracker::init): the stream is linked into the update list with the interrupts off, each connection masks them itself.
AUDIO_COLD_OS void audioEngine::connectUsbMultiTap([[maybe_unused]] Platform* platform)
{
#ifndef PLATFORM_IMX
    const Platform::UsbMultiSink sink = platform->usbAudioMultiSink();
    if (sink == nullptr) return;
    static_assert(UsbMultiTap::kTracks == kVoices, "one USB channel per track");
    void* mem = malloc(sizeof(UsbMultiTap));
    if (mem == nullptr) return;   // no heap: the stream stays silent (the ring is never written), the rest runs as usual
    DISABLE_GLOBAL_INTERRUPTS();
    UsbMultiTap* tap = new (mem) UsbMultiTap(sink);
    ENABLE_GLOBAL_INTERRUPTS();
    for (int i = 0; i < kVoices; i++)
    {
        connections.push_back(new AudioConnection(instrumentPlayer[i].getAudioVoice()->getAmplifier(), 0, tap, uint8_t(i)));
    }
#ifdef FEATURE_SYNTH
    static_assert(UsbMultiTap::kSynthParts == kSynthParts, "one USB channel per synth part");
    for (int p = 0; p < kSynthParts; p++)
    {
        connections.push_back(new AudioConnection(synthVoice.getPolySynth(), uint8_t(SynthVoice::kPostFaderLeftChannelOffset + p), tap,
                                                  uint8_t(UsbMultiTap::kSynthLeft + p)));
        connections.push_back(new AudioConnection(synthVoice.getPolySynth(), uint8_t(SynthVoice::kPostFaderRightChannelOffset + p), tap,
                                                  uint8_t(UsbMultiTap::kSynthRight + p)));
    }
#endif
#endif
}

#ifndef PLATFORM_IMX
AUDIO_COLD_OS void audioEngine::connectVoiceToExportQueue(AudioVoice* voice, ExportQueues* exportQueues, int idx)
{
    connections.push_back(new AudioConnection(
      voice->getMonoToStereo(),
      ExportQueues::ExportChannels::kLeft,
      exportQueues->getQueue(ExportQueues::ExportChannels::kLeft,
                             (mtAudioExport::enStem)((int)mtAudioExport::stem_tracks_start + idx)),
      0));

    connections.push_back(new AudioConnection(
      voice->getMonoToStereo(),
      ExportQueues::ExportChannels::kRight,
      exportQueues->getQueue(ExportQueues::ExportChannels::kRight,
                             (mtAudioExport::enStem)((int)mtAudioExport::stem_tracks_start + idx)),
      0));
}
#else
AUDIO_COLD_OS void audioEngine::connectVoiceToExportQueue(AudioVoice* voice, ExportQueues* exportQueues, int idx)
{
    connections.push_back(new AudioConnection(
      voice->getPanningAmplifier(AudioVoice::VoiceChannels::kLeft),
      0,
      exportQueues->getQueue(ExportQueues::ExportChannels::kLeft,
                             (mtAudioExport::enStem)((int)mtAudioExport::stem_tracks_start + idx)),
      0));

    connections.push_back(new AudioConnection(
      voice->getPanningAmplifier(AudioVoice::VoiceChannels::kRight),
      0,
      exportQueues->getQueue(ExportQueues::ExportChannels::kRight,
                             (mtAudioExport::enStem)((int)mtAudioExport::stem_tracks_start + idx)),
      0));
}
#endif

AUDIO_COLD_OS void audioEngine::connectMixerToExportQueue(MixerAndFxs<kVoices>* mixerAndFxs,
                                            ExportQueues* exportQueues)
{

    connections.push_back(
      new AudioConnection(mixerAndFxs->getPolyverb(),
                          ExportQueues::ExportChannels::kLeft,
                          exportQueues->getQueue(ExportQueues::ExportChannels::kLeft,
                                                 mtAudioExport::enStem::stem_reverb),
                          0));

    connections.push_back(
      new AudioConnection(mixerAndFxs->getPolyverb(),
                          ExportQueues::ExportChannels::kRight,
                          exportQueues->getQueue(ExportQueues::ExportChannels::kRight,
                                                 mtAudioExport::enStem::stem_reverb),
                          0));

    connections.push_back(
      new AudioConnection(mixerAndFxs->getDelay(),
                          ExportQueues::ExportChannels::kLeft,
                          exportQueues->getQueue(ExportQueues::ExportChannels::kLeft,
                                                 mtAudioExport::enStem::stem_delay),
                          0));

    connections.push_back(
      new AudioConnection(mixerAndFxs->getDelay(),
                          ExportQueues::ExportChannels::kRight,
                          exportQueues->getQueue(ExportQueues::ExportChannels::kRight,
                                                 mtAudioExport::enStem::stem_delay),
                          0));
}

AUDIO_COLD_OS void audioEngine::connectOutputToExportQueue(AudioOutput* output, ExportQueues* exportQueues)
{
    connections.push_back(
      new AudioConnection(output->getFinalMixer(AudioOutput::OutputChannels::kLeft),
                          exportQueues->getQueue(ExportQueues::ExportChannels::kLeft,
                                                 mtAudioExport::enStem::stem_master)));
    connections.push_back(
      new AudioConnection(output->getFinalMixer(AudioOutput::OutputChannels::kRight),
                          exportQueues->getQueue(ExportQueues::ExportChannels::kRight,
                                                 mtAudioExport::enStem::stem_master)));
    // (the master level analysers of the export queues had no reader: no connection)
}

// Play, Stop and record start only: cold audio code, flash on the Tracker+ and the Mini where the audio core's RAM is full (config.h)
AUDIO_CORE_RAM_COLD void audioEngine::endAllFx(bool synthOnly)
{
    if (!synthOnly)
    {
        for (uint8_t i = 0; i < 8; i++)
        {
            for (uint8_t n = 0; n < kSeqFxSlots; n++)
                instrumentPlayer[i].endFx(instrumentPlayer[i].lastSeqFx[n], n);
        }

        // the M FX bend of a MIDI track does not stick past the end of the FX (z3phyr2, 579e2976)
        for (int channel = 0; channel < kMidiInstrumentsCount; channel++)
        {
            centerPitchbend((int8_t)(channel + 1), false);
        }
    }
#ifdef FEATURE_SYNTH
    for (int synthIdx = 0; synthIdx < kSynthParts; synthIdx++)
    {
        centerPitchbend((int8_t)(synthIdx + 1), true);

        for (const auto& fxIdAndSynthParam : tablemaps::kFxIdSynthParams)
        {
            for (uint8_t n = 0; n < kSeqFxSlots; n++)
                endSynthFx(fxIdAndSynthParam.fxId, n, synthIdx);
        }
    }
#endif
}

void audioEngine::performanceModeEndAll()
{
    for (uint8_t i = 0; i < 8; i++)
    {
        instrumentPlayer[i].endCutoffPerformanceMode();
        instrumentPlayer[i].endEndPointPerformanceMode();
        instrumentPlayer[i].endFilterTypePerformanceMode();
        instrumentPlayer[i].endGranularPositionPerformanceMode();
        instrumentPlayer[i].endPanningPerformanceMode();
        instrumentPlayer[i].endDelaySendPerformanceMode();
        instrumentPlayer[i].endReverbSendPerformanceMode();
        instrumentPlayer[i].endSamplePlaybackPerformanceMode();
        instrumentPlayer[i].endStartPointPerformanceMode();
        instrumentPlayer[i].endTunePerformanceMode();
        instrumentPlayer[i].endVolumePerformanceMode();
        instrumentPlayer[i].endWavetableWindowPerformanceMode();
        instrumentPlayer[i].endAmpLfoRatePerformanceMode();
        instrumentPlayer[i].endCutoffLfoRatePerformanceMode();
        instrumentPlayer[i].endPositionLfoRatePerformanceMode();
        instrumentPlayer[i].endPanningLfoRatePerformanceMode();
        instrumentPlayer[i].endFinetuneLfoRatePerformanceMode();
        instrumentPlayer[i].endBitDepthPerformanceMode();
        instrumentPlayer[i].endOverdrivePerformanceMode();
    }
}

#ifdef PLATFORM_IMX
void audioEngine::refreshOutputSourceOutsideTheRecorder()
{
    bool isUsbOutputAndInput = mtConfig.common.usbAudioMode == 3;

    // to handle  usb feedback loop
    if (isUsbOutputAndInput && usb->isAttached() && usbAudio != nullptr && usbAudio->isInputActive())
    {
        setOutputSource(audioEngine::OutputSourceType::kUsbInput);
    }
    else
    {
        setOutputSource(audioEngine::OutputSourceType::kRegularMix);
    }
}

void audioEngine::forceUsbGainOutsideTheRecorder()
{
    input.getUsbRecordingAmplifier(AudioInput::InputChannels::kLeft)->gain(1.0f);
    input.getUsbRecordingAmplifier(AudioInput::InputChannels::kRight)->gain(1.0f);
}
#endif

void audioEngine::refreshTrackVolume()
{
    for (uint8_t track = 0; track < 8; track++)
    {
        instrumentPlayer[track].setRefreshBit(VOLUME_MASK);
    }
}
AUDIO_COLD_OS void audioEngine::refreshReverbVolume()
{
    for (uint8_t track = 0; track < 8; track++)
    {
        instrumentPlayer[track].setRefreshBit(REVERB_SEND_MASK);
    }
#ifdef FEATURE_SYNTH
    refreshSynthParam(SynthParam::kReverbSend);
#endif
}
AUDIO_COLD_OS void audioEngine::refreshDelayVolume()
{
    for (uint8_t track = 0; track < 8; track++)
    {
        instrumentPlayer[track].setRefreshBit(DELAY_SEND_MASK);
    }
#ifdef FEATURE_SYNTH
    refreshSynthParam(SynthParam::kDelaySend);
#endif
}

// refreshAllSends for the audio interrupt: plain flag stores, no NVIC masking (the refresh bits and the dirty flags are served by
// instrumentPlayer[].update() and updateSynthParams() later in the same audioEngine::update)
AUDIO_CORE_RAM void audioEngine::refreshSendsInIrq()
{
    for (uint8_t track = 0; track < 8; track++)
    {
        instrumentPlayer[track].setRefreshBit(REVERB_SEND_MASK | DELAY_SEND_MASK);
    }
#ifdef FEATURE_SYNTH
    for (int synthIdx = 0; synthIdx < kSynthParts; synthIdx++)
    {
        isSynthParamDirty[synthIdx][(int)SynthParam::kReverbSend] = true;
        isSynthParamDirty[synthIdx][(int)SynthParam::kDelaySend] = true;
    }
#endif
    refreshLineInStreamDelaySend();
    refreshLineInStreamReverbSend();
}

AUDIO_COLD_OS void audioEngine::refreshAllSends()
{
    refreshReverbVolume();
    refreshDelayVolume();
    refreshLineInStreamDelaySend();
    refreshLineInStreamReverbSend();
}

void audioEngine::refreshLineInStreamVolume()
{
    if (mtProject.values.lineInMute)
    {
        tracksAndFxsMixer[(int)MixerAndFxChannelType::kLeft]->gain(3, AMP_MUTED);
        tracksAndFxsMixer[(int)MixerAndFxChannelType::kRight]->gain(3, AMP_MUTED);
    }
    else
    {
        tracksAndFxsMixer[(int)MixerAndFxChannelType::kLeft]->gain(
          3, mixAmpLogValues[mtProject.values.lineInVolume]);
        tracksAndFxsMixer[(int)MixerAndFxChannelType::kRight]->gain(
          3, mixAmpLogValues[mtProject.values.lineInVolume]);
    }
}

AUDIO_COLD_OS void audioEngine::forceLineInStreamVolume(uint8_t value)
{
    tracksAndFxsMixer[(int)MixerAndFxChannelType::kLeft]->gain(3, mixAmpLogValues[value]);
    tracksAndFxsMixer[(int)MixerAndFxChannelType::kRight]->gain(3, mixAmpLogValues[value]);
}

void audioEngine::refreshLineInStreamDelaySend()
{
    float gain = AMP_MUTED;

    if (!mtProject.values.lineInDelaySendMute && !fxDelayMuted())
    {
        if (mtProject.values.sendsMode == sendsModePreFader)
        {
            gain = mixAmpLogValues[mtProject.values.lineInDelaySend] / 2;
        }
        else
        {
            if (!mtProject.values.lineInMute)
            {
                gain = mixAmpLogValues[mtProject.values.lineInVolume] *
                       mixAmpLogValues[mtProject.values.lineInDelaySend] / 2;
            }
        }
    }

    if (gain < 0.01)
    {
        gain = 0;
    }

    preDelayMixer->gain(8, gain);
    preDelayMixer->gain(9, gain);
    FF_AE_SIDE_LINEIN(sideDelayMixer, gain);
}

void audioEngine::refreshLineInStreamReverbSend()
{
    float gain = AMP_MUTED;

    if (!mtProject.values.lineInReverbSendMute && !fxReverbMuted())
    {
        if (mtProject.values.sendsMode == sendsModePreFader)
        {
            gain = mixAmpLogValues[mtProject.values.lineInReverbSend] / 2;
        }
        else
        {
            if (!mtProject.values.lineInMute)
            {
                gain = mixAmpLogValues[mtProject.values.lineInVolume] *
                       mixAmpLogValues[mtProject.values.lineInReverbSend] / 2;
            }
        }
    }

    if (gain < 0.01f)
    {
        gain = 0;
    }

    prePolyverbMixer->gain(8, gain);
    prePolyverbMixer->gain(9, gain);
    FF_AE_SIDE_LINEIN(sidePolyverbMixer, gain);
}

void audioEngine::disableLineInImpact()
{
    tracksAndFxsMixer[(int)MixerAndFxChannelType::kLeft]->gain(3, AMP_MUTED);
    tracksAndFxsMixer[(int)MixerAndFxChannelType::kRight]->gain(3, AMP_MUTED);
    preDelayMixer->gain(8, AMP_MUTED);
    preDelayMixer->gain(9, AMP_MUTED);
    prePolyverbMixer->gain(8, AMP_MUTED);
    prePolyverbMixer->gain(9, AMP_MUTED);
    FF_AE_SIDE_LINEIN_MUTE();
}
void audioEngine::enableLineInImpact()
{
    refreshLineInStreamVolume();
    refreshLineInStreamDelaySend();
    refreshLineInStreamReverbSend();
}

void audioEngine::setHeadphonesVolume(uint8_t value)
{
    codec->setMasterVolume(value / 100.0f);
}
void audioEngine::muteHeadphones()
{
    codec->setMasterVolume(0.0f);
}
void audioEngine::unmuteHeadphones()
{
    codec->setMasterVolume((float)mtConfig.audioCodecConfig.volume / 100.0f);
}

AUDIO_COLD_OS void audioEngine::setPreviewVolume(uint8_t value)
{
    finalMixer[AudioOutput::OutputChannels::kLeft]->gain(
      AudioOutput::FinalMixInputs::kSdCardPreview, mixAmpLogValues[value]);
    finalMixer[AudioOutput::OutputChannels::kRight]->gain(
      AudioOutput::FinalMixInputs::kSdCardPreview, mixAmpLogValues[value]);
}

void audioEngine::setInterpolationEnable(bool value)
{
    for (uint8_t i = 0; i < 8; i++)
    {
        instrumentPlayer[i].setInterpolationEnable(value);
    }
}

AUDIO_COLD_OS void audioEngine::setDelayFeedback(uint8_t value)
{
    delay->setFeedback(value / 100.0);
}

void audioEngine::setDelayTime(uint16_t value)
{
    delay->setTime(value);
}

int audioEngine::getDelayTime()
{
    return delay->getTime();
}

void audioEngine::setDelayFilterFrequency(uint16_t value)
{
    delay->setFilterFrequency(value);
}

AUDIO_CORE_RAM void audioEngine::setDelayParams(uint8_t value)
{
    delay->setPingpongEnable(value & 0b10000000);
    delay->setSyncEnable(value & 0b01000000);
    delay->setRate(value & 0b00111111);
}
void audioEngine::setReverbSize(float value)
{
    polyverb->setTime(value);
}
void audioEngine::setReverbDamp(float value)
{
    polyverb->setDamp(1.0f - value);
}
void audioEngine::setReverbPredelay(float value)
{
    polyverb->SetPredelayLength(value);
}
void audioEngine::setReverbDiffusion(float value)
{
    polyverb->SetDiffusion(value);
}

void audioEngine::setLimiterAttack(uint16_t attack)
{
    limiter[AudioOutput::OutputChannels::kLeft]->setAttack(attack);
    limiter[AudioOutput::OutputChannels::kRight]->setAttack(attack);
}
AUDIO_COLD_OS void audioEngine::setLimiterRelease(float release)
{
    limiter[AudioOutput::OutputChannels::kLeft]->setRelease(release);
    limiter[AudioOutput::OutputChannels::kRight]->setRelease(release);
}
void audioEngine::setLimiterThreshold(uint16_t threshold)
{
    limiter[AudioOutput::OutputChannels::kLeft]->setThreshold(threshold);
    limiter[AudioOutput::OutputChannels::kRight]->setThreshold(threshold);
}

AUDIO_COLD_OS void audioEngine::setLimiterSidechain(uint8_t sidechain)
{
    limiter[AudioOutput::OutputChannels::kLeft]->setSidechainEnable((bool)sidechain);
    limiter[AudioOutput::OutputChannels::kRight]->setSidechainEnable((bool)sidechain);

    uint8_t mux = sidechain ? sidechain - 1 : 0;

#ifndef PLATFORM_IMX
    output.getLimiterSidechainMux()->setOut(mux);
    output.getLimiterSidechainMux()->setEnabled(sidechain != 0);
#else
    output.getLimiterSidechainMux(AudioOutput::OutputChannels::kLeft)->setOut(mux);
    output.getLimiterSidechainMux(AudioOutput::OutputChannels::kLeft)->setEnabled(sidechain != 0);
    output.getLimiterSidechainMux(AudioOutput::OutputChannels::kRight)->setOut(mux);
    output.getLimiterSidechainMux(AudioOutput::OutputChannels::kRight)->setEnabled(sidechain != 0);
#endif
}
#ifdef FEATURE_SYNTH

#include "mtAudioEngine_duck.inc"

AUDIO_CORE_RAM bool audioEngine::isSynthFx(uint8_t fx_id)
{
    switch (fx_id)
    {
        case Sequencer::strFxConsts::FX_TYPE_OFF:
        case Sequencer::strFxConsts::FX_TYPE_PANNING:
        case Sequencer::strFxConsts::FX_TYPE_DELAY_SEND:
        case Sequencer::strFxConsts::FX_TYPE_SEND_CC_A:
        case Sequencer::strFxConsts::FX_TYPE_SEND_CC_B:
        case Sequencer::strFxConsts::FX_TYPE_SEND_CC_C:
        case Sequencer::strFxConsts::FX_TYPE_SEND_CC_D:
        case Sequencer::strFxConsts::FX_TYPE_SEND_CC_E:
        case Sequencer::strFxConsts::FX_TYPE_SEND_CC_F:
        case Sequencer::strFxConsts::FX_TYPE_REVERB_SEND: return true;
        default: return false;
    }
}

AUDIO_CORE_RAM void audioEngine::seqSynthFx(uint8_t fx_id,
                                            uint8_t fx_val,
                                            uint8_t fx_n,
                                            uint8_t synthIdx)
{

    if (!isSynthFx(fx_id))
    {
        return;
    }

    if (fx_id == Sequencer::strFxConsts::FX_TYPE_OFF)
    {
        if (lastSynthFxId[synthIdx][fx_n].has_value())
        {
            endSynthFx(lastSynthFxId[synthIdx][fx_n].value(), fx_n, synthIdx);
        }

        lastSynthFxId[synthIdx][fx_n].reset();
        return;
    }

    lastSynthFxId[synthIdx][fx_n] = fx_id;

    float max = sequencer.getFxMax(fx_id);
    float min = sequencer.getFxMin(fx_id);

    float value = mapClamped<float>(fx_val,
                                    min,
                                    max,
                                    synthParamsBoundaries[(int)fxIdToSynthParam(fx_id)].min,
                                    synthParamsBoundaries[(int)fxIdToSynthParam(fx_id)].max);

    setSynthParam(fxIdToSynthParam(fx_id), synthIdx, value, fxNumberToSynthValuesSource(fx_n));
}

#include "mtAudioEngine_patchfx.inc"

AUDIO_CORE_RAM void audioEngine::endSynthFx(uint8_t fx_id, uint8_t fx_n, uint8_t synthIdx)
{
    if (!isSynthFx(fx_id))
    {
        return;
    }

    cleanSynthParam(fxIdToSynthParam(fx_id), synthIdx, fxNumberToSynthValuesSource(fx_n));
}

AUDIO_COLD_OS void audioEngine::refreshSynthInstrumentParams(SynthPartSettings& synthSettings, int synthIdx)
{
    setSynthParam(
      SynthParam::kVolume, synthIdx, synthSettings.gainDb, SynthValuesSource::kInstrument);
    setSynthParam(
      SynthParam::kPanning, synthIdx, synthSettings.panning, SynthValuesSource::kInstrument);
    setSynthParam(
      SynthParam::kReverbSend, synthIdx, synthSettings.reverbSend, SynthValuesSource::kInstrument);
    setSynthParam(
      SynthParam::kDelaySend, synthIdx, synthSettings.delaySend, SynthValuesSource::kInstrument);

    int macroIdx = 0;
    for (auto macroVal : synthSettings.macroValue)
    {
        SynthParam param = (SynthParam)(SynthParam::kMacro1 + macroIdx);
        setSynthParam(param, synthIdx, macroVal, SynthValuesSource::kInstrument);
        macroIdx++;
    }
}

AUDIO_COLD_OS float audioEngine::getSynthVoiceRMS(uint8_t channel, int synthIdx)
{
    if (channel > 1)
        channel = 1;
    float localVal = -1.0f;
    AudioAnalyzeRMS* rms = mixerAndFxs.getSynthRMS(synthIdx, (MixerAndFxChannelType)channel);
    if (rms->available())
    {
        localVal = rms->read();
        if (localVal < 0.01f)
            localVal = 0.0f;
    }
    return localVal;
}

void audioEngine::setSynthParam(SynthParam param,
                                int synthIdx,
                                float value,
                                SynthValuesSource source)
{
    DISABLE_AUDIO_INTERRUPTS();
    synthParams[synthIdx][(int)param][(int)source] = value;
    isSynthParamDirty[synthIdx][(int)param] = true;
    ENABLE_AUDIO_INTERRUPTS();
}

void audioEngine::refreshSynthParam(SynthParam param)
{
    DISABLE_AUDIO_INTERRUPTS();
    for (int synthIdx = 0; synthIdx < kSynthParts; synthIdx++)
    {
        isSynthParamDirty[synthIdx][(int)param] = true;
    }
    ENABLE_AUDIO_INTERRUPTS();
}

void audioEngine::cleanSynthParam(SynthParam param, int synthIdx, SynthValuesSource source)
{
    DISABLE_AUDIO_INTERRUPTS();
    synthParams[synthIdx][(int)param][(int)source] = std::nullopt;
    isSynthParamDirty[synthIdx][(int)param] = true;
    ENABLE_AUDIO_INTERRUPTS();
}

AUDIO_CORE_RAM void audioEngine::setSynthDelaySend(int synthIdx, float value)
{
    float gain = 1.0f;

    if (mtProject.values.sendsMode == sendsModePreFader)
    {
        gain = fxDelayMuted()
                 ? AMP_MUTED
                 : sendsAmpLogValues[(int)value] * mixAmpLogValues[sendfx::delayVol()];
    }
    else if (mtProject.values.sendsMode == sendsModePostFader)
    {
        float gainFromDelay =
          sendsAmpLogValues[(int)value] * mixAmpLogValues[sendfx::delayVol()];
        float gainFromVolume =
          polysynth::sdk::dbToAmplitude(calculateParamValue(synthIdx, SynthParam::kVolume));

        gain = fxDelayMuted() ? AMP_MUTED : gainFromDelay * gainFromVolume;
    }

    int mixerInputIdx = MixerAndFxs<kVoices>::kFirstSynthSendInput + synthIdx;
    mixerAndFxs.getPreFxMixer(MixerAndFxs<kVoices>::FxType::kDelay)->gain(mixerInputIdx, gain);
}

AUDIO_CORE_RAM void audioEngine::setSynthReverbSend(int synthIdx, float value)
{
    float gain = 1.0f;

    if (mtProject.values.sendsMode == sendsModePreFader)
    {
        gain = fxReverbMuted()
                 ? AMP_MUTED
                 : sendsAmpLogValues[(int)value] * mixAmpLogValues[sendfx::reverbVol()];
    }
    else if (mtProject.values.sendsMode == sendsModePostFader)
    {
        float gainFromReverb =
          sendsAmpLogValues[(int)value] * mixAmpLogValues[sendfx::reverbVol()];
        float gainFromVolume =
          polysynth::sdk::dbToAmplitude(calculateParamValue(synthIdx, SynthParam::kVolume));

        gain = fxReverbMuted() ? AMP_MUTED : gainFromReverb * gainFromVolume;
    }

    int mixerInputIdx = MixerAndFxs<kVoices>::kFirstSynthSendInput + synthIdx;
    mixerAndFxs.getPreFxMixer(MixerAndFxs<kVoices>::FxType::kReverb)->gain(mixerInputIdx, gain);
}

AUDIO_CORE_RAM void audioEngine::setSynthPanning(int synthIdx, float value)
{
    float gainR = mapClamped<float>(value, -100.0f, 0.0f, 0.0f, 1.0f);
    float gainL = mapClamped<float>(value, 0.0f, 100.0f, 1.0f, 0.0f);

    synthVoice.getPanningAmplifier(synthIdx, SynthVoice::Channels::kLeft)->gain(gainL);
    synthVoice.getPanningAmplifier(synthIdx, SynthVoice::Channels::kRight)->gain(gainR);
}

AUDIO_CORE_RAM void audioEngine::setSynthGain(int synthIdx, float value)
{
    synthVoice.getPolySynth()->setGain(synthIdx, value);
    if (mtProject.values.sendsMode == sendsModePostFader)
    {
        // this part's sends follow its gain (another part's sends do not, and the gain of a part with automation moves every block)
        isSynthParamDirty[synthIdx][(int)SynthParam::kReverbSend] = true;
        isSynthParamDirty[synthIdx][(int)SynthParam::kDelaySend] = true;
    }
}

AUDIO_CORE_RAM void audioEngine::setSynthMacro(int synthIdx, int macroIdx, float value)
{
    assert(synthIdx < kSynthParts);
    assert(macroIdx < kSynthMacrosCount);

    int ccIdx = SynthVoice::kMacroCCIdxStart + macroIdx;
    sendCC(ccIdx, value, synthIdx + 1, true);
}

#include "mtAudioEngine_partauto.inc"

AUDIO_CORE_RAM void audioEngine::updateSynthParams()
{
    for (int synthIdx = 0; synthIdx < kSynthParts; synthIdx++)
    {
        FF_AE_PART_AUTO(synthIdx);
        if (isSynthParamDirty[synthIdx].none())
        {
            continue;
        }

        for (int paramIdx = 0; paramIdx < SynthParam::kSynthParamsCount; paramIdx++)
        {
            updateSynthParam(synthIdx, (SynthParam)paramIdx);
        }
    }
}

AUDIO_CORE_RAM void audioEngine::updateSynthParam(int synthIdx, SynthParam param)
{
    if (isSynthParamDirty[synthIdx][param])
    {
        float result = calculateParamValue(synthIdx, param);

        applySynthValue(synthIdx, param, result);

        isSynthParamDirty[synthIdx][param] = false;
    }
}

AUDIO_CORE_RAM void audioEngine::applySynthValue(int synthIdx, SynthParam param, float value)
{
    switch (param)
    {
        case SynthParam::kDelaySend: setSynthDelaySend(synthIdx, value); break;
        case SynthParam::kReverbSend: setSynthReverbSend(synthIdx, value); break;
        case SynthParam::kPanning: setSynthPanning(synthIdx, value); break;
        case SynthParam::kVolume: setSynthGain(synthIdx, value); break;

        case SynthParam::kMacro1:
        case SynthParam::kMacro2:
        case SynthParam::kMacro3:
        case SynthParam::kMacro4:
        case SynthParam::kMacro5:
        case SynthParam::kMacro6:
        {
            int macroIdx = param - SynthParam::kMacro1;
            setSynthMacro(synthIdx, macroIdx, value);
        }
        break;
        default: assert(false); break;
    }
}

float audioEngine::calculateParamValue(int synthIdx, SynthParam param)
{
    auto& synthParamSource = synthParams[synthIdx][param];

    if (!synthParamSource[SynthValuesSource::kInstrument].has_value())
    {
        return 0.0f;
    }

    float result = synthParamSource[SynthValuesSource::kInstrument].value();

    // the least significant rank first, the last one that has a value wins (FX2 > FX1 > FX4 > FX3)
    if (synthParamSource[SynthValuesSource::kFx4].has_value())
    {
        result = synthParamSource[SynthValuesSource::kFx4].value();
    }

    if (synthParamSource[SynthValuesSource::kFx3].has_value())
    {
        result = synthParamSource[SynthValuesSource::kFx3].value();
    }

    if (synthParamSource[SynthValuesSource::kFx2].has_value())
    {
        result = synthParamSource[SynthValuesSource::kFx2].value();
    }

    if (synthParamSource[SynthValuesSource::kFx1].has_value())
    {
        result = synthParamSource[SynthValuesSource::kFx1].value();
    }

    if (synthParamSource[SynthValuesSource::kPerformance].has_value())
    {
        result = result + synthParamSource[SynthValuesSource::kPerformance].value();
    }

    if (synthParamSource[SynthValuesSource::kAuto].has_value())
    {
        result = result + synthParamSource[SynthValuesSource::kAuto].value();
    }

    assert(synthParamsBoundaries[SynthParam::kSynthParamsCount - 1].max !=
           synthParamsBoundaries[SynthParam::kSynthParamsCount - 1].min);

    result =
      clamp<float>(result, synthParamsBoundaries[param].min, synthParamsBoundaries[param].max);

    return result;
}

#endif

AUDIO_CORE_RAM void audioEngine::setLastUsedVoice(uint8_t v)
{
    lastUsedVoice = v;
}
uint8_t audioEngine::getLastUsedVoice()
{
    return lastUsedVoice;
}

AUDIO_CORE_RAM void audioEngine::makeMetronomeTick(uint8_t accent)
{
    finalMixer[AudioOutput::OutputChannels::kLeft]->gain(
      AudioOutput::FinalMixInputs::kMetronomeTick, sendsAmpLogValues[mtConfig.metronome.volume]);
    finalMixer[AudioOutput::OutputChannels::kRight]->gain(
      AudioOutput::FinalMixInputs::kMetronomeTick, sendsAmpLogValues[mtConfig.metronome.volume]);

    metronomeTick.envelopeSetPassFlag(1);

    metronomeTick.envelopeDelay(0);
    metronomeTick.envelopeAttack(0);
    metronomeTick.envelopeHold(0);
    metronomeTick.envelopeDecay(0);
    metronomeTick.envelopeSustain(1.0f);
    metronomeTick.envelopeRelease(0);
    metronomeTick.envelopeSetLoop(0);

    metronomeTick.envelopeSetIsRandom(false);
    metronomeTick.envelopeNoteOnForPrev(
      (int16_t*)metronomeBeep, sizeof(metronomeBeep) / sizeof(int16_t), 30, 0);

    if (accent)
        metronomeTick.setFineTune(100, 30);
    else
        metronomeTick.setFineTune(45, 30);
    // Pykniecie jest probkowane 8kHz(oszczednosc pamieci), nuta 30 i finetune 45 wynikaja z
    // koniecznosci zamienienia pitcha na odpowiedni dla 44.1 kHz
}

void audioEngine::setBlockedInstrument(int8_t idx)
{
    if ((idx < 0) || (idx >= 48))
        return;
    isBlockedInstrument[idx] = 1;
}
void audioEngine::clearBlockedInstrument(int8_t idx)
{
    if ((idx < 0) || (idx >= 48))
        return;
    isBlockedInstrument[idx] = 0;
}

void audioEngine::setBlockedNoteOnFromInstrument(int8_t idx)
{
    if ((idx < 0) || (idx >= 48))
        return;
    isBlockedNoteOn[idx] = 1;
}
void audioEngine::clearBlockedNoteOnFromInstrument(int8_t idx)
{
    if ((idx < 0) || (idx >= 48))
        return;
    isBlockedNoteOn[idx] = 0;
}

void audioEngine::blockAllNoteOn()
{
    for (uint8_t i = 0; i < kSampleInstrumentsCount; i++)
    {
        setBlockedNoteOnFromInstrument(i);
    }
}
void audioEngine::unblockAllNoteOn()
{
    for (uint8_t i = 0; i < kSampleInstrumentsCount; i++)
    {
        clearBlockedNoteOnFromInstrument(i);
    }
}

float audioEngine::getDelayAverageRMS()
{
    float localVal = -1.0f;

    if (delayRms[(int)MixerAndFxChannelType::kLeft]->available() &&
        delayRms[(int)MixerAndFxChannelType::kRight]->available())
    {
        localVal = (delayRms[(int)MixerAndFxChannelType::kLeft]->read() +
                    delayRms[(int)MixerAndFxChannelType::kRight]->read()) /
                   2.0f;
    }
    return localVal;
}

float audioEngine::getReverbAverageRMS()
{
    float localVal = -1.0f;
    if (polyverbRms[(int)MixerAndFxChannelType::kLeft]->available() &&
        polyverbRms[(int)MixerAndFxChannelType::kRight]->available())
    {
        localVal = (polyverbRms[(int)MixerAndFxChannelType::kLeft]->read() +
                    polyverbRms[(int)MixerAndFxChannelType::kRight]->read()) /
                   2.0f;
    }
    return localVal;
}

float audioEngine::getDryMixAverageRMS()
{
    float localVal = -1.0f;
    if (dryMixRms[(int)MixerAndFxChannelType::kLeft]->available() &&
        dryMixRms[(int)MixerAndFxChannelType::kRight]->available())
    {
        localVal = (dryMixRms[(int)MixerAndFxChannelType::kLeft]->read() +
                    dryMixRms[(int)MixerAndFxChannelType::kRight]->read()) /
                   2.0f;
    }
    return localVal;
}
// 0  - left channel, 1 - right channel
AUDIO_COLD_OS float audioEngine::getDelayRMS(uint8_t channel)
{
    if (channel > 1)
        channel = 1;
    float localVal = -1.0f;

    if (delayRms[channel]->available())
    {
        localVal = delayRms[channel]->read();
    }
    return localVal;
}
// 0  - left channel, 1 - right channel
AUDIO_COLD_OS float audioEngine::getReverbRMS(uint8_t channel)
{
    if (channel > 1)
        channel = 1;
    float localVal = -1.0f;

    if (polyverbRms[channel]->available())
    {
        localVal = polyverbRms[channel]->read();
    }
    return localVal;
}
// 0  - left channel, 1 - right channel
AUDIO_COLD_OS float audioEngine::getLineInRMS(uint8_t channel)
{
    assert(channel <= 1);
    float localVal = -1.0f;
    AudioAnalyzeRMS* rms = input.getStreamRmsI2s((AudioInput::InputChannels)channel);
    if (rms->available())
    {
        localVal = rms->read();
        if (localVal < 0.01f)
        {
            localVal = 0.0f;
        }
    }
    return localVal;
}
// 0  - left channel, 1 - right channel
float audioEngine::getDryMixRMS(uint8_t channel)
{
    float localVal = -1.0f;

    if (dryMixRms[channel]->available())
    {
        localVal = dryMixRms[channel]->read();
    }

    return localVal;
}

void audioEngine::disconnectMixerImpact()
{
    storeMixerValues();
    resetMixerValues();
}
void audioEngine::connectMixerImpact()
{
    restoreMixerValues();
}


void audioEngine::cutAllVolumeEnvelopes()
{
    for (uint8_t player = 0; player < 8; player++)
    {
        instrumentPlayer[player].noteOffCut();
    }
}

void audioEngine::setLineInOutType(uint8_t type)
{
    input.getStereoToMono()->setOutSignalType((AudioStereoToMono::OutSignalType)type);
}

void audioEngine::setHeadroomEnable(bool enabled)
{
    AudioPlayMemory::enableHeadroom(enabled);
}

void audioEngine::setSnapToZeroEnable(bool enabled)
{
    AudioPlayMemory::enableSnapToZero(enabled);
}

AUDIO_COLD_OS void audioEngine::setSaturationType(SaturationType type)
{
#ifdef FEATURE_PLUG_HOST
    // the reserved "Inserts" value (plug::kSatInserts): the master insert plugins on top of the mixer stage picked on the
    // Inserts page (Hard Clip, Soft Clip or Soft Knee, the project sidecar)
    if (type >= SaturationType::kSaturationTypeEnd) type = SaturationType(plug::mixerStage());
#endif
#if defined(FEATURE_SAT_SOFTKNEE)
    // 5..9: the Dirt entries of FF builds, not in this one (plug_host.cpp migrates the project at load)
    if (type > SaturationType::kOverdrive2 && type < SaturationType::kSoftKnee) type = SaturationType::kHardClip;
#endif
    getMixerAndFx()->getTracksMixer(MixerAndFxChannelType::kLeft)->setSaturationType(type);
    getMixerAndFx()->getTracksMixer(MixerAndFxChannelType::kRight)->setSaturationType(type);

    getMixerAndFx()->getTracksAndSendsMixer(MixerAndFxChannelType::kLeft)->setSaturationType(type);
    getMixerAndFx()->getTracksAndSendsMixer(MixerAndFxChannelType::kRight)->setSaturationType(type);
}

#ifdef PLATFORM_IMX

void audioEngine::setOutputSource(OutputSourceType source)
{
    getAudioOutput()->getStream()->selectSource(0, source);
    getAudioOutput()->getStream()->selectSource(1, source);
}
#endif

AUDIO_COLD_OS void audioEngine::setInputConfigOutsideRecorderInterfaceModule()
{
    codec->setInputType(Sgtl5000::InputType::kLineIn);
    codec->setLineInLevel(0);
#ifndef TRACKER_MINI
    radio->enableLineInput(false);
#endif

    refreshLineInStreamVolume();
}

void audioEngine::storeMixerValues()
{
    for (uint8_t track = 0; track < 8; track++)
    {
        mixerValuesStore.trackVolume[track] = mtProject.values.trackVolume[track];
    }

    mixerValuesStore.dryMixVolume = mtProject.values.dryMixVolume;
    mixerValuesStore.reverbVolume = mtProject.values.reverbVolume;
    mixerValuesStore.delayVolume = mtProject.values.delayVolume;
}

void audioEngine::resetMixerValues()
{
    for (uint8_t track = 0; track < 8; track++)
    {
        mtProject.values.trackVolume[track] = DEFAULT_TRACK_VOLUME;
    }

    mtProject.values.dryMixVolume = DEFAULT_DRY_MIX_VOLUME;
    mtProject.values.reverbVolume = DEFAULT_REVERB_VOLUME;
    mtProject.values.delayVolume = DEFAULT_DELAY_VOLUME;
}

void audioEngine::restoreMixerValues()
{
    for (uint8_t track = 0; track < 8; track++)
    {
        mtProject.values.trackVolume[track] = mixerValuesStore.trackVolume[track];
    }

    mtProject.values.dryMixVolume = mixerValuesStore.dryMixVolume;
    mtProject.values.reverbVolume = mixerValuesStore.reverbVolume;
    mtProject.values.delayVolume = mixerValuesStore.delayVolume;
}

AUDIO_COLD_OS playerEngine::playerEngine()
{
    // bazuje na zadeklarowanych wyzej obiektach silnika i na tym ze obiekty playerEngine beda
    // umieszczone w tablicy(instrumentPlayer) na tej podstawie jest wyznaczany index(nChannel)
    nChannel = ((uint32_t)this - (uint32_t)instrumentPlayer) / sizeof(playerEngine);

#ifndef PLATFORM_IMX
    monoToStereoPtr = audioVoice.getMonoToStereo();
    playMemPtr.push_back(audioVoice.getMemoryPlayer());
    filterPtr.push_back(audioVoice.getFilter());
    bitDepthPtr.push_back(audioVoice.getBitDepth());
    audioVoice.getBitDepth()->setEqVoice(int8_t(nChannel), int8_t(nChannel));   // the per track EQ (track_eq.h): this voice reads the EQ of its track, a pair follower the leader's
    ampPtr.push_back(audioVoice.getAmplifier());
    rmsPtr.push_back(audioVoice.getRMS());
#else
    for (int channel = 0; channel < AudioVoice::VoiceChannels::kChannelsCount; channel++)
    {
        playMemPtr.push_back(audioVoice.getMemoryPlayer((AudioVoice::VoiceChannels)channel));
        filterPtr.push_back(audioVoice.getFilter((AudioVoice::VoiceChannels)channel));
        bitDepthPtr.push_back(audioVoice.getBitDepth((AudioVoice::VoiceChannels)channel));
        audioVoice.getBitDepth((AudioVoice::VoiceChannels)channel)->setEqVoice(int8_t(nChannel), int8_t(nChannel * trackeq::kChannels + channel));   // per track EQ, L and R
        ampPtr.push_back(audioVoice.getAmplifier((AudioVoice::VoiceChannels)channel));
        panningAmplifierPtr.push_back(
          audioVoice.getPanningAmplifier((AudioVoice::VoiceChannels)channel));
        rmsPtr.push_back(audioVoice.getRMS((AudioVoice::VoiceChannels)channel));
    }
#endif
    envelopePtr[envCutoff] =
      audioVoice.getEnvelopeGenerator(AudioVoice::EnvelopeGeneratorType::kFilter);
    envelopePtr[envWtPos] =
      audioVoice.getEnvelopeGenerator(AudioVoice::EnvelopeGeneratorType::kWavetablePosition);
    envelopePtr[envPan] =
      audioVoice.getEnvelopeGenerator(AudioVoice::EnvelopeGeneratorType::kPanning);
    envelopePtr[envGranPos] =
      audioVoice.getEnvelopeGenerator(AudioVoice::EnvelopeGeneratorType::kGranularPosition);
    envelopePtr[envFinetune] =
      audioVoice.getEnvelopeGenerator(AudioVoice::EnvelopeGeneratorType::kFinetune);

    for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
    {
        playMemPtr[channel]->envelopeReleaseNoteOn(RELEASE_NOTE_ON_VAL);

        if (channel == 0)
        {
            playMemPtr[channel]->setSamplePointsSource(nullptr);
        }
        else
        {
            playMemPtr[channel]->setSamplePointsSource(playMemPtr[0]);
        }
    }
}

AUDIO_CORE_RAM void playerEngine ::modGlide(uint16_t value)
{
    for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
    {
        playMemPtr[channel]->setGlide(value, currentNote, currentInstrument_idx);
    }
}

AUDIO_CORE_RAM void playerEngine ::modFineTune(int8_t value)
{
    for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
    {
        playMemPtr[channel]->setFineTune(value, currentNote);
    }
}

AUDIO_CORE_RAM void playerEngine ::modPanning(int16_t value)
{
    float gainR = 0, gainL = 0;
    if (value < 50)
    {
        gainR = (0 + value) / 50.0;
        gainL = 1.0;
    }
    else if (value > 50)
    {
        gainR = 1.0;
        gainL = (100 - value) / 50.0;
    }
    else if (value == 50)
    {
        gainR = 1.0;
        gainL = 1.0;
    }
#ifndef PLATFORM_IMX
    if (pairLeader != nullptr)
        return; // follower of a pair: the leader's panning sets both chains
    if (monoToStereoRPtr != nullptr)
    {   // pair: the L chain to the left bus, the R chain to the right bus, one balance knob (today's law, centre = unity on both sides)
        monoToStereoPtr->gain(gainL, MonoToStereo::Channel::left);
        monoToStereoPtr->gain(0.0f, MonoToStereo::Channel::right);
        monoToStereoRPtr->gain(0.0f, MonoToStereo::Channel::left);
        monoToStereoRPtr->gain(gainR, MonoToStereo::Channel::right);
        return;
    }
    monoToStereoPtr->gain(gainL, MonoToStereo::Channel::left);
    monoToStereoPtr->gain(gainR, MonoToStereo::Channel::right);
#else
    panningAmplifierPtr[(int)MixerAndFxChannelType::kLeft]->gain(gainL);
    panningAmplifierPtr[(int)MixerAndFxChannelType::kRight]->gain(gainR);
#endif
}

AUDIO_CORE_RAM void playerEngine::modVolume(float value)
{
    if (pairLeader != nullptr)
        return; // follower of a pair: the leader's volume drives both chains
    float gain = mtProject.values.dryMixMute
                   ? AMP_MUTED
                   : value * mixAmpLogValues[mtProject.values.trackVolume[nChannel]] *
                       mixAmpLogValues[mtProject.values.dryMixVolume];

    for (int channel = 0; channel < (int)ampPtr.size(); channel++)
    {
        ampPtr[channel]->gain(gain);
    }
}

AUDIO_CORE_RAM void playerEngine ::modLP1(uint16_t value)
{
    for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
    {
        playMemPtr[channel]->setLP1(value);
    }
}
AUDIO_CORE_RAM void playerEngine ::modLP2(uint16_t value)
{
    for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
    {
        playMemPtr[channel]->setLP2(value);
    }
}

AUDIO_CORE_RAM void playerEngine ::modCutoff(float value)
{
    for (int channel = 0; channel < (int)filterPtr.size(); channel++)
    {
        filterPtr[channel]->setCutoff(value);
    }
}
AUDIO_CORE_RAM void playerEngine ::modResonance(float value)
{
    if (mtProject.instrument[currentInstrument_idx].filterEnable)
    {
        for (int channel = 0; channel < (int)filterPtr.size(); channel++)
        {
            filterPtr[channel]->resonance(value + RESONANCE_OFFSET);
        }
    }
}
AUDIO_CORE_RAM void playerEngine ::modOverdrive(uint8_t value)
{
    for (int channel = 0; channel < (int)filterPtr.size(); channel++)
    {
        filterPtr[channel]->setOverdriveAmount(value);
        filterPtr[channel]->setDriveMode(instrmods::drive(instrmods::store(), currentInstrument_idx));
    }
}

AUDIO_CORE_RAM void playerEngine ::modBitDepth(uint8_t value)
{
    for (int channel = 0; channel < (int)bitDepthPtr.size(); channel++)
    {
        bitDepthPtr[channel]->setBitDepth(value);
    }
}

AUDIO_CORE_RAM void playerEngine ::modWavetableWindow(uint16_t value)
{
    for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
    {
        playMemPtr[channel]->setWavetableWindow(value);
    }
}

AUDIO_CORE_RAM void playerEngine ::modGranularPosition(uint16_t value)
{
    for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
    {
        playMemPtr[channel]->setGranularPosition(value);
    }
}

AUDIO_CORE_RAM void playerEngine ::modGranularGrainLength()
{
    for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
    {
        playMemPtr[channel]->setGranularGrainLength();
    }
}

AUDIO_CORE_RAM void playerEngine ::modGranularGrainLength(uint16_t value)
{
    for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
    {
        playMemPtr[channel]->setGranularGrainLength(value);
    }
}

AUDIO_CORE_RAM void playerEngine ::modTune(int8_t value)
{
    for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
    {
        playMemPtr[channel]->setTune(value, currentNote);
    }
}

// The send of this track into a pre fx mixer (the MK66 mixers are mono sums). A pair sends the sum of its two chains at half gain each (the IMX
// law), so a stereo pair sends what a mono track with the same send value does. The follower's input is wired to its own filter already
AUDIO_CORE_RAM void playerEngine::setPairSend(AudioMixer<MixerAndFxs<audioEngine::kVoices>::kSendsInputsCount>* mixer, float gain)
{
    if (pairLeader != nullptr)
        return; // follower of a pair: the leader sets both inputs
#ifdef FW_STEREO_SENDS
    SendMixer* const side = mixer == prePolyverbMixer ? sidePolyverbMixer : sideDelayMixer;
#endif
    if (pairFollower != nullptr)
    {
        mixer->gain(nChannel, gain * 0.5f);
        mixer->gain(pairFollower->nChannel, gain * 0.5f);
#ifdef FW_STEREO_SENDS
        // side = (L - R) / 2: left chain at +gain/2, right chain at -gain/2
        side->gain(nChannel, gain * 0.5f);
        side->gain(pairFollower->nChannel, gain * -0.5f);
#endif
    }
    else
    {
        mixer->gain(nChannel, gain);
#ifdef FW_STEREO_SENDS
        side->gain(nChannel, 0.0f);
#endif
    }
}

AUDIO_CORE_RAM void playerEngine ::modDelaySend(uint8_t value)
{
    if (pairLeader != nullptr)
        return;
#ifdef PLATFORM_IMX
    static constexpr int kInputsChannels = 2;
#endif
    if (mtProject.values.sendsMode == sendsModePreFader)
    {

        float gain = fxDelayMuted()
                       ? AMP_MUTED
                       : sendsAmpLogValues[value] * mixAmpLogValues[sendfx::delayVol()];
#ifndef PLATFORM_IMX
        setPairSend(preDelayMixer, gain);
#else
        preDelayMixer->gain(nChannel, gain / 2.0f);
        preDelayMixer->gain(nChannel + audioEngine::kVoices + kInputsChannels, gain / 2.0f);
#endif
    }
    else if (mtProject.values.sendsMode == sendsModePostFader)
    {
        bool isMute = (fxDelayMuted() || mtProject.values.trackMute[nChannel]);
        float gainFromDelay =
          sendsAmpLogValues[value] * mixAmpLogValues[sendfx::delayVol()];
        float gainFromVolume = getMostSignificantAmount() *
                               ampLogValues[getMostSignificantVolume()] *
                               mixAmpLogValues[mtProject.values.trackVolume[nChannel]];

        float gain = isMute ? AMP_MUTED : gainFromDelay * gainFromVolume;
#ifndef PLATFORM_IMX
        setPairSend(preDelayMixer, gain);
#else
        preDelayMixer->gain(nChannel, gain / 2.0f);
        preDelayMixer->gain(nChannel + audioEngine::kVoices + kInputsChannels, gain / 2.0f);
#endif
    }
}
AUDIO_CORE_RAM void playerEngine ::modReverbSend(uint8_t value)
{
    if (pairLeader != nullptr)
        return;
#ifdef PLATFORM_IMX
    static constexpr int kInputsChannels = 2;
#endif
    if (mtProject.values.sendsMode == sendsModePreFader)
    {
        float gain = fxReverbMuted()
                       ? AMP_MUTED
                       : sendsAmpLogValues[value] * mixAmpLogValues[sendfx::reverbVol()];
#ifndef PLATFORM_IMX
        setPairSend(prePolyverbMixer, gain);
#else
        prePolyverbMixer->gain(nChannel, gain / 2.0f);
        prePolyverbMixer->gain(nChannel + audioEngine::kVoices + kInputsChannels, gain / 2.0f);
#endif
    }
    else if (mtProject.values.sendsMode == sendsModePostFader)
    {
        bool isMute = (fxReverbMuted() || mtProject.values.trackMute[nChannel]);
        float gainFromReverb =
          sendsAmpLogValues[value] * mixAmpLogValues[sendfx::reverbVol()];
        float gainFromVolume = getMostSignificantAmount() *
                               ampLogValues[getMostSignificantVolume()] *
                               mixAmpLogValues[mtProject.values.trackVolume[nChannel]];

        float gain = isMute ? AMP_MUTED : gainFromReverb * gainFromVolume;
#ifndef PLATFORM_IMX
        setPairSend(prePolyverbMixer, gain);
#else
        prePolyverbMixer->gain(nChannel, gain / 2.0f);
        prePolyverbMixer->gain(nChannel + audioEngine::kVoices + kInputsChannels, gain / 2.0f);
#endif
    }
}

void playerEngine::modSeqPoints(uint32_t sp, uint32_t ep, uint8_t fx_n)
{
    if (ep != SKIP_MODIFICATION_THIS_VALUE)
        currentSeqModValues.endPoint = ep;
    if (sp != SKIP_MODIFICATION_THIS_VALUE)
        currentSeqModValues.startPoint = sp;

    int32_t startPoint, loopPoint1, loopPoint2, endPoint;

    startPoint = sp != SKIP_MODIFICATION_THIS_VALUE
                   ? currentSeqModValues.startPoint
                   : mtProject.instrument[currentInstrument_idx].startPoint;
    loopPoint1 = mtProject.instrument[currentInstrument_idx].loopPoint1;
    loopPoint2 = mtProject.instrument[currentInstrument_idx].loopPoint2;
    endPoint = ep != SKIP_MODIFICATION_THIS_VALUE
                 ? currentSeqModValues.endPoint
                 : mtProject.instrument[currentInstrument_idx].endPoint;

    //	if(ep != NOT_MOD_POINTS )
    // trackControlParameter[(int)controlType::sequencerMode][(int)parameterList::endPoint] = 1;
    //	if(sp != NOT_MOD_POINTS )
    // trackControlParameter[(int)controlType::sequencerMode][(int)parameterList::startPoint] = 1;

    if (!isSingleShotMode(mtProject.instrument[currentInstrument_idx].playMode))
    {
        if (startPoint < SAMPLE_POINT_POS_MIN)
            startPoint = SAMPLE_POINT_POS_MIN;
        else if (startPoint > SAMPLE_POINT_POS_MAX)
            startPoint = SAMPLE_POINT_POS_MAX;

        if (endPoint < SAMPLE_POINT_POS_MIN)
            endPoint = SAMPLE_POINT_POS_MIN;
        else if (endPoint > SAMPLE_POINT_POS_MAX)
            endPoint = SAMPLE_POINT_POS_MAX;

        uint32_t loopSize = loopPoint2 - loopPoint1;

        if (endPoint > loopPoint2)
        {
            if (startPoint > loopPoint1)
            {
                if ((int32_t)(startPoint + 1 + loopSize) > (int32_t)endPoint)
                {
                    loopPoint2 = endPoint - 1;
                    loopPoint1 = loopPoint2 - loopSize;
                    startPoint = loopPoint1 > 0 ? loopPoint1 - 1 : 0;
                }
                else
                {
                    loopPoint1 = startPoint + 1;
                    loopPoint2 = loopPoint1 + loopSize;
                }
                seqSetHold(fx_n, (int)parameterList::loopPoint1, 1);
                seqSetHold(fx_n, (int)parameterList::loopPoint2, 1);
            }
            else // endPoint > od loopPoint2 , startPoint < od loopPoint1  - nic nie trzeba ruszac
            {
                seqSetHold(fx_n, (int)parameterList::loopPoint1, 0);
                seqSetHold(fx_n, (int)parameterList::loopPoint2, 0);
            }
        }
        else
        {
            if (startPoint > loopPoint1)
            {
                startPoint = loopPoint1 > 0 ? loopPoint1 - 1 : 0;
                endPoint =
                  loopPoint2 < SAMPLE_POINT_POS_MAX ? loopPoint2 + 1 : SAMPLE_POINT_POS_MAX;
                seqSetHold(fx_n, (int)parameterList::loopPoint1, 0);
                seqSetHold(fx_n, (int)parameterList::loopPoint2, 0);
            }
            else
            {
                if ((int32_t)(endPoint - 1 - loopSize) < (int32_t)startPoint)
                {
                    loopPoint1 = startPoint + 1;
                    loopPoint2 = startPoint + loopSize;
                    endPoint =
                      loopPoint2 < SAMPLE_POINT_POS_MAX ? loopPoint2 + 1 : SAMPLE_POINT_POS_MAX;
                }
                else
                {
                    loopPoint2 = endPoint - 1;
                    loopPoint1 = loopPoint2 - loopSize;
                }
                seqSetHold(fx_n, (int)parameterList::loopPoint1, 1);
                seqSetHold(fx_n, (int)parameterList::loopPoint2, 1);
            }
        }
    }
    else
    {
        if (startPoint < SAMPLE_POINT_POS_MIN)
            startPoint = SAMPLE_POINT_POS_MIN;
        else if (startPoint > SAMPLE_POINT_POS_MAX)
            startPoint = SAMPLE_POINT_POS_MAX;

        if (endPoint < SAMPLE_POINT_POS_MIN)
            endPoint = SAMPLE_POINT_POS_MIN;
        else if (endPoint > SAMPLE_POINT_POS_MAX)
            endPoint = SAMPLE_POINT_POS_MAX;
    }

    currentSeqModValues.loopPoint1 = loopPoint1;
    currentSeqModValues.loopPoint2 = loopPoint2;

    for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
    {
        playMemPtr[channel]->setForcedPoints(startPoint, loopPoint1, loopPoint2, endPoint);
        playMemPtr[channel]->setPointsForceFlag();
    }
}

// Tracker+ and Mini: flash, not ITC. The exclusive read and write is 8 B more than the plain |= and the ITC has 8 B left after review 2.1
// round 3: out of ITC it costs one veneer for the ITC callers and frees its 12 B (finding 21)
#ifdef PLATFORM_IMX
void playerEngine::setRefreshBit(uint32_t mask)
#else
AUDIO_CORE_RAM void playerEngine::setRefreshBit(uint32_t mask)
#endif
{
    // The UI pages (main loop) and the audio interrupt (note on, the sequencer) set bits, the interrupt clears them. An exclusive read and
    // write (LDREX/STREX) that retries when the interrupt came in between, so no side loses a bit (finding 21). The interrupt itself is never
    // preempted by the main loop: its plain |= and &= stay. The host sim spells the same loop out to put its preempt point between the
    // load and the store (isr_share_sim.sh R1), the firmware takes the compiler's fetch-or (the smallest form, this is ITC code)
#ifdef UI_SHOT_HOST
    uint32_t old = __atomic_load_n(&refreshRegister, __ATOMIC_RELAXED);
    FF_HOST_PREEMPT(FF_PREEMPT_REFRESH_BIT);
    while (!__atomic_compare_exchange_n(&refreshRegister, &old, old | mask, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
    {
    }
#else
    __atomic_fetch_or(&refreshRegister, mask, __ATOMIC_RELAXED);
#endif
}

AUDIO_CORE_RAM void playerEngine ::changeFilterType(uint8_t type)
{
    for (int channel = 0; channel < (int)filterPtr.size(); channel++)
    {
        filterPtr[channel]->setType(type);
    }
}

AUDIO_CORE_RAM void playerEngine ::filterDisconnect()
{
    for (int channel = 0; channel < (int)filterPtr.size(); channel++)
    {
        filterPtr[channel]->disconnect();
    }
}

AUDIO_CORE_RAM void playerEngine ::filterConnect()
{
    for (int channel = 0; channel < (int)filterPtr.size(); channel++)
    {
        filterPtr[channel]->connect();
    }
}

void playerEngine ::clean(void)
{

    currentInstrument_idx = 0;
    currentNote = 0;
    refreshRegister = 0;
    for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
    {
        playMemPtr[channel]->clean();
    }
}

void playerEngine::setInterpolationEnable(bool value)
{
    for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
    {
        playMemPtr[channel]->setInterpolationEnable(value);
    }
}

float playerEngine ::fmap(float x, float in_min, float in_max, float out_min, float out_max)
{
    return (x - in_min) * (out_max - out_min) / (in_max - in_min) + out_min;
}

AUDIO_COLD_OS uint8_t playerEngine ::noteOnWithoutInstrument(std::vector<int16_t*> addr,
                                               uint32_t len,
                                               uint8_t type,
                                               uint8_t note,
                                               int8_t velocity)
{

    initEnvelopesParameters(envAmp, (envelopeGenerator::strEnv*)&passEnvelope);

    if (refreshRegister & VOLUME_MASK)
    {
        refreshRegister &= (~VOLUME_MASK);
    }

    for (uint8_t i = envPan; i < ACTIVE_ENVELOPES; i++)
    {
        envelopePtr[i]->kill();
    }

    filterDisconnect();

    if (velocity >= 0 && velocity < AMP_LOG_VALUES)
    {
        modVolume(ampLogValues[velocity]); // wracam z 50 do 100, a teraz ze 100 do 50
    }
    else
    {
        modVolume(ampLogValues[50]);
    }

    modPanning(50);
    modDelaySend(AMP_MUTED);
    modReverbSend(AMP_MUTED);
    modBitDepth(BIT_DEPTH_MAX);
    modOverdrive(OVERDRIVE_DISABLED);

    engine.setLimiterAttack(300);
    engine.setLimiterRelease(10);
    engine.setLimiterThreshold(LIMITER_THRESHOLD_MAX);
    engine.setLimiterSidechain(LIMITER_SIDECHAIN_DEFAULT);

    // A linked stereo pair's leader has two chains, the callers (sample editor and recorder preview) pass one address on the MK66: the second chain
    // plays the same data (what the assert only checked, and NDEBUG removes)
    if (addr.empty())
        return 0;
    const int lastAddr = (int)addr.size() - 1;

    for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
    {
        int16_t* const a = addr[channel < lastAddr ? channel : lastAddr];
        playMemPtr[channel]->envelopeSetIsRandom(false);

        if (note == 255)
        {
            playMemPtr[channel]->envelopeNoteOnForPrev(a, len, type);
        }
        else
        {
            playMemPtr[channel]->envelopeNoteOnForPrev(a, len, note, type);
        }
    }

    return 1;
}
uint8_t playerEngine ::getInterfaceEndReleaseFlag()
{
    return interfaceEndReleaseFlag;
}
void playerEngine ::clearInterfaceEndReleaseFlag()
{
    interfaceEndReleaseFlag = 0;
}

uint8_t playerEngine ::getInterfacePlayingEndFlag()
{
    return interfacePlayingEndFlag;
}
void playerEngine ::clearInterfacePlayingEndFlag()
{
    interfacePlayingEndFlag = 0;
}

void playerEngine::setTrackIsDisplayed()
{
    isTrackDisplayed = true;
}
void playerEngine::clearTrackIsDisplayed()
{
    isTrackDisplayed = false;
}
bool playerEngine::getEndDisplayTrackFlag()
{
    return onEndDisplay;
}
void playerEngine::clearEndDisplayTrackFlag()
{
    onEndDisplay = false;
}

uint16_t playerEngine ::getWavePosition()
{
    return playMemPtr[0]
      ->getPosition(); // should be the same for all channels, so returned the first one
}

int16_t* playerEngine ::getWaveStartAddressIfPlaying(int channel)
{
    return playMemPtr[channel]->getStartAddresIfPlaying();
}

uint32_t playerEngine ::getLengthIfPlaying()
{
    return playMemPtr[0]
      ->getLengthIfPlaying(); // should be the same for all channels, so returned the first one
}
//**************************************************************************************************************************************
// state: 1 - solo ON, 0 - solo OFF
// Na potrzeby eksportu - nie wykorzystywana w mixerze
void audioEngine::soloTrack(uint8_t channel, uint8_t state)
{
    if (channel >= 8)
        return;

    if (state == 1)
    {
        for (uint8_t i = 0; i < 8; i++)
        {
            if (i == channel)
            {
                if (!mtProject.values.trackMute[i])
                {
                    muteDelaySend(i, 1);
                    muteReverbSend(i, 1);
                }
                continue;
            }
            if (!mtProject.values.trackMute[i])
                muteTrack(i, 1);
        }
    }
    else if (state == 0)
    {
        for (uint8_t i = 0; i < 8; i++)
        {
            if (i == channel)
            {
                muteDelaySend(i, 0);
                muteReverbSend(i, 0);
                continue;
            }
            if (!mtProject.values.trackMute[i])
                muteTrack(i, 0);
        }
    }
}

// selectLR :  0 - L, 1- R, state: 1 - solo ON, 0 - solo OFF
void audioEngine::soloDelaySend(uint8_t state)
{
    if (state == 1)
    {
        forceDelaySend = 1;
        for (uint8_t i = 0; i < 8; i++)
        {
            if (!mtProject.values.trackMute[i])
                muteTrack(i, 1);
        }
    }
    else if (state == 0)
    {
        forceDelaySend = 0;
        for (uint8_t i = 0; i < 8; i++)
        {
            if (!mtProject.values.trackMute[i])
                muteTrack(i, 0);
        }
    }
}

void audioEngine::soloReverbSend(uint8_t state)
{
    if (state == 1)
    {
        forceReverbSend = 1;
        for (uint8_t i = 0; i < 8; i++)
        {
            if (!mtProject.values.trackMute[i])
                muteTrack(i, 1);
        }
    }
    else if (state == 0)
    {
        forceReverbSend = 0;
        for (uint8_t i = 0; i < 8; i++)
        {
            if (!mtProject.values.trackMute[i])
                muteTrack(i, 0);
        }
    }
}

void audioEngine::clearDelay()
{
    delay->clear();
    for (uint8_t channel = 0; channel < 8; channel++)
    {
        instrumentPlayer[channel].modDelaySend(AMP_MUTED);
    }
#ifdef FEATURE_SYNTH
    for (int synthIdx = 0; synthIdx < kSynthParts; synthIdx++)
    {
        setSynthDelaySend(synthIdx, AMP_MUTED);
    }
#endif
}
void audioEngine::resetDelay()
{
    if (delay != nullptr)
        delay->clear();
}
void audioEngine::clearReverb()
{
    polyverb->reset();
    for (uint8_t channel = 0; channel < 8; channel++)
    {
        instrumentPlayer[channel].modReverbSend(AMP_MUTED);
    }
#ifdef FEATURE_SYNTH
    for (int synthIdx = 0; synthIdx < kSynthParts; synthIdx++)
    {
        setSynthReverbSend(synthIdx, AMP_MUTED);
    }
#endif
}

AUDIO_COLD_OS void audioEngine::resetLimiter()
{
    limiter[AudioOutput::OutputChannels::kLeft]->begin();
    limiter[AudioOutput::OutputChannels::kRight]->begin();

    const bool scEnabled = mtProject.values.limiterSidechain != 0;
    const uint8_t scMux = mtProject.values.limiterSidechain ? mtProject.values.limiterSidechain - 1 : 0;
#ifndef PLATFORM_IMX
    output.getLimiterSidechainMux()->setOut(scMux);
    output.getLimiterSidechainMux()->setEnabled(scEnabled);
#else
    output.getLimiterSidechainMux(AudioOutput::OutputChannels::kLeft)->setOut(scMux);
    output.getLimiterSidechainMux(AudioOutput::OutputChannels::kLeft)->setEnabled(scEnabled);
    output.getLimiterSidechainMux(AudioOutput::OutputChannels::kRight)->setOut(scMux);
    output.getLimiterSidechainMux(AudioOutput::OutputChannels::kRight)->setEnabled(scEnabled);
#endif
}

void audioEngine::muteDelaySend(uint8_t channel, uint8_t state)
{
    if (channel >= 8)
    {
        return;
    }

    if (state == 0)
    {
        instrumentPlayer[channel].onlyDelayMuteState = 0;
    }
    else
    {
        instrumentPlayer[channel].onlyDelayMuteState = 1;
    }

    instrumentPlayer[channel].setRefreshBit(DELAY_SEND_MASK);
}

void audioEngine::muteReverbSend(uint8_t channel, uint8_t state)
{
    if (channel >= 8)
    {
        return;
    }

    if (state == 0)
    {
        instrumentPlayer[channel].onlyReverbMuteState = 0;
    }
    else
    {
        instrumentPlayer[channel].onlyReverbMuteState = 1;
    }

    instrumentPlayer[channel].setRefreshBit(REVERB_SEND_MASK);
}

//**************************************************************************************************************************************
// PERFORMANCE MODE

// state = 1 mutuje
void audioEngine::muteTrack(uint8_t channel, uint8_t state)
{
    if (channel >= 8)
    {
        return;
    }

    if (state == MUTE_DISABLE)
    {
        instrumentPlayer[channel].muteState = 0;
    }
    else
    {
        instrumentPlayer[channel].muteState = 1;
    }

    instrumentPlayer[channel].setRefreshBit(VOLUME_MASK);
    instrumentPlayer[channel].setRefreshBit(DELAY_SEND_MASK);
    instrumentPlayer[channel].setRefreshBit(REVERB_SEND_MASK);
}

//************************************************************************************************************
bool playerEngine::isZeroInPointZone(uint16_t position,
                                     uint32_t sampleLength,
                                     int16_t* sampleAddress)
{
    return AudioPlayMemory::isZeroInPointZone(position, sampleLength, sampleAddress);
}

AUDIO_COLD_OS void playerEngine::init(
  Timer* timer,
  AudioMixer<MixerAndFxs<audioEngine::kVoices>::kSendsInputsCount>* preDelayMixer,
  AudioMixer<MixerAndFxs<audioEngine::kVoices>::kSendsInputsCount>* prePolyverbMixer)
{
    playerEngine::timer = timer;
    playerEngine::preDelayMixer = preDelayMixer;
    playerEngine::prePolyverbMixer = prePolyverbMixer;

    for (int envIdx = 1; envIdx < envMax; envIdx++)
    {
        envelopePtr[envIdx]->begin(timer);
        envelopePtr[envIdx]->init(&mtProject.instrument[0].envelope[envIdx]);
    }

    for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
    {
        playMemPtr[channel]->init(timer, channel, nChannel);
    }
    fm = &s_freeVoices[nChannel];
    memset(fm, 0, sizeof(*fm));
    fm->rnd = 0x9E3779B9u + nChannel;
    s_trigCounts[nChannel] = 0;
}

AUDIO_COLD_OS uint32_t playerEngine::getEnvelopeWtPosMod()
{
    if ((envelopePtr[envWtPos]->isKeyPressed() == 1) || (envelopePtr[envWtPos]->getPhase() != 0))
    {
        uint32_t localWTPos = mtProject.instrument[currentInstrument_idx].wtBasePos();
        int32_t localWTMod =
          currentEnvelopeModification[envWtPos] *
          mtProject.instrument[currentInstrument_idx].wtWindowCount();

        if ((int)(localWTPos + localWTMod) >
            (int)(mtProject.instrument[currentInstrument_idx].wtWindowCount() - 1))
        {
            localWTPos =
              ((int)(mtProject.instrument[currentInstrument_idx].wtWindowCount() -
                     1) >= 0)
                ? mtProject.instrument[currentInstrument_idx].wtWindowCount() - 1
                : 0;
        }
        else if ((int)(localWTPos + localWTMod) < 0)
        {
            localWTPos = 0;
        }
        else
        {
            localWTPos += localWTMod;
        }

        return localWTPos;
    }
    else
    {
        return mtProject.instrument[currentInstrument_idx].wtBasePos();
    }
}

AUDIO_COLD_OS uint32_t playerEngine::getEnvelopeGranPosMod()
{

    if ((envelopePtr[envGranPos]->isKeyPressed() == 1) ||
        (envelopePtr[envGranPos]->getPhase() != 0))
    {
        uint32_t localGranPos =
          mtProject.instrument[currentInstrument_idx].granular.currentPosition;
        int32_t localGranMod = currentEnvelopeModification[envGranPos] * MAX_16BIT;

        if ((int)(localGranPos + localGranMod) > MAX_16BIT)
        {
            localGranPos = MAX_16BIT;
        }
        else if ((int)(localGranPos + localGranMod) < 0)
        {
            localGranPos = 0;
        }
        else
        {
            localGranPos += localGranMod;
        }

        return localGranPos;
    }
    else
    {
        return mtProject.instrument[currentInstrument_idx].granular.currentPosition;
    }
}

AUDIO_COLD_OS uint32_t playerEngine::getEnvelopeGranLenMod()
{
    uint32_t sampleLen = mtProject.instrument[currentInstrument_idx].sample.length;
    int32_t maxGrainLen = (sampleLen > 0 && sampleLen < MAX_GRANULAR_LENGTH)
                            ? static_cast<int32_t>(sampleLen)
                            : static_cast<int32_t>(MAX_GRANULAR_LENGTH);
    if (maxGrainLen < MIN_GRANULAR_LENGTH)
        maxGrainLen = MIN_GRANULAR_LENGTH;

    int32_t localGranLen =
      (trackControlParameter[(int)controlType::sequencerMode]
                            [(int)parameterList::granularLength] ||
       trackControlParameter[(int)controlType::sequencerMode2]
                            [(int)parameterList::granularLength])
        ? static_cast<int32_t>(currentSeqModValues.granularLength)
        : static_cast<int32_t>(mtProject.instrument[currentInstrument_idx].granular.grainLength);

    if (mtProject.instrument[currentInstrument_idx].isGranLenEnvEnabled() &&
        ((envelopePtr[envGranLen]->isKeyPressed() == 1) ||
         (envelopePtr[envGranLen]->getPhase() != 0)))
    {
        int32_t localGranMod =
          static_cast<int32_t>(currentEnvelopeModification[envGranLen] *
                               (maxGrainLen - MIN_GRANULAR_LENGTH));
        localGranLen += localGranMod;
    }

    return static_cast<uint32_t>(clamp<int32_t>(localGranLen, MIN_GRANULAR_LENGTH, maxGrainLen));
}

void playerEngine::calcLfoBasedEnvelope(envelopeGenerator::strEnv* env,
                                        strInstrument::strEnvBasedLfo* lfo,
                                        uint8_t rate,
                                        uint8_t isAmp,
                                        uint8_t loopMode)
{
    env->loop = loopMode;
    env->enable = 1;
    env->amount = lfo->amount;
    env->sustain = lfo->amount;

    uint8_t envelopeConstrain =
      isAmp ? CONSTRAIN_SPEED_AMP_ENVELOPE : CONSTRAIN_SPEED_OTHER_ENVELOPE;
    if (rate > envelopeConstrain)
        rate = envelopeConstrain;

    float lfoFrequency = (sequencer.getCurrentTempo() / 15.0);

    float periodTime =
      (1000 / lfoFrequency) * (isAmp ? tempoSyncRatesAmp[rate] : tempoSyncRatesOthers[rate]);

    if (loopMode == 3)
    {
        env->attack = periodTime;
        env->decay = periodTime;
        env->delay = 0;
        env->hold = 0;
        env->release = periodTime;
        return;
    }

    if (isAmp && loopMode == 1 && fm != nullptr && ampShapeSetup(env, lfo, periodTime))
        return;

    switch (lfo->shape)
    {
        case lfoShapeReverseSaw:

            env->attack = 0;
            env->decay = periodTime;
            env->delay = 0;
            env->sustain = 0.0f;
            env->hold = 0;
            env->release = 0;

            break;

        case lfoShapeSaw:

            env->attack = periodTime;
            env->decay = 0;
            env->delay = 0;
            env->sustain = 0.0f;
            env->hold = 0;
            env->release = 0;

            break;

        case lfoShapeTriangle:

            env->attack = periodTime / 2;
            env->decay = periodTime / 2;
            ;
            env->delay = 0;
            env->sustain = 0.0f;
            env->hold = 0;
            env->release = 0;

            break;
        case lfoShapeSquare:
            env->attack = 0;
            env->decay = 0;
            env->delay = 0;
            env->sustain = 0.0f;
            env->hold = periodTime / 2;
            env->release = periodTime / 2;
            break;
        case lfoShapeRandom:
            env->attack = 0;
            env->decay = 0;
            env->delay = 0;
            env->sustain = 0.0f;
            env->hold = periodTime;
            env->release = 0;
            break;
    }
}

// Volume LFO shapes that are not the stock loop (instrMods.h, volshapes round). The Amp envelope is the integer kernel of AudioPlayMemory, which
// stays as it is: Once is a plain one shot envelope of the shape (loop 0, sustain 0 ends the voice after the period, a Random Once is a sustain at one
// random level), Exp up and Exp down keep the Saw and Rev Saw loop and freeModsBlock bends the ramp once per block, Drunk is a sustain
// level that freeModsBlock steps once per period. true = env is set up, calcLfoBasedEnvelope returns
AUDIO_CORE_RAM_COLD __attribute__((noinline)) bool playerEngine::ampShapeSetup(envelopeGenerator::strEnv* env, strInstrument::strEnvBasedLfo* lfo, float periodTime)
{
    const uint8_t var = instrmods::var(instrmods::store(), currentInstrument_idx, envAmp);
    const bool once = instrmods::isOnce(lfo->shape, lfo->wtSust);
    if (var == instrmods::kVarExpUp || var == instrmods::kVarExpDown || (var == instrmods::kVarNone && !once))
        return false;   // the stock Saw / Rev Saw loop timing (Exp up and down are bent per block), or a plain looping shape
    constexpr float kOnceRelease = 10.0f;   // ms, a note off in the middle of the period
    env->delay = 0;
    env->attack = 0;
    env->hold = 0;
    env->decay = 0;
    env->release = kOnceRelease;
    env->sustain = 0.0f;
    env->loop = 0;
    if (var == instrmods::kVarDrunk)
    {
        fm->ampPeriod = periodTime;
        fm->ampLevel = fm->ampLevel < 0.02f ? 0.5f : fm->ampLevel;
        env->sustain = fm->ampLevel;
    }
    else if (lfo->shape == lfoShapeRandom)
    {
        fm->rnd = fm->rnd * 1664525u + 1013904223u;
        env->sustain = 0.02f + 0.98f * float(fm->rnd >> 8) * (1.0f / 16777216.0f);
    }
    else if (lfo->shape == lfoShapeTriangle)
    {
        env->attack = periodTime / 2;
        env->decay = periodTime / 2;
    }
    else
        env->hold = periodTime / 2;   // Square: high for half the period, then the sustain 0 ends the voice
    return true;
}

AUDIO_CORE_FLASH bool playerEngine::ampLfoIsRandom(uint8_t instr_idx) const
{
    const strInstrument& in = mtProject.instrument[instr_idx];
    return in.envelope[envAmp].loop == 1 && in.lfo[envAmp].shape == lfoShapeRandom && !instrmods::isOnce(in.lfo[envAmp].shape, in.lfo[envAmp].wtSust) &&
           instrmods::var(instrmods::store(), instr_idx, envAmp) != instrmods::kVarDrunk;
}

// Once per block while the Amp LFO has a bent shape (called from freeModsBlock)
AUDIO_CORE_RAM_COLD __attribute__((noinline)) void playerEngine::ampShapeBlock()
{
    instrmods::Voice& v = *fm;
    if (v.ampVar == instrmods::kVarDrunk)
    {
        v.ampAcc += instrmods::kBlockMs;
        if (v.ampPeriod > 0.0f && v.ampAcc >= v.ampPeriod)
        {
            v.ampAcc = 0.0f;
            v.rnd = v.rnd * 1664525u + 1013904223u;
            float l = instrmods::drunkStep(v.ampLevel < 0.02f ? 0.5f : v.ampLevel, float(v.rnd >> 8) * (1.0f / 16777216.0f), 1.0f);
            v.ampLevel = l < 0.02f ? 0.02f : l;   // 0 would end the voice
            for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
                playMemPtr[channel]->envelopeSustain(v.ampLevel);
        }
        return;
    }
    for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
        playMemPtr[channel]->envelopeCurveBlock(v.ampVar);
}

AUDIO_CORE_FLASH float playerEngine::getRMSValue()
{
    float localVal = -1.0f;
    bool isAvailable = true;
    // a linked pair leader reports its own chain only (the L bus): the R chain is the follower's own RMS, the Mixer draws it in the second slot
    const int channels = pairFollower != nullptr ? 1 : (int)rmsPtr.size();
    for (int channel = 0; channel < channels; channel++)
    {
        isAvailable &= rmsPtr[channel]->available();
    }

    if (isAvailable)
    {
        localVal = 0.0f;
        for (int channel = 0; channel < channels; channel++)
        {
            localVal += rmsPtr[channel]->read();
        }

        localVal /= (float)channels;
    }

    return localVal;
}

AudioVoice* playerEngine::getAudioVoice()
{
    return &audioVoice;
}

void playerEngine::setPassEnvelope(uint8_t state)
{
    for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
    {
        playMemPtr[channel]->envelopeSetPassFlag(state);
    }
    envelopePassFlag = state;
}

//=================================================================================================
// Linked stereo track pairs (core/source/stereoPairs.h)
#ifndef PLATFORM_IMX
AUDIO_COLD_OS void playerEngine::linkChain(playerEngine* follower)
{
    if (follower == nullptr || pairFollower != nullptr || follower->pairLeader != nullptr || timer == nullptr)
        return;
    AudioNoInterrupts();
    noteOffCut();
    follower->noteOffCut();
    voiceStreamManager.dropVoiceRing(nChannel);   // the follower's ring holds the R channel of the leader from now on
    voiceStreamManager.dropVoiceRing(follower->nChannel);
    // the follower's chain becomes channel 1 of this voice: R data (address[1]), start, end and loops copied from chain 0
    AudioPlayMemory* pm = follower->audioVoice.getMemoryPlayer();
    pm->init(timer, 1, nChannel);
    pm->envelopeReleaseNoteOn(RELEASE_NOTE_ON_VAL);
    pm->setSamplePointsSource(playMemPtr[0]);
    playMemPtr.push_back(pm);
    filterPtr.push_back(follower->audioVoice.getFilter());
    bitDepthPtr.push_back(follower->audioVoice.getBitDepth());
    ampPtr.push_back(follower->audioVoice.getAmplifier());
    rmsPtr.push_back(follower->audioVoice.getRMS());
    monoToStereoRPtr = follower->audioVoice.getMonoToStereo();
    pairFollower = follower;
    follower->pairLeader = this;
    // the L chain to the left bus only, the R chain to the right bus only, centre pan, and the send of both at half gain
    monoToStereoPtr->gain(1.0f, MonoToStereo::Channel::left);
    monoToStereoPtr->gain(0.0f, MonoToStereo::Channel::right);
    monoToStereoRPtr->gain(0.0f, MonoToStereo::Channel::left);
    monoToStereoRPtr->gain(1.0f, MonoToStereo::Channel::right);
    preDelayMixer->gain(nChannel, 0.0f);
    preDelayMixer->gain(follower->nChannel, 0.0f);
    prePolyverbMixer->gain(nChannel, 0.0f);
    prePolyverbMixer->gain(follower->nChannel, 0.0f);
    FF_AE_SIDE_PAIR_ZERO(nChannel, follower);
    setRefreshBit(VOLUME_MASK | PANNING_MASK);
    AudioInterrupts();
}

AUDIO_COLD_OS void playerEngine::unlinkChain()
{
    if (pairFollower == nullptr)
        return;
    AudioNoInterrupts();
    playerEngine* follower = pairFollower;
    noteOffCut();
    voiceStreamManager.dropVoiceRing(nChannel);   // the follower's ring is its own again
    voiceStreamManager.dropVoiceRing(follower->nChannel);
    // the follower's chain is its own again: channel 0, its own voice index, its own gains (the next note on of the track sets the rest)
    AudioPlayMemory* pm = playMemPtr[1];
    pm->setSamplePointsSource(nullptr);
    pm->init(timer, 0, follower->nChannel);
    playMemPtr.pop_back();
    filterPtr.pop_back();
    bitDepthPtr.pop_back();
    ampPtr.pop_back();
    rmsPtr.pop_back();
    monoToStereoPtr->gain(1.0f, MonoToStereo::Channel::left);
    monoToStereoPtr->gain(1.0f, MonoToStereo::Channel::right);
    monoToStereoRPtr->gain(1.0f, MonoToStereo::Channel::left);
    monoToStereoRPtr->gain(1.0f, MonoToStereo::Channel::right);
    monoToStereoRPtr = nullptr;
    preDelayMixer->gain(follower->nChannel, 0.0f);
    prePolyverbMixer->gain(follower->nChannel, 0.0f);
    FF_AE_SIDE_PAIR_ZERO(nChannel, follower);
    follower->pairLeader = nullptr;
    pairFollower = nullptr;
    setRefreshBit(VOLUME_MASK | PANNING_MASK);
    follower->setRefreshBit(VOLUME_MASK | PANNING_MASK);
    AudioInterrupts();
}
#else
void playerEngine::linkChain(playerEngine*) {}
void playerEngine::unlinkChain() {}
#endif

AUDIO_COLD_OS void audioEngine::setStereoPairs(uint8_t mask)
{
#ifndef PLATFORM_IMX
    mask &= uint8_t((1u << stereopairs::kPairs) - 1u);
    for (int k = 0; k < stereopairs::kPairs; k++)
    {
        playerEngine& leader = instrumentPlayer[2 * k];
        const bool want = ((mask >> k) & 1u) != 0;
        if (want && leader.pairFollower == nullptr)
            leader.linkChain(&instrumentPlayer[2 * k + 1]);
        else if (!want && leader.pairFollower != nullptr)
            leader.unlinkChain();
    }
    uint8_t now = 0;
    for (int k = 0; k < stereopairs::kPairs; k++)
        now |= uint8_t((instrumentPlayer[2 * k].pairFollower != nullptr ? 1u : 0u) << k);
    stereopairs::g_mask = now;
    trackeq::refreshSources(now);   // the follower voice of a linked pair runs the leader track's EQ
#ifdef FW_STEREO_SENDS
    delay->setStereoIn(now != 0);
    refreshLineInStreamDelaySend(); // the line in side sends follow "a pair is linked"
    refreshLineInStreamReverbSend();
#endif
    stereopairs::mirror(mtProject.values.trackMute);   // a pair is one strip: the second track shows and keeps what the leader has
    stereopairs::mirror(mtProject.values.trackVolume);
#else
    (void)mask;
#endif
}

// gapfill-g12: the send effect step FX (send_fx.h)
namespace sendfx
{
volatile uint8_t g_delayVol = kNone;
volatile uint8_t g_reverbVol = kNone;
namespace
{
uint8_t s_active = 0;   // bit i: FX kFirst + i moved its parameter since the last Stop
float s_size = 0.0f;    // XRS, XRD: kept while a freeze holds the reverb, applied when it lets go
float s_damp = 0.0f;
bool s_freeze = false;
constexpr float kReverbInputGain = 0.1f; // AudioEffectPolyverb's constructor

void applyReverb()
{
    AudioEffectPolyverb* r = engine.getMixerAndFx()->getPolyverb();
    if (s_freeze)
    {
        // the tail circulates with no loss (decay 1.0, no damping) and nothing new goes in
        r->setTime(1.0f);
        r->setDamp(1.0f);
        r->setInputGain(0.0f);
        return;
    }
    r->setTime((s_active & (1u << 2)) ? s_size : mtProject.values.reverb.size);
    r->setDamp(1.0f - ((s_active & (1u << 3)) ? s_damp : mtProject.values.reverb.damp));
    r->setInputGain(kReverbInputGain);
}
} // namespace

uint8_t activeMask() { return s_active; }

void step(uint8_t fx, uint8_t v)
{
    if (fx < kFirst || fx > kLast)
        return;
    const uint8_t bit = uint8_t(1u << (fx - kFirst));
    s_active |= bit;
    AudioEffectShortDelay* d = engine.getMixerAndFx()->getDelay();
    switch (fx - kFirst)
    {
        case 0: // XDT: v sixths of a step at the tempo of this step
        {
            const float tempo = sequencer.getCurrentTempo();
            if (tempo > 0.0f)
                d->setTime(float(v) * (15000.0f / kTicksPerStep) / tempo); // setTime clamps to MAX_SHORT_DELAY_TIME
            break;
        }
        case 1: d->setFeedback(float(v) / 100.0f); break; // XDF, 0..99 % as the Delay page
        case 2: s_size = float(v) / 100.0f; applyReverb(); break; // XRS, 0..100 % as the Reverb page Size
        case 3: s_damp = float(v) / 100.0f; applyReverb(); break; // XRD, 0..100 % Damping
        case 4: s_freeze = v != 0; applyReverb(); break; // XRZ, 0 lets go, 1 holds the tail
        case 5: engine.getMixerAndFx()->getModFx()->setReturn(mixAmpLogValues[v > 100 ? 100 : v]); break; // VMX
        case 6: g_delayVol = v > 100 ? 100 : v; engine.refreshSendsFromSeq(); break; // VDE
        default: g_reverbVol = v > 100 ? 100 : v; engine.refreshSendsFromSeq(); break; // VRE
    }
}

void clearSeq()
{
    const uint8_t a = s_active;
    if (a == 0)
        return;
    s_active = 0;
    if (a & 0x03)
    {
        engine.setDelayFeedback(mtProject.values.delayFeedback);
        engine.setDelayTime(mtProject.values.delayTime);
        engine.setDelayParams(mtProject.values.delayParams); // a synced delay takes its rate back
    }
    if (a & 0x1C)
    {
        s_freeze = false;
        applyReverb();
    }
    if (a & 0x20)
        engine.getMixerAndFx()->getModFx()->setReturn(1.0f);
    if (a & 0x40)
    {
        g_delayVol = kNone;
        engine.refreshDelayVolume();
    }
    if (a & 0x80)
    {
        g_reverbVol = kNone;
        engine.refreshReverbVolume();
    }
}
} // namespace sendfx
