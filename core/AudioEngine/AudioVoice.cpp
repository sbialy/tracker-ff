#include "AudioVoice.h"
#include "stereoMirrorGate.h"

#ifndef PLATFORM_IMX
AudioVoice::AudioVoice()
{
    connections.push_back(new AudioConnection(&memoryPlayer, &bitDepth));
    connections.push_back(new AudioConnection(&bitDepth, &filter));
    connections.push_back(new AudioConnection(&filter, &amplifier));
    connections.push_back(new AudioConnection(&amplifier, &monoToStereo));
    connections.push_back(new AudioConnection(&amplifier, &rms));
}
#else
AudioVoice::AudioVoice()
{
    monoSplit.bind(memoryPlayer, bitDepth, filter);
    stereoMirror.bind(&monoSplit);
    for (int channel = 0; channel < VoiceChannels::kChannelsCount; channel++)
    {
        connections.push_back(new AudioConnection(&memoryPlayer[channel], 0, &monoSplit, channel));
        connections.push_back(new AudioConnection(&monoSplit, channel, &bitDepth[channel], 0));
        connections.push_back(new AudioConnection(&bitDepth[channel], &filter[channel]));
        connections.push_back(new AudioConnection(&filter[channel], 0, &stereoMirror, channel));
        connections.push_back(new AudioConnection(&stereoMirror, channel, &amplifier[channel], 0));
        connections.push_back(new AudioConnection(&amplifier[channel], &panningAmplifier[channel]));
        connections.push_back(new AudioConnection(&amplifier[channel], &rms[channel]));
    }
}

AUDIO_CORE_RAM void AudioMonoSplit::update()
{
    audio_block_t* left = receiveReadOnly(0);
    audio_block_t* right = receiveReadOnly(1);

    stereomirror::GateIn g;
    g.leftStart = player[0].getStartAddresIfPlaying();
    g.rightStart = player[1].getStartAddresIfPlaying();
    g.leftRandomAmp = player[0].envelopeIsRandom();
    g.rightRandomAmp = player[1].envelopeIsRandom();
    g.leftBlock = left ? left->data : nullptr;
    g.rightBlock = right ? right->data : nullptr;
    g.samples = AUDIO_BLOCK_SAMPLES;
    g.latched = latched;
    // the state compare only matters on the way in (a holding mirror keeps the right chain idle, its state is the left one)
    g.chainsEqual = !latched && bitDepth[1].sameStateAs(bitDepth[0]) && filter[1].sameStateAs(filter[0]);

    if (stereomirror::allow(g))
    {
        latched = true;
    }
    else if (latched && (right != nullptr || g.rightStart != nullptr))
    {
        // the right chain has its own input again (a block, or a playing right player): it continues from the left state, which is
        // where it would be had it run
        bitDepth[1].copyStateFrom(bitDepth[0]);
        filter[1].copyStateFrom(filter[0]);
        latched = false;
    }
    // (a holding mirror with no right block, the players stopped: the left filter and EQ tails go on to both channels)

    if (left != nullptr)
    {
        transmit(left, 0);
        release(left);
    }
    if (right != nullptr)
    {
        if (!latched)
            transmit(right, 1);
        release(right);
    }
}

AUDIO_CORE_RAM void AudioStereoMirror::update()
{
    audio_block_t* left = receiveReadOnly(0);
    audio_block_t* right = receiveReadOnly(1);
    const bool mirrored = split->isMirrored();
    if (left != nullptr)
    {
        transmit(left, 0);
        if (mirrored)
            transmit(left, 1);
        release(left);
    }
    if (right != nullptr)
    {
        if (!mirrored)
            transmit(right, 1);
        release(right); // while mirrored: the tail of the idle right filter, the left one stands for it
    }
}
#endif

#ifndef PLATFORM_IMX
AudioPlayMemory* AudioVoice::getMemoryPlayer()
{
    return &memoryPlayer;
}
#else
AudioPlayMemory* AudioVoice::getMemoryPlayer(VoiceChannels channel)
{
    return &memoryPlayer[channel];
}
#endif

#ifndef PLATFORM_IMX
AudioBitDepth* AudioVoice::getBitDepth()
{
    return &bitDepth;
}
#else
AudioBitDepth* AudioVoice::getBitDepth(VoiceChannels channel)
{
    return &bitDepth[channel];
}
#endif

#ifndef PLATFORM_IMX
AudioFilterStateVariable* AudioVoice::getFilter()
{
    return &filter;
}
#else
AudioFilterStateVariable* AudioVoice::getFilter(VoiceChannels channel)
{
    return &filter[channel];
}
#endif

#ifndef PLATFORM_IMX
AudioAmplifier* AudioVoice::getAmplifier()
{
    return &amplifier;
}
#else
AudioAmplifier* AudioVoice::getAmplifier(VoiceChannels channel)
{
    return &amplifier[channel];
}
#endif

#ifndef PLATFORM_IMX
MonoToStereo* AudioVoice::getMonoToStereo()
{
    return &monoToStereo;
}
#else
AudioAmplifier* AudioVoice::getPanningAmplifier(VoiceChannels channel)
{
    return &panningAmplifier[channel];
}
#endif

#ifndef PLATFORM_IMX
AudioAnalyzeRMS* AudioVoice::getRMS()
{
    return &rms;
}
#else
AudioAnalyzeRMS* AudioVoice::getRMS(VoiceChannels channel)
{
    return &rms[channel];
}
#endif

envelopeGenerator* AudioVoice::getEnvelopeGenerator(EnvelopeGeneratorType type)
{
    return &envelope[type];
}
