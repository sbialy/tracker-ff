// The image's side of the text tenant (extrasTexts.h)
#include "extrasTexts.h"

#include "ext_tenants.h"

#ifdef FEATURE_TEXT_MODULE
#include "ext_hooks.h"

const void* extrasTextBlob(uint32_t id, uint32_t* bytes)
{
    *bytes = 0;
    if (!ext_texts_load()) return nullptr;   // loads /Plugins/Ext/extras-abi<major>.plg on the first ask, one try per power cycle
    return ext_hooks.texts(id, bytes);
}
#else
const void* extrasTextBlob(uint32_t id, uint32_t* bytes) { return textsOp(id, bytes); }
#endif

#ifdef FEATURE_MODIT_MODULE
#include "core/interfacePopups.h"
#include "ext_hooks.h"

// ffHookExtrasNotice (ff_hooks.h): one short popup per power cycle, the tenants have fallen back already and nothing waits for the user
void extrasNoticePoll()
{
    const char* line1 = nullptr;
    const char* line2 = nullptr;
    if (ext_extras_notice(&line1, &line2))
    {
        mtPopups.show(0, line1, line2);
    }
}
#endif

const char* extrasTextResolve(const char* text)
{
    if (!text || text[0] != '\001') return text;
    uint32_t bytes = 0;
    const char* resolved = static_cast<const char*>(extrasTextBlob(static_cast<uint8_t>(text[1]), &bytes));
    return resolved ? resolved : "";
}
