// Tracker+ and Mini only (core/Makefile leaves this file and effector/ptfx_picker.cpp out of the original image).
// The file picker overlay of the sample editor: Load Effect and the file parameters of an effect. The effect list control shows the
// folder, the buttons move in it. The interface to the rest is ptfx_picker.h (PtfxPickRequest).
#include "core/interfacePopups.h"
#include "mtAudioEngine.h"
#include "ptfx_manager.h"
#include "ptfx_paths.h"
#include "ptfx_picker.h"
#include "sampleEditor/sampleEditor.h"
#include "Platform.h"
#include "TrackerImpl.h"
#include "util_math.h"

#include <cr_section_macros.h>
#include <cstdio>
#include <cstring>
#include <strings.h>

static cSampleEditor* SE = &sampleEditor;

// the title of the overlay lives here, the title bar keeps the pointer
__NOINIT(EXTERNAL_RAM) static char s_overlayTitle[40];
__NOINIT(EXTERNAL_RAM) static char s_overlayPath[kMaxFilePathLen + 1];
__NOINIT(EXTERNAL_RAM) static char s_startDir[kMaxFilePathLen + 1];
static PtfxPickRequest s_request;

static void functPickerUp();
static void functPickerDown();
static void functPickerPageBack();
static void functPickerPageNext();
static void functPickerEncoder(int16_t value);
static void functPickerParent();
static void functPickerSelect();
static void functPickerCancel();

static FileSystem* cardFs()
{
    TrackerImpl* tracker = TrackerImpl::getInstance();
    Platform* platform = tracker ? tracker->getPlatform() : nullptr;
    return platform ? platform->getFileSystem() : nullptr;
}

static void setOverlayTitle()
{
    const char* dir = PtfxPicker::isOpen() ? PtfxPicker::currentDir() : "";
    size_t room = sizeof(s_overlayTitle) - 1 - strlen(s_request.title);
    size_t dl = strlen(dir);
    if (dl > room)
    {
        dir += dl - room; // the end of a long path is the part that tells folders apart
    }
    snprintf(s_overlayTitle, sizeof(s_overlayTitle), "%s%s", s_request.title, dir);
}

// the shared part of the overlay screens: everything of the editor screens hidden, the eight buttons relabelled
void cSampleEditor::showOverlayScreen(const char* const texts[8])
{
    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlHide(bar[i]);
        display.refreshControl(bar[i]);
    }
    for (uint8_t i = 0; i < kEffectPageParams; i++)
    {
        display.setControlHide(paramList[i]);
        display.refreshControl(paramList[i]);
    }
    hideSpectrum();
    hideSpectrumPoints();
    hidePlayhead();
    display.setControlHide(frame);
    display.refreshControl(frame);
    display.setControlHide(blankSpaceCover);
    display.refreshControl(blankSpaceCover);

    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlText(label[i], texts[i]);
        display.setControlText2(label[i], "");
        display.setControlValue(label[i], 0);
        display.setControlColors(label[i],
                                 texts[i][0] != '\0' ? display.getTheme().activeLabelsColors : display.getTheme().inactiveLabelsColors);
        display.setControlStyle(label[i], controlStyleCenterX | controlStyleCenterY | controlStyleFont3);
        display.setControlStyle2(label[i], controlStyleCenterX | controlStyleCenterY | controlStyleFont2);
        display.setControlPosition(label[i], (800 / 8) * i + (800 / 16), 424);
        display.setControlSize(label[i], 800 / 8 - 6, 55);
        display.setControlShow(label[i]);
        display.refreshControl(label[i]);
    }
    display.setRemoveControlStyle(label[4], controlStyleSpecialFx2);

    showTitleBar(s_overlayTitle);
    display.setControlValue(bgLabel, 255);
    display.setControlShow(bgLabel);
    display.refreshControl(bgLabel);
    display.synchronizeRefresh();
}

