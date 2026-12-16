// Feature hooks of the Master screens (fMasterParams.cpp, included once after MP and the prototypes): send ducking on the limiter screen's
// second page (FEATURE_SEND_DUCK) and the Master Inserts page of the plugin host (FEATURE_PLUG_HOST, plug_ui.h). Without the features
// every hook is empty and the stock code runs.
// A hook that may end the calling function (..._OR_RETURN) is a statement macro, as in devhooks.h: it expands to the very tokens the
// inline block had, so the image stays byte identical (as an always inline bool function GCC lays out some of these early returns
// differently under -Os). The others are always inline functions.
#define FF_MP_HOOK static inline __attribute__((always_inline))

#ifdef FEATURE_SEND_DUCK
// send ducking (the limiter screen's second page): field 0 depth, 1 release, 2 threshold, 4 source
static void duckEdit(int field, int16_t value, bool toDefault);

// a limiter value key or encoder on the ducking page edits the ducking field instead, and the caller returns
#define FF_MP_DUCK_EDIT_OR_RETURN(field, value, toDefault) \
    if (MP->duckPage)                                       \
    {                                                       \
        duckEdit(field, value, toDefault);                  \
        return;                                             \
    }

// the Sidechain key on the ducking page: steps the ducking source (with a wrap) or selects it, and the caller returns
#define FF_MP_DUCK_SIDECHAIN_OR_RETURN()                                                                                   \
    if (MP->duckPage)                                                                                                      \
    {                                                                                                                      \
        if (MP->selectedPlaceLimiter == 4)                                                                                 \
            duckEdit(4, engine.getSendDuck().source >= kDuckSourceMax ? -kDuckSourceMax : 1, false); /* with a wrap */     \
        else                                                                                                               \
        {                                                                                                                  \
            MP->selectedPlaceLimiter = 4;                                                                                  \
            MP->refreshLimiterFrame();                                                                                     \
        }                                                                                                                  \
        return;                                                                                                            \
    }
#else
#define FF_MP_DUCK_EDIT_OR_RETURN(field, value, toDefault)
#define FF_MP_DUCK_SIDECHAIN_OR_RETURN()
#endif

#ifdef FEATURE_PLUG_HOST
// a key or the encoder while the Master Inserts page is up: the page takes it (`call`) and the caller returns
#define FF_MP_PLUG_OR_RETURN(call) \
    if (plugUiActive())             \
    {                               \
        call;                       \
        return;                     \
    }

// the Saturation list runs on into the master insert plugins (insert 1): `pos` is the new list position, the caller returns
#define FF_MP_PLUG_SAT_OR_RETURN(pos) \
    plugUiSatSet(pos);                 \
    MP->showSaturationType();          \
    return;

// Shift + Saturation opens the Master Inserts page (the two plugin slots and their parameters), the caller returns
#define FF_MP_PLUG_SHIFT_SATURATION_OR_RETURN() \
    if (plugUiShiftHeld())                       \
    {                                            \
        plugUiOpen();                            \
        return;                                  \
    }

// The Master screen the key press started on, for the release of a hold (returnToScreen): the Track Settings overview is a screen of its own
static bool s_trackBeforeMasterPress;
#define FF_MP_TRK_SNAPSHOT() s_trackBeforeMasterPress = trackUiActive()
#define FF_MP_TRK_RETURN() \
    if (s_trackBeforeMasterPress) \
        trackUiOpen(true);

// Shift + Master opens the Track Settings overview from anywhere (original Tracker and Tracker+, the Mini has no Master key: Menu > Master has the entry)
#ifndef TRACKER_MINI
#define FF_MP_TRK_SHIFT_HELD() (buttons->isButtonPressed(interfaceButtonShift))
static bool s_trackShiftMaster;   // Shift was down when the Master key went down on a Master screen
#define FF_MP_TRK_SHIFT_PRESS() s_trackShiftMaster = MP->buttons->isButtonPressed(interfaceButtonShift)
#define FF_MP_TRK_SHIFT_RELEASE_OR_RETURN() \
    if (s_trackShiftMaster)                 \
    {                                       \
        s_trackShiftMaster = false;         \
        MP->switchToMaster();               \
        trackUiOpen();                      \
        return;                             \
    }
#else
#define FF_MP_TRK_SHIFT_HELD() false
#define FF_MP_TRK_SHIFT_PRESS()
#define FF_MP_TRK_SHIFT_RELEASE_OR_RETURN()
#endif

// start(): the Master page the module was left on opens again (the Track Settings overview), Shift + Master opens it, the Mini Menu popup's mode 5 opens it
#define FF_MP_TRK_START_DECL(mode) const bool trackPage = (mode) == 0 && (trackUiWasUp() || FF_MP_TRK_SHIFT_HELD())
#ifdef TRACKER_MINI
#define FF_MP_TRK_START_OPEN(mode) if (trackPage || (mode) == 5) trackUiOpen()
#else
#define FF_MP_TRK_START_OPEN(mode) if (trackPage) trackUiOpen()
#endif

