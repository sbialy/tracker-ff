#include "instrMods.h"
#include "ampLogarythmicValues.h"
#include "mtAudioEngine.h"
#include "mtSequencer.h"

using namespace mtAudioEngineConstans;

AUDIO_CORE_RAM void playerEngine::update()
{
    if (pairLeader != nullptr)
        return; // follower of a linked stereo pair: its chain is the leader's channel 1, the leader's update drives it
    if (isBlockedInstrument[currentInstrument_idx])
        return;
    //**************HANDLE UPDATE END RELEASE
    // obsluga tego zdarzenia jako pierwsza zeby zapobiec zawieszaniu nut
    handleUpdateEndReleaseAction();
    //***********************
    //**************HANDLE UPDATE END PLAY DETECT
    handleUpdateEndPlayDetect();
    //***********************
    //**************HANDLE UPDATE ENVELOPE
    // stablicowanie warunkow odswiezenia envelopeow
    bool envelopeCondition[ACTIVE_ENVELOPES];
    envelopeCondition[envAmp] =
      ((mtProject.instrument[currentInstrument_idx].envelope[envAmp].enable == 1) ||
       (trackControlParameter[(int)controlType::sequencerMode][envelopesControlValue[envAmp]]) ||
       (trackControlParameter[(int)controlType::sequencerMode2][envelopesControlValue[envAmp]]) ||
       (trackControlParameter[(int)controlType::performanceMode][envelopesControlValue[envAmp]]));
    envelopeCondition[envCutoff] = (mtProject.instrument[currentInstrument_idx].filterEnable == 1);
    envelopeCondition[envPan] = true;
    envelopeCondition[envWtPos] =
      (mtProject.instrument[currentInstrument_idx].sample.type == mtSampleTypeWavetable) ||
      (mtProject.instrument[currentInstrument_idx].playMode == playModeWavetable) ||
      mtProject.instrument[currentInstrument_idx].isScan() ||
      ((mtProject.instrument[currentInstrument_idx].sample.type == mtSampleTypeWaveFile) &&
       (mtProject.instrument[currentInstrument_idx].playMode == playModeGranular));
    envelopeCondition[envGranPos] =
      ((mtProject.instrument[currentInstrument_idx].sample.type == mtSampleTypeWaveFile) &&
       (mtProject.instrument[currentInstrument_idx].playMode == playModeGranular));
    envelopeCondition[envFinetune] = true;
    //*******
    for (uint8_t i = envAmp; i < ACTIVE_ENVELOPES; i++)
    {
        handleUpdateEnvelope(i, envelopeCondition[i]);
    }
    //***********************
    if (fm != nullptr && fm->active)
        freeModsBlock();   // G10 free slots (cold): before the refresh handlers, which then see the new sums
    //**************HANDLE UPDATE REFRESH PARAMS
    if (refreshRegister)
    {
        // Jako pierwsza obsluga parametrow sterowanych z envelope
        handleUpdateRefreshCutoff();
        handleUpdateRefreshPanning();
        handleUpdateRefreshGranPos();
        handleUpdateRefreshWtPos();
        handleUpdateRefreshFinetune();
        //**********
        handleUpdateRefreshLP1();
        handleUpdateRefreshLP2();
        handleUpdateRefreshTune();
        handleUpdateRefreshVolume();
        handleUpdateRefreshResonance();
        handleUpdateRefreshDelay();
        handleUpdateRefreshReverb();
        handleUpdateRefreshOverdrive();
        handleUpdateRefreshBitDepth();
        handleUpdateRefreshGranLen();
        handleUpdateRefreshGranWave();
        handleUpdateRefreshGranLoop();
        handleUpdateRefreshAmpLFO();
        handleUpdateRefreshCutoffLFO();
        handleUpdateRefreshWtPosLFO();
        handleUpdateRefreshGranPosLFO();
        handleUpdateRefreshPanningLFO();
        handleUpdateRefreshFinetuneLFO();
    }
    //***********************
}
inline void playerEngine::handleUpdateEndPlayDetect()
{
    currentPlayState = playMemPtr[0]->isPlaying();
    if (currentPlayState == 0 && lastPlayState == 1)
    {
        //		playMemPtr->envelopeNoteOff();
        interfacePlayingEndFlag = 1;
        if (isTrackDisplayed)
            onEndDisplay = true;
    }
    lastPlayState = currentPlayState;
}

