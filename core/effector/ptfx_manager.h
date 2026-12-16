#ifndef PTFX_MANAGER_H_
#define PTFX_MANAGER_H_

#include "mtEffectModular.h"
#include "ptfx_loader.h"
#include "tracker_plugin.h"
#include <stdint.h>

static constexpr uint16_t kBuiltInEffectsCount = 18;

struct PtfxEntry
{
    char       filename[42];
    char       displayName[32];
    uint16_t   flags;
};

#ifdef PLATFORM_IMX
static constexpr uint16_t kEffectNameSlots = kBuiltInEffectsCount + 2;
#else
// the original lists the .ptfx files of the effects folder (a scan table), up to this many
static constexpr uint16_t kMaxModularPlugins = 128;
static constexpr uint16_t kEffectNameSlots = kBuiltInEffectsCount + kMaxModularPlugins;
#endif

// The effect list of the sample editor: the built in effects, then (when one is loaded) the .ptfx the user picked with
// "Load Effect...", then the "Load Effect..." row itself. An effect file is read when it is picked, the effects folder is never
// scanned into a table, so the folder can hold any number of files.
class PtfxManager
{
  public:
    static void initEffectList();
    static bool hasLoadedPlugin();
    static const char* getActivePluginDisplayName();
    static const char* getActiveFileName(); // .ptfx file name of the loaded plug-in ("" when none)

    // Loads a .ptfx from an SD path into executable RAM and configures mtEffectModular. false: lastError() says why and no plug-in
    // is left loaded (modularEffect holds none)
    static bool loadPluginFromPath(const char* filepath, mtEffectModular& modularEffect);
    // The plug-in of a list row after the built in ones. Tracker+ and Mini: the one Load Effect picked, read again (the code buffer is
    // shared with the card browsing and the SD stream). Original: the scanned file of that row.
    static bool loadListedPlugin(uint16_t listIdx, mtEffectModular& modularEffect);
    // a short text for the user about the last failed load ("" when the last one worked)
    static const char* lastError();

    // Sample editor effects that live on the card (FW_SE_PTFX): the list slot keeps the built in position and name, the code is
    // <effects folder>/se_<name>.ptfx. A slot whose file is not on the card is listed as "Missing: <name>" and cannot be applied.
#ifdef FW_SE_PTFX
    static bool isMovedSlot(uint16_t listIdx);
    static bool isMovedAvailable(uint16_t listIdx);
    // true: the card file is loaded and mtEffectModular is configured. false: modularEffect holds no plugin and the active header is cleared
    static bool loadMoved(uint16_t listIdx, mtEffectModular& modularEffect);
    static const char* getMovedFileName(uint16_t listIdx);
#else
    static constexpr bool isMovedSlot(uint16_t) { return false; }
    static bool loadMoved(uint16_t, mtEffectModular&) { return false; }
#endif
    // true for the file name of a moved built in effect: Load Effect does not list those
    static bool isMovedFileName(const char* name);

    // Active loaded plugin header (single in-RAM instance)
    static const PtfxHeader& getActiveHeader();

    // Effect list helpers for cSampleEditor::effectListData
    static char** getEffectListNames();
    static uint16_t getTotalEffectListCount();
    static bool isLoadedPluginListIndex(uint16_t listIndex);
#ifdef PLATFORM_IMX
    static bool isLoadEffectListIndex(uint16_t listIndex);
    static uint16_t getLoadEffectListIndex();
#else
    static constexpr bool isLoadEffectListIndex(uint16_t) { return false; }
#endif

  private:
    static void rebuildEffectDisplayNames();

    static bool       s_initialized;
    static bool       s_hasLoadedPlugin;
    static PtfxEntry  s_activeEntry;
    static char*      s_effectDisplayNames[kEffectNameSlots];
    static PtfxHeader s_activeHeader;
};

#endif /* PTFX_MANAGER_H_ */
