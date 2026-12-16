// R2-14 host test, see usb_midi_nowait_test.sh
#include <cstdint>
#include <cstdio>
#include <cstddef>

// the USB stack around usb_midi_write_packed
#define MIDI_TX_ENDPOINT 4
#define MIDI_TX_SIZE 64
#define TX_TIMEOUT 50
struct usb_packet_t { uint16_t len; uint16_t index; uint8_t buf[MIDI_TX_SIZE]; };
static uint8_t usb_configuration = 1;
static int g_yields = 0, g_free = 0, g_txCount = 0, g_sent = 0;
static usb_packet_t g_pkt;
static usb_packet_t* usb_malloc() { if (g_free > 0) { --g_free; g_pkt.index = 0; return &g_pkt; } return nullptr; }
static int usb_tx_packet_count(int) { return g_txCount; }
static void usb_tx(int, usb_packet_t*) { ++g_sent; }
static void yield() { ++g_yields; }
#include "write_packed.inc"

// the MIDI clock timer around onMidiClockTimer
struct { void end() {} } s_midiClockTimer;
void (*volatile s_midiClockCallback)() = nullptr;
static int g_seenNowait = -1;
static void clockCb() { g_seenNowait = usb_midi_tx_nowait; usb_midi_write_packed(0x0F0F8F); }
#include "on_clock.inc"

static int g_fail = 0, g_checks = 0;
static void check(bool ok, const char* what) { ++g_checks; if (!ok) { ++g_fail; std::printf("FAIL %s\n", what); } else std::printf("ok   %s\n", what); }

static void reset() { tx_packet = nullptr; transmit_previous_timeout = 0; usb_midi_tx_nowait = 0; g_yields = 0; g_free = 0; g_txCount = 0; g_sent = 0; }

int main()
{
    // 1. the stock wait (main loop caller): no packet, the writer yields until TX_TIMEOUT and latches (the reference that the stub can spin)
    reset();
    usb_midi_write_packed(0x0F0F8F);
    check(g_yields == TX_TIMEOUT && transmit_previous_timeout == 1, "main loop caller, host not reading: waits TX_TIMEOUT yields then latches");
    // 2. nowait: no packet, returns at once, no yield, no latch
    reset();
    usb_midi_tx_nowait = 1;
    usb_midi_write_packed(0x0F0F8F);
    check(g_yields == 0, "nowait, host not reading: 0 yields");
    check(transmit_previous_timeout == 0, "nowait drop does not latch the timeout");
    // 3. nowait with a free packet: the message goes into the packet
    reset();
    usb_midi_tx_nowait = 1; g_free = 1;
    usb_midi_write_packed(0x0F0F8F);
    check(tx_packet == &g_pkt && g_pkt.index == 1 && ((uint32_t*)g_pkt.buf)[0] == 0x0F0F8F && g_yields == 0, "nowait, packet free: message queued");
    // 4. TX_PACKET_LIMIT full: nowait drops at once too
    reset();
    usb_midi_tx_nowait = 1; g_free = 1; g_txCount = TX_PACKET_LIMIT;
    usb_midi_write_packed(0x0F0F8F);
    check(g_yields == 0 && tx_packet == nullptr, "nowait, endpoint queue full: 0 yields, dropped");
    // 5. the real onMidiClockTimer: the callback runs with nowait set, no yield when the host is not reading, flag restored after
    reset();
    s_midiClockCallback = clockCb;
    onMidiClockTimer();
    check(g_seenNowait == 1, "onMidiClockTimer runs the clock callback with nowait set");
    check(g_yields == 0, "onMidiClockTimer, host not reading: 0 yields in the priority 0 timer");
    check(usb_midi_tx_nowait == 0, "onMidiClockTimer restores nowait");
    // 6. a later main loop write still waits (the flag did not leak), and the clock drop did not latch
    usb_midi_write_packed(0x0F0F8F);
    check(g_yields == TX_TIMEOUT, "main loop write after the clock still waits");
    std::printf("usb_midi_nowait_test: %d checks, %d failing\n", g_checks, g_fail);
    std::printf(g_fail ? "FAIL\n" : "PASS\n");
    return g_fail ? 1 : 0;
}
