#!/bin/bash
# wdog_crash_run.sh <axf> <outdir>   (absolute paths)
# Watchdog row with the crash report: the watchdog run (wdog_run_one.sh, two audio interrupt hangs, one restart, then halted), then the
# judgements on the same run: wdog_verdict.py (reset, record, silence, halt) and crash_verdict.py with the watchdog cause (the boot after the
# first trip writes Crash/crash-1.txt to the emulated card, one file, under 2 KB, cause 0xfa17d09e watchdog, the decoder resolves the pc of the
# endless branch). Run it under heavy-slot.sh run test, 4 to 8 minutes of Renode wall time. Exit 0 only when both verdicts PASS.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
bash "$here/wdog_run_one.sh" "$1" "$2"
python3 -I "$here/wdog_verdict.py" "$2"
CRASH_CAUSE='cause 0xfa17d09e watchdog' python3 -I "$here/crash_verdict.py" "$2" "$1"