inline void playerEngine::handleUpdateEnvelope(uint8_t type, bool enableCondition)
{
    if (enableCondition)
    {
        if (type == envAmp)
        {
            uint8_t curAmpLoop = mtProject.instrument[currentInstrument_idx].envelope[envAmp].loop;
            if ((curAmpLoop == 1 || curAmpLoop == 3) ||
                (trackControlParameter[(int)controlType::sequencerMode]
                                      [(int)parameterList::lfoAmp]) ||
                (trackControlParameter[(int)controlType::sequencerMode2]
                                      [(int)parameterList::lfoAmp]) ||
                (trackControlParameter[(int)controlType::performanceMode]
                                      [(int)parameterList::lfoAmp]))
            {
                if (playMemPtr[0]->envelopeGetState() != 0)
                {
                    if (sequencer.getSeqState())
                    {
                        currentSeqTempo = sequencer.getCurrentTempo();

                        if (currentSeqTempo != lastSeqTempo)
                        {
                            uint8_t mostSignificantLFORate =
                              mtProject.instrument[currentInstrument_idx].lfo[envAmp].speed;
                            if (trackControlParameter[(int)controlType::performanceMode]
                                                     [(int)parameterList::lfoAmp])
                            {
                                mostSignificantLFORate = currentPerformanceValues.lfoAmpRate;
                            }
                            else if ((trackControlParameter[(int)controlType::sequencerMode2]
                                                           [(int)parameterList::lfoAmp]) ||
                                     (trackControlParameter[(int)controlType::performanceMode]
                                                           [(int)parameterList::lfoAmp]))
                            {
                                mostSignificantLFORate = currentSeqModValues.lfoAmpRate;
                            }
                            uint8_t targetLoop = (curAmpLoop == 3) ? 3 : 1;
                            calcLfoBasedEnvelope(
                              &lfoBasedEnvelope[envAmp],
                              &mtProject.instrument[currentInstrument_idx].lfo[envAmp],
                              mostSignificantLFORate,
                              1,
                              targetLoop);
                            initEnvelopesParameters(envAmp, &lfoBasedEnvelope[envAmp]);
                        }

                        lastSeqTempo = currentSeqTempo;
                    }
                }
            }
        }
        else
        {
            if ((mtProject.instrument[currentInstrument_idx].isEnvEnabled(type)) ||
                (trackControlParameter[(int)controlType::sequencerMode]
                                      [envelopesControlValue[type]]) ||
                (trackControlParameter[(int)controlType::sequencerMode2]
                                      [envelopesControlValue[type]]) ||
                (trackControlParameter[(int)controlType::performanceMode]
                                      [envelopesControlValue[type]]))
            {
                bool isActiveEnvelope = ((envelopePtr[type]->isKeyPressed() == 1) ||
                                         (envelopePtr[type]->getPhase() != 0));

                uint8_t curLoop = mtProject.instrument[currentInstrument_idx].envelope[type].loop;
                if ((curLoop == 1 || curLoop == 3) ||
                    (trackControlParameter[(int)controlType::sequencerMode]
                                          [envelopesControlValue[type]]) ||
                    (trackControlParameter[(int)controlType::sequencerMode2]
                                          [envelopesControlValue[type]]) ||
                    (trackControlParameter[(int)controlType::performanceMode]
                                          [envelopesControlValue[type]]))
                {
                    if (isActiveEnvelope)
                    {
                        if (sequencer.getSeqState())
                        {
                            envelopePtr[type]->syncTrackerSeq(sequencer.getSeqTimer(),
                                                              sequencer.getCurrentTempo());
                            envelopePtr[type]->setSync(1);
                        }
                        else
                        {
                            envelopePtr[type]->setSync(0);
                        }
                    }
                }
                else
                {
                    envelopePtr[type]->setSync(0);
                }
                if (isActiveEnvelope)
                {
                    currentEnvelopeModification[type] = envelopePtr[type]->getOut();
                    if (type == envGranLen &&
                        mtProject.instrument[currentInstrument_idx].playMode == playModeGranular)
                    {
                        refreshRegister |= GRANULAR_LEN_SEND_MASK;
                    }
                    else
                    {
                        refreshRegister |= envTargetRefreshMask[type];
                    }
                }
            }
        }
    }
}

inline void playerEngine::handleUpdateEndReleaseAction()
{
    if (playMemPtr[0]->envelopeEndRelease())
    {
        for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
        {
            playMemPtr[channel]->envelopeClearEndReleaseFlag();
        }
        interfaceEndReleaseFlag = 1;
        if (isTrackDisplayed)
            onEndDisplay = true;
        //		playMemPtr->stop();
        for (uint8_t i = envPan; i < ACTIVE_ENVELOPES; i++)
        {
            uint8_t curLoop = mtProject.instrument[currentInstrument_idx].envelope[i].loop;
            if ((mtProject.instrument[currentInstrument_idx].isEnvEnabled(i) &&
                 (curLoop == 1 || curLoop == 3)) ||
                (trackControlParameter[(int)controlType::sequencerMode]
                                      [envelopesControlValue[i]]) ||
                (trackControlParameter[(int)controlType::sequencerMode2]
                                      [envelopesControlValue[i]]) ||
                (trackControlParameter[(int)controlType::performanceMode]
                                      [envelopesControlValue[i]]))
            {
                currentEnvelopeModification[i] = 0;
                envelopePtr[i]->stop();
            }
        }
    }
}

