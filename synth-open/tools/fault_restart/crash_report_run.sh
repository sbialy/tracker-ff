#!/bin/bash
# crash_report_run.sh <axf> <outdir>   (absolute paths)
# Crash report row (fix/fault-report-card): the F1 fault restart run (run_one.sh, a forced trap, one restart, a second trap that halts), then
# the judgements on the same run: verdict.py (silent, one restart) and crash_verdict.py (Crash/crash-N.txt is on the emulated card, one file,
# under 2 KB, fault cause, decoder resolves the pc). Run it under heavy-slot.sh run test, 4 to 8 minutes of Renode wall time.
# The card image is read with fat_find.py (no mtools needed). Exit 0 only when both verdicts PASS.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
bash "$here/run_one.sh" "$1" "$2"
python3 -I "$here/verdict.py" "$2"
python3 -I "$here/crash_verdict.py" "$2" "$1"
