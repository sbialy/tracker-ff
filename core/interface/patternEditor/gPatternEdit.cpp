#include "mtCapture.h"
#include "mtNoteName.h"
#include "stereoPairs.h"
#include "tapeFx.h"
#include "mtChord.h"
#include "mtPatternGen.h"
#include "mtFollowChord.h"
#include "config.h"
#include "core/interfacePopups.h"
#include "fileManager.h"
#include "mtAudioExport.h"
#include "mtStructs.h"
#include "patternEditor/patternEditor.h"
#include "performanceMode/performanceMode.h"
#include "scales.h"

#ifdef GUI_HANDLE_SYNTH
#include "Synth.h"
#endif

static const uint16_t framesPlaces[8][4] = {
    { 0 + 1, 423, 800 / 8 - 1, 55 },
    { (800 / 8) * 1 + 1, 423, 800 / 8 - 1, 55 },
    { (800 / 8) * 2 + 1, 423, 800 / 8 - 1, 55 },
    { (800 / 8) * 3 + 1, 423, 800 / 8 - 1, 55 },
    { (800 / 8) * 4 + 1, 423, 800 / 8 - 1, 55 },
    { (800 / 8) * 5 + 1, 423, 800 / 8 - 1, 55 },
    { (800 / 8) * 6 + 1, 423, 800 / 8 - 1, 55 },
    { (800 / 8) * 7 + 1, 423, 800 / 8 - 1, 55 },
};

static const uint16_t framesPopupPlaces[9][4] = {
    { 0 + 1, 58, 800 / 8 - 3, 364 },
    { (800 / 8) * 1 + 1, 58, 800 / 8 - 3, 364 },
    { (800 / 8) * 2 + 1, 58, 800 / 8 - 3, 364 },
    { (800 / 8) * 3 + 1, 58, 800 / 8 - 3, 364 },
    { (800 / 8) * 4 + 1, 58, 800 / 8 - 3, 364 },
    { (800 / 8) * 5 + 1, 58, 800 / 8 - 3, 364 },
    { (800 / 8) * 6 + 1, 58, 800 / 8 - 3, 364 },
    { (800 / 8) * 7 + 1, 58, 800 / 8 - 3, 364 },
    { (800 / 8) * 1 + 1, 58, 800 / 4 - 3, 364 },
};

static const uint8_t fillTypeListCount = 3;
// features-140: idea-gen adds Role to the Note column, idea-groove Quantize to the Micro-move column, both as type 3 of that column
static const uint8_t fillTypeListCountNote = 4;  // the Note column has the fourth type, Role
static const uint8_t fillTypeListCountMicro = 4; // the Micro-move column adds Quantize
const char fillTypeListLabels[5][11] = {
    "Constant",
    "From-To",
    "Random",
    "Role",
    "Quantize",
};
const char* ptrfillTypeListMicroNames[fillTypeListCountMicro] = {
    &fillTypeListLabels[0][0],
    &fillTypeListLabels[1][0],
    &fillTypeListLabels[2][0],
    &fillTypeListLabels[4][0],
};
const char* ptrfillTypeListNames[fillTypeListCountNote] = {
    &fillTypeListLabels[0][0],
    &fillTypeListLabels[1][0],
    &fillTypeListLabels[2][0],
    &fillTypeListLabels[3][0],
};
// the types of the Fill Type list of a column: Note 4 (Role), Micro-move of the mic/vol view 4 (Quantize), the rest 3
static uint8_t fillTypeCountOf(uint8_t editParam, bool micVolView)
{
    if (editParam == cPatternEditor::EditNote) return fillTypeListCountNote;
    if (micVolView && editParam == cPatternEditor::EditFx1) return fillTypeListCountMicro;
    return fillTypeListCount;
}
//------------------------------------------------------------
static const uint8_t fillScaleFilterCount = 2;
const char fillScaleFilterLabels[fillScaleFilterCount][5] = {
    "No",
    "Yes",
};
const char* ptrfillScaleFilterNames[fillScaleFilterCount] = {
    &fillScaleFilterLabels[0][0],
    &fillScaleFilterLabels[1][0],
};
//------------------------------------------------------------
static const uint8_t fillStepCount = 7;
const char fillStepLabels[fillStepCount][11] = {
    "Note", "No Note", "Fx", "No Fx", "Random", "Each", "Euclidean",
};

const char* ptrfillStepNames[fillStepCount] = {
    &fillStepLabels[0][0], &fillStepLabels[1][0], &fillStepLabels[2][0], &fillStepLabels[3][0],
    &fillStepLabels[4][0], &fillStepLabels[5][0], &fillStepLabels[6][0],
};
//------------------------------------------------------------

void cPatternEditor::initDisplayControls()
{
    strControlProperties prop;
    // ramka
    frameData.placesCount = 8;
    frameData.startPlace = 0;
    frameData.places[0] = &framesPlaces[0][0];
    frameData.places[1] = &framesPlaces[1][0];
    frameData.places[2] = &framesPlaces[2][0];
    frameData.places[3] = &framesPlaces[3][0];
    frameData.places[4] = &framesPlaces[4][0];
    frameData.places[5] = &framesPlaces[5][0];
    frameData.places[6] = &framesPlaces[6][0];
    frameData.places[7] = &framesPlaces[7][0];
    prop.x = 0;
    prop.y = 0;
    prop.w = 0;
    prop.h = 0;
    prop.style = 0;
    prop.value = 0;
    prop.data = &frameData;
    frameControl = display.createControl<cFrame>(&prop);

    strControlProperties prop2;

    for (uint8_t i = 0; i < 8; i++)
    {
        prop2.text = (char*)"";
        prop2.colors = display.getTheme().activeLabelsColors;

        prop2.style = (controlStyleCenterX | controlStyleFont3 | controlStyleCenterY);
        prop2.x = (800 / 8) * i + (800 / 16);
        prop2.w = 800 / 8 - 6;
        prop2.y = 424;
        prop2.h = 55;

        label[i] = display.createControl<cLabel>(&prop2);
    }

    prop2.text = nullptr;
    prop2.colors = nullptr;
    prop2.value = 255;
    prop2.style = controlStyleNoTransparency | controlStyleShow;
    prop2.x = 0;
    prop2.w = 800;
    prop2.y = 425;
    prop2.h = 54;

    bgLabel = display.createControl<cBgLabel>(&prop2);

    //=====================================================================================================
    // POPUP
    //=====================================================================================================
    labelDataRed.line.color = display.getTheme().red;
    labelDataRed.line.x1 = -40;
    labelDataRed.line.y1 = 50;
    labelDataRed.line.x2 = 40;
    labelDataRed.line.y2 = 50;

    labelDataGreen.line.color = display.getTheme().green;
    labelDataGreen.line.x1 = -40;
    labelDataGreen.line.y1 = 50;
    labelDataGreen.line.x2 = 40;
    labelDataGreen.line.y2 = 50;

    labelDataMore.dotIndicator.count = 3;
    labelDataMore.dotIndicator.current = 0;

    // lista 1
    prop.x = (800 / 8) * (1) + 1;
    prop.y = 58;
    prop.w = 800 / 8 - 3;
    prop.h = 140 + 8 * 28;
    prop.colors = nullptr;
    prop.style = controlStyleBackground |
                 (display.getTheme().bottomScreenShadow > 0 ? controlStyleBottomShadow : 0);
    prop.data = &fillTypeList;
    param1PopupListControl = display.createControl<cList>(&prop);

    // lista 2
    prop.x = (800 / 8) * (4) + 1;
    prop.data = &fillScaleFilterList;
    param2PopupListControl = display.createControl<cList>(&prop);

    // lista 3
    prop.x = (800 / 8) * (0) + 1;
    prop.data = &fillStepList;
    param3PopupListControl = display.createControl<cList>(&prop);

    // lista instrumentów
    prop.x = (800 / 8) * (4) + 1;
    prop.data = &fillInstrumentsFromList;
    intstrumentsFromPopupListControl = display.createControl<cList>(&prop);
    prop.x = (800 / 8) * (5) + 1;
    prop.data = &fillInstrumentsToList;
    intstrumentsToPopupListControl = display.createControl<cList>(&prop);

    // bar val1
    prop.data = nullptr;
    prop.x = (800 / 8) * (2) + 1;
    prop.style = controlStyleValue_0_100 | controlStyleBackground |
                 (display.getTheme().barShadow > 0 ? controlStyleGradient : 0) |
                 (display.getTheme().bottomScreenShadow > 0 ? controlStyleBottomShadow : 0);
    val1PopupBar = display.createControl<cBar>(&prop);

    // bar val2
    prop.x = (800 / 8) * (3) + 1;
    val2PopupBar = display.createControl<cBar>(&prop);

    // bar val3
    prop.x = (800 / 8) * (1) + 1;
    val3PopupBar = display.createControl<cBar>(&prop);

    prop.x = (800 / 8) * (6) + 1;
    prop.value = -1;
    valCancelEmptyPopupBar = display.createControl<cBar>(&prop);

    prop.x = (800 / 8) * (7) + 1;
    valFillEmptyPopupBar = display.createControl<cBar>(&prop);

    // label tytulowy popupu
    prop.value = 0;
    prop.style = (controlStyleCenterY | controlStyleFont4 | controlStyleBackground);
    prop.colors = display.getTheme().topBarLabelColors;
    prop.x = 0;
    prop.y = 28;
    prop.w = 799;
    prop.h = 27;
    patternPopupTitleLabel = display.createControl<cLabel>(&prop);

    // label tla
    prop.style = (controlStyleBackground | controlStyleCenterX | controlStyleNoTransparency);
    prop.colors = display.getTheme().patternFillBgLabelColors;
    prop.x = 400;
    prop.y = 28 + 4;
    prop.w = 800;
    prop.h = 193 + 7 * 28;
    patternPopupLabel = display.createControl<cLabel>(&prop);

    //=====================================================================================================
    //=====================================================================================================
    //=====================================================================================================

    uint32_t commonStyle =
      controlStyleFont4 |
      (mtConfig.general.numberingMode == NumberingMode::kHexadecimal ? controlStyleHexNumbers : 0) |
      (mtConfig.general.numberingMode == NumberingMode::kDecimalWithStepsFrom1
         ? controlStyleStartNumbersFrom1
         : 0) |
      (display.getTheme().bottomScreenShadow > 0 ? controlStyleBottomShadow : 0) |
      (display.getTheme().patternEditorPlayheadShadow > 0 ? controlStyleGradient : 0);

    prop.style = commonStyle;
    prop.x = 0;
    prop.y = mtConfig.general.patternInfo != 0 ? 0 : 28;
    prop.w = 800;
    prop.h = mtConfig.general.patternInfo != 0 ? 423 : 395;
    prop.colors = display.getTheme().patternTrackerColors;
    prop.data = &trackerPattern;
    prop.value = patternViewMode;
    verticalPatternControl = display.createControl<cTracker>(&prop);

    //	prop.style =  (mtConfig.general.hexMode ? controlStyleHexNumbers : 0);
    ////	prop.x = 0;
    ////	prop.y =  mtConfig.general.patternInfo != 1 ? 0 : 28;
    ////	prop.w = 800;
    ////	prop.h = mtConfig.general.patternInfo != 1 ? 423 : 395;
    //	prop.colors = (uint32_t*)patternTrackerColors;
    //	prop.data = &trackerPattern;
    //	prop.value = patternViewMode;
    //	arrangementControl = display.createControl<cArrangement>(&prop);

    prop.style = commonStyle;
    //	prop.x = 0;
    //	prop.y =  mtConfig.general.patternInfo != 1 ? 0 : 28;
    //	prop.w = 800;
    //	prop.h = mtConfig.general.patternInfo != 1 ? 423 : 395;
    prop.colors = display.getTheme().patternTrackerColors;
    prop.data = &trackerPattern;
    prop.value = patternViewMode;
    horizontalPatternControl = display.createControl<cHorizontalTracker>(&prop);

    switch (mtConfig.general.patternArrangement)
    {
        case PatternArrangement::kHorizontal:
        {
            patternControl = horizontalPatternControl;
            if (trackerPattern.middleVisibleStep < 5)
            {
                trackerPattern.middleVisibleStep = 5;
            }
            break;
        }
        // case 2: patternControl = arrangementControl; break;
        default: patternControl = verticalPatternControl; break;
    }
}

