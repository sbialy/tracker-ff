#include "CrashReport.h"
#include "core/interface.h"
#include "core/interfacePopups.h"

#include "Platform.h"
#include "skipback_ui.h"
#include "ff_hooks.h"
#include "ff_host_seam.h"
#include "fileManagerDefs.h"

#ifdef TRACKER_MINI
bool fnButtonShiftPressed[4] = { false, false, false, false };

// Tracks currently active directional/middle button; 0 means none locked.
static uint8_t activeNavButton = 0;

static inline bool isNavButton(uint8_t b)
{
    return b == interfaceButtonMiniMiddle || b == interfaceButtonUp || b == interfaceButtonDown ||
           b == interfaceButtonLeft || b == interfaceButtonRight;
}
#endif

//=======================================================================
void Interface::potChange(uint8_t n, int16_t value)
{
    FF_HOST_PREEMPT(FF_PREEMPT_UI_INPUT);
    ip->processPotsInput(n, value);
}

//=======================================================================
void Interface::buttonChange(uint8_t n, uint8_t value)
{
    FF_HOST_PREEMPT(FF_PREEMPT_UI_INPUT);
    if (value == buttonPress && crashreport::dismissOnKey())
    {
        mtPopups.hide(); // the crash report notice: any key closes it and the key is not used
        return;
    }
    // The question of an old project on the original (project.mtff eng.done, ff_hooks.h): Insert = Yes, Delete = No, every other key is held back
    if (ffEngAskKey(n == interfaceButtonInsert, n == interfaceButtonDelete, value == buttonPress, cWorkspacePath))
    {
        if (value == buttonPress && (n == interfaceButtonInsert || n == interfaceButtonDelete)) mtPopups.hideInfoPopup();
        return;
    }
#ifdef FEATURE_SKIPBACK
    // Skip-back on: Shift + Sample Rec saves the last seconds of the master output on every page
    if (skipback::uiButton(n, value))
    {
        return;
    }
#endif
#ifdef TRACKER_MINI
    if (isNavButton(n))
    {
        // If another nav button is locked, ignore this event until it releases.
        if (activeNavButton != 0 && n != activeNavButton)
        {
            return;
        }

        if (value == buttonPress)
        {
            activeNavButton = n;
        }
        else if (value == buttonRelease && n == activeNavButton)
        {
            activeNavButton = 0;
        }
    }
#endif

#if defined(FEATURE_SYNTH_OPEN) || defined(FEATURE_SYNTH_PATCHFX)
    // Shift + Perform opens the Synth play page from every page except the Performance page (there Shift + Perform is the stock flip of
    // the two track pages with the mute buttons) and the pages that finish work of their own (see trySynthPlayEntry). The Perform press
    // of each page is a plain page switch, none tests Shift. The key release after the press is swallowed, the page then sees none of it.
    if (n == interfaceButtonPerformance)
    {
        static bool swallow;
        if (value == buttonPress && getPlatform()->getButtons()->isButtonPressed(interfaceButtonShift) && trySynthPlayEntry())
        {
            swallow = true;
            return;
        }
        if (swallow)
        {
            swallow = value != buttonRelease;
            return;
        }
    }
#endif

#ifdef FEATURE_PARTS
    // Shift + Song opens the Song screen in its Parts view (on the Song screen it switches the view). No page claims this combination
    if (n != interfaceButtonSong && value == buttonPress) spoilSongTap(); // another key while Song is held: not a tap
    if (n == interfaceButtonSong)
    {
        static bool swallowSong;
        if (value == buttonPress && getPlatform()->getButtons()->isButtonPressed(interfaceButtonShift) && tryPartsEntry())
        {
            swallowSong = true;
            return;
        }
        if (swallowSong)
        {
            swallowSong = value != buttonRelease;
            return;
        }
    }
#endif

    // Play stop lock: a running song stops with Shift + Play only. Starting, Shift + Play and every other key are untouched
    if (interfaceGlobals.playStopLock && n == interfaceButtonPlay && value == buttonPress && sequencer.isPlay() &&
        !getPlatform()->getButtons()->isButtonPressed(interfaceButtonShift))
    {
        return;
    }

    if (value == buttonHold &&
        ((n >= 25 && n <= 27) || (n >= 30 && n <= 32) || n == interfaceButtonMiniMiddle))
    {
        ip->processButtonsInput(n, buttonPress);
    }
    else
    {
        ip->processButtonsInput(n, value);
    }
}

