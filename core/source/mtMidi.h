#ifndef SOURCE_MTMIDI_H_
#define SOURCE_MTMIDI_H_

#include <stdint.h>

typedef uint8_t byte;

constexpr uint32_t MIDI_REFRESH_TIME_US = 500;

static constexpr int kMidiPitchbendMin = -8192;
static constexpr int kMidiPitchbendMax = 8191;

static constexpr int kMaxMidiVelocity = 127;

enum enClockOut
{
    clockOut_Off,
    clockOut_usb,
    clockOut_jack,
    clockOut_usb_and_jack,
    clockOut_count
};

enum enNotesIn
{
    notesIn_None,
    notesIn_usb,
    notesIn_jack,
    notesIn_usb_and_jack,
};

enum enCCIn
{
    ccIn_None,
    ccIn_usb,
    ccIn_jack,
    ccIn_usb_and_jack,
};

enum enNotesOut
{
    notesOut_mode_None,
    notesOut_mode_usb,
    notesOut_mode_jack,
    notesOut_mode_usb_and_jack,
};

enum enClockIn
{
    clockIn_Internal,
    clockIn_Usb,
    clockIn_Jack,

};

constexpr uint8_t ALL_CC_CHANNELS = 0;
class UartMidi;
class UsbMidi;

void midiInit(UartMidi* uartMidi, UsbMidi* usbMidi);
void midiUpdate();
void midiUiUpdate(); // main loop: the UI work the MIDI input asked for (pattern view refresh)
void handleJackNoteOn(byte channel, byte pitch, byte velocity);
void handleJackNoteOff(byte channel, byte pitch, byte velocity);

void handleUsbNoteOn(byte channel, byte pitch, byte velocity);
void handleUsbNoteOff(byte channel, byte pitch, byte velocity);

// hocki clocki
void midiSetAudioBlockStartUs(uint32_t blockStartUs);
void midiSetClockSubBlockOffsetUs(uint32_t offsetUs);
void sendMidiStart();
void sendMidiClock();
void sendMidiStop();

void receiveUsbRealtime(uint8_t type); // includes Clock/Start/Stop/Continue
void receiveUsbStart();
void receiveUsbStop();
void receiveJackStart();
void receiveJackStop();
void receiveJackContinue();
void receiveJackClock();
void handleUsbSongPosition(uint16_t beats);
void handleJackSongPosition(unsigned int);

void handleJackPitchBend(uint8_t channel, int bend);
void handleUsbPitchBend(uint8_t channel, int bend);

void handleJackChannelPressure(uint8_t channel, uint8_t pressure);
void handleUsbChannelPressure(uint8_t channel, uint8_t pressure);

void handleJackProgramChange(uint8_t channel, uint8_t program);
void handleUsbProgramChange(uint8_t channel, uint8_t program);

void handleJackControlChange(byte channel, byte number, byte value);
void handleUSBControlChange(byte channel, byte number, byte value);

void receiveClock();
void receiveStart();
void receiveContinue();
void receiveStop();

void sendCC(uint8_t index, uint8_t value, uint8_t channel, bool toSynth);
void sendProgramChange(uint8_t value, uint8_t channel, bool toSynth);
void sendAfterTouch(uint8_t value, uint8_t channel, bool toSynth);
void sendPolyPressure(uint8_t note, uint8_t value, uint8_t channel, bool toSynth);
void sendPitchbend(int16_t value, int8_t channel, bool toSynth);
// A MIDI Glide Bend ramp on a MIDI track: sendPitchbend, but the value spans +-range semitones (the RPN 0 range of the ramp on a plain
// channel). Only MPE out reads range: it rescales the value to the member range, where the plain call means 2 semitones (R2-21)
void sendGlideBend(int16_t value, int8_t channel, uint8_t range);
void centerPitchbend(int8_t channel, bool toSynth); // bend 0 only on a channel that a sendPitchbend left bent (the end of the M FX)
void sendMidiNoteOn(uint8_t note, uint8_t velo, uint8_t channel, bool toSynth);
void sendMidiNoteOff(uint8_t note, uint8_t velo, uint8_t channel, bool toSynth);

// MPE out (core/source/mtMpeOut.h): the lower zone of the project, 0 = Off, 1..15 = member channels. project.mtff mpe.out
void mpeOutSet(uint8_t members);
uint8_t mpeOutMembers();
void mpeOutBusLost();

void resetMidi();
void setHandleNoteOnAction(void (*action)(uint8_t, uint8_t, uint8_t));
void sendNoteOnRaw(uint8_t note, uint8_t velo, uint8_t channel);

#endif /* SOURCE_MTMIDI_H_ */
