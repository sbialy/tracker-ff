# Sourced by plus_smoke.sh and mini_smoke.sh: the defaults of the pin rev and the devtools checkout.
#
# smoke_pin_rev ROOT          the tracker-ff ref the emu pin is checked against: the branch checked out in ROOT (release-2.1.0-int
#                             on the current line, so no release number is hard-coded here), the commit sha on a detached HEAD.
#                             The caller keeps PLUS_PIN_REV / MINI_PIN_REV as the override.
# smoke_devtools_dir          a poly-devtools console checkout with the UISHOT_PLUS guards, main preferred: the worktree that has
#                             `main` checked out (git worktree list, usually .wt/gtf-main), then the other known checkouts.
#                             .wt/main is NOT main (a feature branch such as capture-video-v2) and a pin built from it fails
#                             parity row 2b against main's overlay allowlist. DEVTOOLS_DIR in the environment wins (the caller).
#                             An optional argument names the file a caller needs instead (a path relative to the checkout, e.g.
#                             tools/mirror/replay.ts or tools/renode-gate/boot_gate.sh): the first checkout that has it is used.

# smoke_int_ref ROOT          the current release line: the highest release-X.Y.Z-int branch (version order, so 2.1.0 beats 2.0.0 and no release
#                             number is hard-coded), release-2.1.0-int if git lists none. The off-bitexact scripts take the merge-base of HEAD and it.
smoke_int_ref() {
    local b
    b=$(git -C "$1" for-each-ref --format='%(refname:short)' 'refs/heads/release-*-int' 2>/dev/null \
        | grep -E '^release-[0-9]+\.[0-9]+\.[0-9]+-int$' | sort -V | tail -1)
    echo "${b:-release-2.1.0-int}"
}

smoke_pin_rev() {
    local b
    b=$(git -C "$1" symbolic-ref --quiet --short HEAD 2>/dev/null) || b=$(git -C "$1" rev-parse HEAD 2>/dev/null) || b=release-2.1.0-int
    echo "$b"
}

_smoke_dt_ok() {   # <dir> [<file the caller needs>]
    if [ -n "${2:-}" ]; then [ -f "$1/$2" ]; else grep -q UISHOT_PLUS "$1/firmware/include/UsbTest.h" 2>/dev/null; fi
}

smoke_devtools_dir() {
    local repo d need="${1:-}"
    for repo in "$HOME/prj/poly-devtools" /Volumes/StoreCI/prj/poly-devtools; do
        [ -e "$repo/.git" ] || continue
        d=$(git -C "$repo" worktree list --porcelain 2>/dev/null | awk '/^worktree /{p=substr($0,10)} /^branch refs\/heads\/main$/{print p; exit}')
        [ -n "$d" ] && _smoke_dt_ok "$d" "$need" && { echo "$d"; return 0; }
    done
    for d in "$HOME/prj/poly-devtools/.wt/gtf-main" "$HOME/prj/poly-devtools/.wt/main" "$HOME/prj/poly-devtools/.wt/rel-200-int" "$HOME/prj/poly-devtools"; do
        _smoke_dt_ok "$d" "$need" && { echo "$d"; return 0; }
    done
    return 1
}

# RT_STANDIN=<dir> (review 2.1 round 8): a worker session whose /Volumes/StoreCI hangs (build/emu, agt and build/release-* are links onto it) points this at an
# internal copy laid out as card/ (Plugins/Synth/*.plg, the OG emu card), ptfx/ (ot_*.ptfx), bridge-ref/ (parity refs). Every card default of the smoke scripts,
# plug_guest_test, bridge_check and the run_tests card jobs goes through these two functions: the stand-in when RT_STANDIN has the folder, else the StoreCI
# path as before. The explicit variables (CARD, KIT_SYNTH, PLUG_CARD, PTFX_DIR) still win. build/poly-rev210d-r0-psyn is such a copy.
smoke_card_dir() {
    if [ -n "${RT_STANDIN:-}" ] && [ -d "$RT_STANDIN/card" ]; then echo "$RT_STANDIN/card"; else echo "$HOME/prj/poly/build/emu/current/card"; fi
}
smoke_ptfx_dir() {
    if [ -n "${RT_STANDIN:-}" ] && [ -d "$RT_STANDIN/ptfx" ]; then echo "$RT_STANDIN/ptfx"; else echo "$HOME/prj/poly/build/release-2.0.0-int/effects"; fi
}