//=======================================================================
bool Interface::powerButtonChange(uint8_t state)
{
    if (ip->isPowerButtonBlocked())
    {
        return false;
    }

    if (state == 1 && getPlatform()->getButtons()->isButtonPressed(interfaceButtonShift))
    {
        display.scheduleScreenShot(1);

        return true;
    }

    return ip->processPowerButton(state);
}

//=======================================================================
void Interface::padPressed(uint8_t n, int8_t, int8_t, uint8_t velo)
{
    FF_HOST_PREEMPT(FF_PREEMPT_UI_INPUT);
    ip->processPadsInput(n, 1, velo);
}

//=======================================================================
void Interface::padReleased(uint8_t n)
{
    FF_HOST_PREEMPT(FF_PREEMPT_UI_INPUT);
    ip->processPadsInput(n, 0, 0);
}

//=======================================================================
void Interface::padHold(uint8_t n)
{
    ip->processPadsInput(n, 2, 0);
}

//=======================================================================
#ifdef TRACKER_MINI
// A Fn key goes straight to the page, past Interface::buttonChange. Shift + the Song key (the shifted binding of a Fn key that is Song) has to
// open the Parts view like on the Song key itself, and that check is in buttonChange (parity round 1, M5)
static void fnToPage(uint8_t button, uint8_t state)
{
    if (button == interfaceButtonSong) // the Mini is an IMX product, every IMX build has the Parts (config/ff_release.mk)
    {
        mtInterface.buttonChange(button, state);
        return;
    }
    if (state == buttonPress) mtInterface.spoilSongTap(); // another key while a Song Fn key is held: not a tap
    mtInterface.ip->processButtonsInput(button, state);
}

static void functMiniFn1(uint8_t state)
{
    if (state == buttonPress)
    {
        fnButtonShiftPressed[0] =
          mtInterface.getPlatform()->getButtons()->isButtonPressed(interfaceButtonShift);
    }

    if (fnButtonShiftPressed[0])
    {
        fnToPage(
          InterfaceMenuPopup::modules[mtConfig.interface.functionKeysBinding[4]].button, state);
    }
    else
    {
        fnToPage(
          InterfaceMenuPopup::modules[mtConfig.interface.functionKeysBinding[0]].button, state);
    }

    if (state == buttonRelease)
    {
        fnButtonShiftPressed[0] = false;
    }
}

static void functMiniFn2(uint8_t state)
{
    if (state == buttonPress)
    {
        fnButtonShiftPressed[1] =
          mtInterface.getPlatform()->getButtons()->isButtonPressed(interfaceButtonShift);
    }

    if (fnButtonShiftPressed[1])
    {
        fnToPage(
          InterfaceMenuPopup::modules[mtConfig.interface.functionKeysBinding[5]].button, state);
    }
    else
    {
        fnToPage(
          InterfaceMenuPopup::modules[mtConfig.interface.functionKeysBinding[1]].button, state);
    }

    if (state == buttonRelease)
    {
        fnButtonShiftPressed[1] = false;
    }
}

static void functMiniFn3(uint8_t state)
{
    if (state == buttonPress)
    {
        fnButtonShiftPressed[2] =
          mtInterface.getPlatform()->getButtons()->isButtonPressed(interfaceButtonShift);
    }

    if (fnButtonShiftPressed[2])
    {
        fnToPage(
          InterfaceMenuPopup::modules[mtConfig.interface.functionKeysBinding[6]].button, state);
    }
    else
    {
        fnToPage(
          InterfaceMenuPopup::modules[mtConfig.interface.functionKeysBinding[2]].button, state);
    }

    if (state == buttonRelease)
    {
        fnButtonShiftPressed[2] = false;
    }
}

