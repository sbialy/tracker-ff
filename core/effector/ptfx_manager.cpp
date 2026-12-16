#include "ptfx_manager.h"
#include "Platform.h"
#include "TrackerImpl.h"
#include "mtAudioEngine.h"
#include "ptfx_paths.h"
#include "sampleEditor/sampleEditor.h"

#include <cr_section_macros.h>
#include <cstdio>
#include <cstring>
#include <strings.h>

extern uint8_t externalRamScratchBuff[];

__NOINIT(EXTERNAL_RAM) PtfxEntry PtfxManager::s_activeEntry;
__NOINIT(EXTERNAL_RAM) PtfxHeader PtfxManager::s_activeHeader;
__NOINIT(EXTERNAL_RAM) char* PtfxManager::s_effectDisplayNames[kEffectNameSlots];
#ifdef PLATFORM_IMX
__NOINIT(EXTERNAL_RAM) static char s_activePath[kMaxFilePathLen + 1]; // file of the plug-in that is loaded (a different one drops the text and file choices)
#else
__NOINIT(EXTERNAL_RAM) static PtfxEntry s_ptfxEntries[kMaxModularPlugins]; // the scan of the effects folder (original: no picker)
static uint16_t s_pluginCount = 0;
#endif

bool PtfxManager::s_initialized = false;
bool PtfxManager::s_hasLoadedPlugin = false;

static FileSystem* cardFileSystem()
{
    TrackerImpl* tracker = TrackerImpl::getInstance();
    Platform* platform = tracker ? tracker->getPlatform() : nullptr;
    return platform ? platform->getFileSystem() : nullptr;
}

#ifdef FW_SE_PTFX
// The sample editor effects moved out of the image. slot = the built in list position (enSampleEditorEffect), file = <effects folder>/<file> (ptfx_paths.h)
// (built in tracker-effects-os, src/ptfx). The generic scan skips these names so an effect is never listed twice.
struct MovedEffect
{
    uint8_t     slot;
    const char* file;
};
static const MovedEffect kMovedEffects[] = {
    { editorEffectAmplifier, "se_amplifier.ptfx" },
    { editorEffectOverdrive, "se_overdrive.ptfx" },
    { editorEffectDelay, "se_delay.ptfx" },
    { editorEffectBitcrusher, "se_bitcrusher.ptfx" },
    { editorEffectChorus, "se_chorus.ptfx" },
    { editorEffectFlanger, "se_flanger.ptfx" },
    { editorEffectEQ, "se_equalizer.ptfx" },
    { editorEffectLimiter, "se_limiter.ptfx" },
    { editorEffectCompresor, "se_compressor.ptfx" },
};
static constexpr uint8_t kMovedCount = sizeof(kMovedEffects) / sizeof(kMovedEffects[0]);

__NOINIT(EXTERNAL_RAM) static char s_missingNames[kMovedCount][24];
static uint16_t s_movedAvailable = 0; // bit n = kMovedEffects[n] is on the card

static const MovedEffect* findMoved(uint16_t listIdx, uint8_t* bit = nullptr)
{
    for (uint8_t i = 0; i < kMovedCount; i++)
    {
        if (kMovedEffects[i].slot == listIdx)
        {
            if (bit)
                *bit = i;
            return &kMovedEffects[i];
        }
    }
    return nullptr;
}


bool PtfxManager::isMovedSlot(uint16_t listIdx)
{
    return findMoved(listIdx) != nullptr;
}

bool PtfxManager::isMovedAvailable(uint16_t listIdx)
{
    uint8_t bit = 0;
    return findMoved(listIdx, &bit) && (s_movedAvailable & (1u << bit));
}

const char* PtfxManager::getMovedFileName(uint16_t listIdx)
{
    const MovedEffect* m = findMoved(listIdx);
    return m ? m->file : "";
}