void cPatternEditor::showDefaultScreen()
{
    showTitleBar();

    showPattern(1);
    showLength(1);
    showStep();

    frameData.places[0] = &framesPlaces[0][0];
    frameData.places[1] = &framesPlaces[1][0];
    frameData.places[2] = &framesPlaces[2][0];
    frameData.places[3] = &framesPlaces[3][0];
    frameData.places[4] = &framesPlaces[4][0];
    frameData.places[5] = &framesPlaces[5][0];
    frameData.places[6] = &framesPlaces[6][0];
    frameData.places[7] = &framesPlaces[7][0];

    activateLabelsBorder();

    display.setControlShow(bgLabel);
    display.refreshControl(bgLabel);

    display.setControlShow(patternControl);
    display.refreshControl(patternControl);

    mtPopups.hideInfoPopup();

    display.synchronizeRefresh();
}

void cPatternEditor::showEditModeLabels()
{
    display.setControlColors(label[3], display.getTheme().activeLabelsColors);
    display.setControlColors(label[4], display.getTheme().activeLabelsColors);
    display.setControlColors(label[5], display.getTheme().activeLabelsColors);
    display.setControlColors(label[6], display.getTheme().activeButtonLabelsColors);
    display.setControlColors(label[7], display.getTheme().activeLabelsColors);

    display.refreshControl(label[3]);
    display.refreshControl(label[4]);
    display.refreshControl(label[5]);
    display.refreshControl(label[6]);
    display.refreshControl(label[7]);

    display.synchronizeRefresh();
}

void cPatternEditor::hideEditModeLabels()
{
    display.setControlColors(label[3], display.getTheme().inactiveLabelsColors);
    //	display.setControlColors(label[4], display.getTheme().inactiveLabelsColors);
    display.setControlColors(label[5], display.getTheme().inactiveLabelsColors);
    display.setControlColors(label[6], display.getTheme().inactiveButtonLabelsColors);
    display.setControlColors(label[7], display.getTheme().inactiveLabelsColors);

    display.refreshControl(label[3]);
    display.refreshControl(label[4]);
    display.refreshControl(label[5]);
    display.refreshControl(label[6]);
    display.refreshControl(label[7]);

    display.synchronizeRefresh();
}

static elapsedMillis lastShownPattern_blinkTimer;

void cPatternEditor::showPattern(uint8_t forceShow, uint8_t shiftPressed)
{
    uint16_t patternToShow = sequencer.isPerformanceMode() ? 4444 : mtProject.values.actualPattern;
    uint16_t nextSequential = sequencer.sequencialSwitch_GetNext();

    if (lastShownPatternOnTitleBar != patternToShow || forceShow)
    {
        lastShownPatternOnTitleBar = patternToShow;
        showTitleBarPattern();
    }

    if (fillState)
        return;
    if (shiftPressed)
        return;
    if (actualActionButtonsPage != 0)
        return;

    patternToShow = mtProject.values.actualPattern;

    // blink czy nie?
    if (nextSequential > 0)
    {
        patternToShow = nextSequential;

        if (lastShownPattern_blinkState == 0)
        {
            // start blinking, it will blink between states 1 and 2
            lastShownPattern_blinkState = 1;
        }
    }
    else if (lastShownPattern_blinkState != 0)
    {
        lastShownPattern_blinkState = 0;
        display.setControlColors(label[0], display.getTheme().activeLabelsColors);
        display.refreshControl(label[0]);
    }

    // refresh value
    if (lastShownPattern != patternToShow || forceShow)
    {
        lastShownPattern = patternToShow;
        const char* numberFormat =
          mtConfig.general.numberingMode == NumberingMode::kHexadecimal ? "%02X" : "%d";

        snprintf(cPattern, 5, numberFormat, patternToShow);
        if (lastShownPattern_blinkState == 0)
        {
            display.setControlColors(label[0], display.getTheme().activeLabelsColors);
        }
        display.setControlText2(label[0], cPattern);
        display.refreshControl(label[0]);
    }

    // refresh colors
    if (lastShownPattern_blinkState != 0 && lastShownPattern_blinkTimer >= 200)
    {
        lastShownPattern_blinkTimer = 0;

        if (lastShownPattern_blinkState == 1)
        {
            lastShownPattern_blinkState = 2;
            display.setControlColors(label[0], display.getTheme().redBlinkLabelColors);
        }
        else if (lastShownPattern_blinkState == 2)
        {
            lastShownPattern_blinkState = 1;
            display.setControlColors(label[0], display.getTheme().activeLabelsColors);
        }
        display.refreshControl(label[0]);
    }
}

void cPatternEditor::showLength(uint8_t forceShow)
{
    if (fillState)
        return;
    if (actualActionButtonsPage != 0)
        return;

    const char* numberFormat =
      mtConfig.general.numberingMode == NumberingMode::kHexadecimal ? "%02X" : "%d";
    const Sequencer::strPattern* pattern = sequencer.getPatternToUI();
    uint8_t localLength = pattern->track[0].length + 1;
    // polymeter: "track/pattern" when the cursor track has its own length
    uint8_t trackLength = Sequencer::getTrackLastStep(pattern, trackerPattern.actualTrack) + 1;
    uint16_t shown = uint16_t(localLength | (trackLength << 8));

    if (lastLength != shown || forceShow)
    {
        lastLength = shown;
        if (trackLength != localLength)
        {
            const char* polyFormat =
              mtConfig.general.numberingMode == NumberingMode::kHexadecimal ? "%02X/%02X" : "%d/%d";
            sprintf(cLength, polyFormat, trackLength, localLength);
        }
        else
            sprintf(cLength, numberFormat, localLength);
        display.setControlText2(label[1], cLength);
        display.refreshControl(label[1]);
    }
}

void cPatternEditor::showStep()
{
    if (actualActionButtonsPage != 0)
        return;

    sprintf(cStep, "%d", mtProject.values.patternEditStep);

    display.setControlText2(label[2], cStep);
    display.refreshControl(label[2]);
}

void cPatternEditor::refreshPatternParams()
{
    showPattern();
    showLength();
}

//##############################################################################################
//###############################             FILL             #################################
//##############################################################################################

void cPatternEditor::showFillNote()
{
    // scale
    fillScaleFilterList.linesCount = 13;
    fillScaleFilterList.start = fillData[editParam].param;
    fillScaleFilterList.length = MAX_SCALE;
    fillScaleFilterList.data = (char**)(&scaleNames);
    fillScaleFilterList.lineWidthMax = 800 / 8 - 30;
    fillScaleFilterList.lineTextLenMax = 15;

    display.setControlData(param2PopupListControl, &fillScaleFilterList);

    display.setControlValue(label[2], 0);
    display.setControlText(label[2], "Scale");
    display.setControlText2(label[2], "");
}