inline void playerEngine::handleUpdateRefreshLP1()
{
    if (refreshRegister & LP1_MASK)
    {
        refreshRegister &= (~LP1_MASK);
        modLP1(mtProject.instrument[currentInstrument_idx].loopPoint1);
    }
}
inline void playerEngine::handleUpdateRefreshLP2()
{
    if (refreshRegister & LP2_MASK)
    {
        refreshRegister &= (~LP2_MASK);
        modLP2(mtProject.instrument[currentInstrument_idx].loopPoint2);
    }
}
inline void playerEngine::handleUpdateRefreshFinetune()
{
    if (refreshRegister & FINETUNE_MASK)
    {
        refreshRegister &= (~FINETUNE_MASK);

        if (!isActiveEnvelope(envFinetune))
        {
            currentEnvelopeModification[envFinetune] = 0;
        }

        int32_t localFinetuneMod =
          (currentEnvelopeModification[envFinetune] + trackMod[instrmods::kFine]) * MAX_INSTRUMENT_FINETUNE;

        int16_t localFinetune = 0;

        if (trackControlParameter[(int)controlType::sequencerMode][(int)parameterList::fineTune] ||
            trackControlParameter[(int)controlType::sequencerMode2][(int)parameterList::fineTune])
        {
            localFinetune = currentSeqModValues.fineTune;
        }
        else
        {
            localFinetune = mtProject.instrument[currentInstrument_idx].fineTune;
        }

        if ((int)(localFinetune + localFinetuneMod) < MIN_INSTRUMENT_FINETUNE)
            localFinetune = MIN_INSTRUMENT_FINETUNE;
        else if ((int)(localFinetune + localFinetuneMod) >= MAX_INSTRUMENT_FINETUNE)
            localFinetune = MAX_INSTRUMENT_FINETUNE;
        else
            localFinetune += localFinetuneMod;

        for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
        {
            playMemPtr[channel]->setForcedFineTune(localFinetune);
        }

        modFineTune(localFinetune);
    }
}
inline void playerEngine::handleUpdateRefreshTune()
{
    if (refreshRegister & TUNE_MASK)
    {
        refreshRegister &= (~TUNE_MASK);

        int8_t localTune;
        if (trackControlParameter[(int)controlType::performanceMode]
                                 [(int)parameterList::tune])
        {
            localTune = currentPerformanceValues.tune;
        }
        else if (trackControlParameter[(int)controlType::sequencerMode]
                                      [(int)parameterList::tune] ||
                 trackControlParameter[(int)controlType::sequencerMode2]
                                      [(int)parameterList::tune])
        {
            localTune = currentSeqModValues.tune;
        }
        else
        {
            localTune = mtProject.instrument[currentInstrument_idx].tune;
        }

        modTune(localTune);

        for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
        {
            playMemPtr[channel]->setForcedTune(localTune);
        }
    }
}
inline void playerEngine::handleUpdateRefreshVolume()
{
    if (refreshRegister & VOLUME_MASK)
    {
        refreshRegister &= (~VOLUME_MASK);

        uint8_t volume = getMostSignificantVolume();
        float localAmount = getMostSignificantAmount();

        float gain = ampLogValues[volume] * localAmount;
        if (tableVol != 100)
            gain *= float(tableVol) * 0.01f; // a table row's V (only when a table changed it: the stock product stays bit exact)
        modVolume(gain);
    }
}
inline void playerEngine::handleUpdateRefreshPanning()
{
    if (refreshRegister & PANNING_MASK)
    {
        refreshRegister &= (~PANNING_MASK);

        if (!isActiveEnvelope(envPan))
        {
            currentEnvelopeModification[envPan] = 0;
        }

        int32_t localPanningMod = (currentEnvelopeModification[envPan] + trackMod[instrmods::kPan]) * PANNING_MAX;

        int16_t localPanning = 0;

        if (trackControlParameter[(int)controlType::sequencerMode][(int)parameterList::panning] ||
            trackControlParameter[(int)controlType::sequencerMode2][(int)parameterList::panning])
        {
            localPanning = currentSeqModValues.panning;
        }
        else
        {
            localPanning = mtProject.instrument[currentInstrument_idx].panning;
        }

        if (trackControlParameter[(int)controlType::performanceMode][(int)parameterList::panning])
        {
            localPanning = (int16_t)clamp<int>(
              (int)localPanning + (int)performanceMod.panning, (int)PANNING_MIN, (int)PANNING_MAX);
        }

        localPanning = (int16_t)clamp<int>(
          (int)localPanning + (int)localPanningMod, (int)PANNING_MIN, (int)PANNING_MAX);

        modPanning(localPanning);
    }
}
inline void playerEngine::handleUpdateRefreshCutoff()
{
    if (refreshRegister & CUTOFF_MASK)
    {
        refreshRegister &= (~CUTOFF_MASK);

        if (!isActiveEnvelope(envCutoff))
        {
            currentEnvelopeModification[envCutoff] = 0;
        }

        float localCutoff = 0.0f;

        if (trackControlParameter[(int)controlType::performanceMode]
                                 [(int)parameterList::filterCutoff])
        {
            localCutoff = currentPerformanceValues.filterCutoff;
        }
        else if (trackControlParameter[(int)controlType::sequencerMode]
                                      [(int)parameterList::filterCutoff] ||
                 trackControlParameter[(int)controlType::sequencerMode2]
                                      [(int)parameterList::filterCutoff])
        {
            localCutoff = currentSeqModValues.filterCutoff;
        }
        else
        {
            localCutoff = mtProject.instrument[currentInstrument_idx].cutOff;
        }

        const float cutoffMod = currentEnvelopeModification[envCutoff] + trackMod[instrmods::kCut];
        if (localCutoff + cutoffMod < 0.0f)
            localCutoff = 0.0f;
        else if (localCutoff + cutoffMod > 1.0f)
            localCutoff = 1.0f;
        else
            localCutoff += cutoffMod;

        modCutoff(localCutoff);
    }
}
inline void playerEngine::handleUpdateRefreshResonance()
{
    if (refreshRegister & RESONANCE_MASK)
    {
        refreshRegister &= (~RESONANCE_MASK);
        modResonance(mtProject.instrument[currentInstrument_idx].resonance);
    }
}
void playerEngine::handleUpdateRefreshDelay()
{
    if (refreshRegister & DELAY_SEND_MASK)
    {
        refreshRegister &= (~DELAY_SEND_MASK);

        uint8_t localDelaySend = 0;

        if (trackControlParameter[(int)controlType::sequencerMode][(int)parameterList::delaySend] ||
            trackControlParameter[(int)controlType::sequencerMode2][(int)parameterList::delaySend])
        {
            localDelaySend = currentSeqModValues.delaySend;
        }
        else
        {
            localDelaySend = mtProject.instrument[currentInstrument_idx].delaySend;
        }

        if (trackControlParameter[(int)controlType::performanceMode][(int)parameterList::delaySend])
        {
            localDelaySend = clamp<int>(
              (int)localDelaySend + (int)performanceMod.delaySend, (int)SEND_MIN, (int)SEND_MAX);
        }

        if (fm != nullptr && (fm->touched & (1u << instrmods::kDDelay)))
            localDelaySend = uint8_t(clamp<int>((int)localDelaySend + int(fm->sum[instrmods::kDDelay - 1] * SEND_MAX), (int)SEND_MIN, (int)SEND_MAX));

        if (((muteState == MUTE_DISABLE) && (onlyDelayMuteState == MUTE_DISABLE)) ||
            ((engine.forceDelaySend == 1) && !mtProject.values.trackMute[nChannel]))
        {
            modDelaySend(localDelaySend);
        }
        else
        {
            modDelaySend(AMP_MUTED);
        }
    }
}

