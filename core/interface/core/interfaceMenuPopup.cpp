#include "interfaceMenuPopup.h"
#include "core/interface.h"
#if defined(TRACKER_MINI) && defined(FEATURE_SYNTH_PATCHFX)
#include "synthPlay/synthPlay.h"
#endif

InterfaceMenuPopup mtMenuPopup;

#if defined(TRACKER_MINI) && defined(FEATURE_SYNTH_PATCHFX)
// IMX port P12: box 12 opens the Synth play page (the Mini has no Shift + Perform), the last free box of the 4 x 3 grid
const uint8_t kMenuModulesCount = 12;
#else
const uint8_t kMenuModulesCount = 11;
#endif
const char* const kModuleNamesList[kMenuModulesCount] = { "Pattern",
                                                          "Instrument Parameters",
                                                          "Sample Playback",
                                                          "Master",
                                                          "Song",
                                                          "Sample Loader",
                                                          "File",
                                                          "Config",
                                                          "Perform",
                                                          "Sample Editor",
                                                          "Sample Recorder",
#if defined(TRACKER_MINI) && defined(FEATURE_SYNTH_PATCHFX)
                                                          "Synth Play",
#endif
};

#ifdef TRACKER_MINI

// Every page the Params key reaches (cInstrumentEditor::start: 5 is the third page, 6 the fourth). A synth part has Synth, Macros,
// Automation and Table, a sample part Parameters, Envelopes and Table: miniInstrumentPageCount() sets the count when the Menu opens
uint32_t instrumentParamOptions[4] = { 1, 2, 5, 6 };
InterfaceMenuPopup::ModuleModes instrumentParamModes = { 4, instrumentParamOptions, { 4, 0 } };
uint8_t miniInstrumentPageCount(); // fIinstrEdit.cpp
#ifdef FEATURE_PLUG_HOST
// mode 4: the Master Inserts page (plug_ui.cpp), the Mini has no Shift + Saturation route on the stock panel layout of the popup
uint32_t masterOptions[5] = { (1 << 8), (2 << 8), (3 << 8), (4 << 8), (5 << 8) };   // mode 5: the Track Settings overview (synth-open/track_ui.cpp)
InterfaceMenuPopup::ModuleModes masterModes = { 5, masterOptions, { 5, 0 } };
#else
uint32_t masterOptions[3] = { (1 << 8), (2 << 8), (3 << 8) };
InterfaceMenuPopup::ModuleModes masterModes = { 3, masterOptions, { 3, 0 } };
#endif
uint32_t performOptions[2] = { 1, 2 };
InterfaceMenuPopup::ModuleModes performModes = { 2, performOptions, { 2, 0 } };

const InterfaceMenuPopup::ModuleRef InterfaceMenuPopup::modules[kMenuModulesCount] = {
    { mtInterface.modules[2], interfaceButtonPattern, 0, nullptr },
    { mtInterface.modules[5], interfaceButtonParams, 0, &instrumentParamModes },
    { mtInterface.modules[3], interfaceButtonSamplePlay, 0, nullptr },
    { mtInterface.modules[12], interfaceButtonMaster, 0, &masterModes },
    { mtInterface.modules[4], interfaceButtonSong, 0, nullptr },
    { mtInterface.modules[1], interfaceButtonSampleLoad, 0, nullptr },
    { mtInterface.modules[0], interfaceButtonFile, 0, nullptr },
    { mtInterface.modules[7], interfaceButtonConfig, 0, nullptr },
    { mtInterface.modules[9], interfaceButtonPerformance, 0, &performModes },
    { mtInterface.modules[6], interfaceButtonSampleEdit, 0, nullptr },
    { mtInterface.modules[8], interfaceButtonSampleRec, 0, nullptr },
#ifdef FEATURE_SYNTH_PATCHFX
    // the Synth play page, opened by synthPlayBox. It has no key of its own: Game (no other box has it) only tells it apart from the box picked
    { mtInterface.modules[11], interfaceButtonGame, 0, nullptr },
#endif

};

