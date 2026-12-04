// mtAudioEngine.cpp, included where this block was: the Patch and Morph step FX into the synth's patch bank (FEATURE_SYNTH_OPEN or FEATURE_SYNTH_PATCHFX), audio callback
#if defined(FEATURE_SYNTH_OPEN) || defined(FEATURE_SYNTH_PATCHFX)
// Audio callback (Sequencer::tick): synth patch change FX, bank slot -> part values. A slot that holds no patch (never made, deleted, a
// patch of another engine, a Random FX roll onto one) plays slot 0, the base patch, instead of keeping the last patch. Both applies are
// copies out of the preloaded bank, no card access. Ignored without a synth.
AUDIO_CORE_RAM void audioEngine::seqPatchChange(uint8_t slot, uint8_t synthIdx)
{
    if (patchBankSynth != nullptr && !patchBankSynth->applyPatchBankSlot(synthIdx, slot) && slot != 0)
    {
        patchBankSynth->applyPatchBankSlot(synthIdx, 0);
    }
}

// Audio callback (Sequencer::tick): the filled slots of the part's bank as a bit mask, read from the bank rows (no card access, no allocation)
AUDIO_CORE_RAM uint16_t audioEngine::seqPatchFilledMask(uint8_t synthIdx) const
{
    return patchBankSynth != nullptr ? patchBankSynth->patchFilledMask(synthIdx) : uint16_t(0);
}
#endif
#if defined(FEATURE_SYNTH_OPEN) || defined(FEATURE_SYNTH_PATCHFX)

// Audio callback: Morph FX, blend of the open slot and `slot` (-1: the part's Morph target) by amount 0..100
AUDIO_CORE_RAM void audioEngine::seqPatchMorph(int8_t slot, uint8_t amount, uint8_t synthIdx)
{
    if (patchBankSynth != nullptr)
    {
        patchBankSynth->applyPatchMorph(synthIdx, slot, amount);
    }
}
#endif
