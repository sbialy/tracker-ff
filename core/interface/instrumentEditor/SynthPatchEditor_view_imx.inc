// SynthPatchEditor.cpp, included where this block was: Tracker+ and Mini, the cycle view of a plugin engine (plug_ext_synth.view, ABI 1.2) in the patch editor
#if defined(FEATURE_PLUG_HOST) && !defined(FEATURE_SYNTH_OPEN)
#include "engines/PlugSynthVoice.h"
namespace
{
uint32_t s_viewMs;
constexpr uint32_t kServiceMs = 50;
} // namespace

// The box of the MK66 editor (200 x 50 at x 184, y 41, right of the model logo and above the section grid): the Tracker+ and Mini editors share
// its layout. The engine's view goes through PlugSynthVoice view (the stored values of the part's patch, the engine's own parameters)
void cInstrumentEditor::initSynthView()
{
    s_viewData.init(kViewPoints, strTrackerSpectrum::PointsLimit::k200);
    s_viewData.spectrumType = 1;   // a line through the points with a centre line
    strControlProperties prop;
    prop.x = 184;
    prop.y = 41;
    prop.w = kViewPoints;
    prop.h = 50;
    prop.data = &s_viewData;
    synthViewControl = display.createControl<cSpectrum>(&prop);
    synthViewOn = false;
    s_viewShown = false;
}

// The current view of the part's engine, drawn when it changed. Hidden when the engine has no view (a built-in engine, an engine without one)
void cInstrumentEditor::showSynthView()
{
    if (synthViewControl < 0)
    {
        return;
    }
    const int part = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    bool have = false;
    if (part >= 0 && part < kSynthParts)
    {
        const polysynth::Patch& patch = getSynth()->getPatch(part);
        const auto& md = patch.getMetadata();
        float values[84];   // ot::audio::kSynthParamMax
        const uint32_t count = uint32_t(std::min<size_t>(md.params.size(), 84u));
        for (uint32_t i = 0; i < count; i++)
        {
            values[i] = float(patch.getParamValue(int(i)).value_or(md.params[i].defaultValue.value_or(0)));
        }
        have = md.instrumentTypeId >= 0 && polysynth::plugimx::view(md.instrumentTypeId, values, count, s_viewNew, kViewPoints);
    }
    if (!have)
    {
        if (s_viewShown)
        {
            display.setControlHide(synthViewControl);
            display.synchronizeRefresh();
        }
        s_viewShown = false;
        return;
    }
    bool same = s_viewShown;
    for (int i = 0; i < kViewPoints; i++)
    {
        const int8_t v = int8_t(int(s_viewNew[i]) * 109 / 127);
        const int8_t up = v > 0 ? v : 0, lo = v < 0 ? v : 0;
        same = same && s_viewData.upperData[i] == up && s_viewData.lowerData[i] == lo;
        s_viewData.upperData[i] = up;
        s_viewData.lowerData[i] = lo;
    }
    if (same)
    {
        return;
    }
    display.setControlShow(synthViewControl);
    display.refreshControl(synthViewControl);
    display.synchronizeRefresh();
    s_viewShown = true;
}

// Main loop (ff_hooks.h, next to synthModelTick): keeps the view of the open patch editor page current
void synthViewTick()
{
    if (!IE->synthViewOn || IE->mode != mtInstEditModeSynthPatchEdit || !mtInterface.isInstrumentParamsScreenActive() ||
        mtInterface.getPlatform()->getTimer()->millis() - s_viewMs < kViewMs)
    {
        return;
    }
    s_viewMs = mtInterface.getPlatform()->getTimer()->millis();
    IE->showSynthView();
}

// Main loop (ff_hooks.h): the service of the engine of each part about every 50 ms (plug_ext_synth.service, ABI 1.2), the only time its PLUG_EXT_FILES
// functions work. An engine builds its wave from the card there (ALCO: the file of A File, B File). Nothing runs for a part without a plugin engine
void synthServiceTick()
{
#if defined(FEATURE_SYNTH_PATCHFX)
    IE->getSynth()->patchCfgTick(); // every pass: the macros and automation of the slot a Patch FX picked (Synth_patchfx_imx.inc)
#endif
    static uint32_t s_serviceMs;
    if (mtInterface.getPlatform()->getTimer()->millis() - s_serviceMs < kServiceMs)
    {
        return;
    }
    s_serviceMs = mtInterface.getPlatform()->getTimer()->millis();
    for (int part = 0; part < kSynthParts; part++)
    {
        const polysynth::Patch& patch = IE->getSynth()->getPatch(part);
        const auto& md = patch.getMetadata();
        if (md.instrumentTypeId < 0 || md.params.empty())
        {
            continue;
        }
        float values[84];
        const uint32_t count = uint32_t(std::min<size_t>(md.params.size(), 84u));
        for (uint32_t i = 0; i < count; i++)
        {
            values[i] = float(patch.getParamValue(int(i)).value_or(md.params[i].defaultValue.value_or(0)));
        }
        polysynth::plugimx::service(md.instrumentTypeId, uint32_t(part), values, count);
    }
}

#ifdef UI_SHOT_HOST
// ui_shot: what the view shows (host_poke.cpp synthview trace): 0 shown, 1 a sum of its points
int uishotSynthView(int f)
{
    if (f == 0)
    {
        return s_viewShown ? 1 : 0;
    }
    int sum = 0;
    for (int i = 0; i < kViewPoints; i++)
    {
        sum += s_viewData.upperData[i] * 3 - s_viewData.lowerData[i] * 5;
    }
    return sum;
}
#endif
#endif
