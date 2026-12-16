// fMasterParams.cpp, included where the send ducking page block is: the DJ filter and ModFX page of the limiter screen, its buttons and value edits.
// The page edits the project base: the DJ filter knob, resonance and type (djf_dsp.h, the MIDI knob CC 89 / 90 is the same value) and the ModFX
// type and send (modfx_base.h). project.mtff keeps them (djf.knob, djf.res, djf.type, modfx.type, modfx.send). A DJF step FX in play and an FX 61 / 62 step
// win over the base while they last, see the CHANGELOG item.
static void functToggleMfxPage()
{
    const bool on = !MP->fxPage;
    ffMpDuckPageOff(MP);   // the limiter or the ducking page goes
    MP->fxPage = on;
    MP->selectedPlaceLimiter = 0;
    MP->switchToLimiterScreen();
}

static void functSelectMfxType()
{
    MP->selectedPlaceLimiter = 3;
    MP->refreshLimiterFrame();
}

static void functMfxBack()
{
    ffMpDuckPageOff(MP);
    MP->selectedPlaceLimiter = 0;
    MP->switchToLimiterScreen();
}

static void mfxEdit(int field, int16_t value, bool toDefault)
{
    switch (field)
    {
        case 0:   // DJ Filter: the knob 0..255, 128 is the centre (off)
            djf::setKnob(toDefault ? uint8_t(djf::kOff) : uint8_t(clamp<int>(int(djf::g_ctl.knob) + value, 0, 255)));
            MP->showMfxFilter();
            break;
        case 1:   // DJ Res
            djf::setRes(toDefault ? uint8_t(djf::kResDefault) : uint8_t(clamp<int>(int(djf::g_ctl.res) + value, 0, 255)));
            MP->showMfxRes();
            break;
        case 2:   // DJ Type (G13): LP:HP, LP:BS, BS:HP
            djf::setType(toDefault ? 0 : uint8_t(clamp<int>(int(djf::g_ctl.type) + value, 0, djf::kTypes - 1)));
            MP->showMfxDjType();
            break;
        case 3:   // ModFX Type, the base type (an FX 62 step latches another one over it)
            modfxbase::type = toDefault ? 0 : uint8_t(clamp<int>(int(modfxbase::type) + value, 0, modfxbase::kTypes - 1));
            modfxbase::apply();
            MP->showMfxType();
            break;
        default:  // 4: ModFX Send, the base send of the sample tracks
            modfxbase::send = toDefault ? 0 : uint8_t(clamp<int>(int(modfxbase::send) + value, 0, modfxbase::kSendMax));
            modfxbase::apply();
            MP->showMfxSend();
            break;
    }
    newFileManager.setProjectStructChanged();
}