void playerEngine::handleUpdateRefreshReverb()
{
    if (refreshRegister & REVERB_SEND_MASK)
    {
        refreshRegister &= (~REVERB_SEND_MASK);

        uint8_t localReverbSend = 0;

        if (trackControlParameter[(int)controlType::sequencerMode]
                                 [(int)parameterList::reverbSend] ||
            trackControlParameter[(int)controlType::sequencerMode2][(int)parameterList::reverbSend])
        {
            localReverbSend = currentSeqModValues.reverbSend;
        }
        else
        {
            localReverbSend = mtProject.instrument[currentInstrument_idx].reverbSend;
        }

        if (trackControlParameter[(int)controlType::performanceMode]
                                 [(int)parameterList::reverbSend])
        {
            localReverbSend = clamp<int>(
              (int)localReverbSend + (int)performanceMod.reverbSend, (int)SEND_MIN, (int)SEND_MAX);
        }

        if (fm != nullptr && (fm->touched & (1u << instrmods::kDReverb)))
            localReverbSend = uint8_t(clamp<int>((int)localReverbSend + int(fm->sum[instrmods::kDReverb - 1] * SEND_MAX), (int)SEND_MIN, (int)SEND_MAX));

        if (((muteState == 0) && (onlyReverbMuteState == 0)) ||
            ((engine.forceReverbSend == 1) && !mtProject.values.trackMute[nChannel]))
        {
            modReverbSend(localReverbSend);
        }
        else
        {
            modReverbSend(AMP_MUTED);
        }
    }
}

inline void playerEngine::handleUpdateRefreshOverdrive()
{
    if (refreshRegister & OVERDRIVE_MASK)
    {
        uint8_t overdrive;
        refreshRegister &= (~OVERDRIVE_MASK);

        if (trackControlParameter[(int)controlType::performanceMode][(int)parameterList::overdrive])
        {
            overdrive = currentPerformanceValues.overdrive;
        }
        else if (trackControlParameter[(int)controlType::sequencerMode]
                                      [(int)parameterList::overdrive] ||
                 trackControlParameter[(int)controlType::sequencerMode2]
                                      [(int)parameterList::overdrive])
        {
            overdrive = currentSeqModValues.overdrive;
        }
        else
        {
            overdrive = mtProject.instrument[currentInstrument_idx].overdrive;
        }

        modOverdrive(overdrive);
    }
}

inline void playerEngine::handleUpdateRefreshBitDepth()
{
    if (refreshRegister & BIT_DEPTH_MASK)
    {
        uint8_t bitDepth;
        refreshRegister &= (~BIT_DEPTH_MASK);

        if (trackControlParameter[(int)controlType::performanceMode][(int)parameterList::bitDepth])
        {
            bitDepth = currentPerformanceValues.bitDepth;
        }
        else if (trackControlParameter[(int)controlType::sequencerMode]
                                      [(int)parameterList::bitDepth] ||
                 trackControlParameter[(int)controlType::sequencerMode2]
                                      [(int)parameterList::bitDepth])
        {
            bitDepth = currentSeqModValues.bitDepth;
        }
        else
        {
            bitDepth = mtProject.instrument[currentInstrument_idx].bitDepth;
        }

        modBitDepth(bitDepth);
    }
}