bool ptfxFilePickOpen(const PtfxPickRequest& request)
{
    FileSystem* fs = cardFs();
    if (fs == nullptr || request.mode != PtfxPickRequest::Mode::kOpenFile || request.onConfirm == nullptr)
    {
        return false;
    }
    s_request = request;
    snprintf(s_startDir, sizeof(s_startDir), "%s", request.startDir != nullptr ? request.startDir : request.rootDir);

    if (!PtfxPicker::open(fs, request.rootDir, s_startDir, request.ext, request.folders, request.hide))
    {
        PtfxPicker::close();
        mtPopups.show(0, "Folder not found");
        return false;
    }
    SE->pickerActive = true;
    setOverlayTitle();
    static const char* const kTexts[8] = {"Parent", "", "", "", "", "", "Cancel", "Select"};
    SE->showPickerScreen(kTexts);
    SE->setPickerFunctions();
    SE->refreshPicker();
    return true;
}

bool ptfxFilePickIsOpen()
{
    return SE->pickerActive;
}

void cSampleEditor::showPickerScreen(const char* const texts[8])
{
    // the effect list control shows the folder, over the whole width
    display.setControlPosition(effectList, 1, 29);
    display.setControlSize(effectList, 797, 394);
    showOverlayScreen(texts);
}

void cSampleEditor::refreshPicker()
{
    pickerListData.start = 0;
    pickerListData.length = PtfxPicker::lines();
    pickerListData.linesCount = std::min<uint16_t>(PtfxPicker::lines(), PtfxPicker::kLines);
    pickerListData.data = PtfxPicker::names();
    display.setControlData(effectList, &pickerListData);
    display.setControlValue(effectList, PtfxPicker::selected());
    showEffectList();

    setOverlayTitle();
    showTitleBar(s_overlayTitle);
    display.synchronizeRefresh();
}

void cSampleEditor::setPickerFunctions()
{
    ip->clearButtonsRange(interfaceButton0, interfaceButton7);
    ip->clearButton(interfaceButtonLeft);
    ip->clearButton(interfaceButtonRight);
    ip->clearButton(interfaceButtonUp);
    ip->clearButton(interfaceButtonDown);
    ip->clearButton(interfaceButtonDelete);
    ip->clearAllPots();

    ip->setButtonObj(interfaceButtonUp, buttonPress, functPickerUp);
    ip->setButtonObj(interfaceButtonDown, buttonPress, functPickerDown);
    ip->setButtonObj(interfaceButtonLeft, buttonPress, functPickerPageBack);
    ip->setButtonObj(interfaceButtonRight, buttonPress, functPickerPageNext);
    ip->setButtonObj(interfaceButtonDelete, buttonPress, functPickerParent);
    ip->setButtonObj(interfaceButton0, buttonPress, functPickerParent);
    ip->setButtonObj(interfaceButton6, buttonPress, functPickerCancel);
    ip->setButtonObj(interfaceButton7, buttonPress, functPickerSelect);
    ip->setPotObj(interfacePot0, functPickerEncoder);
}

// the effect list control is the picker list while it is open: its place and its data go back
void cSampleEditor::closePicker()
{
    if (!pickerActive)
    {
        return;
    }
    pickerActive = false;
    PtfxPicker::close();
    display.setControlPosition(effectList, (800 / 8) * 6 + 1, 29);
    display.setControlSize(effectList, 800 / 4 - 3, 394);
    display.setControlData(effectList, &effectListData);
}

void cSampleEditor::abandonOverlay()
{
    closePicker();
    if (keyboardManager.getState())
    {
        keyboardManager.deactivateKeyboard();
    }
}

