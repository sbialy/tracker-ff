#!/usr/bin/env bash
# The pinned module set of run_tests.sh (the shipped .plg, .plgi and .ptfx files the plug and index jobs read). Sourced by run_tests.sh and
# by run_tests_modules_test.sh.
#
# Why: the default set used to come only from the local module builds (external.py fetch --from-local), which are shared, mutable build
# directories next to the checkout. Another round rebuilding an engine, a lock that pins a tag nobody built here or a worktree with no
# module checkouts beside it made the fetch fail, six plug jobs went RED and every round copied a module folder by hand. A PLUGDIR passed
# by hand was never compared with the lock, so a stale folder gave late REDs or a GREEN on the wrong bytes.
#
# Now:
#   - a set that matched the lock once is kept in the shared cache RT_CACHE/modules/<key> (key = sha256 of the lock file, 16 hex digits)
#     and every later run of any worktree with the same lock takes it from there. A cache folder is trusted only after external.py check
#     passes on it (every pinned file, sha256), a folder that fails is removed
#   - the order for the default set is: cache, local module builds, release assets. The first that gives a full set wins and seeds the cache
#   - a PLUGDIR given by the caller is checked against the lock before any job starts. A difference stops the run RED at once.
#     PLUGDIR_UNPINNED=1 lets a round that tests a rebuilt, not yet pinned module go on (a loud line, never in TIER=rc). A PLUGDIR that
#     matches seeds the cache
#
#   rt_modules_key LOCK                     -> the cache key of a lock file
#   rt_modules_check EXTPY DIR              -> external.py check, its lines on stdout, rc 0 = every pinned file matches
#   rt_modules_seed EXTPY CACHE LOCK DIR    -> copy a matching DIR into the cache (no-op when the key is there, off or DIR differs)
#   rt_modules_resolve EXTPY CACHE LOCK DEST LOG
#                                           -> fill DEST with the pinned set, print "modules: <where from>", rc 0 = DEST matches the lock
# EXTPY is engines/external.py of the tree under test (its lock sits next to it), CACHE the cache root or empty (no cache).
# RT_MODULES_NO_ASSETS=1 skips the release asset download (the unit test, a round without network).

rt_modules_py() { python3 -I "$@"; }

rt_modules_key() { shasum -a 256 "$1" 2> /dev/null | cut -c1-16; }

rt_modules_check() { rt_modules_py "$1" check "$2"; }

rt_modules_seed() {
  local extpy=$1 cache=$2 lock=$3 dir=$4 key dst tmp
  [ -n "$cache" ] || return 0
  key=$(rt_modules_key "$lock"); [ -n "$key" ] || return 0
  dst=$cache/modules/$key
  [ -d "$dst" ] && return 0
  mkdir -p "$cache/modules" || return 0
  tmp=$(mktemp -d "$cache/modules/.seed.XXXXXX") || return 0
  # the copy is what gets checked, not DIR: a source that differs or changes under the copy never lands in the cache
  if cp -R "$dir/." "$tmp/" 2> /dev/null && rt_modules_check "$extpy" "$tmp" > /dev/null 2>&1 && mv "$tmp" "$dst" 2> /dev/null; then return 0; fi
  rm -rf "$tmp"   # a second run seeded the key first (mv onto a filled folder fails), or the copy failed
  return 0
}

rt_modules_resolve() {
  local extpy=$1 cache=$2 lock=$3 dest=$4 log=$5 key src=""
  key=$(rt_modules_key "$lock")
  : > "$log"
  rm -rf "$dest"
  if [ -n "$cache" ] && [ -n "$key" ] && [ -d "$cache/modules/$key" ]; then
    echo "### cache $cache/modules/$key" >> "$log"
    if rt_modules_check "$extpy" "$cache/modules/$key" >> "$log" 2>&1; then
      mkdir -p "$dest" && cp -R "$cache/modules/$key/." "$dest/" && src="the shared cache $cache/modules/$key"
    else
      echo "### cache folder differs from the lock, removed" >> "$log"; rm -rf "$cache/modules/$key"
    fi
  fi
  if [ -z "$src" ]; then
    echo "### external.py fetch --from-local" >> "$log"; rm -rf "$dest"
    rt_modules_py "$extpy" fetch "$dest" --from-local >> "$log" 2>&1 && src="the local module builds"
  fi
  if [ -z "$src" ] && [ -z "${RT_MODULES_NO_ASSETS:-}" ]; then
    echo "### external.py fetch (release assets)" >> "$log"; rm -rf "$dest"
    rt_modules_py "$extpy" fetch "$dest" >> "$log" 2>&1 && src="the release assets"
  fi
  # one last check on what the jobs will read, whatever the source was
  if [ -n "$src" ] && rt_modules_check "$extpy" "$dest" >> "$log" 2>&1; then
    rt_modules_seed "$extpy" "$cache" "$lock" "$dest"
    echo "modules: $src (lock key $key)"
    return 0
  fi
  echo "modules: none (no cache folder for lock key ${key:-?}, the local module builds and the release assets do not give the pinned set)"
  return 1
}