void cPatternEditor::fillInstrumentNames()
{
    for (int i = 0; i < kSampleInstrumentsCount; i++)
    {
        if (mtProject.instrument[i].isActive)
        {
            strncpy(&interfaceGlobals.intrumentsNames[i][0],
                    mtProject.instrument[i].sample.file_name,
                    SAMPLE_NAME_SIZE);
        }
        else
        {
            strcpy(&interfaceGlobals.intrumentsNames[i][0], "- empty -");
        }

        interfaceGlobals.ptrIntrumentsNames[i] = &interfaceGlobals.intrumentsNames[i][0];
    }
    for (int i = 0; i < kMidiInstrumentsCount; i++)
    {
        sprintf(
          &interfaceGlobals.intrumentsNames[kSampleInstrumentsCount + i][0], "MIDI %d", i + 1);
        interfaceGlobals.ptrIntrumentsNames[kSampleInstrumentsCount + i] =
          &interfaceGlobals.intrumentsNames[kSampleInstrumentsCount + i][0];
    }

#ifdef FEATURE_SYNTH
    for (int i = 0; i < kSynthInstrumentsCount; i++)
    {
        int listPos = i + kMidiInstrumentsCount + kSampleInstrumentsCount;

        strncpy(interfaceGlobals.intrumentsNames[listPos],
                synth->getSynthName(i).c_str(),
                SAMPLE_NAME_SIZE);

        interfaceGlobals.ptrIntrumentsNames[listPos] = interfaceGlobals.intrumentsNames[listPos];
    }
#endif
}

void cPatternEditor::showFillInstr()
{
    // display.setControlHide(param2PopupListControl);
    display.setControlHide(label[2]);

    fillInstrumentNames();

    fillInstrumentsFromList.linesCount = 13;
    fillInstrumentsFromList.start = fillData[editParam].from;
    fillInstrumentsFromList.length = kTotalInstrumentsCount;
    fillInstrumentsFromList.data = interfaceGlobals.ptrIntrumentsNames;
    fillInstrumentsFromList.lineWidthMax = 800 / 8 - 30;
    fillInstrumentsFromList.lineTextLenMax = 15;
    display.setControlPosition(intstrumentsFromPopupListControl, (800 / 8) * (4) + 1, -1);
    display.setControlData(intstrumentsFromPopupListControl, &fillInstrumentsFromList);

    fillInstrumentsToList.linesCount = 13;
    fillInstrumentsToList.start = fillData[editParam].to;
    fillInstrumentsToList.length = kTotalInstrumentsCount;
    fillInstrumentsToList.data = interfaceGlobals.ptrIntrumentsNames;
    fillInstrumentsToList.lineWidthMax = 800 / 8 - 30;
    fillInstrumentsToList.lineTextLenMax = 15;
    display.setControlPosition(intstrumentsToPopupListControl, (800 / 8) * (5) + 1, -1);
    display.setControlData(intstrumentsToPopupListControl, &fillInstrumentsToList);

    display.setControlShow(intstrumentsFromPopupListControl);
    display.setControlHide(val1PopupBar);

    if (fillPlace == 2)
    {
        fillPlace = 0;
    }
}

void cPatternEditor::showFillMicVol()
{
    display.setControlHide(label[2]);
    display.setControlHide(param2PopupListControl);

    if (fillPlace == 2)
    {
        fillPlace = 0;
    }

    refreshFillFrom();
    refreshFillTo();
}

void cPatternEditor::showFillFx()
{
    // fx
    fillFxTypeList.linesCount = 13;
    fillFxTypeList.start = fillData[editParam].param + 1;
    fillFxTypeList.length = FX_COUNT + 1 - FX_COUNT_HIDDEN_FXes;
    fillFxTypeList.data = (char**)(&interfaceGlobals.ptrAllFxNamesShort);
    fillFxTypeList.lineWidthMax = 800 / 8 - 30;
    fillFxTypeList.lineTextLenMax = 15;

    display.setControlData(param2PopupListControl, &fillFxTypeList);

    refreshFillParam();
    refreshFillFrom();
    refreshFillTo();
}

void cPatternEditor::showFillPopup()
{
    uint8_t fillIdx = getFillDataIdx();
    const uint8_t typeCount = fillTypeCountOf(editParam, isMicVolView);
    if (fillData[fillIdx].type >= typeCount)
        fillData[fillIdx].type = 0;

    if (fillData[fillIdx].oneValue() || isFillRole())
    {
        if (fillPlace > 4)
            fillPlace = 4;
        if (isFillRole() && fillPlace == 0) // the Where? list is not there for a role
            fillPlace = 3;
    }
    else
    {
        if (fillPlace > 5)
            fillPlace = 5;
    }
    if (fillData[EditNote].from == 0) // first time open, init to defaults
    {
        fillData[EditNote].from = mtProject.values.padBoardRootNote;
        fillData[EditNote].to = mtProject.values.padBoardRootNote;
        fillData[EditNote].param = mtProject.values.padBoardScale;
    }

    frameData.places[0] = &framesPopupPlaces[0][0];
    frameData.places[1] = &framesPopupPlaces[1][0];
    frameData.places[2] = &framesPopupPlaces[2][0];
    frameData.places[3] = &framesPopupPlaces[3][0];
    frameData.places[4] = &framesPopupPlaces[4][0];
    frameData.places[5] = &framesPopupPlaces[5][0];
    frameData.places[6] = &framesPopupPlaces[6][0];
    frameData.places[7] = &framesPopupPlaces[7][0];

    // step
    fillStepList.linesCount = fillStepCount;
    fillStepList.start = fillData[fillIdx].fillStep;
    fillStepList.length = fillStepCount;
    fillStepList.data = (char**)(&ptrfillStepNames);
    fillStepList.lineWidthMax = 800 / 8 - 30;
    fillStepList.lineTextLenMax = 11;

    display.setControlPosition(param3PopupListControl, (800 / 8) * (0) + 1, -1);
    display.setControlData(param3PopupListControl, &fillStepList);
    display.setControlShow(param3PopupListControl);

    display.setControlValue(label[0], 0);
    display.setControlText(label[0], "Where?");
    display.setControlText2(label[0], "");

    // typ
    fillTypeList.linesCount = typeCount;
    fillTypeList.start = fillData[fillIdx].type;
    fillTypeList.length = typeCount;
    fillTypeList.data = (isMicVolView && editParam == EditFx1) ? (char**)(&ptrfillTypeListMicroNames) : (char**)(&ptrfillTypeListNames);
    fillTypeList.lineWidthMax = 800 / 8 - 30;
    fillTypeList.lineTextLenMax = 11;

    display.setControlPosition(param1PopupListControl, (800 / 8) * (3) + 1, -1);
    display.setControlData(param1PopupListControl, &fillTypeList);
    display.setControlValue(param1PopupListControl, fillData[fillIdx].type);

    display.setControlText(label[3], "Fill Type");
    display.setControlValue(label[3], 0);

    // density
    display.setControlValue(label[1], 1);
    display.setControlText(label[1], "Density");
    display.setControlText2(label[1], "");
    display.setControlPosition(val3PopupBar, (800 / 8) * (1) + 1, -1);
    display.setControlValue(val3PopupBar, fillData[fillIdx].density[fillDensityStep(fillIdx)]);

    // val to/from
    display.setControlPosition(val1PopupBar, (800 / 8) * (4) + 1, -1);
    display.setControlPosition(val2PopupBar, (800 / 8) * (5) + 1, -1);

    // param
    fillEmptyList.linesCount = 13;
    fillEmptyList.start = 0;
    fillEmptyList.length = 0;
    fillEmptyList.data = NULL;
    display.setControlPosition(param2PopupListControl, (800 / 8) * (2) + 1, -1);
    display.setControlData(param2PopupListControl, &fillEmptyList);
    display.setControlValue(param2PopupListControl, -1);

    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlStyle(label[i],
                                controlStyleCenterX | controlStyleCenterY | controlStyleFont3 |
                                  controlStyleShow);
        display.setControlStyle2(label[i],
                                 controlStyleCenterX | controlStyleCenterY | controlStyleFont2);
        display.setControlColors(label[i], display.getTheme().activeLabelsColors);
        display.refreshControl(label[i]);
    }

    display.setControlShow(val1PopupBar);
    display.setControlShow(val2PopupBar);
    display.setControlHide(intstrumentsFromPopupListControl);
    display.setControlHide(intstrumentsToPopupListControl);

    display.setControlShow(val3PopupBar);
    display.setControlShow(valCancelEmptyPopupBar);
    display.setControlShow(valFillEmptyPopupBar);
    display.setControlShow(param3PopupListControl);
    display.setControlShow(param2PopupListControl);
    display.setControlShow(param1PopupListControl);

    display.setControlValue(label[6], 0);
    display.setControlValue(label[7], 0);
    display.setControlText(label[6], "Cancel");
    display.setControlText2(label[6], "");
    display.setControlText(label[7], "Fill");
    display.setControlText2(label[7], "");

    // pozostale
    switch (editParam)
    {
        case 0:
            showFillNote();
            display.setControlText(patternPopupTitleLabel, " Fill Notes");
            break;
        case 1:
            showFillInstr();
            display.setControlText(patternPopupTitleLabel, " Fill Instruments");
            break;
        case 2:
            if (isMicVolView)
            {
                showFillMicVol();
                display.setControlText(patternPopupTitleLabel, " Fill Micro-move");
            }
            else
            {
                showFillFx();
                display.setControlText(patternPopupTitleLabel, " Fill Fx 1");
            }
            break;
        case 3:
            if (isMicVolView)
            {
                showFillMicVol();
                display.setControlText(patternPopupTitleLabel, " Fill Volume");
            }
            else
            {
                showFillFx();
                display.setControlText(patternPopupTitleLabel, " Fill Fx 2");
            }
            break;

        default: display.setControlText(patternPopupTitleLabel, " Fill"); break;
    }

    display.setControlValue(bgLabel, 255);

    display.refreshControl(val1PopupBar);
    display.refreshControl(val3PopupBar);
    display.refreshControl(valCancelEmptyPopupBar);
    display.refreshControl(valFillEmptyPopupBar);
    display.refreshControl(param3PopupListControl);
    display.refreshControl(param2PopupListControl);
    display.refreshControl(param1PopupListControl);

    display.setControlShow(patternPopupLabel);
    display.refreshControl(patternPopupLabel);
    display.setControlShow(patternPopupTitleLabel);
    display.refreshControl(patternPopupTitleLabel);

    display.refreshControl(bgLabel);

    display.setControlHide(patternControl);
    display.refreshControl(patternControl);

    refreshFillType();
    refreshFillPlace();
    refreshFillDensity();
    activateFillPopupBorder();

    display.synchronizeRefresh();
}