// back to the screen below the picker, the effect screen keeps its page and its selected parameter
void cSampleEditor::leaveOverlay()
{
    closePicker();
    if (keyboardManager.getState())
    {
        keyboardManager.deactivateKeyboard();
    }
    if (screenType == mainScreen)
    {
        prepareDisplayDataMainScreen();
        showMainScreen();
        setMainScreenFunctions();
    }
    else
    {
        for (uint8_t i = 0; i < getCurrentEffectDisplayParams().paramsNumber; i++)
        {
            reloadParameterValueText(i);
            reloadParameterBarValue(i);
        }
        showEffectParamsScreen();
        setParamsScreenFunctions();
    }
}

// The secondary sample (the .wav of a file parameter) is decoded into the scratch buffer next to the plug-in code. Whatever else used
// that buffer in the meantime, this decodes the chosen file again, or empties the sample when no file is chosen.
void cSampleEditor::restoreModularFiles()
{
    const PtfxHeader& header = PtfxManager::getActiveHeader();
    int last = -1;
    for (uint8_t i = 0; i < header.num_params && i < kMaxParametersInEffect; i++)
    {
        if (header.params[i].display_type == PARAM_FILE && PtfxLoader::getSelectedFilePath(i)[0] != '\0')
        {
            last = i;
        }
    }
    if (last < 0)
    {
        PtfxLoader::loadSecondaryWavFile("");
        return;
    }
    if (!PtfxLoader::loadSecondaryWavFile(PtfxLoader::getSelectedFilePath(last)))
    {
        PtfxLoader::setSelectedFilePath(last, ""); // the file is gone or no longer a wav
    }
}

// ---- the two requests the sample editor makes
static void onLoadEffectChosen(uint32_t, const char* path)
{
    const bool ok = PtfxManager::loadPluginFromPath(path, sampleEditorModular);
    if (!ok)
    {
        mtPopups.show(0, PtfxManager::lastError()[0] != '\0' ? PtfxManager::lastError() : "Effect did not load");
    }
    SE->effectListData.length = PtfxManager::getTotalEffectListCount();
    SE->effectListData.data = PtfxManager::getEffectListNames();
    SE->selectedEffectListIdx = ok ? (uint16_t)(PtfxManager::getLoadEffectListIndex() - 1) : PtfxManager::getLoadEffectListIndex();
    SE->onEffectRowChanged();
    SE->leaveOverlay();
}

static void onFileParamChosen(uint32_t key, const char* path)
{
    const int paramIdx = (int)key;
    const PtfxHeader& header = PtfxManager::getActiveHeader();
    if (paramIdx >= 0 && paramIdx < header.num_params)
    {
        PtfxLoader::setSelectedFilePath(paramIdx, path);
        bool ok = PtfxLoader::loadSecondaryWavFile(path);
        if (!ok)
        {
            const char* why = PtfxLoader::getLastError();
            PtfxLoader::setSelectedFilePath(paramIdx, "");
            SE->restoreModularFiles(); // the sample of an earlier choice stays
            mtPopups.show(0, why[0] != '\0' ? why : "Invalid WAV file");
        }
        SE->effectDisplayParamsToAdjust[SE->currentEffectIdx].parameter[paramIdx] = ok ? 1.0f : 0.0f;
        SE->currentEffect->setParameter(SE->effectDisplayParamsToAdjust[SE->currentEffectIdx].parameter[paramIdx], paramIdx);
    }
    SE->leaveOverlay();
}

void cSampleEditor::openLoadEffectPicker()
{
    const char* dir = PtfxPaths::effectsDir(TrackerImpl::getInstance()->getPlatform()->getFileSystem());
    PtfxPickRequest r;
    r.title = "Load effect ";
    r.ext = ".ptfx";
    r.rootDir = dir;
    r.startDir = dir;
    r.hide = PtfxManager::isMovedFileName;
    r.contextKey = kPickLoadEffect;
    r.onConfirm = onLoadEffectChosen;
    ptfxFilePickOpen(r);
}