bool PtfxManager::loadMoved(uint16_t listIdx, mtEffectModular& modularEffect)
{
    const MovedEffect* m = findMoved(listIdx);
    char filepath[kMaxFilePathLen + 1];
    if (m && !PtfxPaths::effectFile(cardFileSystem(), filepath, sizeof(filepath), m->file))
        m = nullptr;

    PtfxInitFunc         initFunc         = nullptr;
    PtfxSetParamFunc     setParamFunc     = nullptr;
    PtfxProcessBlockFunc processBlockFunc = nullptr;

    if (!m || !PtfxLoader::loadPlugin(filepath, s_activeHeader, initFunc, setParamFunc, processBlockFunc))
    {
        // no stale plugin: the next process would run the previous effect's code
        memset(&s_activeHeader, 0, sizeof(s_activeHeader));
        modularEffect.configurePlugin(s_activeHeader, nullptr, 0, PtfxLoader::getHostApi(), nullptr, nullptr, nullptr);
        return false;
    }

    modularEffect.configurePlugin(s_activeHeader,
                                  PtfxLoader::getScratchBuffer(),
                                  PtfxLoader::getMaxScratchSizeFor(s_activeHeader),
                                  PtfxLoader::getHostApi(),
                                  initFunc,
                                  setParamFunc,
                                  processBlockFunc);
    return true;
}
// which of the moved effect files are on the card, read when the sample editor opens (nine files, no folder listing)
static void scanMoved()
{
    s_movedAvailable = 0;
    FileSystem* fs = cardFileSystem();
    for (uint8_t i = 0; i < kMovedCount; i++)
    {
        snprintf(s_missingNames[i], sizeof(s_missingNames[i]), "Missing: %s", effectNamesLabels[kMovedEffects[i].slot]);
    }
    if (!fs || !fs->isSdCardInserted())
        return;
    for (uint8_t i = 0; i < kMovedCount; i++)
    {
        char path[kMaxFilePathLen + 1];
        PtfxHeader h;
        if (PtfxPaths::effectFile(fs, path, sizeof(path), kMovedEffects[i].file) && fs->exists(path) &&
            PtfxLoader::readHeader(path, h))
        {
            s_movedAvailable |= (1u << i);
        }
    }
}
static bool movedFileName(const char* name)
{
    for (uint8_t i = 0; i < kMovedCount; i++)
    {
        if (strcasecmp(name, kMovedEffects[i].file) == 0)
            return true;
    }
    return false;
}

// a moved slot reads its own name when the file is on the card, "Missing: <name>" when not
static void movedNamesInto(char** names)
{
    for (uint8_t i = 0; i < kMovedCount; i++)
    {
        names[kMovedEffects[i].slot] =
          (s_movedAvailable & (1u << i)) ? effectNamesLabels[kMovedEffects[i].slot] : s_missingNames[i];
    }
}
#else
static bool movedFileName(const char*)
{
    return false;
}
static void movedNamesInto(char**) {}
static void scanMoved() {}
#endif


bool PtfxManager::isMovedFileName(const char* name)
{
    return movedFileName(name);
}

#ifdef PLATFORM_IMX
// Tracker+ and Mini: the built in rows, the plug-in picked with Load Effect (when there is one) and the "Load Effect..." row
void PtfxManager::rebuildEffectDisplayNames()
{
    memset(s_effectDisplayNames, 0, sizeof(s_effectDisplayNames));

    for (uint16_t i = 0; i < kBuiltInEffectsCount; i++)
    {
        s_effectDisplayNames[i] = effectNamesLabels[i];
    }

    movedNamesInto(s_effectDisplayNames);

    if (s_hasLoadedPlugin)
    {
        s_effectDisplayNames[kBuiltInEffectsCount] = s_activeEntry.displayName;
        s_effectDisplayNames[kBuiltInEffectsCount + 1] = const_cast<char*>("Load Effect...");
    }
    else
    {
        s_effectDisplayNames[kBuiltInEffectsCount] = const_cast<char*>("Load Effect...");
        s_effectDisplayNames[kBuiltInEffectsCount + 1] = nullptr;
    }
}

