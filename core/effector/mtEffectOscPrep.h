#ifndef EFFECTOR_MTEFFECTOSCPREP_H_
#define EFFECTOR_MTEFFECTOSCPREP_H_

#include "mtEffect.h"
#include "osc_prep.h"

// Sample Editor "Osc Prep": the selection becomes a row of whole cycles for Oscillator mode (osc_prep.h). On Apply the
// instrument goes to Oscillator with Loop on one cycle and End on the last kept cycle, Undo puts the old mode and points back.
// A selection with no pitch (noise, under about 75 ms) gives no result, the same as an effect with nothing to do.
class mtEffectOscPrep : public mtEffect
{
  public:
    virtual void setParameter(float& value, int idx) override;
    virtual bool startProcess() override;
    virtual int32_t processBlock() override;
    virtual bool getProcessState() override;
    virtual uint32_t getExpectedProcessLength() override;
    void onApplyCommitted(int instrumentIdx);
    void onUndo(int instrumentIdx);

  private:
    float period();
    float amount = 1.0f;
    bool state = false;
    const int16_t* cachedAddr = nullptr;
    uint32_t cachedLen = 0;
    float cachedPeriod = 0.0f;
    // the result of the last process, written to the instrument on Apply
    bool haveLoop = false;
    oscprep::Loop loop{};
    uint16_t endPoint = 0;
    // the instrument before the last Apply (Undo)
    bool haveSaved = false;
    uint8_t savedMode = 0;
    uint16_t savedPoints[4] = {};
};

extern mtEffectOscPrep sampleEditorOscPrep;

#endif /* EFFECTOR_MTEFFECTOSCPREP_H_ */
