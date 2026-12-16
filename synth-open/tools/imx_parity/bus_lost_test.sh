#!/bin/sh
# Review 2.1 R2-3: Tracker+ and Mini let go of what the USB host held when the bus goes (a bus reset, a detach, our own re-enumeration),
# as the original does (usb_dev.c usb_bus_lost, UsbMidiImpl::takeBusLost). Cut out of the sources and run here: the bus lost helper,
# USB_DeviceReset and the BusReset / Detach cases of USB_DeviceCallback (platforms/imx/usb/composite.c), and UsbMidiImpl::takeBusLost
# (platforms/imx/source/UsbMidiImpl.cpp), which midiUpdate asks through ffHookUsbMidiPolled (core/include/ff_hooks.h).
#   synth-open/tools/imx_parity/bus_lost_test.sh [WORKTREE]
set -e
ROOT=$(cd "${1:-$(dirname "$0")/../../..}" && pwd)
T=$(mktemp -d "${TMPDIR:-/tmp}/buslost.XXXXXX"); trap 'rm -rf "$T"' EXIT
C="$ROOT/platforms/imx/usb/composite.c"
U="$ROOT/platforms/imx/source/UsbMidiImpl.cpp"
H="$ROOT/platforms/imx/source/UsbMidiImpl.h"
grep -q 'bool takeBusLost() override' "$H" || { echo "FAIL  B0 UsbMidiImpl (IMX) does not override takeBusLost"; echo FAIL; exit 1; }
{ grep '^volatile uint8_t usb_bus_lost' "$C"
  awk '/^static void USB_DeviceCompositeBusLost\(void\)/{on=1} on{print} on&&/^}/{exit}' "$C"
  awk '/^void USB_DeviceReset\(\)/{on=1} on{print} on&&/^}/{exit}' "$C"; } > "$T/composite.inc"
grep -q 'USB_DeviceCompositeBusLost' "$T/composite.inc" && grep -q 'USB_DeviceReset' "$T/composite.inc" || { echo "bus_lost_test: composite.c parts not found"; echo FAIL; exit 1; }
# the two cases, each up to its break
awk '/case kUSB_DeviceEventBusReset:/{on=1} on{print} on&&/^        break;/{exit}' "$C" > "$T/cases.inc"
awk '/case kUSB_DeviceEventDetach:/{on=1} on{print} on&&/^        break;/{exit}' "$C" >> "$T/cases.inc"
[ "$(grep -c '^        case kUSB_DeviceEvent' "$T/cases.inc")" = 2 ] || { echo "bus_lost_test: the BusReset and Detach cases not found"; echo FAIL; exit 1; }
awk '/^bool UsbMidiImpl::takeBusLost\(\)/{on=1} on{print} on&&/^}/{exit}' "$U" > "$T/take.inc"
grep -q 'usb_bus_lost' "$T/take.inc" || { echo "FAIL  B0 UsbMidiImpl::takeBusLost (IMX) does not read usb_bus_lost"; echo FAIL; exit 1; }
cat > "$T/run.cpp" <<'CPP'
#include <cstdint>
#include <cstdio>
typedef int usb_status_t;
typedef void* usb_device_handle;
enum { kStatus_USB_Success = 0, kStatus_USB_InvalidRequest = 1 };
enum { kUSB_DeviceEventBusReset = 1, kUSB_DeviceEventDetach = 2, kUSB_DeviceEventSetInterface = 3 };
struct Sub { uint8_t attach, stop; };
struct Composite { usb_device_handle deviceHandle; Sub cdcVcom, mscDisk, audioUnified; uint8_t speed, attach, currentConfiguration; } g_composite;
static int g_statusResets = 0;
static void USB_DeviceAudioRecorderStatusReset() { g_statusResets++; }
static void USB_DeviceAudioPlayerStatusReset() { g_statusResets++; }
static void USB_DeviceStop(usb_device_handle) {}
static void USB_DeviceRun(usb_device_handle) {}
static void SDK_DelayAtLeastUs(uint32_t, uint32_t) {}
#define SDK_DEVICE_MAXIMUM_CPU_CLOCK_FREQUENCY 600000000u
#include "composite.inc"
static usb_status_t callback(usb_device_handle handle, uint32_t event)
{
    (void)handle;
    usb_status_t error = kStatus_USB_InvalidRequest;
    switch (event)
    {
#include "cases.inc"
        default: break;
    }
    return error;
}
struct UsbMidiImpl { bool takeBusLost(); };
#include "take.inc"
int main()
{
    int fail = 0;
    auto check = [&](bool ok, const char* what) { printf("%s  %s\n", ok ? "ok  " : "FAIL", what); fail += !ok; };
    UsbMidiImpl midi;
    check(!midi.takeBusLost(), "B1 no bus event, nothing lost");
    g_composite.attach = 1;
    check(callback(nullptr, kUSB_DeviceEventDetach) == kStatus_USB_Success && g_composite.attach == 0, "B2 detach unconfigures the composite");
    check(midi.takeBusLost() && !midi.takeBusLost(), "B3 a detach (cable pulled) is taken once by takeBusLost");
    g_composite.attach = 1;
    callback(nullptr, kUSB_DeviceEventBusReset);
    check(g_composite.attach == 0 && midi.takeBusLost() && !midi.takeBusLost(), "B4 a bus reset is taken once");
    callback(nullptr, kUSB_DeviceEventSetInterface);
    check(!midi.takeBusLost(), "B5 other events lose nothing");
    USB_DeviceReset();
    check(midi.takeBusLost(), "B6 our own re-enumeration (USB_DeviceReset) is a lost bus");
    printf("%s\n", fail ? "FAIL" : "PASS");
    return fail ? 1 : 0;
}
CPP
c++ -std=c++20 -O1 -Wall -Wno-unused -I "$T" "$T/run.cpp" -o "$T/run"
"$T/run"
