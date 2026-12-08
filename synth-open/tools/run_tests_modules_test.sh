#!/usr/bin/env bash
# The pinned module set of run_tests.sh (rt_modules.sh) on a synthetic lock: a copy of engines/external.py beside a two set lock whose
# local_dirs are folders of this test. No real module, no network (RT_MODULES_NO_ASSETS=1).
#   M1  local builds match the lock: resolve fills DEST from them, DEST passes the check, the cache gets the key
#   M2  the local builds drift afterwards (another round rebuilt a module): resolve still gives the pinned set, from the cache
#   M3  no cache and drifted local builds: resolve fails (rc 1), names no source and leaves nothing a job could read as the pinned set
#   M4  a cache folder with a changed file is not trusted: removed, the local builds are used and the key is seeded again
#   M5  a cache folder with a missing file is not trusted either
#   M6  check: a matching PLUGDIR passes, a stale one and one with a missing file fail and name the file
#   M7  seed: a matching PLUGDIR seeds an empty cache, a stale PLUGDIR never does, an empty CACHE (RT_CACHE=off) is a no-op
#   M8  a changed lock is another key: the old cache folder is not used for it
#   M9  run_tests.sh sources rt_modules.sh, checks a caller's PLUGDIR before the jobs and resolves the default set through it
# Prints "run_tests_modules_test: PASS" or the failed rows and exits 1.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
W=$(mktemp -d "${TMPDIR:-/tmp}/rt_mod.XXXXXX")
trap 'rm -rf "$W"' EXIT
# shellcheck disable=SC1091
. "$HERE/rt_modules.sh"
export RT_MODULES_NO_ASSETS=1
bad=0
chk() { if [ "$2" = "$3" ]; then :; else echo "FAIL $1: got '$2' want '$3'"; bad=$((bad+1)); fi; }
fail() { echo "FAIL $1"; bad=$((bad+1)); }
sha() { shasum -a 256 "$1" | cut -d' ' -f1; }

# a tree: W/fw/engines/{external.py,external.lock.json}, the local build folders W/mods-a and W/mods-b next to W/fw (lockpath is relative
# to the checkout)
mkdir -p "$W/fw/engines" "$W/mods-a" "$W/mods-b" "$W/pins"
cp "$HERE/../../engines/external.py" "$W/fw/engines/external.py"
printf 'alpha engine v1\n' > "$W/pins/alpha.plg"; printf 'alpha logo\n' > "$W/pins/alpha.plgi"; printf 'beta effect v1\n' > "$W/pins/beta.plg"
printf 'notice a\n' > "$W/pins/NOTICE.md"
write_lock() {  # the pinned bytes are those of W/pins
  cat > "$W/fw/engines/external.lock.json" <<JSON
{"sets": {
 "set-a": {"visibility": "public", "repo": "x/a", "tag": "v1", "tag_commit": "0000000000000000000000000000000000000000", "local_repo": "../mods-a", "local_dirs": ["../mods-a"],
           "files": {"alpha.plg": "$(sha "$W/pins/alpha.plg")", "alpha.plgi": "$(sha "$W/pins/alpha.plgi")"}, "notice_files": {"NOTICE.md": "$(sha "$W/pins/NOTICE.md")"}},
 "set-b": {"visibility": "private", "repo": "x/b", "tag": "v1", "tag_commit": "0000000000000000000000000000000000000000", "local_repo": "../mods-b", "local_dirs": ["../mods-b"],
           "files": {"beta.plg": "$(sha "$W/pins/beta.plg")"}}
}}
JSON
}
good_local() { cp "$W/pins/alpha.plg" "$W/pins/alpha.plgi" "$W/pins/NOTICE.md" "$W/mods-a/"; cp "$W/pins/beta.plg" "$W/mods-b/"; }
EXT=$W/fw/engines/external.py; LOCK=$W/fw/engines/external.lock.json; C=$W/cache
write_lock; good_local
KEY=$(rt_modules_key "$LOCK")
chk "key length" "${#KEY}" 16

# M1
o=$(rt_modules_resolve "$EXT" "$C" "$LOCK" "$W/d1" "$W/l1.log"); rc=$?
chk "M1 rc" "$rc" 0
case $o in "modules: the local module builds"*) ;; *) fail "M1 source: $o";; esac
rt_modules_check "$EXT" "$W/d1" > /dev/null 2>&1 || fail "M1: DEST does not pass the check"
[ -f "$W/d1/set-a/NOTICE.md" ] || fail "M1: the notice file is not in DEST/set-a"
[ -f "$C/modules/$KEY/alpha.plg" ] || fail "M1: the cache was not seeded"

# M2: drift, the cache still serves the pinned set
printf 'alpha engine REBUILT\n' > "$W/mods-a/alpha.plg"
o=$(rt_modules_resolve "$EXT" "$C" "$LOCK" "$W/d2" "$W/l2.log"); rc=$?
chk "M2 rc" "$rc" 0
case $o in "modules: the shared cache"*) ;; *) fail "M2 source: $o";; esac
chk "M2 bytes" "$(sha "$W/d2/alpha.plg")" "$(sha "$W/pins/alpha.plg")"

# M3: no cache, drifted local builds
o=$(rt_modules_resolve "$EXT" "" "$LOCK" "$W/d3" "$W/l3.log"); rc=$?
chk "M3 rc" "$rc" 1
case $o in "modules: none"*) ;; *) fail "M3 line: $o";; esac
grep -q "alpha.plg has sha256" "$W/l3.log" || fail "M3: the log does not name the drifted file"
[ ! -f "$W/d3/alpha.plg" ] || fail "M3: the drifted file reached DEST"
o=$(rt_modules_resolve "$EXT" "$W/empty-cache" "$LOCK" "$W/d3b" "$W/l3b.log"); chk "M3 rc, empty cache" "$?" 1
[ ! -d "$W/empty-cache/modules/$KEY" ] || fail "M3: a failed resolve seeded the cache"

