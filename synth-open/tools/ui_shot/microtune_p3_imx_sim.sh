#!/bin/bash
# microtune_p3_imx_sim.sh PLUS|MINI SIM [EVIDENCE_DIR]
#
# A microtuning phase 3 sim (microtune_names_sim.sh, microtune_snap_sim.sh, ...) on the Tracker+ and the Mini simulator: the same scenario file on a ui_shot built with
# PLATFORM=IMX PRODUCT=PLUS or MINI (build/ui-shot-plus, build/ui-shot-mini, made here when missing: only the host simulator, never the firmware targets).
# The Mini has no encoder in its lists: LISTKEYS=tap moves a list by Down and Up. Ends with "RESULT: GREEN" (exit 0) or "RESULT: RED (n failing)".
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
P="${1:?usage: microtune_p3_imx_sim.sh PLUS|MINI SIM [EVIDENCE_DIR]}"
S="${2:?usage: microtune_p3_imx_sim.sh PLUS|MINI SIM [EVIDENCE_DIR]}"
case "$P" in
    PLUS) OUT="$ROOT/build/ui-shot-plus"; LK=enc ;;
    MINI) OUT="$ROOT/build/ui-shot-mini"; LK=tap ;;
    *) echo "microtune_p3_imx_sim.sh: PLUS or MINI" >&2; exit 99 ;;
esac
BIN="${UI_SHOT_BIN:-$OUT/ui_shot}"
PRIV=""
trap '[ -z "$PRIV" ] || rm -rf "$PRIV"; [ -z "${LOCKED:-}" ] || rt_lock_release "$IMX_LOCK"' EXIT
if [ -z "${UI_SHOT_BIN:-}" ]; then
    # Many run_tests jobs (the names, snap, degree label, flow and fx microtune sims of both products) build and then read the same build/ui-shot-plus or
    # build/ui-shot-mini. The make shim lock of run_tests serialises one make call only, so a job could start its run while another job's make still relinked the
    # binary (microtune_snap_plus_sim and tuning_degree_label_plus_sim: a row with an empty output under load, GREEN alone). The build and the copy now sit under
    # the lock of imx_midi_sim.sh (build/imx_midi_sim.lock), and the run reads a private copy of the binary that no later make can touch.
    . "$HERE/../rt_make_lock.sh"
    IMX_LOCK="$ROOT/build/imx_midi_sim.lock"; mkdir -p "$ROOT/build"
    rt_lock_acquire "$IMX_LOCK"; LOCKED=1
    make -s -C "$HERE" -j"$(sh "$HERE/../jobs.sh" n)" PLATFORM=IMX PRODUCT="$P" >"$OUT.make.log" 2>&1 || { tail -30 "$OUT.make.log"; exit 2; }
    PRIV="$(mktemp -d "${TMPDIR:-/tmp}/ms_$P.XXXXXX")"
    cp -p "$BIN" "$PRIV/ui_shot" || { echo "microtune_p3_imx_sim.sh: cannot copy $BIN" >&2; exit 2; }
    # ui_shot reads external/, gen/ and the symbol tables (host_symtab.txt: the heap model) from beside its own binary. The link step rewrites host_syms.txt and
    # host_symtab.txt, a sim that started meanwhile read a cut table and died in the EveModel constructor (a null malloc, the old empty-row flake, caught by the
    # stderr report of microtune_snap_mini_sim in the round 8 gate): the files are copied with the binary, the directories are linked (not obj/)
    for f in "$OUT"/*; do b=$(basename "$f"); case "$b" in ui_shot|obj) ;; *) if [ -d "$f" ]; then ln -s "$f" "$PRIV/$b"; else cp -p "$f" "$PRIV/$b"; fi;; esac; done
    BIN="$PRIV/ui_shot"
    rt_lock_release "$IMX_LOCK"; LOCKED=""
fi
[ -x "$BIN" ] || { echo "microtune_p3_imx_sim.sh: no ui_shot at $BIN" >&2; exit 99; }
. "${HERE:-$(dirname "$0")}/ui_shot_fresh.sh"; ui_shot_fresh "$BIN"   # a prebuilt or kept binary older than the sources: exit 3, UI_SHOT_STALE_OK=1 overrides
LISTKEYS="$LK" BIN="$BIN" PLAT="$P" bash "$HERE/$S" "${3:-}"; exit $?