void PtfxManager::initEffectList()
{
    if (!s_initialized)
    {
        memset(&s_activeEntry, 0, sizeof(s_activeEntry));
        memset(&s_activeHeader, 0, sizeof(s_activeHeader));
        s_hasLoadedPlugin = false;
        s_initialized = true;
        PtfxLoader::clearSelectedFiles();
    }

    scanMoved();

    FileSystem* fs = cardFileSystem();
    if (fs && fs->isSdCardInserted())
    {
        const char* dir = PtfxPaths::effectsDir(fs);
        if (!fs->exists(dir))
            fs->mkdir(0, dir);
    }

    rebuildEffectDisplayNames();
}
#else
// Original: the scan list of the effects folder (the host ABI is the same, only the picker and the keyboard are left out)
void PtfxManager::rebuildEffectDisplayNames()
{
    memset(s_effectDisplayNames, 0, sizeof(s_effectDisplayNames));
    for (uint16_t i = 0; i < kBuiltInEffectsCount; i++)
    {
        s_effectDisplayNames[i] = effectNamesLabels[i];
    }
    movedNamesInto(s_effectDisplayNames);
    for (uint16_t i = 0; i < s_pluginCount; i++)
    {
        s_effectDisplayNames[kBuiltInEffectsCount + i] = s_ptfxEntries[i].displayName;
    }
}

__attribute__((noinline)) void PtfxManager::initEffectList()
{
    if (!s_initialized)
    {
        memset(&s_activeHeader, 0, sizeof(s_activeHeader));
        s_initialized = true;
        PtfxLoader::clearSelectedFiles();
    }
    s_pluginCount = 0;
    scanMoved();

    FileSystem* fs = cardFileSystem();
    if (fs && fs->isSdCardInserted())
    {
        const char* dir = PtfxPaths::effectsDir(fs);
        if (!fs->exists(dir))
        {
            fs->mkdir(0, dir);
        }
        else
        {
            // externalRamScratchBuff is free while the list is made
            engine.getSdPlayer()->stop();
            char** scanFileList = reinterpret_cast<char**>(externalRamScratchBuff);
            char* scanNamesBuffer = reinterpret_cast<char*>(externalRamScratchBuff + kMaxModularPlugins * sizeof(char*));
            int filesCount = kMaxModularPlugins;
            fs->listDirContents(
              dir,
              FileSystem::DirContentType::kFiles,
              [](const char* name) {
                  size_t len = strlen(name);
                  return len > 5 && strcasecmp(name + len - 5, ".ptfx") == 0;
              },
              scanNamesBuffer,
              kMaxModularPlugins * 48,
              48,
              filesCount,
              scanFileList);

            for (int i = 0; i < filesCount && s_pluginCount < kMaxModularPlugins; i++)
            {
                if (movedFileName(scanFileList[i]))
                    continue; // a built in slot, listed under its own name by scanMoved
                char path[kMaxFilePathLen + 1];
                PtfxHeader h;
                if (!PtfxPaths::effectFile(fs, path, sizeof(path), scanFileList[i]) || !PtfxLoader::readHeader(path, h))
                    continue;
                PtfxEntry* entry = &s_ptfxEntries[s_pluginCount];
                snprintf(entry->filename, sizeof(entry->filename), "%s", scanFileList[i]);
                if (h.flags & PTFX_FLAG_IMX_ONLY)
                    continue; // needs a Tracker+ or Mini
                entry->flags = h.flags;
                snprintf(entry->displayName, sizeof(entry->displayName), "%s", h.display_name[0] != '\0' ? h.display_name : entry->filename);
                size_t nameLen = strlen(entry->displayName);
                if (h.display_name[0] == '\0' && nameLen > 5)
                    entry->displayName[nameLen - 5] = '\0'; // ".ptfx"
                s_pluginCount++;
            }
        }
    }
    rebuildEffectDisplayNames();
}
#endif

#ifdef PLATFORM_IMX
bool PtfxManager::hasLoadedPlugin()
{
    return s_hasLoadedPlugin;
}

const char* PtfxManager::getActivePluginDisplayName()
{
    return s_hasLoadedPlugin ? s_activeEntry.displayName : "";
}

const char* PtfxManager::getActiveFileName()
{
    return s_hasLoadedPlugin ? s_activeEntry.filename : "";
}
#else
// the original lists every scanned file, the loaded one is named by its header
const char* PtfxManager::getActivePluginDisplayName()
{
    return s_activeHeader.display_name;
}
#endif

const PtfxHeader& PtfxManager::getActiveHeader()
{
    return s_activeHeader;
}

const char* PtfxManager::lastError()
{
    return PtfxLoader::getLastError();
}