void cPatternEditor::refreshFillType()
{
    uint8_t fillIdx = getFillDataIdx();

    display.setControlValue(param1PopupListControl, fillData[fillIdx].type);
    display.refreshControl(param1PopupListControl);

    fillText1[0] = 0;
    fillText2[0] = 0;

    // a role has no Where? list (it fills the whole selection) and no To
    const bool role = isFillRole();
    if (role)
    {
        display.setControlHide(param3PopupListControl);
        display.setControlText(label[0], "");
        display.setControlText2(label[0], "");
    }
    else
    {
        display.setControlShow(param3PopupListControl);
        display.setControlText(label[0], "Where?");
        display.setControlText2(label[0], "");
    }
    display.refreshControl(label[0]);
    display.refreshControl(param3PopupListControl);

    if (fillData[fillIdx].oneValue() || role)
    {
        display.setControlValue(val2PopupBar, -1);
        display.setControlText(label[5], "");
        display.setControlText2(label[5], "");
    }
    else
    {
        display.setControlText(label[4], "From");
        display.setControlText(label[5], "To");
    }

    if (editParam == EditNote)
    {
        display.setControlText2(label[4], (char*)noteName(fillData[fillIdx].from));
        display.setControlValue(val1PopupBar, (fillData[fillIdx].from * 100) / (127));

        if (role)
        {
            display.setControlText(label[4], "Role");
            display.setControlText2(label[4], patternGen::roleName(fillData[fillIdx].role));
            display.setControlValue(val1PopupBar,
                                    (fillData[fillIdx].role * 100) / (patternGen::roleCount - 1));
        }
        else if (fillData[fillIdx].oneValue())
        {
            display.setControlText(label[4], "Note");
        }
        else
        {
            display.setControlValue(val2PopupBar, (fillData[fillIdx].to * 100) / (127));
            display.setControlText2(label[5], (char*)noteName(fillData[fillIdx].to));
        }
    }
    else if (editParam == EditInstr)
    {
        if (fillData[fillIdx].from < kSampleInstrumentsCount)
            sprintf(fillText1, "%d", (fillData[fillIdx].from + 1));
        else
            sprintf(fillText1, "%d", (fillData[fillIdx].from + 3));
        display.setControlText2(label[4], fillText1);
        display.setControlValue(intstrumentsFromPopupListControl, fillData[fillIdx].from);

        if (fillData[fillIdx].oneValue())
        {
            display.setControlText(label[4], "Instrument");
        }
        else
        {
            if (fillData[fillIdx].to < kSampleInstrumentsCount)
                sprintf(fillText2, "%d", (fillData[fillIdx].to + 1));
            else
                sprintf(fillText2, "%d", (fillData[fillIdx].to + 3));
            display.setControlText2(label[5], fillText2);
            display.setControlValue(intstrumentsToPopupListControl, fillData[fillIdx].to);
        }
    }
    else if (editParam == EditFx1 || editParam == EditFx2)
    {
        sprintf(fillText1, "%d", (fillData[fillIdx].from));
        display.setControlText2(label[4], fillText1);

        if (isMicVolView)
        {
            display.setControlValue(val1PopupBar, fillData[fillIdx].from);
            if (isQuantizeFill())
            {
                display.setControlText(label[4], "Strength");
            }
            else if (fillData[fillIdx].oneValue())
            {
                display.setControlText(label[4], editParam == EditFx1 ? "Micro-move" : "Volume");
            }
            else
            {
                sprintf(fillText2, "%d", (fillData[fillIdx].to));
                display.setControlText2(label[5], fillText2);
                display.setControlValue(val2PopupBar, fillData[fillIdx].to);
            }
        }
        else
        {
            display.setControlValue(val1PopupBar, (fillData[fillIdx].from * 100) / (255));

            if (fillData[fillIdx].oneValue())
            {
                display.setControlText(label[4], "Fx Value");
            }
            else
            {
                sprintf(fillText2, "%d", (fillData[fillIdx].to));
                display.setControlText2(label[5], fillText2);
                display.setControlValue(val2PopupBar, (fillData[fillIdx].to * 100) / (255));
            }
        }
    }

    refreshFillFrom();
    refreshFillTo();
    refreshFillDensity(); // a role shows the Random density, the others the one of their Where? mode

    display.setControlText(label[7], isQuantizeFill() ? "Quantize" : "Fill");
    display.refreshControl(label[7]);

    display.refreshControl(val1PopupBar);
    display.refreshControl(val2PopupBar);

    display.refreshControl(label[2]);
    display.refreshControl(label[3]);
    display.refreshControl(label[4]);
    display.refreshControl(label[5]);
}

void cPatternEditor::refreshFillFrom()
{
    uint8_t fillIdx = getFillDataIdx();

    fillText1[0] = 0;
    if (editParam == EditNote && isFillRole())
    {
        display.setControlText2(label[4], patternGen::roleName(fillData[fillIdx].role));
        display.setControlValue(val1PopupBar,
                                (fillData[fillIdx].role * 100) / (patternGen::roleCount - 1));
    }
    else if (editParam == EditNote)
    {
        display.setControlText2(label[4], (char*)noteName(fillData[fillIdx].from));
        display.setControlValue(val1PopupBar, (fillData[fillIdx].from * 100) / (127));
    }
    else if (editParam == EditInstr)
    {
        if (fillData[fillIdx].from < kSampleInstrumentsCount)
            sprintf(fillText1, "%d", (fillData[fillIdx].from + 1));
        else
            sprintf(fillText1, "%d", (fillData[fillIdx].from + 3));
        display.setControlText2(label[4], fillText1);
        display.refreshControl(label[4]);

        display.setControlHide(val1PopupBar);
        display.setControlShow(intstrumentsFromPopupListControl);
        display.setControlValue(intstrumentsFromPopupListControl, fillData[fillIdx].from);
        display.refreshControl(intstrumentsFromPopupListControl);
    }
    else if (editParam == EditFx1 || editParam == EditFx2)
    {
        if (isMicVolView)
        {
            if (fillData[fillIdx].from < 0)
                fillData[fillIdx].from = 0;
            if (fillData[fillIdx].from > 100)
                fillData[fillIdx].from = 100;

            uint8_t fxType = editParam == EditFx1 ? sequencer.fx.FX_TYPE_MICROMOVE
                                                  : sequencer.fx.FX_TYPE_VOLUME;
            if (isQuantizeFill())
            {
                // strength percent (0 = nothing moves, 100 = on the grid), not a micromove value
                fillData[fillIdx].quantize = clamp<int16_t>(fillData[fillIdx].quantize, 0, 100);
                snprintf(fillText1, fillTextLen, "%d%%", int(fillData[fillIdx].quantize));
                display.setControlText2(label[4], fillText1);
                display.setControlValue(val1PopupBar, fillData[fillIdx].quantize);
            }
            else
            {
                sequencer.makeFxValLabelWithAlgin(fillText1,
                                                  fillTextLen,
                                                  fxType,
                                                  fillData[fillIdx].from,
                                                  Sequencer::fxValLabelAlign_center);
                display.setControlText2(label[4], fillText1);
                display.setControlValue(val1PopupBar, fillData[fillIdx].from);
            }
        }
        else
        {
            int16_t min_fx =
              sequencer.getFxMin(interfaceGlobals.fxNameToId(fillData[fillIdx].param));

            int16_t max_fx =
              sequencer.getFxMax(interfaceGlobals.fxNameToId(fillData[fillIdx].param));

            if (fillData[fillIdx].from < min_fx)
                fillData[fillIdx].from = min_fx;
            if (fillData[fillIdx].from > max_fx)
                fillData[fillIdx].from = max_fx;

            //		int16_t valToView = sequencer.getFxValueCorrection(
            //				interfaceGlobals.fxIDs[fillData[editParam].param],
            //				fillData[editParam].from);

            sequencer.makeFxValLabelWithAlgin(fillText1,
                                              fillTextLen,
                                              interfaceGlobals.fxNameToId(fillData[fillIdx].param),
                                              fillData[fillIdx].from,
                                              Sequencer::fxValLabelAlign_center);

            display.setControlText2(label[4], fillText1);

            // An FX with a single value, like Off, has no range to place the bar in.
            int16_t range_fx = max_fx - min_fx;
            display.setControlValue(
              val1PopupBar,
              range_fx > 0 ? ((fillData[fillIdx].from - min_fx) * 100) / range_fx : 0);
        }
    }

    display.setControlValue(label[4], 1);
    display.refreshControl(label[4]);
    display.refreshControl(val1PopupBar);
}