void cSampleEditor::openParamFilePicker(int paramIdx)
{
    const PtfxHeader& header = PtfxManager::getActiveHeader();
    if (paramIdx < 0 || paramIdx >= header.num_params)
    {
        return;
    }
    if (header.params[paramIdx].display_type == PARAM_SAVE_FILE)
    {
        mtPopups.show(0, "Save file is not supported"); // none of the CE 1.1 effects saves a file, the type id is accepted
        return;
    }
    // the extension filter sits in unit[]
    static char ext[8];
    memcpy(ext, header.params[paramIdx].unit, 6);
    ext[6] = '\0';
    // starts in the folder of the last choice, else at the root of the card
    static char start[kMaxFilePathLen + 1];
    snprintf(start, sizeof(start), "%s", PtfxLoader::getSelectedFilePath(paramIdx));
    char* slash = strrchr(start, '/');
    if (slash != nullptr && slash != start)
    {
        *slash = '\0';
    }
    else
    {
        strcpy(start, "/");
    }
    PtfxPickRequest r;
    r.title = "Select file ";
    r.ext = ext;
    r.rootDir = "/";
    r.startDir = start;
    r.contextKey = (uint32_t)paramIdx;
    r.onConfirm = onFileParamChosen;
    ptfxFilePickOpen(r);
}

static void functPickerUp()
{
    PtfxPicker::move(-1);
    SE->refreshPicker();
}
static void functPickerDown()
{
    PtfxPicker::move(1);
    SE->refreshPicker();
}
static void functPickerPageBack()
{
    PtfxPicker::page(-1);
    SE->refreshPicker();
}
static void functPickerPageNext()
{
    PtfxPicker::page(1);
    SE->refreshPicker();
}
static void functPickerEncoder(int16_t value)
{
    PtfxPicker::move(clamp<int>(value, -5, 5));
    SE->refreshPicker();
}
static void functPickerParent()
{
    PtfxPicker::up();
    SE->refreshPicker();
}
static void functPickerSelect()
{
    if (PtfxPicker::activate(s_overlayPath, sizeof(s_overlayPath)) != PtfxPicker::Result::kFile)
    {
        SE->refreshPicker();
        return;
    }
    const PtfxPickRequest r = s_request;
    SE->closePicker();
    r.onConfirm(r.contextKey, s_overlayPath);
}
static void functPickerCancel()
{
    const PtfxPickRequest r = s_request;
    SE->leaveOverlay();
    if (r.onCancel != nullptr)
    {
        r.onCancel(r.contextKey);
    }
}

// ---- the keyboard for a text parameter (Speech Gen)
static constexpr int kKeyboardPresetName = -2; // the keyboard asks for the name of a preset, not for a text parameter
static int s_keyboardParam = -1;
static void savePresetNamed(const char* name);

static void functKeyboardLeft()
{
    SE->keyboardManager.makeMove('a');
}
static void functKeyboardRight()
{
    SE->keyboardManager.makeMove('d');
}
static void functKeyboardUp()
{
    SE->keyboardManager.makeMove('w');
}
static void functKeyboardDown()
{
    SE->keyboardManager.makeMove('s');
}
static void functKeyboardEnter()
{
    SE->keyboardManager.confirmKey();
}
static void functKeyboardBackspace(uint8_t state)
{
    if (state == buttonPress || state == buttonHold)
    {
        SE->keyboardManager.makeBackspace();
    }
}
static void functKeyboardCancel()
{
    SE->keyboardManager.deactivateKeyboard();
    SE->leaveOverlay();
}
static void functKeyboardOk()
{
    const int idx = s_keyboardParam;
    if (idx == kKeyboardPresetName)
    {
        char name[40];
        snprintf(name, sizeof(name), "%s", SE->keyboardManager.getName());
        SE->keyboardManager.deactivateKeyboard();
        SE->leaveOverlay();
        savePresetNamed(name);
        return;
    }
    const PtfxHeader& header = PtfxManager::getActiveHeader();
    const char* text = SE->keyboardManager.getName();
    if (idx >= 0 && idx < header.num_params)
    {
        PtfxLoader::setSelectedFilePath(idx, text);
        float value = text[0] != '\0' ? 1.0f : 0.0f;
        SE->effectDisplayParamsToAdjust[SE->currentEffectIdx].parameter[idx] = value;
        // the plug-in reads the text again in set_param (Speech Gen speaks it)
        SE->currentEffect->setParameter(value, idx);
    }
    SE->keyboardManager.deactivateKeyboard();
    SE->leaveOverlay();
}