inline void playerEngine::handleUpdateRefreshWtPos()
{
    if (refreshRegister & WT_POS_SEND_MASK)
    {
        refreshRegister &= (~WT_POS_SEND_MASK);
        if ((!mtProject.instrument[currentInstrument_idx].isWtPosEnvEnabled()) &&
            (!trackControlParameter[(int)controlType::sequencerMode]
                                   [(int)parameterList::lfoWavetablePosition]) &&
            (!trackControlParameter[(int)controlType::sequencerMode2]
                                   [(int)parameterList::lfoWavetablePosition]) &&
            (!trackControlParameter[(int)controlType::performanceMode]
                                   [(int)parameterList::lfoWavetablePosition]))
        {
            currentEnvelopeModification[envWtPos] = 0;
        }

        int32_t localWtPosisionMod =
          (currentEnvelopeModification[envWtPos] + trackMod[instrmods::kPos]) *
          mtProject.instrument[currentInstrument_idx].wtWindowCount();
        uint32_t localWtPos = 0;

        if (trackControlParameter[(int)controlType::performanceMode]
                                 [(int)parameterList::wavetablePosition])
        {
            localWtPos = currentPerformanceValues.wavetablePosition;
        }
        else if (trackControlParameter[(int)controlType::sequencerMode]
                                      [(int)parameterList::wavetablePosition] ||
                 trackControlParameter[(int)controlType::sequencerMode2]
                                      [(int)parameterList::wavetablePosition])
        {
            localWtPos = currentSeqModValues.wavetablePosition;
        }
        else
        {
            localWtPos = mtProject.instrument[currentInstrument_idx].wtBasePos();
        }

        if ((int)(localWtPos + localWtPosisionMod) < 0)
        {
            localWtPos = 0;
        }
        else if ((int)(localWtPos + localWtPosisionMod) >
                 (int)(mtProject.instrument[currentInstrument_idx].wtWindowCount() -
                       1))
        {
            localWtPos =
              mtProject.instrument[currentInstrument_idx].wtWindowCount() - 1;
        }
        else
            localWtPos += localWtPosisionMod;

        for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
        {
            playMemPtr[channel]->setWavetableWindow(localWtPos);
            playMemPtr[channel]->setForcedWavetableWindow(localWtPos);
        }
    }
}
inline void playerEngine::handleUpdateRefreshGranPos()
{
    if (refreshRegister & GRANULAR_POS_SEND_MASK)
    {
        refreshRegister &= (~GRANULAR_POS_SEND_MASK);
        if ((!mtProject.instrument[currentInstrument_idx].envelope[envGranPos].enable) &&
            (!trackControlParameter[(int)controlType::sequencerMode]
                                   [(int)parameterList::lfoGranularPosition]) &&
            (!trackControlParameter[(int)controlType::sequencerMode2]
                                   [(int)parameterList::lfoGranularPosition]) &&
            (!trackControlParameter[(int)controlType::sequencerMode2]
                                   [(int)parameterList::lfoGranularPosition]))
        {
            currentEnvelopeModification[envGranPos] = 0;
        }

        int32_t localGranPosisionMod = (currentEnvelopeModification[envGranPos] + trackMod[instrmods::kPos]) * MAX_16BIT;

        uint16_t localGranPosition = 0;
        if (trackControlParameter[(int)controlType::performanceMode]
                                 [(int)parameterList::granularPosition])
        {
            localGranPosition = currentPerformanceValues.granularPosition;
        }
        else if (trackControlParameter[(int)controlType::sequencerMode]
                                      [(int)parameterList::granularPosition] ||
                 trackControlParameter[(int)controlType::sequencerMode2]
                                      [(int)parameterList::granularPosition])
        {
            localGranPosition = currentSeqModValues.granularPosition;
        }
        else
        {
            localGranPosition =
              mtProject.instrument[currentInstrument_idx].granular.currentPosition;
        }

        if ((int)(localGranPosition + localGranPosisionMod) < 0)
            localGranPosition = 0;
        else if ((int)(localGranPosition + localGranPosisionMod) >= MAX_16BIT)
            localGranPosition = MAX_16BIT;
        else
            localGranPosition += localGranPosisionMod;

        modGranularPosition(localGranPosition);
    }
}
inline void playerEngine::handleUpdateRefreshGranLen()
{
    if (refreshRegister & GRANULAR_LEN_SEND_MASK)
    {
        refreshRegister &= (~GRANULAR_LEN_SEND_MASK);
        if (!mtProject.instrument[currentInstrument_idx].isGranLenEnvEnabled())
        {
            currentEnvelopeModification[envGranLen] = 0;
        }

        uint32_t sampleLen = mtProject.instrument[currentInstrument_idx].sample.length;
        int32_t maxGrainLen = (sampleLen > 0 && sampleLen < MAX_GRANULAR_LENGTH)
                                ? static_cast<int32_t>(sampleLen)
                                : static_cast<int32_t>(MAX_GRANULAR_LENGTH);
        if (maxGrainLen < MIN_GRANULAR_LENGTH)
            maxGrainLen = MIN_GRANULAR_LENGTH;

        int32_t localGranLenMod =
          static_cast<int32_t>(currentEnvelopeModification[envGranLen] *
                               (maxGrainLen - MIN_GRANULAR_LENGTH));

        int32_t localGranLength = 0;
        if (trackControlParameter[(int)controlType::sequencerMode]
                                 [(int)parameterList::granularLength] ||
            trackControlParameter[(int)controlType::sequencerMode2]
                                 [(int)parameterList::granularLength])
        {
            localGranLength = currentSeqModValues.granularLength;
        }
        else
        {
            localGranLength =
              mtProject.instrument[currentInstrument_idx].granular.grainLength;
        }

        localGranLength = clamp<int32_t>(
          localGranLength + localGranLenMod, MIN_GRANULAR_LENGTH, maxGrainLen);

        modGranularGrainLength(static_cast<uint16_t>(localGranLength));
    }
}
inline void playerEngine::handleUpdateRefreshGranWave()
{
    if (refreshRegister & GRANULAR_WAVE_SEND_MASK)
    {
        refreshRegister &= (~GRANULAR_WAVE_SEND_MASK);
        for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
        {
            playMemPtr[channel]->setGranularWave(
              mtProject.instrument[currentInstrument_idx].granular.shape);
        }
    }
}
inline void playerEngine::handleUpdateRefreshGranLoop()
{
    if (refreshRegister & GRANULAR_LOOP_SEND_MASK)
    {
        refreshRegister &= (~GRANULAR_LOOP_SEND_MASK);
        for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
        {
            playMemPtr[channel]->setGranularLoopMode(
              mtProject.instrument[currentInstrument_idx].granular.type);
        }
    }
}
inline void playerEngine::handleUpdateRefreshAmpLFO()
{
    if (refreshRegister & LFO_AMP_SEND_MASK)
    {
        refreshRegister &= (~LFO_AMP_SEND_MASK);

        if ((mtProject.instrument[currentInstrument_idx].envelope[envAmp].enable) &&
            (!trackControlParameter[(int)controlType::sequencerMode][(int)parameterList::lfoAmp]) &&
            (!trackControlParameter[(int)controlType::sequencerMode2]
                                   [(int)parameterList::lfoAmp]) &&
            (!trackControlParameter[(int)controlType::performanceMode][(int)parameterList::lfoAmp]))
        {
            uint8_t curAmpLoop = mtProject.instrument[currentInstrument_idx].envelope[envAmp].loop;
            if (curAmpLoop == 1 || curAmpLoop == 3)
            {
                calcLfoBasedEnvelope(&lfoBasedEnvelope[envAmp],
                                     &mtProject.instrument[currentInstrument_idx].lfo[envAmp],
                                     mtProject.instrument[currentInstrument_idx].lfo[envAmp].speed,
                                     1,
                                     curAmpLoop);
                initEnvelopesParameters(envAmp, &lfoBasedEnvelope[envAmp]);
                if (currentInstrument_idx == mtProject.values.lastUsedInstrument)
                {
                    setSyncParamsLFO(envAmp);
                }
                bool isRandom = (curAmpLoop == 1) && ampLfoIsRandom(currentInstrument_idx);

                const uint32_t ampPairSeed = (isRandom && pairFollower != nullptr) ? (timer->micros() | 1u) : 0u;
                for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
                {
                    playMemPtr[channel]->envelopeSetIsRandom(isRandom);
                    playMemPtr[channel]->envelopeSetPairSeed(ampPairSeed);
                }
            }
            else
            {
                initEnvelopesParameters(envAmp, &mtProject.instrument[currentInstrument_idx].envelope[envAmp]);
                for (int channel = 0; channel < (int)playMemPtr.size(); channel++)
                {
                    playMemPtr[channel]->envelopeSetIsRandom(false);
                }
            }
        }
    }
}
inline void playerEngine::handleUpdateRefreshCutoffLFO()
{
    if (refreshRegister & LFO_FILTER_SEND_MASK)
    {
        refreshRegister &= (~LFO_FILTER_SEND_MASK);

        if (mtProject.instrument[currentInstrument_idx].filterEnable)
        {
            if ((mtProject.instrument[currentInstrument_idx].envelope[envCutoff].enable) &&
                (!trackControlParameter[(int)controlType::sequencerMode]
                                       [(int)parameterList::lfoCutoff]) &&
                (!trackControlParameter[(int)controlType::sequencerMode2]
                                       [(int)parameterList::lfoCutoff]) &&
                (!trackControlParameter[(int)controlType::performanceMode]
                                       [(int)parameterList::lfoCutoff]))
            {
                uint8_t curCutoffLoop = mtProject.instrument[currentInstrument_idx].envelope[envCutoff].loop;
                if (curCutoffLoop == 1 || curCutoffLoop == 3)
                {
                    calcLfoBasedEnvelope(
                      &lfoBasedEnvelope[envCutoff],
                      &mtProject.instrument[currentInstrument_idx].lfo[envCutoff],
                      mtProject.instrument[currentInstrument_idx].lfo[envCutoff].speed,
                      0,
                      curCutoffLoop);
                    initEnvelopesParameters(envCutoff, &lfoBasedEnvelope[envCutoff]);
                    if (currentInstrument_idx == mtProject.values.lastUsedInstrument)
                    {
                        setSyncParamsLFO(envCutoff);
                    }

                    bool isRandom = (curCutoffLoop == 1) &&
                      (mtProject.instrument[currentInstrument_idx].lfo[envCutoff].shape ==
                       lfoShapeRandom);
                    envelopePtr[envCutoff]->setIsRandom(isRandom);
                    envelopePtr[envCutoff]->setLfoVariant(instrmods::var(instrmods::store(), currentInstrument_idx, envCutoff));
                }
                else
                {
                    initEnvelopesParameters(
                      envCutoff, &mtProject.instrument[currentInstrument_idx].envelope[envCutoff]);
                    envelopePtr[envCutoff]->setIsRandom(false);
                }
            }
        }
    }
}
inline void playerEngine::handleUpdateRefreshWtPosLFO()
{
    if (refreshRegister & LFO_WT_POS_SEND_MASK)
    {
        refreshRegister &= (~LFO_WT_POS_SEND_MASK);

        const bool isGranular =
          (mtProject.instrument[currentInstrument_idx].sample.type == mtSampleTypeWaveFile) &&
          (mtProject.instrument[currentInstrument_idx].playMode == playModeGranular);
        const bool isWavetable =
          (mtProject.instrument[currentInstrument_idx].sample.type == mtSampleTypeWavetable) ||
          (mtProject.instrument[currentInstrument_idx].playMode == playModeWavetable) ||
          mtProject.instrument[currentInstrument_idx].isScan();

        if (isWavetable || isGranular)
        {
            if ((mtProject.instrument[currentInstrument_idx].isEnvEnabled(envWtPos)) &&
                (!trackControlParameter[(int)controlType::sequencerMode]
                                       [(int)parameterList::lfoWavetablePosition]) &&
                (!trackControlParameter[(int)controlType::sequencerMode2]
                                       [(int)parameterList::lfoWavetablePosition]) &&
                (!trackControlParameter[(int)controlType::performanceMode]
                                       [(int)parameterList::lfoWavetablePosition]))
            {
                uint8_t curWtLoop = mtProject.instrument[currentInstrument_idx].envelope[envWtPos].loop;
                if (curWtLoop == 1 || curWtLoop == 3)
                {
                    calcLfoBasedEnvelope(
                      &lfoBasedEnvelope[envWtPos],
                      &mtProject.instrument[currentInstrument_idx].lfo[envWtPos],
                      mtProject.instrument[currentInstrument_idx].lfo[envWtPos].speed,
                      0,
                      curWtLoop);
                    initEnvelopesParameters(envWtPos, &lfoBasedEnvelope[envWtPos]);
                    if (currentInstrument_idx == mtProject.values.lastUsedInstrument)
                    {
                        setSyncParamsLFO(envWtPos);
                    }

                    bool isRandom = (curWtLoop == 1) &&
                      (mtProject.instrument[currentInstrument_idx].lfo[envWtPos].shape ==
                       lfoShapeRandom);
                    envelopePtr[envWtPos]->setIsRandom(isRandom);
                    envelopePtr[envWtPos]->setLfoVariant(instrmods::var(instrmods::store(), currentInstrument_idx, envWtPos));
                }
                else
                {
                    initEnvelopesParameters(
                      envWtPos, &mtProject.instrument[currentInstrument_idx].envelope[envWtPos]);
                    envelopePtr[envWtPos]->setIsRandom(false);
                }
            }
            else if (isGranular)
            {
                currentEnvelopeModification[envGranLen] = 0;
                refreshRegister |= GRANULAR_LEN_SEND_MASK;
            }
            else if (isWavetable)
            {
                currentEnvelopeModification[envWtPos] = 0;
                refreshRegister |= WT_POS_SEND_MASK;
            }
        }
    }
}
inline void playerEngine::handleUpdateRefreshGranPosLFO()
{
    if (refreshRegister & LFO_GRAN_POS_SEND_MASK)
    {
        refreshRegister &= (~LFO_GRAN_POS_SEND_MASK);
        if ((mtProject.instrument[currentInstrument_idx].sample.type == mtSampleTypeWaveFile) &&
            (mtProject.instrument[currentInstrument_idx].playMode == playModeGranular))
        {
            if ((mtProject.instrument[currentInstrument_idx].envelope[envGranPos].enable) &&
                (!trackControlParameter[(int)controlType::sequencerMode]
                                       [(int)parameterList::lfoGranularPosition]) &&
                (!trackControlParameter[(int)controlType::sequencerMode2]
                                       [(int)parameterList::lfoGranularPosition]) &&
                (!trackControlParameter[(int)controlType::performanceMode]
                                       [(int)parameterList::lfoGranularPosition]))
            {
                uint8_t curGranLoop = mtProject.instrument[currentInstrument_idx].envelope[envGranPos].loop;
                if (curGranLoop == 1 || curGranLoop == 3)
                {
                    calcLfoBasedEnvelope(
                      &lfoBasedEnvelope[envGranPos],
                      &mtProject.instrument[currentInstrument_idx].lfo[envGranPos],
                      mtProject.instrument[currentInstrument_idx].lfo[envGranPos].speed,
                      0,
                      curGranLoop);
                    initEnvelopesParameters(envGranPos, &lfoBasedEnvelope[envGranPos]);
                    if (currentInstrument_idx == mtProject.values.lastUsedInstrument)
                    {
                        setSyncParamsLFO(envGranPos);
                    }

                    bool isRandom = (curGranLoop == 1) &&
                      (mtProject.instrument[currentInstrument_idx].lfo[envGranPos].shape ==
                       lfoShapeRandom);
                    envelopePtr[envGranPos]->setIsRandom(isRandom);
                    envelopePtr[envGranPos]->setLfoVariant(instrmods::var(instrmods::store(), currentInstrument_idx, envGranPos));
                }
                else
                {
                    initEnvelopesParameters(
                      envGranPos,
                      &mtProject.instrument[currentInstrument_idx].envelope[envGranPos]);
                    envelopePtr[envGranPos]->setIsRandom(false);
                }
            }
        }
    }
}
inline void playerEngine::handleUpdateRefreshPanningLFO()
{
    if (refreshRegister & LFO_PANNING_SEND_MASK)
    {
        refreshRegister &= (~LFO_PANNING_SEND_MASK);

        if ((mtProject.instrument[currentInstrument_idx].envelope[envPan].enable) &&
            (!trackControlParameter[(int)controlType::sequencerMode]
                                   [(int)parameterList::lfoPanning]) &&
            (!trackControlParameter[(int)controlType::sequencerMode2]
                                   [(int)parameterList::lfoPanning]) &&
            (!trackControlParameter[(int)controlType::performanceMode]
                                   [(int)parameterList::lfoPanning]))
        {
            uint8_t curPanLoop = mtProject.instrument[currentInstrument_idx].envelope[envPan].loop;
            if (curPanLoop == 1 || curPanLoop == 3)
            {
                calcLfoBasedEnvelope(&lfoBasedEnvelope[envPan],
                                     &mtProject.instrument[currentInstrument_idx].lfo[envPan],
                                     mtProject.instrument[currentInstrument_idx].lfo[envPan].speed,
                                     0,
                                     curPanLoop);
                initEnvelopesParameters(envPan, &lfoBasedEnvelope[envPan]);
                if (currentInstrument_idx == mtProject.values.lastUsedInstrument)
                {
                    setSyncParamsLFO(envPan);
                }

                bool isRandom = (curPanLoop == 1) &&
                  (mtProject.instrument[currentInstrument_idx].lfo[envPan].shape == lfoShapeRandom);
                envelopePtr[envPan]->setIsRandom(isRandom);
                envelopePtr[envPan]->setLfoVariant(instrmods::var(instrmods::store(), currentInstrument_idx, envPan));
            }
            else
            {
                initEnvelopesParameters(
                  envPan, &mtProject.instrument[currentInstrument_idx].envelope[envPan]);
                envelopePtr[envPan]->setIsRandom(false);
            }
        }
    }
}