bool PtfxManager::loadPluginFromPath(const char* filepath, mtEffectModular& modularEffect)
{
    if (!filepath || filepath[0] == '\0')
        return false;

    PtfxHeader           tempHeader{};
    PtfxInitFunc         initFunc         = nullptr;
    PtfxSetParamFunc     setParamFunc     = nullptr;
    PtfxProcessBlockFunc processBlockFunc = nullptr;

    bool loaded = PtfxLoader::loadPlugin(filepath, tempHeader, initFunc, setParamFunc, processBlockFunc);

    if (!loaded)
    {
        // the code buffer may be half written: nothing of the previous plug-in may run
        modularEffect.unloadPlugin();
        memset(&s_activeHeader, 0, sizeof(s_activeHeader));
#ifdef PLATFORM_IMX
        s_activePath[0] = '\0';
        s_hasLoadedPlugin = false;
        rebuildEffectDisplayNames();
#endif
        return false;
    }

#ifdef PLATFORM_IMX
    // another effect: the file and text parameters of the one before do not belong to it
    if (strncmp(s_activePath, filepath, sizeof(s_activePath)) != 0)
        PtfxLoader::clearSelectedFiles();
    snprintf(s_activePath, sizeof(s_activePath), "%s", filepath);
#endif

    memcpy(&s_activeHeader, &tempHeader, sizeof(PtfxHeader));

#ifdef PLATFORM_IMX
    const char* slash = strrchr(filepath, '/');
    snprintf(s_activeEntry.filename, sizeof(s_activeEntry.filename), "%s", slash != nullptr ? slash + 1 : filepath);
    s_activeEntry.flags = s_activeHeader.flags;
    snprintf(s_activeEntry.displayName, sizeof(s_activeEntry.displayName), "%s",
             s_activeHeader.display_name[0] != '\0' ? s_activeHeader.display_name : s_activeEntry.filename);

    s_hasLoadedPlugin = true;
    rebuildEffectDisplayNames();
#endif
    s_initialized = true;

    modularEffect.configurePlugin(s_activeHeader,
                                  PtfxLoader::getScratchBuffer(),
                                  PtfxLoader::getMaxScratchSizeFor(s_activeHeader),
                                  PtfxLoader::getHostApi(),
                                  initFunc,
                                  setParamFunc,
                                  processBlockFunc);

    return true;
}

// the plug-in of a list row of the loaded kind: Load Effect's one on Tracker+ and Mini, a scanned file on the original
bool PtfxManager::loadListedPlugin(uint16_t listIdx, mtEffectModular& modularEffect)
{
#ifdef PLATFORM_IMX
    (void)listIdx;
    if (!s_hasLoadedPlugin || s_activePath[0] == '\0')
        return false;
    static char path[kMaxFilePathLen + 1];
    memcpy(path, s_activePath, sizeof(path)); // loadPluginFromPath rewrites it
    return loadPluginFromPath(path, modularEffect);
#else
    if (listIdx < kBuiltInEffectsCount || listIdx - kBuiltInEffectsCount >= s_pluginCount)
        return false;
    static char path[kMaxFilePathLen + 1];
    if (!PtfxPaths::effectFile(cardFileSystem(), path, sizeof(path), s_ptfxEntries[listIdx - kBuiltInEffectsCount].filename))
        return false;
    return loadPluginFromPath(path, modularEffect);
#endif
}

char** PtfxManager::getEffectListNames()
{
    return s_effectDisplayNames;
}

#ifdef PLATFORM_IMX
uint16_t PtfxManager::getTotalEffectListCount()
{
    return s_hasLoadedPlugin ? (kBuiltInEffectsCount + 2) : (kBuiltInEffectsCount + 1);
}

bool PtfxManager::isLoadedPluginListIndex(uint16_t listIndex)
{
    return s_hasLoadedPlugin && (listIndex == kBuiltInEffectsCount);
}

bool PtfxManager::isLoadEffectListIndex(uint16_t listIndex)
{
    return listIndex == getLoadEffectListIndex();
}

uint16_t PtfxManager::getLoadEffectListIndex()
{
    return s_hasLoadedPlugin ? (kBuiltInEffectsCount + 1) : kBuiltInEffectsCount;
}
#else
uint16_t PtfxManager::getTotalEffectListCount()
{
    return kBuiltInEffectsCount + s_pluginCount;
}

bool PtfxManager::isLoadedPluginListIndex(uint16_t listIndex)
{
    return listIndex >= kBuiltInEffectsCount && listIndex < kBuiltInEffectsCount + s_pluginCount;
}
#endif
