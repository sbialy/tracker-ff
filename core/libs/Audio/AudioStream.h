/* Teensyduino Core Library
 * http://www.pjrc.com/teensy/
 * Copyright (c) 2017 PJRC.COM, LLC.
 *
 * Permission is hereby granted, free of charge, to any person obtaining
 * a copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sublicense, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 *
 * 1. The above copyright notice and this permission notice shall be
 * included in all copies or substantial portions of the Software.
 *
 * 2. If the Software is incorporated into a build system that allows
 * selection among a list of target devices, then similar target
 * devices manufactured by PJRC.COM must be included in the list of
 * target devices and selectable in the same manner.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
 * NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS
 * BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
 * ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
 * CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#ifndef AudioStream_h
#define AudioStream_h

#ifndef __ASSEMBLER__
#include "config.h"
#include <stdio.h>  // for NULL
#include <string.h> // for memcpy
#include <stdint.h>

#endif

// AUDIO_BLOCK_SAMPLES determines how many samples the audio library processes
// per update.  It may be reduced to achieve lower latency response to events,
// at the expense of higher interrupt and DMA setup overhead.
//
// Less than 32 may not work with some input & output objects.  Multiples of 16
// should be used, since some synthesis objects generate 16 samples per loop.
//
// Some parts of the audio library may have hard-coded dependency on 128 samples.
// Please report these on the forum with reproducible test cases.
#define AUDIO_BLOCK_SAMPLES     128

// SYNTH_OPEN images: a NULL input block means a block of silence, not a missing one. Idle voices transmit nothing (effect_envelope.cpp),
// and every consumer behaves exactly as if it had received a block of zeros: the same output and the same state (gain ramps, filter,
// limiter, meters, export taps), see synth-open/README.md, Audio CPU. Tracker+ / Mini take the same rule (upstream CE 1.1 7482cc8c does it on
// every platform). The closed synth library never sees an audio block, the PolySynth bridge (synth_PolySynth.cpp) does. Stock builds keep
// the old code paths.
#if defined(FEATURE_SYNTH_OPEN) || defined(PLATFORM_IMX)
#define AUDIO_NULL_IS_SILENCE 1
#endif
// FX mute sleep (fx_mute_gate.h): a muted reverb or delay and its send mixer leave update_all. Only needs a NULL block read as nothing by
// the mixers behind the FX (stock mixers do), not the whole NULL is silence rule: SYNTH_OPEN images (MK66) and Tracker+ / Mini.
#if defined(AUDIO_NULL_IS_SILENCE) || defined(PLATFORM_IMX)
#define AUDIO_FX_MUTE 1
#endif
#define AUDIO_SAMPLE_RATE_EXACT 44117.64706f // 48 MHz / 1088, or 96 MHz * 2 / 17 / 256
#define AUDIO_SAMPLE_RATE       AUDIO_SAMPLE_RATE_EXACT

#ifndef __ASSEMBLER__
class AudioStream;
class AudioConnection;
class playerEngine;

typedef struct audio_block_struct
{
    uint8_t ref_count;
    uint8_t reserved1;
    uint16_t memory_pool_index;
    int16_t data[AUDIO_BLOCK_SAMPLES];
} audio_block_t;

class AudioConnection
{
  public:
    AudioConnection(AudioStream* source, AudioStream* destination)
      : src(source)
      , dst(destination)
      , src_index(0)
      , dest_index(0)
      , next_dest(NULL)
    {
        isConnected = false;
        connect();
    }
    AudioConnection(AudioStream* source,
                    unsigned char sourceOutput,
                    AudioStream* destination,
                    unsigned char destinationInput)
      : src(source)
      , dst(destination)
      , src_index(sourceOutput)
      , dest_index(destinationInput)
      , next_dest(NULL)
    {
        isConnected = false;
        connect();
    }
    // m8g-modfx: made but not connected (connect() later). A path that is idle in most projects stays out of the graph until it is used,
    // so its destination holds no reference to the source blocks (the other destinations keep writing them in place, the pool use is
    // the same as without the path)
    AudioConnection(AudioStream* source,
                    unsigned char sourceOutput,
                    AudioStream* destination,
                    unsigned char destinationInput,
                    bool connectNow)
      : src(source)
      , dst(destination)
      , src_index(sourceOutput)
      , dest_index(destinationInput)
      , next_dest(NULL)
    {
        isConnected = false;
        if (connectNow)
            connect();
    }
    bool connected() const { return isConnected; }
    // m8g-modfx: point a connected connection at another destination (the master mix into the ModFX stream at its first use). It stays
    // in the source's destination list where it is, so the source transmits in the same order. A block already queued in the old
    // destination stays there and that stream takes it in its next update. Never call it with interrupts disabled (it enables them)
    void retarget(AudioStream* destination, unsigned char destinationInput);
    friend class AudioStream;
    ~AudioConnection() { disconnect(); }
    void disconnect(void);
    void connect(void);
    friend class playerEngine;
    friend class audioEngine;

  protected:
    AudioStream* src;
    AudioStream* dst;
    unsigned char src_index;
    unsigned char dest_index;
    AudioConnection* next_dest;
    bool isConnected;
};

#define AudioMemory(num)                                                                           \
    (                                                                                              \
      {                                                                                            \
          static DMAMEM audio_block_t data[num];                                                   \
          AudioStream::initialize_memory(data, num);                                               \
      })

#define AudioMemoryUsage()         (AudioStream::memory_used)
#define AudioMemoryUsageMax()      (AudioStream::memory_used_max)
#define AudioMemoryUsageMaxReset() (AudioStream::memory_used_max = AudioStream::memory_used)

class UsbAudio;

class AudioStream
{
  public:
    AudioStream(unsigned char ninput, audio_block_t** iqueue)
      : num_inputs(ninput)
      , inputQueue(iqueue)
    {
        active = false;
        destination_list = NULL;
        for (int i = 0; i < num_inputs; i++)
        {
            inputQueue[i] = NULL;
        }
        // add to a simple list, for update_all
        // TODO: replace with a proper data flow analysis in update_all
        if (first_update == NULL)
        {
            first_update = this;
        }
        else
        {
            AudioStream* p;
            for (p = first_update; p->next_update; p = p->next_update)
                ;
            p->next_update = this;
        }
        next_update = NULL;
        numConnections = 0;
    }
    static void initialize_memory(audio_block_t* data, unsigned int num);
    bool isActive(void) { return active; }
    // m8g-djf: one stream out of update_all, wherever it is in the list (detachTail takes only the last two), returns the stream before
    // it (nullptr: not in the list or the first one, left as is). rejoinOneAfter(prev, a) puts it back after prev, its construction place
    static AudioStream* detachOne(AudioStream* a);
    static void rejoinOneAfter(AudioStream* prev, AudioStream* a);
#ifdef AUDIO_FX_MUTE
    // FX mute (fx_mute_gate.h), audio interrupt: out of update_all, the input blocks in the queue released. transmit() drops blocks for
    // an inactive stream, so nothing reaches the queue until wakeStream().
    void sleepStream();
    // FX mute, main loop: back into update_all, active as AudioConnection::connect leaves it
    void wakeStream() { active = numConnections > 0; }
#endif
    static uint16_t memory_used;
    static uint16_t memory_used_max;
    static bool renderMode;
    static void update_all(void);
    // m8g-modfx: a path built but not used yet. detachTail(a, b) takes a and b, the last two streams constructed (a then b), out of
    // update_all and returns the stream before them (nullptr: not the tail, left as is). rejoinAfter(prev, a, b) puts them back after
    // prev, at the place their construction gave them, so their update order towards every other stream is the same
    static AudioStream* detachTail(AudioStream* a, AudioStream* b);
    static void rejoinAfter(AudioStream* prev, AudioStream* a, AudioStream* b);
#ifdef PLATFORM_IMX
    static void setUsbAudio(UsbAudio* usbAudio) { AudioStream::usbAudio = usbAudio; }
#endif

  protected:
#ifdef PLATFORM_IMX
    static UsbAudio* usbAudio;
#endif
    bool active;
    // some stream that transmits into this one is updated after it in update_all (its blocks reach this stream one round later, so a
    // block can be in flight in its input between two rounds). Set by AudioConnection::connect(), never cleared.
    bool hasLaterSource = false;
    unsigned char num_inputs;
    static audio_block_t* allocate(void);
    static void release(audio_block_t* block);
    void transmit(audio_block_t* block, unsigned char index = 0);
    audio_block_t* receiveReadOnly(unsigned int index = 0);
    audio_block_t* receiveWritable(unsigned int index = 0);
    friend void artificial_isr(void);
    friend class AudioConnection;
    uint8_t numConnections;

  private:
    AudioConnection* destination_list;
    audio_block_t** inputQueue;
    static bool update_scheduled;
    virtual void update(void) = 0;
    static AudioStream* first_update; // for update_all
    AudioStream* next_update;         // for update_all
    static audio_block_t* memory_pool;
    static uint32_t memory_pool_available_mask[];
    static uint16_t memory_pool_first_mask;
};

#endif
#endif