void cPatternEditor::refreshFillTo()
{
    uint8_t fillIdx = getFillDataIdx();

    fillText2[0] = 0;

    if (fillData[fillIdx].oneValue() || isFillRole())
    {
        display.setControlText(label[5], "");
        display.setControlText2(label[5], "");
        display.refreshControl(label[5]);

        display.setControlValue(val2PopupBar, -1);
        display.refreshControl(val2PopupBar);
        display.setControlData(intstrumentsToPopupListControl, &fillEmptyList);
        display.setControlValue(intstrumentsToPopupListControl, -1);
        display.refreshControl(intstrumentsToPopupListControl);
        return;
    }

    if (editParam == EditNote)
    {
        display.setControlText2(label[5], (char*)noteName(fillData[fillIdx].to));
        display.setControlValue(val2PopupBar, (fillData[fillIdx].to * 100) / (127));
        display.refreshControl(label[5]);
    }
    else if (editParam == EditInstr)
    {
        if (fillData[fillIdx].to < kSampleInstrumentsCount)
            sprintf(fillText2, "%d", (fillData[fillIdx].to + 1));
        else
            sprintf(fillText2, "%d", (fillData[fillIdx].to + 3));
        display.setControlText2(label[5], fillText2);
        display.refreshControl(label[5]);

        display.setControlHide(val2PopupBar);
        display.setControlShow(intstrumentsToPopupListControl);
        display.setControlData(intstrumentsToPopupListControl, &fillInstrumentsToList);
        display.setControlValue(intstrumentsToPopupListControl, fillData[fillIdx].to);
        display.refreshControl(intstrumentsToPopupListControl);
    }
    else if (editParam == EditFx1 || editParam == EditFx2)
    {
        if (isMicVolView)
        {
            if (fillData[fillIdx].to < 0)
                fillData[fillIdx].to = 0;
            if (fillData[fillIdx].to > 100)
                fillData[fillIdx].to = 100;

            uint8_t fxType = editParam == EditFx1 ? sequencer.fx.FX_TYPE_MICROMOVE
                                                  : sequencer.fx.FX_TYPE_VOLUME;
            sequencer.makeFxValLabelWithAlgin(fillText2,
                                              fillTextLen,
                                              fxType,
                                              fillData[fillIdx].to,
                                              Sequencer::fxValLabelAlign_center);
            display.setControlText2(label[5], fillText2);
            display.setControlValue(val2PopupBar, fillData[fillIdx].to);
            display.refreshControl(label[5]);
        }
        else
        {
            int16_t min_fx =
              sequencer.getFxMin(interfaceGlobals.fxNameToId(fillData[fillIdx].param));
            int16_t max_fx =
              sequencer.getFxMax(interfaceGlobals.fxNameToId(fillData[fillIdx].param));

            if (fillData[fillIdx].to < min_fx)
                fillData[fillIdx].to = min_fx;
            if (fillData[fillIdx].to > max_fx)
                fillData[fillIdx].to = max_fx;

            //		int16_t valToView = sequencer.getFxValueCorrection(
            //				interfaceGlobals.fxIDs[fillData[editParam].param],
            //				fillData[editParam].to);
            //
            //		sprintf(fillText2, "%d", (valToView));
            //

            sequencer.makeFxValLabelWithAlgin(fillText2,
                                              fillTextLen,
                                              interfaceGlobals.fxNameToId(fillData[fillIdx].param),
                                              fillData[fillIdx].to,
                                              Sequencer::fxValLabelAlign_center);

            display.setControlText2(label[5], fillText2);

            // An FX with a single value, like Off, has no range to place the bar in.
            int16_t range_fx = max_fx - min_fx;
            display.setControlValue(
              val2PopupBar, range_fx > 0 ? ((fillData[fillIdx].to - min_fx) * 100) / range_fx : 0);
            display.refreshControl(label[5]);
        }
    }

    display.setControlValue(label[5], 1);
    display.refreshControl(val2PopupBar);
}

void cPatternEditor::refreshFillParam()
{
    if (editParam == EditNote)
    {
        display.setControlValue(param2PopupListControl, fillData[editParam].param);
        display.setControlShow(param2PopupListControl);
        display.refreshControl(param2PopupListControl);
    }
    else if ((editParam == EditFx1 || editParam == EditFx2) && !isMicVolView)
    {
        display.setControlValue(param2PopupListControl, fillData[editParam].param + 1);
        display.setControlShow(param2PopupListControl);
        display.refreshControl(param2PopupListControl);

        display.setControlValue(label[2], 1);
        display.setControlText(label[2], "Fx Type");
        fxTypeText[0] = interfaceGlobals.ptrAllFxNames[fillData[editParam].param + 1][0];
        fxTypeText[1] = 0;
        display.setControlText2(label[2], fxTypeText);
        display.refreshControl(label[2]);

        refreshFillFrom();
        refreshFillTo();
    }
}

void cPatternEditor::refreshFillDensity()
{
    uint8_t fillIdx = getFillDataIdx();
    const char* labelText = nullptr;
    int value;
    const uint8_t densStep = fillDensityStep(fillIdx);
    switch (densStep)
    {
        case Sequencer::fillStepRandom:
            labelText = "Density";
            value = fillData[fillIdx].density[densStep] * 100 /
                    Sequencer::MAX_FILL_DENSITY;
            sprintf(fillTextDensity, "%d %%", value);
            break;
        case Sequencer::fillStepByStep:
            labelText = "Step";
            value = fillData[fillIdx].density[densStep] * 100 /
                    Sequencer::MAX_FILL_DENSITY;
            sprintf(
              fillTextDensity, "%d", fillData[fillIdx].density[densStep]);
            break;
        case Sequencer::fillStepEuclidean:
            labelText = "Events";
            value = fillData[fillIdx].density[densStep] * 100 /
                    Sequencer::MAX_FILL_DENSITY;
            sprintf(
              fillTextDensity, "%d", fillData[fillIdx].density[densStep]);
            break;
        default: break;
    }
    if (labelText != nullptr)
    {
        display.setControlText(label[1], labelText);
        display.setControlText2(label[1], fillTextDensity);
        display.refreshControl(label[1]);
        display.setControlValue(val3PopupBar, value);
    }
    else
    {
        display.setControlText(label[1], "");
        display.setControlText2(label[1], "");
        display.refreshControl(label[1]);
        display.setControlValue(val3PopupBar, -1);
    }
    display.refreshControl(val3PopupBar);
}

void cPatternEditor::refreshFillStep()
{
    uint8_t fillIdx = getFillDataIdx();
    //------------------------------
    // step
    // Serial.println(fillStep+2);
    display.setControlValue(param3PopupListControl, fillData[fillIdx].fillStep);
    // display.setControlText(bottomLabel[5], "Step");

    display.refreshControl(param3PopupListControl);

    refreshFillDensity();
}

void cPatternEditor::hideFillPopup()
{
    display.setControlHide(param1PopupListControl);
    display.setControlHide(val1PopupBar);
    display.setControlHide(val2PopupBar);
    display.setControlHide(val3PopupBar);
    display.setControlHide(intstrumentsFromPopupListControl);
    display.setControlHide(intstrumentsToPopupListControl);
    display.setControlHide(valCancelEmptyPopupBar);
    display.setControlHide(valFillEmptyPopupBar);
    display.setControlHide(param3PopupListControl);
    display.setControlHide(param2PopupListControl);

    display.setControlValue(bgLabel, 255);

    display.setControlHide(patternPopupTitleLabel);
    display.setControlHide(patternPopupLabel);
}
//

//##############################################################################################
//###############################                              #################################
//##############################################################################################

void cPatternEditor::activateFillPopupBorder()
{
    if (fillPlace < 0 || fillPlace > frameData.placesCount - 1)
    {
        display.setControlHide(frameControl);
        display.refreshControl(frameControl);
        return;
    }

    display.setControlValue(frameControl, fillPlace);
    display.setControlShow(frameControl);
    display.refreshControl(frameControl);
}

void cPatternEditor::activateLabelsBorder()
{
    if (selectedPlace < 0 || selectedPlace > frameData.placesCount - 1)
    {
        display.setControlHide(frameControl);
        display.refreshControl(frameControl);
        return;
    }

    display.setControlValue(frameControl, selectedPlace);
    display.setControlShow(frameControl);
    display.refreshControl(frameControl);
}

//##############################################################################################
//###############################        MUTE BUTTONS          #################################
//##############################################################################################
void cPatternEditor::showMuteButtons(uint8_t state, bool midiTracks)
{
    if (state)
    {
        for (int i = 0; i < 8; i++)
        {

            mtProject.values.TrackNames[i][7] = 0;
            display.setControlValue(label[i], 1);
            display.setControlStyle(label[i],
                                    controlStyleCenterX | controlStyleCenterY | controlStyleFont3 |
                                      controlStyleShow);
            display.setControlStyle2(label[i],
                                     controlStyleCenterX | controlStyleCenterY | controlStyleFont3);

            char* topText = (char*)"";
            char* bottomText = (char*)"";
            auto colors = display.getTheme().inactiveLabelsColors;

            // a linked stereo pair is one button "1+2", the follower has none and the buttons after it are one slot up
            const int tr = midiTracks ? i : stereopairs::nthVisible(i);
            bool showButton = midiTracks ? i < kMidiTracks : tr < kSampleTracks;
            if (showButton)
            {
                int mute =
                  midiTracks ? mtProject.values.midiTrackMute[tr] : mtProject.values.trackMute[tr];
                topText = midiTracks ? mtProject.values.midiTrackNames[tr]
                                     : stereopairs::isLeader(tr) ? (char*)stereopairs::label(tr >> 1) : mtProject.values.TrackNames[tr];
                bottomText = mute ? (char*)"Unmute" : (char*)"Mute";
                colors = mute ? display.getTheme().inactiveLabelsColors
                              : display.getTheme().activeLabelsColors;
            }

            display.setControlText(label[i], topText);
            display.setControlText2(label[i], bottomText);
            display.setControlColors(label[i], colors);

            display.refreshControl(label[i]);
        }

        display.synchronizeRefresh();
    }
    else
    {
        showDefaultScreen();
    }
}

