// The open project and the engines of the synth parts for the crash report (CrashReport.h). Called by the fault handler of the original
// (PlatformImpl.cpp ffFaultCapture): plain copies of RAM that is already there, no allocation, no lock, no card.
#include "CrashReport.h"

#include "Platform.h"
#include "fileManager.h"
#include "mtStructs.h"

extern strMtProject mtProject;

extern "C" void crashContextCapture(char* project, int32_t* engine)
{
    const char* name = newFileManager.getCurrentProjectName();
    int i = 0;
    for (; i < crashreport::kProjectLen - 1 && name[i]; i++)
    {
        project[i] = name[i];
    }
    project[i] = 0;
    for (int p = 0; p < crashreport::kParts; p++)
    {
#ifdef FEATURE_SYNTH
        engine[p] = mtProject.values.synthPart[p].synthType;
#else
        engine[p] = -1;
#endif
    }
}

namespace crashreport
{
namespace
{
struct PlatformSource : RecordSource
{
    Platform* p;
    bool take(Record& r) override { return p->takeFaultRecord(r); }
    void ack() override { p->ackFaultRecord(); }
};

// "2.0.0" or "2.0.0 beta 4", by hand (no printf family)
int putNum(char* o, int n, unsigned v)
{
    char t[10];
    int k = 0;
    do
    {
        t[k++] = char('0' + v % 10);
        v /= 10;
    } while (v);
    while (k)
    {
        o[n++] = t[--k];
    }
    return n;
}
} // namespace

bool bootReport(Platform* platform)
{
    if (platform == nullptr)
    {
        return false;
    }
    char version[32];
    int n = putNum(version, 0, FW_VER_MAJOR);
    version[n++] = '.';
    n = putNum(version, n, FW_VER_MINOR);
    version[n++] = '.';
    n = putNum(version, n, FW_VER_PATCH);
    if (FW_VER_BETA != 255)
    {
        for (const char* s = " beta "; *s; s++)
        {
            version[n++] = *s;
        }
        n = putNum(version, n, FW_VER_BETA);
    }
    version[n] = 0;
    const char* device =
#ifdef TRACKER_MINI
      "Mini";
#elif defined(PLATFORM_IMX)
      "Plus";
#else
      "OG";
#endif
    const Build b{ version, platform->getSystemInfo()->buildId, device };
    PlatformSource src;
    src.p = platform;
    return bootReport(platform->getFileSystem(), b, src);
}
} // namespace crashreport