void cSampleEditor::openModularParamTextKeyboard(int paramIdx)
{
    const PtfxHeader& header = PtfxManager::getActiveHeader();
    if (paramIdx < 0 || paramIdx >= header.num_params)
    {
        return;
    }
    s_keyboardParam = paramIdx;
    keyboardManager.fillName(PtfxLoader::getSelectedFilePath(paramIdx));
    int maxLen = (uint8_t)header.params[paramIdx].unit[2];
    if (maxLen <= 0 || maxLen > 64)
    {
        maxLen = 64;
    }
    snprintf(s_overlayTitle, sizeof(s_overlayTitle), "Text %s", header.params[paramIdx].label);
    hideEffectList();
    static const char* const kTexts[8] = {"Enter", "", "", "", "", "Cancel", "", "OK"};
    showOverlayScreen(kTexts);
    setTextParamKeyboardFunctions();
    keyboardManager.activateKeyboard(maxLen);
}

void cSampleEditor::setTextParamKeyboardFunctions()
{
    ip->clearButtonsRange(interfaceButton0, interfaceButton7);
    ip->clearButton(interfaceButtonLeft);
    ip->clearButton(interfaceButtonRight);
    ip->clearButton(interfaceButtonUp);
    ip->clearButton(interfaceButtonDown);
    ip->clearButton(interfaceButtonDelete);
    ip->clearAllPots();

    ip->setButtonObj(interfaceButtonLeft, buttonPress, functKeyboardLeft);
    ip->setButtonObj(interfaceButtonRight, buttonPress, functKeyboardRight);
    ip->setButtonObj(interfaceButtonUp, buttonPress, functKeyboardUp);
    ip->setButtonObj(interfaceButtonDown, buttonPress, functKeyboardDown);
    ip->setButtonObj(interfaceButtonDelete, functKeyboardBackspace);
    ip->setButtonObj(interfaceButton0, buttonPress, functKeyboardEnter);
    ip->setButtonObj(interfaceButton5, buttonPress, functKeyboardCancel);
    ip->setButtonObj(interfaceButton7, buttonPress, functKeyboardOk);
}


// ---- presets (the last page of a loaded effect)
//
// The same file as the CE 1.1 firmware writes (.ptp, "PTFP" version 1, in <effects folder>/Presets/<effect name>/), so a preset
// of a shared card loads on either. The file and text parameters are stored as paths.
struct PtfxPresetFileHeader
{
    char magic[4];
    uint16_t version;
    char pluginFile[42];
    uint8_t numParams;
    uint8_t fileMask;
    float params[12];
};

static constexpr uint32_t kPickPreset = 0xFFFEu;
static constexpr const char* kPresetExt = ".ptp";

static bool isPathParam(uint8_t type)
{
    return type == PARAM_FILE || type == PARAM_SAVE_FILE || type == PARAM_TEXT;
}

// <effects folder>/Presets/<display name of the loaded effect>, characters a card name cannot hold become '_'
static bool presetFolder(char* out, size_t cap)
{
    const char* raw = PtfxManager::getActivePluginDisplayName();
    if (raw[0] == '\0')
    {
        raw = "Plugin";
    }
    char name[32];
    size_t n = 0;
    for (const char* c = raw; *c != '\0' && n < sizeof(name) - 1; c++)
    {
        const bool bad = *c == '/' || *c == '\\' || *c == ':' || *c == '*' || *c == '?' || *c == '"' || *c == '<' || *c == '>' || *c == '|';
        name[n++] = bad ? '_' : *c;
    }
    while (n > 0 && (name[n - 1] == ' ' || name[n - 1] == '.'))
    {
        n--;
    }
    name[n] = '\0';
    return PtfxPaths::presetsDir(cardFs(), out, cap, n > 0 ? name : "Plugin");
}

