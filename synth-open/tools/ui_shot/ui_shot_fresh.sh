# Sourced by the sims that take a prebuilt ui_shot (UI_SHOT_BIN, run_tests, a kept build/ui-shot* flavour).
#
# ui_shot_fresh BIN [ROOT]    exits 3 with "stale ui_shot" when BIN is older than the sources it was built from, returns 0 otherwise.
#   stale = BIN is older than the newest commit that touched core/ or the ui_shot sources (git log -1 --format=%ct), or than any
#           tracked file under those two directories (a checkout or a merge gives the changed files a new mtime, a docs-only commit does not).
#   mtimes only, no hashing: a few ms. A script that builds the binary itself (no UI_SHOT_BIN) runs make first, which rebuilds by its own
#   dependency list, so it only needs this after a make that may have kept an old binary.
#   UI_SHOT_STALE_OK=1 turns the refusal into a warning (a deliberate A/B against an older binary).
# Why: devround 1208 ran fx_microtune_sim.sh on a build/ui-shot/ui_shot from 12-07 21:33 and F4/F5c went RED, a fresh build of the same
# commit was GREEN 9/9. A red or green from an old binary proves nothing.
ui_shot_fresh() {
    local bin="$1" root="${2:-}" newer ct bt f
    # the build inputs only: the scripts, docs, goldens and flows of the harness dir do not change the binary
    local -a ps=(core synth-open/tools/ui_shot ':(exclude)*.sh' ':(exclude)*.py' ':(exclude)*.md' ':(exclude)*.txt' ':(exclude)synth-open/tools/ui_shot/goldens' ':(exclude)synth-open/tools/ui_shot/flows')
    [ -n "$root" ] || root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
    [ -e "$bin" ] || return 0   # the caller's own "no ui_shot" check reports a missing binary
    git -C "$root" rev-parse --git-dir >/dev/null 2>&1 || return 0   # a tree without git (a release tarball): nothing to compare
    bt=$(stat -f %m "$bin" 2>/dev/null || stat -c %Y "$bin" 2>/dev/null) || return 0
    ct=$(git -C "$root" log -1 --format=%ct -- "${ps[@]}" 2>/dev/null)
    newer=""
    if [ -n "$ct" ] && [ "$ct" -gt "$bt" ]; then
        newer="the last commit touching core/ or the ui_shot sources ($(git -C "$root" log -1 --format=%h -- "${ps[@]}")) is newer than it"
    else
        f=$(git -C "$root" ls-files -z -- "${ps[@]}" | (cd "$root" && xargs -0 -n 4000 find -L -newer "$bin" -print 2>/dev/null) | head -1)
        [ -z "$f" ] || newer="$f is newer than it"
    fi
    [ -n "$newer" ] || return 0
    if [ "${UI_SHOT_STALE_OK:-}" = 1 ]; then
        echo "WARNING: stale ui_shot $bin ($newer), UI_SHOT_STALE_OK=1 so it runs anyway" >&2
        return 0
    fi
    echo "stale ui_shot $bin: $newer." >&2
    echo "stale ui_shot, rm -rf build/ui-shot* and rebuild (make -C synth-open/tools/ui_shot), or UI_SHOT_STALE_OK=1 to run it anyway" >&2
    exit 3
}