#ifdef FEATURE_SYNTH_PATCHFX
// The Synth play box: the page opens as with Shift + Perform on Tracker+ (Interface::trySynthPlayEntry: the page that is left runs its own
// checks, a running song asks first). True when the box was the Synth play box (taken or refused, nothing else is switched)
static bool synthPlayBox(const InterfaceMenuPopup::ModuleRef& ref)
{
    if (ref.module != &synthPlay)
    {
        return false;
    }
    return true;
}
#endif

static void functLeftPopup();
static void functRightPopup();
static void functUpPopup();
static void functDownPopup();
static void functMiddlePopup();

static void functEncoderPopup(int16_t value);

void InterfaceMenuPopup::initPopupsDisplayControls()
{
    boxMenuData.columnsCount = kMenuColumnsCount;
    boxMenuData.rowsCount = kMenuRowsCount;
    boxMenuData.textList = (char**)modulesMenuTexts;
    boxMenuData.modes = modulesMenuModes;

    strControlProperties prop;
    prop.x = (800 - kMenuWidth) / 2;
    prop.y = (480 - kMenuHeight) / 2;
    prop.w = kMenuWidth;
    prop.h = kMenuHeight;
    prop.style = controlStyleCenterX | controlStyleCenterY | controlStyleFont2;
    prop.data = &boxMenuData;
    prop.text = nullptr;
    prop.colors = display.getTheme().miniBoxMenuColors;
    boxMenu = display.createControl<cBoxMenu>(&prop);
}

void InterfaceMenuPopup::refreshColors()
{
    display.setControlColors(boxMenu, display.getTheme().miniBoxMenuColors);
}

void InterfaceMenuPopup::showModulePopup(ModuleBase* sourceModule,
                                         void (*switchModuleCallback)(uint8_t))
{
    constexpr int boxesCount = kMenuRowsCount * kMenuColumnsCount;

    InterfaceMenuPopup::switchModuleCallback = switchModuleCallback;

    for (int box = 0; box < boxesCount; box++)
    {
        if (box >= kMenuModulesCount)
        {
            menuFunctions[box] = 0;
            modulesMenuTexts[box] = nullptr;
            modulesMenuModes[box] = nullptr;
            continue;
        }

        if (box < 8)
        {
            menuFunctions[box] = mtConfig.interface.functionKeysBinding[box];
            if (menuFunctions[box] >= kMenuModulesCount)
            {
                menuFunctions[box] = 0;
            }
        }
        else
        {
            bool assigned;
            for (uint8_t moduleIdx = 0; moduleIdx < kMenuModulesCount; moduleIdx++)
            {
                assigned = false;
                for (uint8_t assignedIdx = 0; assignedIdx < box; assignedIdx++)
                {
                    if (menuFunctions[assignedIdx] == moduleIdx)
                    {
                        assigned = true;
                    }
                }

                if (!assigned)
                {
                    menuFunctions[box] = moduleIdx;
                    break;
                }
            }
        }

        modulesMenuTexts[box] = kModuleNamesList[menuFunctions[box]];
        if (modules[menuFunctions[box]].modes != nullptr)
        {
#ifdef TRACKER_MINI
            if (modules[menuFunctions[box]].modes == &instrumentParamModes)
            {
                instrumentParamModes.count = instrumentParamModes.modes.count = miniInstrumentPageCount();
            }
#endif
            modules[menuFunctions[box]].modes->modes.current =
              modules[menuFunctions[box]].module->getCurrentModeIdx();
            modulesMenuModes[box] = &modules[menuFunctions[box]].modes->modes;
        }
        else
        {
            modulesMenuModes[box] = nullptr;
        }
    }

    selectedBox = 0;

    for (int moduleIdx = 0; moduleIdx < kMenuModulesCount; moduleIdx++)
    {
        if (modules[moduleIdx].module == sourceModule)
        {
            for (uint8_t box = 0; box < boxesCount; box++)
            {
                if (menuFunctions[box] == moduleIdx)
                {
                    selectedModuleOnShow = moduleIdx;
                    selectedBox = box;
                    break;
                }
            }
        }
    }

    this->sourceModule = sourceModule;
    isVisible = true;

    setModulePopupFunct();

    sourceModule->hideControlsUnderMiniMenu();

    display.setControlValue(boxMenu, selectedBox);
    display.setControlShow(boxMenu);
    display.refreshControl(boxMenu);

    display.synchronizeRefresh();
}