//##############################################################################################
//###############################      REC ARMING BUTTONS       #################################
//##############################################################################################
void cPatternEditor::showRecordArmingButtons(uint8_t state, bool midiTracks)
{

    if (state)
    {
        for (int buttonIdx = 0; buttonIdx < 8; buttonIdx++)
        {
            int trackIdx = midiTracks ? buttonIdx + 8 : stereopairs::nthVisible(buttonIdx);

            display.setControlValue(label[buttonIdx], 1);
            display.setControlStyle(label[buttonIdx],
                                    controlStyleCenterX | controlStyleCenterY | controlStyleFont3 |
                                      controlStyleShow);
            display.setControlStyle2(label[buttonIdx],
                                     controlStyleCenterX | controlStyleCenterY | controlStyleFont3);

            char* topText = (char*)"";
            char* bottomText = (char*)"";
            auto colors = display.getTheme().inactiveLabelsColors;

            bool showButton = midiTracks ? buttonIdx < kMidiTracks : trackIdx < kSampleTracks;
            if (showButton)
            {
                topText = (char*)"Live REC";
                bottomText =
                  sequencer.isRecArmedOnTrack(trackIdx) ? (char*)"Armed" : (char*)"Unarmed";

                colors = sequencer.isRecArmedOnTrack(trackIdx)
                           ? display.getTheme().activeLabelsColors
                           : display.getTheme().inactiveLabelsColors;
            }

            display.setControlText(label[buttonIdx], topText);
            display.setControlText2(label[buttonIdx], bottomText);
            display.setControlColors(label[buttonIdx], colors);

            display.refreshControl(label[buttonIdx]);
        }

        display.synchronizeRefresh();
    }
    else
    {
        showDefaultScreen();
    }
}

//##############################################################################################
//###############################                              #################################
//##############################################################################################
void cPatternEditor::activateGreenSelection() //
{
    trackerPattern.selectColor = 1;
}

void cPatternEditor::activateRedSelection()
{
    trackerPattern.selectColor = 0;
}

void cPatternEditor::deactivateSelection()
{
    trackerPattern.selectColor = 2;
}

void cPatternEditor::showKeyboardExport()
{
    titleBar->show(true);
    titleBar->setTitle("Render Selection");

    display.setControlHide(patternControl);
    display.refreshControl(patternControl);

    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlValue(label[i], 0);
        display.setControlStyle(label[i],
                                controlStyleCenterX | controlStyleCenterY | controlStyleFont3 |
                                  controlStyleShow);
        display.setControlStyle2(label[i],
                                 controlStyleCenterX | controlStyleCenterY | controlStyleFont3);
        display.setControlText(label[i], "");
        display.setControlText2(label[i], "");
        display.setControlColors(label[i], display.getTheme().activeButtonLabelsColors);
    }

    display.setControlText(label[0], "Enter");
    display.setControlText(label[1], "Auto Name");
    display.setControlText(label[5], "Cancel");
    display.setControlText(label[6], "Render");
    display.setControlText2(label[6], renderLoadOn ? "WAV only" : "& Load");
    display.setControlStyle2(label[6],
                             controlStyleCenterX | controlStyleCenterY | controlStyleFont3);
    display.setControlText(label[7], "Render");
    display.setControlText2(label[7], renderLoadOn ? "& Load" : "Selection");
    display.setControlStyle2(label[7],
                             controlStyleCenterX | controlStyleCenterY | controlStyleFont3);

    display.setControlValue(label[6], 1);
    display.setControlValue(label[7], 1);

    for (uint8_t i = 0; i < 8; i++)
    {
        display.refreshControl(label[i]);
    }

    display.setControlValue(bgLabel, 255); // 242
    display.refreshControl(bgLabel);

    mtPopups.hideInfoPopup();

    display.synchronizeRefresh();
}

void cPatternEditor::showKeyboardNameEdit(const char* title, bool autoNameEnabled)
{
    titleBar->show(true);
    titleBar->setTitle(title);

    display.setControlHide(patternControl);

    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlStyle(label[i],
                                controlStyleCenterX | controlStyleFont3 | controlStyleShow);
        display.setControlText(label[i], "");
        display.setControlText2(label[i], "");
        display.setControlColors(label[i], display.getTheme().activeButtonLabelsColors);
    }

    display.setControlText(label[0], "Enter");

    if (autoNameEnabled)
    {
        display.setControlText(label[1], "Auto Name");
    }

    display.setControlText(label[6], "Cancel");
    display.setControlText(label[7], "Save");

    for (uint8_t i = 0; i < 8; i++)
    {
        display.refreshControl(label[i]);
    }

    display.setControlValue(bgLabel, 255);
    display.refreshControl(bgLabel);

    mtPopups.hideInfoPopup();

    display.synchronizeRefresh();
}

void cPatternEditor::hideKeyboardExport()
{
    display.setControlShow(patternControl);
    display.refreshControl(patternControl);
    showDefaultScreen();
    refreshEditState();
    display.synchronizeRefresh();
}

void cPatternEditor::showOverwriteExportDialog()
{
    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlText(label[i], "");
        display.setControlText2(label[i], "");
    }

    display.setControlValue(label[6], 0);
    display.setControlValue(label[7], 0);
    display.setControlText(label[6], "No");
    display.setControlText(label[7], "Yes");

    for (uint8_t i = 0; i < 8; i++)
    {
        display.refreshControl(label[i]);
    }

    display.setControlValue(bgLabel, 255); // 192
    display.refreshControl(bgLabel);

    mtPopups.showInfoPopup("This name already exists.", "Do you want to overwrite it?");

    display.synchronizeRefresh();
}

void cPatternEditor::hideOverwriteExportDialog()
{
    mtPopups.hideInfoPopup();
    showKeyboardExport();
    display.synchronizeRefresh();
}

void cPatternEditor::showExportProgress()
{
    mtPopups.showProgressPopup("Rendering...");
    keyboardManager.deactivateKeyboard();
    display.synchronizeRefresh();
}
void cPatternEditor::refreshExportProgress()
{
    mtPopups.changePopupProgress(exporter.getProgress());
}
void cPatternEditor::hideExportProgress()
{
    mtPopups.hideProgressPopup();
}
// komunikat ze za malo pamieci w banku zeby zaladowac render
void cPatternEditor::showFullMemoryInBank()
{
    mtPopups.show(2, "There is not enough memory", "in sample bank."); // todo: podzielic
}
// komunikat ze nie ma wolnych instrumentow dla rendera
void cPatternEditor::showFullInstrumentInBank()
{
    mtPopups.show(2, "Instrument list is full", "The WAV is saved");
}

void cPatternEditor::showActionButtonPage1Labels()
{
    display.setControlText(label[0], "Pattern");
    display.setControlText(label[1], "Length");
    display.setControlText(label[2], "Step jump");
    const bool capture = !editMode && captureFeatureOn; // the green mode button 3 is Capture (Config > Features), else the red mode Fill
    display.setControlText(label[3], capture ? "Capture" : "Fill");
    display.setControlText(label[4], "Preview");
    display.setControlText(label[5], "Undo");
    display.setControlText(label[6], "Redo");
    display.setControlText(label[7], "More");

    display.setControlText2(label[3], "");
    display.setControlText2(label[4], "");
    display.setControlText2(label[5], "");
    display.setControlText2(label[6], "");
    display.setControlText2(label[7], "");

    showPattern(1);
    showLength(1);
    showStep();

    display.setControlColors(label[0], display.getTheme().activeLabelsColors);
    display.setControlColors(label[1], display.getTheme().activeLabelsColors);
    display.setControlColors(label[2], display.getTheme().activeLabelsColors);
    display.setControlColors(label[4], display.getTheme().activeLabelsColors);

    if (editMode)
    {
        display.setControlColors(label[3], display.getTheme().activeLabelsColors);
        display.setControlColors(label[5], display.getTheme().activeButtonLabelsColors);
        display.setControlColors(label[6], display.getTheme().activeLabelsColors);
    }
    else
    {
        display.setControlColors(label[3], display.getTheme().inactiveLabelsColors);
        display.setControlColors(label[5], display.getTheme().inactiveButtonLabelsColors);
        display.setControlColors(label[6], display.getTheme().inactiveLabelsColors);
    }
    if (capture)
    {
        display.setControlColors(label[3], display.getTheme().activeLabelsColors);
    }
    display.setControlColors(label[7], display.getTheme().moreButtonColors);

    display.setControlData(label[0], &labelDataGreen);
    display.setControlData(label[1], &labelDataGreen);
    display.setControlData(label[2], &labelDataGreen);
    display.setControlData(label[3], capture ? &labelDataGreen : &labelDataRed);
    display.setControlData(label[4], &labelDataGreen);
    display.setControlData(label[5], &labelDataRed);
    display.setControlData(label[6], &labelDataRed);
    display.setControlData(label[7], &labelDataMore);

    labelDataMore.dotIndicator.current = 0;

    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlValue(label[i], (i > 2 && i < 7) ? 0 : 1);
        display.setControlStyle(
          label[i],
          controlStyleCenterX | controlStyleCenterY | controlStyleFont3 | controlStyleShow |
            //  (i > 2 ? controlStyleUnderline : 0) | // underline
            (i == 7
               ? controlStyleSpecialFx2
               : (display.getTheme().patternEditorBottomButtonsLines ? controlStyleSpecialFx : 0)));
        display.setControlStyle2(label[i],
                                 controlStyleCenterX | controlStyleCenterY | controlStyleFont2);
        display.refreshControl(label[i]);
    }

    display.synchronizeRefresh();
}