static void functMiniFn4(uint8_t state)
{
    if (state == buttonPress)
    {
        fnButtonShiftPressed[3] =
          mtInterface.getPlatform()->getButtons()->isButtonPressed(interfaceButtonShift);
    }

    if (fnButtonShiftPressed[3])
    {
        fnToPage(
          InterfaceMenuPopup::modules[mtConfig.interface.functionKeysBinding[7]].button, state);
    }
    else
    {
        fnToPage(
          InterfaceMenuPopup::modules[mtConfig.interface.functionKeysBinding[3]].button, state);
    }

    if (state == buttonRelease)
    {
        fnButtonShiftPressed[3] = false;
    }
}

static void functMiniPlus10(uint8_t state)
{
    if (mtInterface.getPlatform()->getButtons()->isButtonPressed(interfaceButtonShift))
    {
        if (state == buttonPress || state == buttonHold)
        {
            mtInterface.changeMasterVolume(10);
            return;
        }
        return;
    }

    if (state == buttonPress || state == buttonHold)
    {
        mtInterface.ip->processPotsInput(interfacePot0, 10, state);
    }
    else if (state == buttonRelease)
    {
        mtInterface.ip->processPotsInput(interfacePot0, 0, state);
    }
}

static void functMiniPlus1(uint8_t state)
{
    if (mtInterface.getPlatform()->getButtons()->isButtonPressed(interfaceButtonShift))
    {
        if (state == buttonPress || state == buttonHold)
        {
            mtInterface.changeMasterVolume(1);
            return;
        }
        return;
    }

    if (state == buttonPress || state == buttonHold)
    {
        mtInterface.ip->processPotsInput(interfacePot0, 1, state);
    }
    else if (state == buttonRelease)
    {
        mtInterface.ip->processPotsInput(interfacePot0, 0, state);
    }
}

static void functMiniMinus1(uint8_t state)
{
    if (mtInterface.getPlatform()->getButtons()->isButtonPressed(interfaceButtonShift))
    {
        if (state == buttonPress || state == buttonHold)
        {
            mtInterface.changeMasterVolume(-1);
            return;
        }
        return;
    }

    if (state == buttonPress || state == buttonHold)
    {
        mtInterface.ip->processPotsInput(interfacePot0, -1, state);
    }
    else if (state == buttonRelease)
    {
        mtInterface.ip->processPotsInput(interfacePot0, 0, state);
    }
}

static void functMiniMinus10(uint8_t state)
{
    if (mtInterface.getPlatform()->getButtons()->isButtonPressed(interfaceButtonShift))
    {
        if (state == buttonPress || state == buttonHold)
        {
            mtInterface.changeMasterVolume(-10);
            return;
        }
        return;
    }

    if (state == buttonPress || state == buttonHold)
    {
        mtInterface.ip->processPotsInput(interfacePot0, -10, state);
    }
    else if (state == buttonRelease)
    {
        mtInterface.ip->processPotsInput(interfacePot0, 0, state);
    }
}
#endif

void Interface::initSpecialMiniTrackerButtons()
{
#ifdef TRACKER_MINI
    ip->setButtonObj(interfaceButtonMiniFn1, functMiniFn1);
    ip->setButtonObj(interfaceButtonMiniFn2, functMiniFn2);
    ip->setButtonObj(interfaceButtonMiniFn3, functMiniFn3);
    ip->setButtonObj(interfaceButtonMiniFn4, functMiniFn4);

    ip->setButtonObj(interfaceButtonMiniPlus10, functMiniPlus10);
    ip->setButtonObj(interfaceButtonMiniPlus1, functMiniPlus1);
    ip->setButtonObj(interfaceButtonMiniMinus1, functMiniMinus1);
    ip->setButtonObj(interfaceButtonMiniMinus10, functMiniMinus10);
#endif
}