void InterfaceMenuPopup::hideModulePopup(ModuleBase* modulePtr)
{
    display.setControlHide(boxMenu);

    mtInterface.ip->clearButton(interfaceButtonLeft);
    mtInterface.ip->clearButton(interfaceButtonRight);
    mtInterface.ip->clearButton(interfaceButtonUp);
    mtInterface.ip->clearButton(interfaceButtonDown);
    mtInterface.ip->clearButton(interfaceButtonMiniMiddle);

    mtInterface.ip->clearAllPots();

    display.refreshControl(boxMenu);

    display.synchronizeRefresh();

    isVisible = false;

#ifdef FEATURE_SYNTH_PATCHFX
    if (synthPlayBox(modules[menuFunctions[selectedBox]]))
    {
        switchModuleCallback = nullptr;
        // As Perform on Performance page 2 opens it (Interface::openSynthPlayFrom), except from the two sample pages that finish work of
        // their own (the pages Shift + Perform skips, Interface::trySynthPlayEntry). A refusal (that, or the page is already open) gives the
        // page its keys back, as when its own box is picked
        const bool ownWork = modulePtr == mtInterface.modules[6] || modulePtr == mtInterface.modules[8];
        if (ownWork || !mtInterface.openSynthPlayFrom(modulePtr))
        {
            modulePtr->start(modules[selectedModuleOnShow].defaultOption);
        }
        return;
    }
#endif
    uint8_t moduleToSwitch = modules[menuFunctions[selectedBox]].button;
    uint32_t startOptions = modules[menuFunctions[selectedBox]].defaultOption;

    if (modules[selectedModuleOnShow].button != modules[menuFunctions[selectedBox]].button)
    {
        if (switchModuleCallback != nullptr)
        {
            switchModuleCallback(moduleToSwitch);
            switchModuleCallback = nullptr;
        }
        else
        {
            modulePtr->eventFunct(eventSwitchModule, modulePtr, &moduleToSwitch, &startOptions);
        }
    }
    else
    {
        if (switchModuleCallback != nullptr)
        {
            switchModuleCallback(moduleToSwitch);
            switchModuleCallback = nullptr;
        }
        else
        {
            modulePtr->start(modules[menuFunctions[selectedBox]].defaultOption);
        }
    }
}

void InterfaceMenuPopup::setModulePopupFunct()
{
    mtInterface.ip->clearButtonsRange(interfaceButton0, interfaceButton32);

    mtInterface.ip->setPotObj(interfacePot0, functEncoderPopup);

    mtInterface.ip->setButtonObj(interfaceButtonLeft, buttonPress, functLeftPopup);
    mtInterface.ip->setButtonObj(interfaceButtonRight, buttonPress, functRightPopup);
    mtInterface.ip->setButtonObj(interfaceButtonUp, buttonPress, functUpPopup);
    mtInterface.ip->setButtonObj(interfaceButtonDown, buttonPress, functDownPopup);

    mtInterface.ip->setButtonObj(interfaceButtonMiniMiddle, buttonPress, functMiddlePopup);
}

void InterfaceMenuPopup::handleFailedSwitching()
{
    // source module handles functions assignment
    display.setControlHide(boxMenu);
    display.refreshControl(boxMenu);
    display.synchronizeRefresh();

    isVisible = false;
}

void InterfaceMenuPopup::changeModulePopupValue(int16_t value, uint8_t dir)
{
    if (dir > 0)
    {
        switch (dir)
        {
            case 1:
                selectedBox = selectedBox < kMenuColumnsCount
                                ? ((kMenuRowsCount - 1) * kMenuColumnsCount) + selectedBox
                                : selectedBox - kMenuColumnsCount;
                break;
            case 2:
                selectedBox = selectedBox % kMenuColumnsCount >= kMenuColumnsCount - 1
                                ? selectedBox - (kMenuColumnsCount - 1)
                                : selectedBox + 1;
                break;
            case 3:
                selectedBox = selectedBox >= (kMenuRowsCount - 1) * kMenuColumnsCount
                                ? selectedBox - ((kMenuRowsCount - 1) * kMenuColumnsCount)
                                : selectedBox + kMenuColumnsCount;
                break;
            case 4:
                selectedBox = selectedBox % kMenuColumnsCount == 0
                                ? selectedBox + (kMenuColumnsCount - 1)
                                : selectedBox - 1;
                break;
            default: selectedBox = 0; break;
        }
        if (selectedBox >= kMenuModulesCount)
        {
            selectedBox = kMenuModulesCount - 1;
        }
    }
    else
    {
        if (selectedBox + value < 0)
        {
            selectedBox = 0;
        }
        else if (selectedBox + value > (kMenuModulesCount - 1))
        {
            selectedBox = kMenuModulesCount - 1;
        }
        else
        {
            selectedBox += value;
        }
    }
    display.setControlValue(boxMenu, selectedBox);
    display.refreshControl(boxMenu);
}