void cPatternEditor::showActionButtonPage2Labels()
{
    display.setControlText(label[0], "Render");
    display.setControlText(label[1], "Invert");
    display.setControlText(label[2], "Duplicate");
    display.setControlText(label[3], "Expand");
    display.setControlText(label[4], "Shrink");
    display.setControlText(label[5], "Copy");
    display.setControlText(label[6], "Paste");
    display.setControlText(label[7], "More");

    display.setControlText2(label[0], "Selection");
    display.setControlText2(label[1], "");
    display.setControlText2(label[2], "Pattern");
    display.setControlText2(label[3], "Pattern");
    display.setControlText2(label[4], "Pattern");
    display.setControlText2(label[5], "Pattern");
    display.setControlText2(label[6], "Pattern");
    display.setControlText2(label[7], "");

    if (editMode)
    {
        display.setControlColors(label[0], display.getTheme().activeButtonLabelsColors);
        display.setControlColors(label[1], display.getTheme().activeButtonLabelsColors);
        display.setControlColors(label[2], display.getTheme().activeButtonLabelsColors);
        display.setControlColors(label[3], display.getTheme().activeButtonLabelsColors);
        display.setControlColors(label[4], display.getTheme().activeButtonLabelsColors);
        display.setControlColors(label[5], display.getTheme().activeButtonLabelsColors);
        display.setControlColors(label[6], display.getTheme().activeButtonLabelsColors);
    }
    else
    {
        display.setControlColors(label[0], display.getTheme().inactiveButtonLabelsColors);
        display.setControlColors(label[1], display.getTheme().inactiveButtonLabelsColors);
        display.setControlColors(label[2], display.getTheme().inactiveButtonLabelsColors);
        display.setControlColors(label[3], display.getTheme().inactiveButtonLabelsColors);
        display.setControlColors(label[4], display.getTheme().inactiveButtonLabelsColors);
        display.setControlColors(label[5], display.getTheme().inactiveButtonLabelsColors);
        display.setControlColors(label[6], display.getTheme().inactiveButtonLabelsColors);
    }
    display.setControlColors(label[7], display.getTheme().moreButtonColors);

    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlValue(label[i], 1);
        display.setControlData(label[i], i == 7 ? &labelDataMore : &labelDataRed);
        display.setControlStyle(
          label[i],
          controlStyleCenterX | controlStyleCenterY | controlStyleFont3 | controlStyleShow |
            //  controlStyleUnderline  | // underline
            (i == 7
               ? controlStyleSpecialFx2
               : (display.getTheme().patternEditorBottomButtonsLines ? controlStyleSpecialFx : 0)));
        display.setControlStyle2(label[i],
                                 controlStyleCenterX | controlStyleCenterY | controlStyleFont3);
        display.refreshControl(label[i]);
    }

    display.setControlValue(label[1], 0);

    labelDataMore.dotIndicator.current = 1;

    display.synchronizeRefresh();
}

void cPatternEditor::showActionButtonPage3Labels()
{
    display.setControlText(label[0], "Pattern");
    display.setControlText(label[1], "Track");
#ifdef FEATURE_FF_CORE
    display.setControlText(label[2], "Groove");
#else
    display.setControlText(label[2], "");
#endif
    // features-140: Follow chord on F4 and F5 (Groove of idea-groove has F3)
    display.setControlText(label[3], "Follow");
    display.setControlText(label[4], "Chord");
    display.setControlText(label[5], editMode ? "V/m FX" : "");
    display.setControlText(label[6], "");
    display.setControlText(label[7], "More");

    display.setControlText2(label[0], "Name");
    display.setControlText2(label[1], "Name");
    display.setControlText2(label[4], "");
    display.setControlText2(label[5], editMode ? "to fields" : "");
    display.setControlText2(label[6], "");
    display.setControlText2(label[7], "");

    if (editMode)
    {
    }
    else
    {
    }

    display.setControlColors(label[0], display.getTheme().activeButtonLabelsColors);
    display.setControlColors(label[1], display.getTheme().activeButtonLabelsColors);
    display.setControlColors(label[2], display.getTheme().activeButtonLabelsColors);
    display.setControlColors(label[3], display.getTheme().activeButtonLabelsColors);
    display.setControlColors(label[4], display.getTheme().activeButtonLabelsColors);
    display.setControlColors(label[5], display.getTheme().activeButtonLabelsColors);
    display.setControlColors(label[7], display.getTheme().moreButtonColors);

    display.setControlData(label[0], &labelDataGreen);
    display.setControlData(label[1], &labelDataGreen);
    display.setControlData(label[2], &labelDataGreen);
    display.setControlData(label[3], &labelDataGreen);
    display.setControlData(label[4], &labelDataGreen);
    display.setControlData(label[5], &labelDataGreen);
    display.setControlData(label[7], &labelDataMore);
    showFollowChordLabels(); // texts only, the loop below draws them

    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlValue(label[i], 1);
        display.setControlStyle(
          label[i],
          controlStyleCenterX | controlStyleCenterY | controlStyleFont3 | controlStyleShow |
            (i == 7 ? controlStyleSpecialFx2
                    : (i < 5 ? (display.getTheme().patternEditorBottomButtonsLines
                                  ? controlStyleSpecialFx
                                  : 0)
                             : 0)));
        display.setControlStyle2(label[i],
                                 controlStyleCenterX | controlStyleCenterY | controlStyleFont3);
        display.refreshControl(label[i]);
    }

    labelDataMore.dotIndicator.current = 2;

#ifdef FEATURE_FF_CORE
    showGrooveLabel();
#endif
    display.synchronizeRefresh();
}

// Groove of the track under the cursor: off, +17 (odd steps 17 % of a step late), -25 (recorded micromove 50 % toward the grid)
void cPatternEditor::showGrooveLabel()
{
    const int g = sequencer.getTrackGroove(uint8_t(clamp<int>(trackerPattern.actualTrack, 0, kAllTracks - 1)));
    if (g == 0)
        snprintf(grooveText, sizeof(grooveText), "off");
    else
        snprintf(grooveText, sizeof(grooveText), "%+d", g);
    display.setControlText2(label[2], grooveText);
    display.refreshControl(label[2]);
}

// The cursor track's Follow chord: F4 its mode, F5 its chord track (features-140, F3 is the Groove) ("-" while it follows nothing)
void cPatternEditor::showFollowChordLabels()
{
    const int8_t track = trackerPattern.actualTrack;
    followShownTrack = track;
    const bool valid = track >= 0 && track < kAllTracks;
    const uint8_t mode = valid ? followchord::setting.mode[track] : static_cast<uint8_t>(followchord::kOff);
    snprintf(followModeText, sizeof(followModeText), "%s", followchord::modeName(mode));
    if (mode == followchord::kOff)
    {
        snprintf(followSourceText, sizeof(followSourceText), "-");
    }
    else
    {
        snprintf(followSourceText, sizeof(followSourceText), "Track %d", followchord::setting.source[track] + 1);
    }
    display.setControlText2(label[3], followModeText);
    display.setControlText2(label[4], followSourceText);
    display.refreshControl(label[3]);
    display.refreshControl(label[4]);
}

void cPatternEditor::showTitleBar()
{
    if (mtConfig.general.patternInfo != 0)
    {
        titleBar->hide();
        return;
    }

    titleBar->show(true);

    showTitleBarPattern();
    showActualParamOnBar(true);
}

void cPatternEditor::showTitleBarPattern()
{
    if (mtConfig.general.patternInfo != 0)
    {
        return;
    }

    char* patternName =
      newFileManager.getPatternsMetadata()->getPatternName(mtProject.values.actualPattern);

    if (patternName == nullptr || patternName[0] == 0)
    {
        snprintf(cTitlePattern,
                 sizeof(cTitlePattern),
                 mtConfig.general.numberingMode == NumberingMode::kHexadecimal ? "Pattern %02X"
                                                                               : "Pattern %d",
                 mtProject.values.actualPattern);
    }
    else
    {
        snprintf(cTitlePattern, sizeof(cTitlePattern), "%s", patternName);
    }

    if (sequencer.isPerformancePatternChanged())
    {
        strncpy(cTitlePattern, "Pattern PERF", 13);
        cTitlePattern[13] = 0;
    }

    // the volume and micro-move of the cursor step ("V100 m12"): the cells only carry marks of them. The name gives way, the title is
    // about 24 characters wide. Not with the V / m columns, they show the numbers themselves
    char vm[sizeof(lastStepVmText)];
    makeStepVmText(vm, sizeof(vm));
    if (vmColumnsOn())
        vm[0] = 0;
    snprintf(lastStepVmText, sizeof(lastStepVmText), "%s", vm);
    if (vm[0] && strcmp(cTitlePattern, "Pattern PERF") != 0)
    {
        constexpr size_t kTitleChars = 24;
        const size_t vmLen = strlen(vm);
        const size_t nameMax = kTitleChars > vmLen + 2 ? kTitleChars - vmLen - 2 : 1;
        if (strlen(cTitlePattern) > nameMax)
            cTitlePattern[nameMax] = 0;
        const size_t n = strlen(cTitlePattern);
        snprintf(cTitlePattern + n, sizeof(cTitlePattern) - n, "  %s", vm);
    }

    titleBar->setTitle(cTitlePattern);
}

// the title bar follows the cursor: its V / m text changes with the step
void cPatternEditor::showStepVmOnBar()
{
    if (mtConfig.general.patternInfo != 0)
        return;
    char vm[sizeof(lastStepVmText)];
    makeStepVmText(vm, sizeof(vm));
    if (vmColumnsOn())
        vm[0] = 0;
    if (strcmp(vm, lastStepVmText) != 0)
        showTitleBarPattern();
}