inline void playerEngine::handleUpdateRefreshFinetuneLFO()
{
    if (refreshRegister & LFO_FINETUNE_SEND_MASK)
    {
        refreshRegister &= (~LFO_FINETUNE_SEND_MASK);

        if ((mtProject.instrument[currentInstrument_idx].envelope[envFinetune].enable) &&
            (!trackControlParameter[(int)controlType::sequencerMode]
                                   [(int)parameterList::lfoFinetune]) &&
            (!trackControlParameter[(int)controlType::sequencerMode2]
                                   [(int)parameterList::lfoFinetune]) &&
            (!trackControlParameter[(int)controlType::performanceMode]
                                   [(int)parameterList::lfoFinetune]))
        {
            uint8_t curFineLoop = mtProject.instrument[currentInstrument_idx].envelope[envFinetune].loop;
            if (curFineLoop == 1 || curFineLoop == 3)
            {
                calcLfoBasedEnvelope(
                  &lfoBasedEnvelope[envFinetune],
                  &mtProject.instrument[currentInstrument_idx].lfo[envFinetune],
                  mtProject.instrument[currentInstrument_idx].lfo[envFinetune].speed,
                  0,
                  curFineLoop);
                initEnvelopesParameters(envFinetune, &lfoBasedEnvelope[envFinetune]);
                if (currentInstrument_idx == mtProject.values.lastUsedInstrument)
                {
                    setSyncParamsLFO(envFinetune);
                }
                bool isRandom = (curFineLoop == 1) &&
                  (mtProject.instrument[currentInstrument_idx].lfo[envFinetune].shape ==
                   lfoShapeRandom);
                envelopePtr[envFinetune]->setIsRandom(isRandom);
                envelopePtr[envFinetune]->setLfoVariant(instrmods::var(instrmods::store(), currentInstrument_idx, envFinetune));
            }
            else
            {
                initEnvelopesParameters(
                  envFinetune, &mtProject.instrument[currentInstrument_idx].envelope[envFinetune]);
                envelopePtr[envFinetune]->setIsRandom(false);
            }
        }
    }
}