void InterfaceMenuPopup::setModulePopupValue(int16_t value)
{
    selectedBox = value;

    display.setControlValue(boxMenu, value);
    display.refreshControl(boxMenu);
}

void InterfaceMenuPopup::changeModuleMode()
{
#ifdef FEATURE_SYNTH_PATCHFX
    if (modules[menuFunctions[selectedBox]].module == &synthPlay)
    {
        return;   // the Synth play box has no modes, it opens on the Menu release (hideModulePopup)
    }
#endif
    ModuleBase* destModule = sourceModule;
    uint32_t options = 0;
    bool srcIsDst = modules[menuFunctions[selectedBox]].module == sourceModule;
    bool destHasModes = modules[menuFunctions[selectedBox]].modes != nullptr;

    if (srcIsDst)
    {
        if (destHasModes)
        {
            int optionsIdx = modules[menuFunctions[selectedBox]].modes->modes.current + 1;
            if (optionsIdx >= modules[menuFunctions[selectedBox]].modes->modes.count)
            {
                optionsIdx = 0;
            }
            options = modules[menuFunctions[selectedBox]].modes->options[optionsIdx];
        }
        else
        {
            if (switchModuleCallback != nullptr)
            {
                uint8_t moduleToSwitch = modules[menuFunctions[selectedBox]].button;
                switchModuleCallback(moduleToSwitch);
                switchModuleCallback = nullptr;
            }
            else
            {
                sourceModule->start(modules[menuFunctions[selectedBox]].defaultOption);
            }
        }

        if (switchModuleCallback != nullptr)
        {
            uint8_t moduleToSwitch = modules[menuFunctions[selectedBox]].button;
            switchModuleCallback(moduleToSwitch);
            switchModuleCallback = nullptr;
        }
        else
        {
            sourceModule->start(options);
        }
    }
    else
    {
        if (destHasModes)
        {
            int optionsIdx = modules[menuFunctions[selectedBox]].modes->modes.current;
            options = modules[menuFunctions[selectedBox]].modes->options[optionsIdx];
        }
        else
        {
            options = modules[menuFunctions[selectedBox]].defaultOption;
        }
        destModule = modules[menuFunctions[selectedBox]].module;
        uint8_t moduleToSwitchButton = modules[menuFunctions[selectedBox]].button;

        if (switchModuleCallback != nullptr)
        {
            switchModuleCallback(moduleToSwitchButton);
            switchModuleCallback = nullptr;
        }
        else
        {
            sourceModule->eventFunct(
              eventSwitchModule, sourceModule, &moduleToSwitchButton, &options);
        }
    }
    if (sourceModule->wasLastSwitchingSuccessfull())
    {
        showModulePopup(destModule);
    }
    else
    {
        handleFailedSwitching();
    }
}

//******************************************************************************************************
static void functLeftPopup()
{
    mtMenuPopup.changeModulePopupValue(0, 4);
}

static void functRightPopup()
{
    mtMenuPopup.changeModulePopupValue(0, 2);
}

static void functUpPopup()
{
    mtMenuPopup.changeModulePopupValue(0, 1);
}

static void functDownPopup()
{
    mtMenuPopup.changeModulePopupValue(0, 3);
}

static void functEncoderPopup(int16_t value)
{
    mtMenuPopup.changeModulePopupValue(value);
}

static void functMiddlePopup()
{
    mtMenuPopup.changeModuleMode();
}

#endif
