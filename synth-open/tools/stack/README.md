# Static stack margin

`stack_margin.py` computes the stack margin of one firmware image and is the release gate on it (`make stack-margin-release`).
Stack room from the heap line (STACK_MARGIN of `mk20dx128.c` + the stack in use at the last `_sbrk` of `Profiler::init`), main loop
depth, audio out interrupt chain per synth plugin, every nested interrupt in both USB modes, the 108 B exception frame. The derivation,
the checks behind each term and the numbers per release are in the release notes of the project. It exits 1 when a plugin of the
release set is below the floor (`--min-margin`, 512 B) at the static bound or when one of its input tables no longer matches the image.

```
make original-release TOOLCHAIN=$PWD/agt/12.3.rel1/bin/arm-none-eabi-
make stack-margin-release TOOLCHAIN=$PWD/agt/12.3.rel1/bin/arm-none-eabi-      # build/stack-margin.txt, .json and the stamp
```

`make stack-margin` is the same on the image of the last `make original` with the same variables (SYNTH_OPEN=1 only, the walker rules
and the tables are those of the synth-open image). Packages with plugins (`package_release.sh --modules` or `--card`) refuse an image without `<image>.ptf.stack-margin` saying PASS for the sha256 of that exact .ptf (`STACK_GATE=skip` for a layout test).
About 50 s on a Mac. CI runs it after the 12.3 stack ratchet (`.github/workflows/build.yml`).

Files:

| File | Content | What fails the gate |
|---|---|---|
| `stack_depth.py` | the call graph walker (frames from the disassembly or the GCC `.su` files), `--payload`, `--recur`, `--dyn-list`, `--dump-frames` (the STACKMODEL frame table, below) | |
| `stack_resolve_fs.txt` | indirect calls of the firmware: virtual calls, ISR trampolines, the SD driver | an edge missing here understates a root, see the noteOff rule below. The first matching caller rule wins (plug::start sits above the FileSystem rule for that reason). Every caller regex must match a function of the image or the gate fails, a rule that may match nothing sits under a `# optional-rule` comment |
| `stack_isr_levels.txt` | every interrupt, its NVIC level and where it is set (flash vectors `vec=`, run time attached `ram`, disabled `off`), plus the source census (`src` rows) | a flash vector without a row, a row without a vector, a changed count of interrupt setup lines in a source file |
| `stack_vla_bounds.txt` | payload bytes of every dynamic frame (VLA), with the size expression and why it is bounded | a dynamic frame without a line, a line without a dynamic frame |
| `stack_recursion.txt` | levels of the recursive functions (`SdCard::delete_node`): `structural` (what the code allows) and `assumed` (what the gate counts, a waiver when smaller) | `--strict-recursion` gates on structural |
| `stack_plugin_depths.txt` | deepest stack of each synth plugin entry (measured 2026-11-16 with plug_depth.sh, the plugin ELFs are in the module repositories) | a plugin entry deeper than the printed plugin budget |
| `stack_resolve_plug.txt`, `plug_depth.sh` | plugin ELFs (module repositories run it for their own depths) | |

Two rules that are easy to get wrong. `OpenInstrument::noteOnNow`, `noteOff` and `releaseAll` call the engine's `noteOn` or `noteOff`
only. Without their rules (top of `stack_resolve_fs.txt`) the generic `OpenInstrument::` rule gives them every engine method including
`render`, and the main loop reads 3,232 B instead of 2,544 B. And the USB interrupt is level 7, or level 4 with the USB audio feature on
(`usb_dev.c:1289`): the gate takes the worse of both modes for every row.

Adding an interrupt, a VLA or a recursion is a review decision that needs its row, its bound and its reason in the same commit. The
census prints what to add.

## Runtime cross-check: STACKMODEL

`stack_margin.py` is a static bound and only as good as its resolve tables (an edge missing in `stack_resolve_fs.txt` understates a root).
`make -C synth-open/tools/ui_shot STACKMODEL=1` is the independent check: the host UI simulator built with `-finstrument-functions` and
`ui_shot/host_stackmodel.cpp`, a virtual ARM stack. Every function that really runs on a UI path adds the frame the ARM image has for it and takes
it off on return, so virtual calls, function pointers and callbacks count without any resolve rule. At every entry it also asks what an audio
interrupt arriving now would do (depth + 108 B exception frame + the ISR chain + 546 B nested interrupts against the 8,424 B room) and writes
down the first overrun per (ISR profile, innermost function). It is reachability, not a probability (the host has no cycle clock), and a
cross-check, not a gate.

```
make -C synth-open/tools/ui_shot STACKMODEL=1                               # build/ui-shot-stack/ui_shot
TOOLCHAIN=.../arm-none-eabi- python3 synth-open/tools/stack/stack_depth.py platforms/mk66/build-trim/PolyendTracker.axf --dump-frames frames.txt
UISHOT_STACK_FRAMES=frames.txt UISHOT_STACK_REPORT=report.txt UISHOT_STACK_ISR="T-Type=3952" \
  build/ui-shot-stack/ui_shot SD_DIR "wait 6000; ...; tap Play; wait 8000; tap Play"
```

- The frame table must come from the release image of the same commit (`make original-release`). `--dump-frames` writes `ns::fn<TAB>bytes`
  (no parameter list, clones folded, the largest frame wins, `(anonymous namespace)` written `{anon}`).
- `UISHOT_STACK_ISR="NAME=bytes,..."`: the audio out ISR chain per profile, from `stack_depth.py --root '^AudioOutputI2S::isr\('` with the plugin
  depth of `stack_plugin_depths.txt` as `--extra` on the PlugSynth entries (or from the audio chain rows of `build/stack-margin.txt`).
  `UISHOT_STACK_ROOM` and `UISHOT_STACK_NEST` override 8,424 and 546.
- Limits: functions inlined on the ARM count 0, host stand-ins add nothing, plugin code (the insert twins, or the Unicorn bridge) has no frame
  table entry, and the sim renders audio on its main thread, so a render path plus the ISR profile counts the audio chain twice (conservative).
- Run on 2.1 (release-2.1.0-int 34a6a2d2 image, 3,111 functions in the table, poly-flags-b123-210): Tape and BBD inserts running, a WTFM synth part
  playing 8 s, 1,006,654 function entries. Max virtual depth 2,376 B (OpenInstrument::render > WtfmEngine::render), deepest UI and sequencer path
  1,632 B (Sequencer::tick > sendNoteOn > OpenInstrument::connect). ISR profile T-Type (3,952 B chain): 0 entries over the room, worst margin
  1,442 B against the 512 B floor.