// the Master key cycle: Global Mixer is followed by the Track Settings overview (synth-open/track_ui.cpp), built on top of the Master values screen, the caller returns
#define FF_MP_TRK_CYCLE_OR_RETURN() \
    switchToMaster();                \
    trackUiOpen();                   \
    return;

// a Master tap on the Track Settings overview goes on to the Inserts page (while there is one), else back to the Master values, the caller returns
#define FF_MP_TRK_NEXT_OR_RETURN()                                                                                  \
    if (trackUiActive())                                                                                             \
    {                                                                                                                \
        FF_MP_PLUG_CYCLE_INSERTS_OR_RETURN();                                                                        \
        switchToMaster();                                                                                            \
        return;                                                                                                      \
    }

// a key or the encoder while the Track Settings overview is up: the page takes it (`call`) and the caller returns
#define FF_MP_TRK_OR_RETURN(call) \
    if (trackUiActive())           \
    {                              \
        call;                      \
        return;                    \
    }

// the Master key cycle, last screen: the Inserts page, built on top of the Master values screen, the caller returns
#define FF_MP_PLUG_CYCLE_INSERTS_OR_RETURN() \
    if (plugUiInCycle())                      \
    {                                         \
        switchToMaster();                     \
        plugUiOpen();                         \
        return;                               \
    }
#else
#define FF_MP_PLUG_OR_RETURN(call)
#define FF_MP_PLUG_SAT_OR_RETURN(pos)
#define FF_MP_PLUG_SHIFT_SATURATION_OR_RETURN()
#define FF_MP_PLUG_CYCLE_INSERTS_OR_RETURN()
#define FF_MP_TRK_START_DECL(mode)
#define FF_MP_TRK_START_OPEN(mode)
#define FF_MP_TRK_SNAPSHOT()
#define FF_MP_TRK_SHIFT_HELD() false
#define FF_MP_TRK_SHIFT_PRESS()
#define FF_MP_TRK_SHIFT_RELEASE_OR_RETURN()
#define FF_MP_TRK_RETURN()
#define FF_MP_TRK_CYCLE_OR_RETURN()
#define FF_MP_TRK_NEXT_OR_RETURN()
#define FF_MP_TRK_OR_RETURN(call)
#endif

// DJ filter and ModFX (the limiter screen's third page): a limiter value key or encoder on it edits the field, and the caller returns.
// Fields 0 DJ Filter, 1 DJ Res, 2 DJ Type, 3 ModFX Type, 4 ModFX Send (the places of the limiter screen, column 3 is the meter column elsewhere)
static void mfxEdit(int field, int16_t value, bool toDefault);
#define FF_MP_MFX_EDIT_OR_RETURN(field, value, toDefault) \
    if (MP->fxPage)                                        \
    {                                                      \
        mfxEdit(field, value, toDefault);                  \
        return;                                            \
    }
// column 3 of the limiter screen: the ModFX Type on the DJ+ModFX page, nothing on the limiter and ducking pages
#define FF_MP_MFX_PLACE3(value, toDefault) \
    if (MP->fxPage)                         \
        mfxEdit(3, value, toDefault);
// the button under the ModFX Send column on that page only selects it
#define FF_MP_MFX_SELECT_OR_RETURN()  \
    if (MP->fxPage)                    \
    {                                  \
        MP->selectedPlaceLimiter = 4;  \
        MP->refreshLimiterFrame();     \
        return;                        \
    }

// cMasterParams::update on the limiter screen: the ducking page shows its own meter. False: the gain reduction meter
FF_MP_HOOK bool ffMpDuckMeter(cMasterParams* mp)
{
    if (mp->fxPage)
        return true;   // the DJ filter and ModFX page has no meter
#ifdef FEATURE_SEND_DUCK
    if (mp->duckPage)
    {
        mp->duckMeterHandler();
        return true;
    }
#endif
    (void)mp;
    return false;
}

// back on the first limiter page (switching screens)
FF_MP_HOOK void ffMpDuckPageOff(cMasterParams* mp)
{
    mp->fxPage = false;
#ifdef FEATURE_SEND_DUCK
    mp->duckPage = false;
#else
    (void)mp;
#endif
}

// the limiter screen's buttons: button 5 toggles the ducking page
FF_MP_HOOK void ffMpDuckPageButton(InputProcessor* ip)
{
#ifdef FEATURE_SEND_DUCK
    ip->setButtonObj(interfaceButton5, buttonPress, functToggleDuckPage);
#else
    (void)ip;
#endif
}

// cMasterParams::update: the Master Inserts page's own refresh
FF_MP_HOOK void ffMpPlugUpdate(Platform* platform)
{
#ifdef FEATURE_PLUG_HOST
    plugUiUpdate(platform->getTimer()->millis());
    trackUiUpdate();
#else
    (void)platform;
#endif
}

// leaving the Master values screen for another Master screen: the Inserts page goes
FF_MP_HOOK void ffMpPlugLeave()
{
#ifdef FEATURE_PLUG_HOST
    plugUiLeave();
    trackUiLeave();
#endif
}
#undef FF_MP_HOOK