static void applyPresetParam(uint8_t i, float value)
{
    SE->effectDisplayParamsToAdjust[SE->currentEffectIdx].parameter[i] = value;
    SE->currentEffect->setParameter(value, i);
    SE->reloadParameterValueText(i);
    SE->reloadParameterBarValue(i);
}

static void onPresetChosen(uint32_t, const char* path)
{
    FileSystem* fs = cardFs();
    PtfxPresetFileHeader hdr{};
    bool readOk = false;
    FileSystem::FileHandle fh{};
    if (fs != nullptr)
    {
        auto [isOpen, opened] = fs->openFile(path, FileSystem::FileOpenMode::kRead);
        if (isOpen)
        {
            fh = opened;
            readOk = fs->readFile(&hdr, sizeof(hdr), fh) == static_cast<int32_t>(sizeof(hdr)) && memcmp(hdr.magic, "PTFP", 4) == 0 && hdr.version == 1;
            if (!readOk)
            {
                fs->closeFile(fh);
            }
        }
    }
    if (!readOk || strcasecmp(hdr.pluginFile, PtfxManager::getActiveFileName()) != 0)
    {
        if (readOk)
        {
            fs->closeFile(fh);
        }
        mtPopups.show(0, readOk ? "Wrong plugin preset" : "Invalid preset file");
        SE->leaveOverlay();
        return;
    }

    const PtfxHeader& header = PtfxManager::getActiveHeader();
    PtfxLoader::clearSelectedFiles();
    for (uint8_t i = 0; i < 12; i++)
    {
        if ((hdr.fileMask & (1u << i)) == 0)
        {
            continue;
        }
        uint16_t pathLen = 0;
        if (fs->readFile(&pathLen, sizeof(pathLen), fh) != static_cast<int32_t>(sizeof(pathLen)) || pathLen > kMaxFilePathLen)
        {
            break;
        }
        char pathBuf[kMaxFilePathLen + 1]{};
        if (pathLen > 0 && fs->readFile(pathBuf, pathLen, fh) != static_cast<int32_t>(pathLen))
        {
            break;
        }
        pathBuf[pathLen] = '\0';
        PtfxLoader::setSelectedFilePath(i, pathBuf);
    }
    fs->closeFile(fh);

    SE->restoreModularFiles(); // decodes the sample of the last file parameter, drops the choice when the file is gone
    const uint8_t count = hdr.numParams < header.num_params ? hdr.numParams : header.num_params;
    for (uint8_t i = 0; i < count && i < 12; i++)
    {
        float value = hdr.params[i];
        if (isPathParam(header.params[i].display_type))
        {
            const char* chosen = PtfxLoader::getSelectedFilePath(i);
            value = (chosen != nullptr && chosen[0] != '\0') ? 1.0f : 0.0f;
        }
        applyPresetParam(i, value);
    }
    SE->setPreviewFunction();
    SE->currentEffect->clearProcessedData();
    mtPopups.show(0, "Preset loaded");
    SE->leaveOverlay();
}

void cSampleEditor::openModularPresetLoad()
{
    char dir[kMaxFilePathLen + 1];
    FileSystem* fs = cardFs();
    if (fs == nullptr || !presetFolder(dir, sizeof(dir)) || !fs->exists(dir))
    {
        mtPopups.show(0, "No presets saved yet");
        return;
    }
    static char root[kMaxFilePathLen + 1];
    snprintf(root, sizeof(root), "%s", dir);
    PtfxPickRequest r;
    r.title = "Load preset ";
    r.ext = kPresetExt;
    r.rootDir = root;
    r.startDir = root;
    r.folders = false;
    r.contextKey = kPickPreset;
    r.onConfirm = onPresetChosen;
    ptfxFilePickOpen(r);
}

