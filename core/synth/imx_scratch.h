#pragma once
// Tracker+ and Mini only: the main loop's large scratch buffers in one SDRAM block, not the heap. On IMX a failed malloc or nothrow new
// never returns null (platforms/imx/source/PlatformTrackerIMX.cpp spins once enableMallocCheck is set), and the 138,752 B DTCM heap is
// split by the closed lib's churn and the plugin engines' picks, so a repeated block of 8 to 19 KB there could freeze the unit the way the
// 53 KB pick buffer did (engine-scroll-freeze). The block is the 40,960 B buffer a plugin engine pick reads its .plg into (Synth.cpp).
// Regions: kPick takes all of it, kList [0, 20,480) (the card scan, the Model list order file), kFile [20,480, 32,768) (a recording
// save's interleaved block, the project file image of a Workspace load), kAuto [32,768, 40,960) (the field 64 slot file). take() returns null when a held use shares its bytes. A revocable holder (the edit mode of the Model list) is let go of
// first, so a pick or a scan always gets its bytes. Main loop only, never from the audio interrupt.
#include <cstdint>

namespace imxscratch
{
enum Use : uint8_t
{
    kPick = 1,
    kList = 2,
    kAuto = 4,
    kFile = 8,
};
constexpr uint32_t kBytes = 40960;
constexpr uint32_t kListBytes = 20480;
constexpr uint32_t kAutoOff = 32768;
constexpr uint32_t kAutoBytes = kBytes - kAutoOff;
constexpr uint32_t kFileOff = kListBytes;
constexpr uint32_t kFileBytes = kAutoOff - kFileOff;

#if defined(FEATURE_SYNTH_OPEN)
// The open synth stack (the non-bridge IMX sims) has no SDRAM scratch (Synth.cpp builds it for the stock stack only): every take is
// refused, so a stock file that leases the scratch (RecordingSave) keeps its heap path there and needs no flag of its own
inline uint8_t* take(Use) { return nullptr; }
inline void give(Use) {}
inline void setRevocable(Use, void (*)()) {}
#else
uint8_t* take(Use use);
void give(Use use);
// The holder of use (held now) can let it go: revoke runs when another use needs those bytes, and must call give(use)
void setRevocable(Use use, void (*revoke)());
#endif

// take / give for one scope
class Lease
{
  public:
    explicit Lease(Use use)
      : use_(use)
      , p_(take(use))
    {
    }
    ~Lease()
    {
        if (p_)
        {
            give(use_);
        }
    }
    Lease(const Lease&) = delete;
    Lease& operator=(const Lease&) = delete;
    uint8_t* get() const { return p_; }

  private:
    Use use_;
    uint8_t* p_;
};
}   // namespace imxscratch