//********************************** G10 free routing modulators (instrMods.h free slots)
// Cold: flash on the Tracker+ and Mini (AUDIO_CORE_RAM_COLD), a hot set member on the Tracker (the tag marks it, no placement). The hot path calls
// freeModsBlock only while fm->active (an instrument with a slot on) and freeNoteOn once per note. The note off is seen in freeModsBlock (the amp
// envelope's key flag), so noteOff itself has no hook.
namespace
{
constexpr uint16_t kTrackDests = (1u << instrmods::kDCut) | (1u << instrmods::kDPan) | (1u << instrmods::kDFine) | (1u << instrmods::kDPos);
}
AUDIO_CORE_RAM_COLD __attribute__((noinline)) void playerEngine::freeNoteOn(uint8_t instr_idx, int8_t note, int8_t velocity)
{
    if (fm == nullptr)
        return;
    instrmods::Voice& v = *fm;
    const bool was = v.active;
    const instrmods::Slot* c = instr_idx < instrmods::kInstr ? instrmods::store().slot[instr_idx] : nullptr;
    // the Volume LFO of the note with a bent shape (Exp up, Exp down, Drunk): driven from freeModsBlock like a slot
    uint8_t ampVar = 0;
    if (instr_idx < instrmods::kInstr && mtProject.instrument[instr_idx].envelope[envAmp].enable && mtProject.instrument[instr_idx].envelope[envAmp].loop == 1)
        ampVar = instrmods::var(instrmods::store(), instr_idx, envAmp);
    uint16_t* const trigs = instrmods::trigCounts();
    if (was || ampVar != 0 || (c != nullptr && instrmods::anyOn(c)))   // else the old path: no slot now, none before
    {
        for (int k = 0; k < instrmods::kDest; k++) v.base[k] = trackMod[k];
        instrmods::noteOn(c, v, note, velocity, trigs);   // a Trig env arms on the counts before this note: its own track fires it on the next block
        v.ampVar = ampVar;
        v.ampAcc = 0.0f;
        if (ampVar != 0)
            v.active = 1;
        if (!v.active)
        {   // the slots went off: every destination they moved gets its plain value back (trackMod already holds the plain tracking)
            const uint16_t t = v.touched;
            for (int d = 0; d < instrmods::kSums; d++) v.sum[d] = 0.0f;
            v.touched = 0;
            uint32_t bits = 0;
            if (t & (1u << instrmods::kDVol)) bits |= VOLUME_MASK;
            if (t & (1u << instrmods::kDRes)) bits |= RESONANCE_MASK;
            if (t & ((1u << instrmods::kDLoopSt) | (1u << instrmods::kDLength))) bits |= LP1_MASK | LP2_MASK;
            if (t & (1u << instrmods::kDDelay)) bits |= DELAY_SEND_MASK;
            if (t & (1u << instrmods::kDReverb)) bits |= REVERB_SEND_MASK;
            if (t & kTrackDests) bits |= CUTOFF_MASK | PANNING_MASK | FINETUNE_MASK | WT_POS_SEND_MASK | GRANULAR_POS_SEND_MASK;
            if (bits) setRefreshBit(bits);
        }
    }
    if (nChannel < instrmods::kTrigTracks) trigs[nChannel]++;   // G11: every note on of the track is a Trig env trigger for the Trig env slots
}
AUDIO_CORE_RAM_COLD __attribute__((noinline)) void playerEngine::freeModsBlock()
{
    using namespace instrmods;
    Voice& v = *fm;
    if (currentInstrument_idx >= kInstr)
        return;
    const Slot* c = store().slot[currentInstrument_idx];
    if (v.ampVar)
        ampShapeBlock();
    if (v.gate && !playMemPtr[0]->envelopeKeyHeld())
        instrmods::noteOff(c, v);   // the key went up (any note off kind clears the amp envelope's key flag): ADSR slots release from here
    trigCheck(c, v, trigCounts());   // G11 Trig env slots fire on their source track's note ons
    step(c, v);
    const uint16_t t = v.touched;
    const float* s = v.sum;
    // cutoff, pan, finetune, position: on top of the round 1 tracking, through the handlers and their clamps
    if (t & kTrackDests)
    {
        trackMod[kCut] = v.base[kCut] + s[kDCut - 1];
        trackMod[kPan] = v.base[kPan] + s[kDPan - 1];
        trackMod[kFine] = v.base[kFine] + s[kDFine - 1];
        trackMod[kPos] = v.base[kPos] + s[kDPos - 1];
        refreshRegister |= CUTOFF_MASK | PANNING_MASK | FINETUNE_MASK | WT_POS_SEND_MASK | GRANULAR_POS_SEND_MASK;
    }
    if (t & (1u << kDDelay)) refreshRegister |= DELAY_SEND_MASK;
    if (t & (1u << kDReverb)) refreshRegister |= REVERB_SEND_MASK;
    // volume, resonance and the loop points: applied here from the same base the handlers use, their refresh bits are served by this
    const strInstrument& in = mtProject.instrument[currentInstrument_idx];
    if (t & (1u << kDVol))
    {
        float gain = ampLogValues[getMostSignificantVolume()] * getMostSignificantAmount();
        if (tableVol != 100) gain *= float(tableVol) * 0.01f;
        modVolume(gain * volMul(s[kDVol - 1]));
        refreshRegister &= ~VOLUME_MASK;
    }
    if (t & (1u << kDRes))
    {
        float r = in.resonance + s[kDRes - 1] * (RESONANCE_MAX - RESONANCE_MIN);
        modResonance(r < RESONANCE_MIN ? RESONANCE_MIN : (r > RESONANCE_MAX ? RESONANCE_MAX : r));
        refreshRegister &= ~RESONANCE_MASK;
    }
    if (t & ((1u << kDLoopSt) | (1u << kDLength)))
    {   // LOOP ST moves Loop Start, LENGTH moves Loop End (the loop modes, play_memory ignores both in the others), inside Start..End
        const uint16_t lp1 = movePoint(in.loopPoint1, s[kDLoopSt - 1], int(in.startPoint), int(in.loopPoint2) - 1);
        const uint16_t lp2 = movePoint(in.loopPoint2, s[kDLength - 1], int(lp1) + 1, int(in.endPoint));
        modLP1(lp1);
        modLP2(lp2);
        modLP1(lp1);   // a Loop Start past the Loop End of the last block is refused before the new Loop End is set
        refreshRegister &= ~(LP1_MASK | LP2_MASK);
    }
}
