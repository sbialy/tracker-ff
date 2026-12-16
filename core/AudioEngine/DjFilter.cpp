// The DJ filter node of the master bus (DjFilter.h, djf_dsp.h).
#include "DjFilter.h"

#include <string.h>

void AudioEffectDjf::update(void)
{
    pos_ = djf::smooth(pos_, djf::target(djf::g_ctl));
    const bool active = pos_ <= 127.5f || pos_ >= 128.5f;
    if (!active)
    {   // the centre: the blocks pass untouched, the state is dropped (the filter is transparent where it leaves)
        if (wasActive_)
        {
            st_.reset();
            wasActive_ = false;
        }
        for (unsigned ch = 0; ch < 2; ch++)
        {
            audio_block_t* b = receiveReadOnly(ch);
            if (b)
            {
                transmit(b, ch);
                release(b);
            }
        }
        return;
    }

    if (!wasActive_)
    {
        st_.reset();
        wasActive_ = true;
    }
    djf::makeCoef(coef_, pos_, djf::g_ctl.res, djf::g_ctl.type);

    audio_block_t* blk[2] = {receiveWritable(0), receiveWritable(1)};
    if (!blk[0] && !blk[1] && st_.quiet())
    {   // a silent bus and nothing left of the filter tail
        st_.reset();
        return;
    }
    for (int ch = 0; ch < 2; ch++)
    {
        if (blk[ch])
            continue;
        blk[ch] = allocate();
        if (!blk[ch])
        {
            if (blk[ch ^ 1])
                release(blk[ch ^ 1]);
            return;
        }
        memset(blk[ch]->data, 0, sizeof(blk[ch]->data));
    }
    djf::process(coef_, st_, blk[0]->data, blk[1]->data);
    for (unsigned ch = 0; ch < 2; ch++)
    {
        transmit(blk[ch], ch);
        release(blk[ch]);
    }
}