void cSampleEditor::openModularPresetSave()
{
    s_keyboardParam = kKeyboardPresetName;
    keyboardManager.fillName("preset");
    snprintf(s_overlayTitle, sizeof(s_overlayTitle), "Preset name");
    hideEffectList();
    static const char* const kTexts[8] = {"Enter", "", "", "", "", "Cancel", "", "OK"};
    showOverlayScreen(kTexts);
    setTextParamKeyboardFunctions();
    keyboardManager.activateKeyboard(24);
}

static void savePresetNamed(const char* name)
{
    FileSystem* fs = cardFs();
    char dir[kMaxFilePathLen + 1];
    char path[kMaxFilePathLen + 1];
    if (name[0] == '\0')
    {
        mtPopups.show(0, "Name is empty");
        return;
    }
    if (fs == nullptr || !presetFolder(dir, sizeof(dir)) || snprintf(path, sizeof(path), "%s/%s%s", dir, name, kPresetExt) >= (int)sizeof(path))
    {
        mtPopups.show(0, "Error saving preset");
        return;
    }
    // <effects folder>/Presets then the folder of the effect
    char parent[kMaxFilePathLen + 1];
    snprintf(parent, sizeof(parent), "%s", dir);
    char* slash = strrchr(parent, '/');
    if (slash != nullptr && slash != parent)
    {
        *slash = '\0';
        if (!fs->exists(parent))
        {
            fs->mkdir(0, parent);
        }
    }
    if (!fs->exists(dir))
    {
        fs->mkdir(0, dir);
    }

    const PtfxHeader& header = PtfxManager::getActiveHeader();
    PtfxPresetFileHeader hdr{};
    memcpy(hdr.magic, "PTFP", 4);
    hdr.version = 1;
    snprintf(hdr.pluginFile, sizeof(hdr.pluginFile), "%s", PtfxManager::getActiveFileName());
    hdr.numParams = header.num_params < 12 ? header.num_params : 12;
    for (uint8_t i = 0; i < 12; i++)
    {
        hdr.params[i] = SE->effectDisplayParamsToAdjust[SE->currentEffectIdx].parameter[i];
        if (i < hdr.numParams && isPathParam(header.params[i].display_type) && PtfxLoader::getSelectedFilePath(i)[0] != '\0')
        {
            hdr.fileMask |= static_cast<uint8_t>(1u << i);
        }
    }
    bool ok = false;
    auto [isOpen, fh] = fs->openFile(path, FileSystem::FileOpenMode::kWriteCreateNew);
    if (isOpen)
    {
        ok = fs->writeFile(&hdr, sizeof(hdr), fh) == static_cast<int32_t>(sizeof(hdr));
        for (uint8_t i = 0; ok && i < 12; i++)
        {
            if ((hdr.fileMask & (1u << i)) != 0)
            {
                const char* chosen = PtfxLoader::getSelectedFilePath(i);
                const uint16_t len = static_cast<uint16_t>(strlen(chosen) < kMaxFilePathLen ? strlen(chosen) : kMaxFilePathLen);
                ok = fs->writeFile(&len, sizeof(len), fh) == static_cast<int32_t>(sizeof(len)) &&
                     (len == 0 || fs->writeFile(chosen, len, fh) == static_cast<int32_t>(len));
            }
        }
        fs->closeFile(fh);
    }
    mtPopups.show(0, ok ? "Preset saved" : "Error saving preset");
}

void cSampleEditor::resetModularEffectParams()
{
    const PtfxHeader& header = PtfxManager::getActiveHeader();
    for (uint8_t i = 0; i < header.num_params && i < kMaxParametersInEffect; i++)
    {
        setDefaultParameter(i);
    }
    mtPopups.show(0, "Parameters reset");
}