void cPatternEditor::showActualParamOnBar(bool forceShow)
{
    if (mtConfig.general.patternInfo != 0)
    {
        return;
    }

    showStepVmOnBar();

    switch (editParam)
    {
        case cPatternEditor::EditNote:
        case cPatternEditor::EditInstr:
        {
            uint8_t idx = mtProject.values.lastUsedInstrument;

            if (lastTitleBarParamValue == idx && lastTitleBarParam <= cPatternEditor::EditInstr &&
                !forceShow)
            {
                return;
            }

            lastTitleBarParamValue = idx;
            lastTitleBarParam = editParam;

            titleBar->showCurrentInstrumentOnRightLabel();
            return;
        }
        case cPatternEditor::EditFx1:
        case cPatternEditor::EditFx2:
        {
            if (isMicVolView)
            {
                uint8_t type_temp = (editParam == cPatternEditor::EditFx1) ? 0xFE : 0xFD;
                if (lastTitleBarParamValue == type_temp && (lastTitleBarParam == editParam) &&
                    !forceShow)
                {
                    return;
                }

                lastTitleBarParamValue = type_temp;
                strncpy(rightTitleBarLabel,
                        editParam == cPatternEditor::EditFx1 ? "Micro-move" : "Volume",
                        35);
                rightTitleBarLabel[35] = 0;
                break;
            }

            const auto& curStep = sequencer.getPatternToUI()->track[trackerPattern.actualTrack].step[trackerPattern.actualStep];
            const uint8_t rank = fxRank();   // 0 FX2, 1 FX1, 2 FX4, 3 FX3
            const fx34::Fx stepFx = fx34::getFx(&curStep, rank);
            uint8_t type_temp = interfaceGlobals.fxIdToName(stepFx.type);
            const bool stepHasFx = type_temp != 0 && type_temp < FX_MAX;   // false: the cell is empty, the title names the last used FX
            if (!stepHasFx)
            {
                uint8_t lastUsedFx = getPreviousUsedFx();
                if (lastUsedFx < FX_MAX)
                {
                    type_temp = lastUsedFx;
                }
                else
                {
                    type_temp = 0;
                }
            }

            uint8_t fxVal_temp = (sequencer.isChanceFamily(stepFx.type) ||
#if defined(FEATURE_SYNTH_OPEN) || defined(FEATURE_SYNTH_PATCHFX)
                                  stepFx.type == sequencer.fx.FX_TYPE_PATCH_MORPH ||
#endif
                                  stepFx.type == sequencer.fx.FX_TYPE_MIDI_CHORD)
                                   ? stepFx.value
                                   : stepFx.type == sequencer.fx.FX_TYPE_TAPE ? uint8_t(tapefx::isStart(stepFx.value)) // the title follows the direction, not the length
                                                                              : stepHasFx ? stepFx.value // any other FX: the title shows the decoded value
                                                                                          : 0xFF;

            if (lastTitleBarParamValue == type_temp && lastTitleBarFx == fxVal_temp &&
                (lastTitleBarParam == editParam) && !forceShow)
            {
                return;
            }

            lastTitleBarParamValue = type_temp;
            lastTitleBarFx = fxVal_temp;

            if (sequencer.isChanceFamily(stepFx.type))
            {
                uint8_t val = stepFx.value;
                // Chance drops the whole step, Chance FX (tracker-ff) only the other FX of the step, the note plays
                const char* const who = stepFx.type == sequencer.fx.FX_TYPE_COND ? "Chance FX" : "Chance";
                if (val <= sequencer.fx.CHANCE_PROB_MAX)
                {
                    snprintf(rightTitleBarLabel, sizeof(rightTitleBarLabel), "%s: %u%%", who, val);
                }
                else if (val == sequencer.fx.CHANCE_GROUP_WITH_LAST)
                {
                    snprintf(rightTitleBarLabel, sizeof(rightTitleBarLabel), "%s: Group with Last", who);
                }
                else if (val == sequencer.fx.CHANCE_NOT_LAST)
                {
                    snprintf(rightTitleBarLabel, sizeof(rightTitleBarLabel), "%s: Not Last", who);
                }
                else if (val >= sequencer.fx.CHANCE_PLAY_SKIP_START &&
                         val <= sequencer.fx.CHANCE_PLAY_SKIP_END)
                {
                    uint8_t idx = val - sequencer.fx.CHANCE_PLAY_SKIP_START;
                    uint8_t n = 1 + idx / sequencer.fx.CHANCE_CYCLE_STEPS;
                    uint8_t m = 1 + idx % sequencer.fx.CHANCE_CYCLE_STEPS;
                    snprintf(rightTitleBarLabel,
                             sizeof(rightTitleBarLabel),
                             "%s: Play %u / Skip %u",
                             who,
                             n,
                             m);
                }
                else if (val >= sequencer.fx.CHANCE_SKIP_PLAY_START &&
                         val <= sequencer.fx.CHANCE_SKIP_PLAY_END)
                {
                    uint8_t idx = val - sequencer.fx.CHANCE_SKIP_PLAY_START;
                    uint8_t n = 1 + idx / sequencer.fx.CHANCE_CYCLE_STEPS;
                    uint8_t m = 1 + idx % sequencer.fx.CHANCE_CYCLE_STEPS;
                    snprintf(rightTitleBarLabel,
                             sizeof(rightTitleBarLabel),
                             "%s: Skip %u / Play %u",
                             who,
                             n,
                             m);
                }
                else if (val >= sequencer.fx.CHANCE_PASS8_START && val <= sequencer.fx.CHANCE_PASS8_END)
                {
                    snprintf(rightTitleBarLabel,
                             sizeof(rightTitleBarLabel),
                             "%s: Pass %u of 8",
                             who,
                             unsigned(1 + val - sequencer.fx.CHANCE_PASS8_START));
                }
                else if (val >= sequencer.fx.CHANCE_PASS16_START && val <= sequencer.fx.CHANCE_PASS16_END)
                {
                    snprintf(rightTitleBarLabel,
                             sizeof(rightTitleBarLabel),
                             "%s: Pass %u of 16",
                             who,
                             unsigned(1 + val - sequencer.fx.CHANCE_PASS16_START));
                }
            }
            else if (stepFx.type == sequencer.fx.FX_TYPE_MIDI_CHORD)
            {   // the readable chord: with the step note "MIDI Chord: Fmaj7/C", else the generic "MIDI Chord: maj7 inv2"
                const auto& st = sequencer.getPatternToUI()
                                   ->track[trackerPattern.actualTrack]
                                   .step[trackerPattern.actualStep];
                char name[20];
                chordName(name, sizeof(name), stepFx.value, st.note >= 0 ? st.note : -1);
                snprintf(rightTitleBarLabel, sizeof(rightTitleBarLabel), "MIDI Chord: %s", name);
            }
#if defined(FEATURE_SYNTH_OPEN) || defined(FEATURE_SYNTH_PATCHFX)
            else if (stepFx.type == sequencer.fx.FX_TYPE_PATCH_MORPH)
            {   // "Morph: 40% to slot 3": the slot of a Patch FX in the other FX slot, else the part's Morph target
                const auto& st = curStep;
                const fx34::Fx other = fx34::getFx(&st, rank ^ 1);   // the other slot of the pair
                const int part = st.instrument - SYNTH_INSTRUMENTS_START_IDX;
#ifdef FEATURE_SYNTH_OPEN
                const int to = other.type == sequencer.fx.FX_TYPE_PATCH_CHANGE ? other.value
                                                                                : polysynth::open::patchBankMorphTarget(part);
#else
                const int to = other.type == sequencer.fx.FX_TYPE_PATCH_CHANGE ? other.value
                             : part >= 0 && part < kSynthInstrumentsCount ? synth->getMorphTarget(part) // IMX: the part's target
                                                                          : Synth::kMorphTarget;
#endif
                snprintf(rightTitleBarLabel, sizeof(rightTitleBarLabel), "Morph: %u%% to slot %d", stepFx.value, to);
            }
#endif
            else if (stepFx.type == sequencer.fx.FX_TYPE_TAPE)
            {   // the letter and the direction follow the value: "W - Tape Stop" / "Z - Tape Start"
                snprintf(rightTitleBarLabel, sizeof(rightTitleBarLabel), "%c - Tape %s", tapefx::letter(stepFx.value),
                         tapefx::isStart(stepFx.value) ? "Start" : "Stop");
            }
            else if (stepHasFx)
            {   // the grid and popup formatter: "Roll: N 8", "Table: Table 3", "Tempo: 120"
                char valText[16];
                sequencer.makeFxValLabelWithAlgin(valText,
                                                  sizeof(valText),
                                                  stepFx.type,
                                                  stepFx.value,
                                                  Sequencer::fxValLabelAlign_center);
                snprintf(rightTitleBarLabel, 36, "%s: %s", interfaceGlobals.ptrFxNames[type_temp], valText);
            }
            else
            {
                strncpy(rightTitleBarLabel, interfaceGlobals.ptrFxNames[type_temp], 35);
            }
            rightTitleBarLabel[35] = 0;
            // the bank 3/4 says so: "FX4: Filter low", "FX3: ..." (the bank 1/2 label stays as it was)
            if (fxBankActive())
            {
                char named[sizeof(rightTitleBarLabel)];
                snprintf(named, sizeof(named), "FX%d: %s", rank == 3 ? 3 : 4, rightTitleBarLabel);
                snprintf(rightTitleBarLabel, sizeof(rightTitleBarLabel), "%s", named);
            }
            break;
        }
    }

    lastTitleBarParam = editParam;

    titleBar->showRightLabel(true);
    titleBar->setRightLabel(rightTitleBarLabel);
}

void cPatternEditor::hideActualParamOnBar()
{
    titleBar->showRightLabel(false);
}

void cPatternEditor::showClockWarning()
{
    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlText(label[i], "");
        display.setControlText2(label[i], "");

        display.refreshControl(label[i]);
        display.setControlShow(label[i]);
    }

    display.setControlValue(label[6], 0);
    display.setControlValue(label[7], 0);
    display.setControlText(label[6], "Yes");
    display.setControlText(label[7], "Cancel");
    display.setControlColors(label[6], display.getTheme().activeLabelsColors);
    display.setControlColors(label[7], display.getTheme().activeLabelsColors);

    display.refreshControl(label[6]);
    display.refreshControl(label[7]);

    // char currentInfo[100];
    // sprintf(currentInfo,"Start rendering using internal clock source (%.0f BPM)?",
    // mtProject.values.globalTempo);
    mtPopups.showInfoPopup("External clock source is set.",
                           "Start rendering using internal clock source?");

    display.setControlValue(bgLabel, 255); // 192
    display.setControlShow(bgLabel);
    display.refreshControl(bgLabel);

    display.synchronizeRefresh();
}