# M4: a poisoned cache folder (changed file) is removed and rebuilt from good local builds
good_local
printf 'poison\n' > "$C/modules/$KEY/beta.plg"
o=$(rt_modules_resolve "$EXT" "$C" "$LOCK" "$W/d4" "$W/l4.log"); rc=$?
chk "M4 rc" "$rc" 0
case $o in "modules: the local module builds"*) ;; *) fail "M4 source: $o";; esac
chk "M4 bytes" "$(sha "$W/d4/beta.plg")" "$(sha "$W/pins/beta.plg")"
chk "M4 cache reseeded" "$(sha "$C/modules/$KEY/beta.plg" 2> /dev/null)" "$(sha "$W/pins/beta.plg")"

# M5: a cache folder with a missing file, and no good local build: fails, the bad folder is gone
rm "$C/modules/$KEY/alpha.plgi"; printf 'alpha engine REBUILT\n' > "$W/mods-a/alpha.plg"
o=$(rt_modules_resolve "$EXT" "$C" "$LOCK" "$W/d5" "$W/l5.log"); chk "M5 rc" "$?" 1
[ ! -d "$C/modules/$KEY" ] || fail "M5: the incomplete cache folder was kept"

# M6: check
good_local
rt_modules_resolve "$EXT" "" "$LOCK" "$W/good" "$W/l6.log" > /dev/null || fail "M6: setup"
o=$(rt_modules_check "$EXT" "$W/good"); chk "M6 good rc" "$?" 0
cp -R "$W/good" "$W/stale"; printf 'old build\n' > "$W/stale/beta.plg"
o=$(rt_modules_check "$EXT" "$W/stale"); chk "M6 stale rc" "$?" 1
echo "$o" | grep -q "beta.plg differs from the pin" || fail "M6: the stale file is not named: $o"
cp -R "$W/good" "$W/short"; rm "$W/short/alpha.plg"
o=$(rt_modules_check "$EXT" "$W/short"); chk "M6 short rc" "$?" 1
echo "$o" | grep -q "alpha.plg is missing" || fail "M6: the missing file is not named: $o"

# M7: seed
rt_modules_seed "$EXT" "$W/c7" "$LOCK" "$W/stale"; [ ! -d "$W/c7/modules/$KEY" ] || fail "M7: a stale PLUGDIR seeded the cache"
rt_modules_seed "$EXT" "$W/c7" "$LOCK" "$W/good"; rt_modules_check "$EXT" "$W/c7/modules/$KEY" > /dev/null 2>&1 || fail "M7: a matching PLUGDIR did not seed the cache"
chk "M7 no temp folder left" "$(find "$W/c7/modules" -maxdepth 1 -name '.seed.*' | wc -l | tr -d ' ')" 0
rt_modules_seed "$EXT" "" "$LOCK" "$W/good"; chk "M7 off rc" "$?" 0
[ ! -e "$W/modules" ] && [ ! -e modules ] || fail "M7: an empty CACHE wrote a modules folder"

# M8: a new pin is a new key, the old folder is not used
printf 'beta effect v2\n' > "$W/pins/beta.plg"; write_lock
KEY2=$(rt_modules_key "$LOCK"); [ "$KEY2" != "$KEY" ] || fail "M8: the key did not change with the lock"
o=$(rt_modules_resolve "$EXT" "$W/c7" "$LOCK" "$W/d8" "$W/l8.log"); chk "M8 rc, only the old key cached and old local builds" "$?" 1
cp "$W/pins/beta.plg" "$W/mods-b/"
o=$(rt_modules_resolve "$EXT" "$W/c7" "$LOCK" "$W/d8" "$W/l8.log"); chk "M8 rc, new local build" "$?" 0
chk "M8 bytes" "$(sha "$W/d8/beta.plg")" "$(sha "$W/pins/beta.plg")"
[ -d "$W/c7/modules/$KEY" ] && [ -d "$W/c7/modules/$KEY2" ] || fail "M8: both keys should be cached"

# M9: the wiring in run_tests.sh
RT=$HERE/run_tests.sh
grep -q '^\. "\$HERE/rt_modules.sh"' "$RT" || fail "M9: run_tests.sh does not source rt_modules.sh"
grep -q 'rt_modules_resolve engines/external.py "\$RT_MOD_CACHE" engines/external.lock.json "\$PLUGDIR"' "$RT" || fail "M9: the default set is not resolved through rt_modules_resolve"
grep -q 'RESULT: RED (PLUGDIR differs from the lock)' "$RT" || fail "M9: no RED for a PLUGDIR that differs from the lock"
pre=$(grep -n 'rt_modules_check engines/external.py "\$PLUGDIR"' "$RT" | head -1 | cut -d: -f1); jobs_at=$(grep -n '^define_jobs() {' "$RT" | head -1 | cut -d: -f1)
[ -n "$pre" ] && [ -n "$jobs_at" ] && [ "$pre" -lt "$jobs_at" ] || fail "M9: the PLUGDIR check is not before the jobs (check line ${pre:-none}, jobs line ${jobs_at:-none})"
! grep -q 'external.py fetch "\$PLUGDIR" --from-local' "$RT" || fail "M9: run_tests.sh still fetches the default set itself"

if [ "$bad" = 0 ]; then echo "run_tests_modules_test: PASS"; else echo "run_tests_modules_test: $bad FAILED"; exit 1; fi
