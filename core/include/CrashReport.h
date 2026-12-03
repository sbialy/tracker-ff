#pragma once
// Crash report for a beta tester (fault-report-card): the fault handler of the original keeps a record in RAM that survives the restart
// (PlatformImpl.cpp ffFaultRestart), the next boot turns it into /Crash/crash-<n>.txt on the card, once, and tells the user on screen.
// No card I/O in the fault handler. Plain text under 2 KB, no printf family (hex and decimal by hand), no user audio, no sample names.
#include <cstdint>

class FileSystem;
class Platform;

namespace crashreport
{
constexpr int kStackWords = 16;
constexpr int kParts = 3;        // synth parts (kSynthInstrumentsCount)
constexpr int kProjectLen = 33;  // PROJECT_NAME_SIZE
constexpr int kMaxFiles = 20;    // the Crash folder keeps this many files, the oldest go first
constexpr int kReportMax = 2048; // a report is always smaller than this
constexpr int kNoticeLen = 36;

// The cause word of the fault record is its magic. A value that is not listed prints as its number alone, so a cause added later still shows.
constexpr uint32_t kCauseFault = 0xFA17C0DE; // a CPU fault (hard fault, bus fault, trap)
constexpr uint32_t kCauseWdog = 0xFA17D09E;  // the software watchdog (audio interrupt hang, main loop stopped)
const char* causeName(uint32_t cause);       // nullptr for a value this build does not know

// What the next boot reads back. haveExtra false: only pc, lr, xpsr and CFSR were kept (the fields after them print as not kept).
struct Record
{
    uint32_t cause;
    uint32_t pc, lr, xpsr, cfsr;
    bool haveExtra;
    uint32_t hfsr, mmfar, bfar;
    uint32_t r0, r1, r2, r3, r12;
    uint32_t frame;    // address of the stacked frame (the stack pointer at the fault)
    uint32_t uptimeMs; // systick_millis_count at the fault
    uint32_t stack[kStackWords]; // the words right above the stacked frame
    char project[kProjectLen];   // open project name at the fault, "" when none
    int32_t engine[kParts];      // synthType (stored engine number) of each synth part
};

struct Build
{
    const char* version; // "2.0.0 beta 4"
    const char* tag;     // build tag, the key of the axf for the decoder
    const char* device;  // "OG", "Plus", "Mini"
};

// The report text. Returns its length (no terminator needed, one is written), 0 when cap is too small.
int format(const Record& r, const Build& b, char* out, int cap);
// Writes /Crash/crash-<n>.txt with the next free number n and keeps at most kMaxFiles files (the oldest are removed first).
// Returns n, 0 when the file could not be written. name gets "crash-<n>.txt".
int writeReport(::FileSystem* fs, const Record& r, const Build& b, char* name, int cap);

// Where the record comes from: the platform's RAM record. take fills the record (false: none, or already reported), ack marks it reported.
struct RecordSource
{
    virtual bool take(Record& r) = 0;
    virtual void ack() = 0;
};
// Boot, after the card is mounted: when the source holds a valid record, write the report, acknowledge the record (written once) and
// arm the on screen notice. Returns true when a report was written. A report that cannot be written keeps the record for the next boot.
bool bootReport(::FileSystem* fs, const Build& b, RecordSource& src);
// The same for a platform (CrashContext.cpp): firmware version, build tag and device from the build.
bool bootReport(Platform* platform);
// The one-time notice for the popup widget: true once after a report was written, fills the two lines.
bool takeNotice(char* line1, int cap1, char* line2, int cap2);
// While the notice is on screen, any key press dismisses it (and is consumed). Returns true when it did.
bool dismissOnKey();
void noticeShown(); // the popup was shown: dismissOnKey acts from here
}
