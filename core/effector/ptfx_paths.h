#ifndef PTFX_PATHS_H_
#define PTFX_PATHS_H_

#include <stddef.h>

class FileSystem;

// The one place that knows where the sample editor effects live on the card. Every lookup of an effect file, of the Presets folder
// or of the Load Effect picker goes through these two functions.
// effectsDir() asks the card layout resolver (CardLayout.h): /System or /.system with the old /Effects as the fallback.
namespace PtfxPaths
{
// folder of the .ptfx files, no trailing slash (the pointer stays valid until the next call)
const char* effectsDir(FileSystem* fs);
// "<effects folder>/<name>" into out, false when it does not fit
bool effectFile(FileSystem* fs, char* out, size_t cap, const char* name);
// "<effects folder>/Presets/<plug-in>", the folder of the presets of one effect. false when it does not fit
bool presetsDir(FileSystem* fs, char* out, size_t cap, const char* pluginName);
} // namespace PtfxPaths

#endif /* PTFX_PATHS_H_ */
