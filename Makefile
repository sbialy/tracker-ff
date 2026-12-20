# Polyend Tracker Community Edition (CE) - Top-Level Monorepo Makefile

ROOT_DIR      := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
# Toolchain pick when TOOLCHAIN is not given: ./agt/12.3.rel1 when it exists (USER RULE 2026-12-02: every Mac build is the native 12.3.rel1,
# the original and the IMX images alike, no GCC 10.3), else arm-none-eabi- on the PATH. make original-release checks the compiler version
# itself (RELEASE_GCC below).
AGT_123       := $(ROOT_DIR)/agt/12.3.rel1/bin/arm-none-eabi-
ifneq ($(wildcard $(AGT_123)gcc),)
  TOOLCHAIN   ?= $(AGT_123)
else
  TOOLCHAIN   ?= arm-none-eabi-
endif

# The IMX images (core/synth/lib_span_abi.h): Tracker+ / Mini swap the dynamic std::span fields at the closed libPolySynth.a boundary (the library was built
# with GCC 10.3, whose span layout is the other way round). The swap is only right for the exact library it was reviewed
# against: make plus/mini run synth-open/tools/check_polysynth_lib.sh against IMX_GCC12_LIB_SHA256 (sha256 of synth/lib/libPolySynth.a)
# and stop when the library changed. Each IMX build dir also keeps a stamp of compiler version + lib hash (imx_abi_stamp.sh) and is rebuilt
# from scratch when it differs, so objects built for another compiler or library are never linked into the image.
IMX_GCC12_LIB_SHA256 := e359c888522886b5c589f2ff166c8621e4f867e35aacc8a57e4afac4249a37f1

NPROC         ?= $(shell sh "$(ROOT_DIR)/synth-open/tools/jobs.sh" n 2>/dev/null || echo 4)
CORE_DIR      := $(ROOT_DIR)/core
MK66_DIR      := $(ROOT_DIR)/platforms/mk66
IMX_DIR       := $(ROOT_DIR)/platforms/imx
SYNTH_DIR     := $(ROOT_DIR)/synth
UTIL_DIR      := $(ROOT_DIR)/util
OUT_DIR       := $(ROOT_DIR)/build

include $(ROOT_DIR)/version.mk

ORIGINAL_POSTFIX ?= $(EDITION_NAME)_$(ORIGINAL_VER_MAJOR).$(ORIGINAL_VER_MINOR).$(ORIGINAL_VER_PATCH)

# make original SYNTH_OPEN=1: synth path on MK66 backed by the open shim in synth-open/
# (never links the closed libPolySynth.a / libPolyDSP.a). Separate core build dir and a "-s" .ptf name.
SYNTH_OPEN_DIR := $(ROOT_DIR)/synth-open
ifeq ($(SYNTH_OPEN),1)
# Engine picker: make original SYNTH_OPEN=1 SYNTH_ENGINES="ACD VAP WTFM CHIP" (names in synth-open/engines.mk, default
# ACD FAT VAP WTFM). Unknown names stop the build with the list of valid ones. make synth-engines prints the flash cost.
include $(SYNTH_OPEN_DIR)/engines.mk
# The optimisation level of each object group (engine DSP, cold synth GUI, cold shim) is fixed in core/makefile (SYNTH_OPT_*).
ORIGINAL_POSTFIX := $(ORIGINAL_POSTFIX)-s
# Flash trims, no feature loss, part of every SYNTH_OPEN build (no TRIM switch, synth-open/README.md, Flash trim): newlib-nano link, std::map
# registry, float math, PERC icons only with PERC, -Os on UI/cold dirs, core/source and the platform. Own build dirs (core and platform, the
# -trim suffix is a path contract of the devtools and tool scripts) and the .ptf tag FF (tracker-ff). Stock make original is untouched.
TRIM_TAG := -trim
SYNTH_TAG_NAME := FF
# PTF_TAG=PLUGH: another TAG in the .ptf name for a dev image (the name checks below still apply: 1 to 4 chars unless RELEASE=1)
ifneq ($(PTF_TAG),)
SYNTH_TAG_NAME := $(PTF_TAG)
endif
# Device-facing .ptf name, two shapes, both start with PolyendTracker_ like stock (rules in synth-open/tools/check_ptf_name.sh):
#   build image (the default: rc, dev, test, console)  PolyendTracker_<TAG>_<sha7>.ptf
#       sha7 = BUILD_TAG, the string baked into the image (BUILD_ID) and reported by the console ping, so file name, ping and
#       commit match (PolyendTracker_FF_1234567.ptf, 29 chars). TAG is 1 to 4 chars (a test or development image tag).
#   public release (RELEASE=1)                         PolyendTracker_<TAG>_<A.B.C>.ptf
#       A.B.C is SYNTH_OPEN_VER without any dash suffix (PolyendTracker_FF_1.3.0.ptf, 27 chars).
# RELEASE=1 is the only switch. Nothing else tells a release apart: package_release.sh packages the .ptf it is given and accepts
# both shapes, build_module.sh (the console repository) globs PolyendTracker_*.ptf in the image dir. Give RELEASE=1 to every make call of
# a public release (make original and make package-release). The name never reaches the image, the bytes are the same either way.
# Config > Firmware on MK66 lists only names that start with PolyendTrac and are >= 15 chars
# (platforms/mk66/3rdparty/SD/SD.cpp:590), and the bootloader reads the name into char[32], so <= 31 chars:
# 15 + 4 (TAG) + 1 + 7 (sha7) + 4 (.ptf) = 31, hence at most 4 chars of TAG in a build image name. BUILD.txt keeps the full record.
SYNTH_OPEN_VER_NUM := $(firstword $(subst -, ,$(SYNTH_OPEN_VER)))
ifeq ($(RELEASE),1)
SYNTH_PTF_VER := $(SYNTH_OPEN_VER_NUM)
PTF_NAME_MODE := --release
else
SYNTH_PTF_VER := $(BUILD_TAG)
PTF_NAME_MODE := --build
endif
SYNTH_PTF := PolyendTracker_$(SYNTH_TAG_NAME)_$(SYNTH_PTF_VER).ptf
ORIGINAL_CORE_BUILD := $(CORE_DIR)/build-MK66-ORIGINAL-SYNTHOPEN$(SYNTH_TAG)$(SYNTH_ENGINES_TAG)$(TRIM_TAG)
# True flash image cap, text+data of the axf (platforms/mk66/makefile has the same default), and the link map used for
# the per-engine report in build/BUILD.txt
FLASH_IMG_MAX ?= 1044480
# Tail pad in bytes. make original starts at 0 and sizes it from the linked image (original recipe), a value here only seeds pass 1
FF_TAIL_PAD ?= 0
# End of the last image that was run on the unit (device-proven, 0xFEFFC = 2.1 top-end test image T 2026-12-04, unit CRC over [0,end) equal, was 0xFC804 = 2.1 image V9 2026-12-03, before that 0xFC2AC = 1.3.0 round 5, re-proven 2026-12-03 by the path independent image 5907b0d7 built with -ffile-prefix-map, the same end from every checkout path). make original warns past it, the release gate
# (synth-open/tools/release_gate.sh) fails past it unless ALLOW_UNPROVEN_END=1, BUILD.txt reports the free bytes against both ceilings
FLASH_IMG_PROVEN ?= 0xFEFFC
BUDGET_TOOL := $(SYNTH_OPEN_DIR)/tools/engine_budget.sh
# Archive members (object file names) of every engine, plus the display icon sections that belong to it: the link map
# is summed over these for the per-engine cost in BUILD.txt and make synth-engines
BUDGET_ENGINE_ARGS := $(foreach e,$(SYNTH_ENGINES_ALL),--engine "$(e)=$(notdir $(patsubst %.cpp,%.o,$(SYNTH_ENGINE_SRCS_$(e)) $(SYNTH_ENGINE_CORE_SRCS_$(e))))"$(if $(SYNTH_ENGINE_SECTIONS_$(e)), --sect "$(e)=$(SYNTH_ENGINE_SECTIONS_$(e))"))
ALL_ENGINES_CORE_BUILD := $(CORE_DIR)/build-MK66-ORIGINAL-SYNTHOPEN$(SYNTH_TAG)-E$(subst $(_se_space),_,$(SYNTH_ENGINES_ALL))$(TRIM_TAG)
else
ifeq ($(filter synth-engines,$(MAKECMDGOALS)),)
# make synth-engines is fine: it re-enters with SYNTH_OPEN=1
ifeq ($(origin SYNTH_ENGINES),command line)
$(error SYNTH_ENGINES only applies to SYNTH_OPEN=1 builds)
endif
endif
ORIGINAL_CORE_BUILD := $(CORE_DIR)/build-MK66-ORIGINAL
endif
# Platform (MK66) build dir. SYNTH_OPEN=1 compiles the platform at -Os with other defines, so it never shares objects with plain builds
MK66_BUILD       := $(MK66_DIR)/build$(TRIM_TAG)
PLUS_POSTFIX     ?= $(IMX_EDITION_TAG)_$(PLUS_VER_MAJOR).$(PLUS_VER_MINOR).$(PLUS_VER_PATCH)
MINI_POSTFIX     ?= $(IMX_EDITION_TAG)_$(MINI_VER_MAJOR).$(MINI_VER_MINOR).$(MINI_VER_PATCH)

.DEFAULT_GOAL := all

.PHONY: all original plus mini ptfx ptfx-check clean version bump-patch bump-minor synth-engines package-release lint-original release-gate
.PHONY: original-relink original-release stack-ratchet stack-ratchet-update stack-ratchet-release stack-ratchet-update-release stack-margin stack-margin-release lint-delta lint-delta-release

# Lint only, the original (MK66) target: -Wconversion scoped to the file manager and plugin host, format and bounds checks with builtins on.
# Prints warnings, builds nothing, never fails. Same variables as `make original` (SYNTH_OPEN=1 adds the plugin host files).
lint-original:
	$(MAKE) -C "$(CORE_DIR)" lint \
		TOOLCHAIN="$(TOOLCHAIN)" PLATFORM=MK66 PRODUCT=ORIGINAL \
		POLYUTIL_DIR="$(UTIL_DIR)" POLYSYNTH_DIR="$(SYNTH_DIR)" \
		SYNTH_OPEN="$(SYNTH_OPEN)" SYNTH_OPEN_DIR="$(SYNTH_OPEN_DIR)" \
		$(if $(SYNTH_ENGINES_SEL),SYNTH_ENGINES="$(SYNTH_ENGINES_SEL)") SYNTH_TAG="$(SYNTH_TAG)"

# Quality gates (synth-open/tools/stack_ratchet.py, lint_delta.py). They read the build or the lint output and change nothing in the image.
# RELEASE_ARGS is the one release recipe, defined in config/ff_release.mk (synth-open/README.md, release image recipe): the five built in engines (CHIP is a plugin), the plugin host,
# USB_AUDIO=1, USB_MSC=1 (the USB drive, Config > USB > Storage, Config > Features > USB drive, off until the user turns it on) and the extension hooks (FEATURE_EXT_HOOKS, part of every SYNTH_OPEN build: Features page, USB audio, Restart mode, Developer mode), the public
# name PolyendTracker_FF_<A.B.C>.ptf. make original-release, the stack ratchet, the lint delta and the README build the same flags, the stack
# baseline is the frame list of this flavour. -DFEATURE_NO_SKIPBACK leaves Skip-back (skipback.h) out of the 1.4.0 release, the code stays for 1.5. SYNTH_TAG=-rel only names the object dirs (it is not a compiler flag): the flags are new, so the dirs are too.
# Pass TOOLCHAIN=... as for make original. make does not track flags: wipe core/build-* and platforms/mk66/build-trim between compilers.
include $(ROOT_DIR)/config/ff_release.mk
# The image's own build id (ping, the project.mtff build= token, usbtest update "same build" check) is the sha7 plus "d" on a TABLE_DWT=1 image
# (config/ff_release.mk): a TABLE_DWT image and the release image of one commit are different builds. 8 chars, alphanumeric, the longest
# build= token (mtff_codec.h kMtffBuildLen). The .ptf name keeps the sha7 (31 chars at most), its TAG (PTF_TAG=TDWT) tells the image apart
# there. Without TABLE_DWT nothing changes
ifeq ($(TABLE_DWT),1)
BUILD_ID_STR := $(BUILD_TAG)d
endif
RELEASE_ARGS := $(FF_RELEASE_ARGS)
STACK_GCC_MAJOR = $(shell $(TOOLCHAIN)gcc -dumpversion 2>/dev/null | cut -d. -f1)
STACK_LOG ?=
STACK_RATCHET = python3 -I "$(SYNTH_OPEN_DIR)/tools/stack_ratchet.py" --root "$(ROOT_DIR)" --baseline "$(SYNTH_OPEN_DIR)/tools/stack_baseline_gcc12.txt" \
	--su-dir "$(ORIGINAL_CORE_BUILD)" --su-dir "$(MK66_BUILD)" $(if $(filter 1,$(SYNTH_OPEN)),--lto-dir "$(MK66_BUILD)") $(if $(STACK_LOG),--log "$(STACK_LOG)")
LINT_BASE ?= origin/main

# MOD import, IT import and IT export (core/FileManager/fileManagerImportMod.cpp, fileManagerImportIt.cpp, fileManagerExportToMod.cpp) are not in the
# release image: they are the first tenant of /Plugins/Ext/extras-abi<major>.plg, the bundle of the release card modules, bound to the extras ABI (not to a build) and loaded at its
# release region s_extRel (synth-open/modit/, core/makefile modit objects, ext_abi.h EXT_SUB_*). On for every SYNTH_OPEN=1
# build (FEATURE_EXT_HOOKS comes with it, no switch): the stock build keeps the three files in the image.
# make original runs extras-module after the image is final, build/extras.plg is the file the package carries (package_release.sh --extras).
.PHONY: extras-module modit-module
modit-module: extras-module
extras-module:
	@test -f "$(MK66_BUILD)/PolyendTracker_$(ORIGINAL_POSTFIX).ptf" || { echo "no image: make original-release first"; exit 1; }
	TOOLCHAIN="$(TOOLCHAIN)" PTF="$(MK66_BUILD)/PolyendTracker_$(ORIGINAL_POSTFIX).ptf" "$(SYNTH_OPEN_DIR)/modit/build_extras.sh" \
		"$(MK66_BUILD)" "$(ORIGINAL_CORE_BUILD)/obj/modit" "$(OUT_DIR)/extras-build"
	@python3 -I "$(SYNTH_OPEN_DIR)/plug/check_ext.py" --rel "$(OUT_DIR)/extras-build/extras.plg"
	@cp "$(OUT_DIR)/extras-build/extras.plg" "$(OUT_DIR)/extras.plg"
	@echo "-> Output: $(OUT_DIR)/extras.plg"
	@# the card file is named after the extras ABI major (Plugins/Ext/extras-abi<major>.plg, synth-open/plug/extras_name.py), not after this build: build/extras.plg is the
	@# build artifact the tools read, the copy with the card name is what goes to the card (no firmware reads a file called extras.plg any more)
	@card=$$(python3 -I "$(SYNTH_OPEN_DIR)/plug/extras_name.py" "$(OUT_DIR)/extras.plg") && cp "$(OUT_DIR)/extras.plg" "$(OUT_DIR)/$$card" && echo "-> Card file: $(OUT_DIR)/$$card (to Plugins/Ext)"

# make original-release: the public release image, build/PolyendTracker_FF_<A.B.C>.ptf (RELEASE=1 is in RELEASE_ARGS)
# The release image is built and run on the unit only with Arm GNU Toolchain 12.3.rel1 (gcc 12.3.1). The source lists are sorted, so the link
# order does not depend on the host. The image is still not byte for byte the same everywhere: the compiler picks its LTO partition order
# with the host libc, so macOS and Linux differ by a few bytes (16 B on 2.1.1) and the macOS Arm archive is the only one that reproduces a
# published .ptf sha. Every host stays inside the flash cap with the room the release script checks. Another compiler links an image that was never run on a unit (GitHub issue 3: an outside build hung at the
# boot logo), so the target stops on it.
RELEASE_GCC := 12.3.1
original-release:
	@have=$$($(TOOLCHAIN)gcc -dumpversion 2>/dev/null); \
	if [ "$$have" != "$(RELEASE_GCC)" ]; then \
		echo "make original-release: $(TOOLCHAIN)gcc is gcc $${have:-(not found)}, the release image needs Arm GNU Toolchain 12.3.rel1 (gcc $(RELEASE_GCC))."; \
		echo "  Unpack it into ./agt/12.3.rel1/ or pass TOOLCHAIN=/path/to/arm-gnu-toolchain-12.3.rel1/bin/arm-none-eabi- (step by step: docs/BUILDING.md)."; \
		exit 1; \
	fi
	$(MAKE) original $(RELEASE_ARGS)

# Stack ratchet: the -fstack-usage .su files of the last build against the committed baseline. Fails on a new frame of 512 B or more, a
# new VLA function, a grown frame, and on the hard cap for the audio chain. STACK_LOG=build.log also checks the -Wvla variables.
# Run it after the same make original (same variables) or use stack-ratchet-release.
stack-ratchet:
	$(STACK_RATCHET)

# Lock a gain in, or take a reviewed new frame into the baseline (the commit must say why)
stack-ratchet-update:
	$(STACK_RATCHET) --update --tag "release image on GCC $(STACK_GCC_MAJOR)"

# Build the release flavour with the log kept, then the ratchet with the VLA check. The log is $(OUT_DIR)/stack-ratchet-build.log
stack-ratchet-release:
	@mkdir -p "$(OUT_DIR)"
	$(MAKE) original $(RELEASE_ARGS) > "$(OUT_DIR)/stack-ratchet-build.log" 2>&1 || { tail -n 60 "$(OUT_DIR)/stack-ratchet-build.log"; exit 1; }
	$(MAKE) --no-print-directory stack-ratchet $(RELEASE_ARGS) STACK_LOG="$(OUT_DIR)/stack-ratchet-build.log"

# The same for the release flavour, from the build and log of the last make stack-ratchet-release (it fails on the new frame, this takes it in)
stack-ratchet-update-release:
	$(MAKE) --no-print-directory stack-ratchet-update $(RELEASE_ARGS) STACK_LOG="$(OUT_DIR)/stack-ratchet-build.log"

# Static worst case stack gate (synth-open/tools/stack/stack_margin.py): the linked image of the last build, main loop + audio chain + every
# nested interrupt against the real stack room (STACK_MARGIN of mk20dx128.c + the stack in use at the last _sbrk of Profiler::init). FAILS when the
# weakest row of the release set is below STACK_FLOOR (512 B), or when the interrupt census, the dynamic frame bounds (stack_vla_bounds.txt) or the
# STACK_MARGIN check no longer match the image. Reads the axf and the .su files, changes nothing in the image. Writes $(OUT_DIR)/stack-margin.txt (the
# report), .json and the stamp package_release.sh checks (PASS + the sha256 of the .ptf it was run for).
# Run it after the same make original (same variables, so the same build dirs) or use stack-margin-release. STACK_PTF names the image for the stamp.
STACK_PTF ?= $(OUT_DIR)/$(SYNTH_PTF)
STACK_MARGIN_TOOL = python3 -I "$(SYNTH_OPEN_DIR)/tools/stack/stack_margin.py" "$(MK66_BUILD)" --root "$(ROOT_DIR)" \
	--su "$(ORIGINAL_CORE_BUILD)" --su "$(MK66_BUILD)" --min-margin 512 $(STACK_MARGIN_ARGS)
stack-margin:
	@test "$(SYNTH_OPEN)" = 1 || { echo "stack-margin gates the synth-open image: pass the variables of make original (SYNTH_OPEN=1 ...), or use make stack-margin-release"; exit 1; }
	@mkdir -p "$(OUT_DIR)"
	@test -f "$(MK66_BUILD)/PolyendTracker.axf" || { echo "$(MK66_BUILD)/PolyendTracker.axf is missing, run make original (same variables) first"; exit 1; }
	@TOOLCHAIN="$(TOOLCHAIN)" $(STACK_MARGIN_TOOL) --json "$(OUT_DIR)/stack-margin.json" --ptf "$(STACK_PTF)" --stamp "$(STACK_PTF).stack-margin" \
		> "$(OUT_DIR)/stack-margin.txt" 2>&1; rc=$$?; cat "$(OUT_DIR)/stack-margin.txt"; exit $$rc

# Build the release flavour (a no-op relink when stack-ratchet-release or original-release ran before), then the gate on it
stack-margin-release:
	@mkdir -p "$(OUT_DIR)"
	$(MAKE) original $(RELEASE_ARGS) > "$(OUT_DIR)/stack-margin-build.log" 2>&1 || { tail -n 60 "$(OUT_DIR)/stack-margin-build.log"; exit 1; }
	$(MAKE) --no-print-directory stack-margin $(RELEASE_ARGS)

# Lint delta: make lint-original, kept to the warnings on lines added since the merge-base with $(LINT_BASE) in the classes that matched the
# device crashes (array-bounds, null-dereference, *-overflow, and -Wconversion in the file manager and plugin host), plus cppcheck on the
# changed files when it is installed. Reviewed false positives: synth-open/tools/lint_delta_allow.txt. Same variables as lint-original.
lint-delta:
	@mkdir -p "$(OUT_DIR)"
	$(MAKE) --no-print-directory lint-original > "$(OUT_DIR)/lint-original.log" 2>&1
	python3 -I "$(SYNTH_OPEN_DIR)/tools/lint_delta.py" --root "$(ROOT_DIR)" --base "$(LINT_BASE)" \
		--allow "$(SYNTH_OPEN_DIR)/tools/lint_delta_allow.txt" --cppcheck "$(OUT_DIR)/lint-original.log"

lint-delta-release:
	$(MAKE) --no-print-directory lint-delta $(RELEASE_ARGS)

all: original plus mini

# The core build and the platform link of the original. Twice in one make original when the tail pad has to change (FF_TAIL_PAD)
# Link time optimisation is on for every SYNTH_OPEN build (see core/makefile, no switch). Symbols a card module needs by name are kept with --undefined.
LTO_KEEP_ARGS = $(foreach s,$(shell grep -v "^\#" $(SYNTH_OPEN_DIR)/lto_keep.txt),-Xlinker --undefined=$(s))
# the image services of the extras ABI (synth-open/modit/ext_svc.def) are named by the table in ext_module.cpp: keep them under a whole image LTO too
# (not _ZSt28__throw_bad_array_new_lengthv: an older libstdc++ lacks it, its table entry is weak in ext_module.cpp, and --undefined would make it a hard
# undefined reference. It is a libstdc++ archive symbol, the table reference alone pulls it in on 12.3)
LTO_KEEP_ARGS += $(foreach s,$(filter-out _ZSt28__throw_bad_array_new_lengthv,$(shell sed -n 's/^EXT_SVC("\(.*\)")$$/\1/p' $(SYNTH_OPEN_DIR)/modit/ext_svc.def)),-Xlinker --undefined=$(s))

# The link line part of the LTO default: SYNTH_OPEN objects are -flto objects, so the link needs -flto too (synth-engines-run links with it as well)
LTO_LINK = $(if $(filter 1,$(SYNTH_OPEN)),-flto=10 $(LTO_KEEP_ARGS) )

# Embedded source paths (__FILE__, asserts, about 430 strings in the image) must not depend on where the checkout lives: the image size and
# the proven end moved with the length of the worktree path. The map reaches both makes below (core/makefile, platforms/mk66/makefile)
PATH_MAP_FLAGS = -ffile-prefix-map=$(ROOT_DIR)=.

define ORIGINAL_BUILD_STEPS
	$(MAKE) -C "$(CORE_DIR)" -j$(NPROC) build \
		TOOLCHAIN="$(TOOLCHAIN)" PATH_MAP_FLAGS="$(PATH_MAP_FLAGS)" \
		PLATFORM=MK66 PRODUCT=ORIGINAL \
		POLYUTIL_DIR="$(UTIL_DIR)" \
		POLYSYNTH_DIR="$(SYNTH_DIR)" \
		SYNTH_OPEN="$(SYNTH_OPEN)" SYNTH_OPEN_DIR="$(SYNTH_OPEN_DIR)" \
		$(if $(SYNTH_ENGINES_SEL),SYNTH_ENGINES="$(SYNTH_ENGINES_SEL)") \
		SYNTH_TAG="$(SYNTH_TAG)" FF_TAIL_PAD="$(FF_TAIL_PAD)"
	$(MAKE) -C "$(MK66_DIR)" -j$(NPROC) build \
		TOOLCHAIN="$(TOOLCHAIN)" PATH_MAP_FLAGS="$(PATH_MAP_FLAGS)" \
		TRACKER_DIR="$(CORE_DIR)" \
		CORE_BUILD_DIR="$(ORIGINAL_CORE_BUILD)" \
		PRODUCT=ORIGINAL \
		TARGET_POSTFIX="$(ORIGINAL_POSTFIX)" \
		BUILD_ID_STR="$(BUILD_ID_STR)" \
		$(if $(filter 1,$(SYNTH_OPEN)),BUILD_DIR="build$(TRIM_TAG)") \
		SYNTH_OPEN="$(SYNTH_OPEN)" \
		$(if $(filter 1,$(SYNTH_OPEN)),LINK_EXTRA="$(LTO_LINK)-Xlinker -Map=build$(TRIM_TAG)/PolyendTracker.map")
endef

original:
	@echo "=================================================================="
	@echo " Building Original Tracker (MK66) - $(EDITION_NAME) $(ORIGINAL_VER_MAJOR).$(ORIGINAL_VER_MINOR).$(ORIGINAL_VER_PATCH) ($(BUILD_TAG))"
	@echo "=================================================================="
	@rm -f "$(MK66_BUILD)/obj/source/PlatformImpl.o"
	@# FW_SDRAM_FILE_POOLS follows SYNTH_OPEN and the plain build shares these objects: rebuild them every time
	@rm -f "$(MK66_BUILD)/obj/source/FileSystemImpl.o" "$(MK66_BUILD)/obj/3rdparty/SD/SdFile.o"
ifeq ($(SYNTH_OPEN),1)
	@# name checked before the long build
	@"$(SYNTH_OPEN_DIR)/tools/check_ptf_name.sh" $(PTF_NAME_MODE) "$(SYNTH_PTF)"
	@rm -f "$(OUT_DIR)/$(SYNTH_PTF)" "$(OUT_DIR)/BUILD.txt" "$(OUT_DIR)/modit.plg" "$(OUT_DIR)/extras.plg"
endif
	$(ORIGINAL_BUILD_STEPS)
ifeq ($(SYNTH_OPEN),1)
	@# Tail pad: the last 4 KB sector of the image must not be short. Pass 1 links with the pad given (0), tail_pad.py reads the pad the image
	@# needs (0 to 2,064 B, synth-open/tools/tail_pad.py), a different pad relinks (only ext_module.o is rebuilt), the result is checked again.
	@# The padded link also moves what follows the pad by up to 20 B more than the pad itself, so a pad that just passed is trimmed once by the
	@# surplus (tail_pad.py --trim) and kept only when the trimmed image still passes: the end then sits at 0xNN800 to 0xNN80F, not up to 0x20 B above it
	@pad=$(FF_TAIL_PAD); ok=; good=; for i in 1 2 3 4 5; do \
		need=$$(python3 -I "$(SYNTH_OPEN_DIR)/tools/tail_pad.py" --toolchain "$(TOOLCHAIN)" --have $$pad "$(MK66_BUILD)/PolyendTracker.axf") || exit 1; \
		if [ "$$need" != "$$pad" ]; then \
			if [ -n "$$good" ]; then echo "tail pad: $$pad B is short, back to $$good B"; \
				$(MAKE) --no-print-directory original-relink FF_TAIL_PAD=$$good || exit 1; pad=$$good; ok=1; break; fi; \
			echo "tail pad: $$pad B -> $$need B (last 4 KB sector rule), relinking"; \
			$(MAKE) --no-print-directory original-relink FF_TAIL_PAD=$$need || exit 1; pad=$$need; continue; fi; \
		if [ -n "$$good" ]; then ok=1; break; fi; \
		good=$$pad; \
		trim=$$(python3 -I "$(SYNTH_OPEN_DIR)/tools/tail_pad.py" --trim --toolchain "$(TOOLCHAIN)" --have $$pad "$(MK66_BUILD)/PolyendTracker.axf") || exit 1; \
		if [ "$$trim" = "$$pad" ]; then ok=1; break; fi; \
		echo "tail pad: $$pad B passes with room to spare, trying $$trim B"; \
		$(MAKE) --no-print-directory original-relink FF_TAIL_PAD=$$trim || exit 1; pad=$$trim; \
	done; [ -n "$$ok" ] || { echo "ERROR: the tail pad does not settle"; exit 1; }; echo "tail pad: $$pad B"
endif
	@mkdir -p "$(OUT_DIR)"
ifeq ($(SYNTH_OPEN),1)
	python3 "$(SYNTH_OPEN_DIR)/tools/check_ptf.py" --warn-proven $(FLASH_IMG_PROVEN) "$(MK66_BUILD)/PolyendTracker_$(ORIGINAL_POSTFIX).ptf"
	@# No static constructor may touch the SDRAM: it is set up in main(), after them (a hit never boots, f563f27)
	python3 "$(SYNTH_OPEN_DIR)/tools/check_static_init.py" --toolchain "$(TOOLCHAIN)" "$(MK66_BUILD)/PolyendTracker.axf"
	@cp "$(MK66_BUILD)/PolyendTracker_$(ORIGINAL_POSTFIX).ptf" "$(OUT_DIR)/$(SYNTH_PTF)"
	@echo "-> Output: $(OUT_DIR)/$(SYNTH_PTF)"
	@# the extras bundle (MOD/IT first) is bound to the extras ABI, not to this image: built from the linked axf (the services it calls are looked up there) after the tail pad settled
	$(MAKE) --no-print-directory extras-module
	@# Size guard of its own: the one in platforms/mk66/makefile only runs while the image is being linked.
	@# BUILD.txt next to the .ptf carries the engine list (the file name cannot: the bootloader limit is 31 chars)
	@TOOLCHAIN="$(TOOLCHAIN)" $(BUDGET_TOOL) report --axf "$(MK66_BUILD)/PolyendTracker.axf" \
		--map "$(MK66_BUILD)/PolyendTracker.map" --engines "$(SYNTH_ENGINES_SEL)" --max $(FLASH_IMG_MAX) --proven $(FLASH_IMG_PROVEN) \
		$(BUDGET_ENGINE_ARGS) --txt "$(OUT_DIR)/BUILD.txt" --ptf "$(SYNTH_PTF)" --version "$(SYNTH_OPEN_VER)" --commit "$(BUILD_TAG)" \
		|| { rm -f "$(OUT_DIR)/$(SYNTH_PTF)"; exit 1; }
	@echo "-> Build info: $(OUT_DIR)/BUILD.txt"
else
	@cp "$(MK66_BUILD)/PolyendTracker_$(ORIGINAL_POSTFIX).ptf" "$(OUT_DIR)/"
	@echo "-> Output: $(OUT_DIR)/PolyendTracker_$(ORIGINAL_POSTFIX).ptf"
endif

# Core build and link only (the tail pad pass of make original)
original-relink:
	$(ORIGINAL_BUILD_STEPS)

# make package-release SYNTH_OPEN=1: folder + zip of the already built build/$(SYNTH_PTF) with LICENSE, NOTICE.md
# and every bundled third-party license text, in build/release/ (synth-open/tools/package_release.sh). Does not build.
package-release:
ifneq ($(SYNTH_OPEN),1)
	$(error package-release needs SYNTH_OPEN=1 (it packages build/PolyendTracker_<TAG>_<sha7>.ptf, or <A.B.C> with RELEASE=1))
endif
	@"$(SYNTH_OPEN_DIR)/tools/check_ptf_name.sh" $(PTF_NAME_MODE) "$(SYNTH_PTF)"
	@test -f "$(OUT_DIR)/$(SYNTH_PTF)" || { echo "build/$(SYNTH_PTF) is missing, run make original SYNTH_OPEN=1 first"; exit 1; }
	@"$(SYNTH_OPEN_DIR)/tools/package_release.sh" "$(OUT_DIR)/$(SYNTH_PTF)" "$(OUT_DIR)/release" --zip --extras "$(OUT_DIR)/extras.plg"

# make release-gate PLG_DIR=<flat folder of the new .plg and .plgi> [OLD_REF=<ref>]: the firmware and engine mismatch simulator against the latest
# published release tag, fails on a RED check that is not in synth-open/tools/ui_shot/mismatch_known_findings.txt. package_release.sh runs it too.
# EXTRAS_PLG defaults to build/extras.plg when make original-release left one: the sims stage a 52 KB stand-in, only the real file shows the
# plug::checkHeader image bound (plug_index.h) to check_ext.py --rel. EXTRAS_PLG= (empty) skips that check.
EXTRAS_PLG ?= $(wildcard $(OUT_DIR)/extras.plg)
release-gate:
	@PLG_DIR="$(PLG_DIR)" OLD_REF="$(OLD_REF)" EXTRAS_PLG="$(EXTRAS_PLG)" $(if $(IMAGE),IMAGE="$(IMAGE)") "$(SYNTH_OPEN_DIR)/tools/release_gate.sh"

# make synth-engines [SYNTH_ENGINES="ACD VAP WTFM CHIP"]: flash cost of every engine and the budget left for the selection
synth-engines:
	@$(MAKE) --no-print-directory synth-engines-run SYNTH_OPEN=1

# Links ALL engines once, with the flash cap lifted for that link only (never flashed), and reads the cost of each engine
# from the link map: only what survives --gc-sections counts. The image is not copied to build/.
synth-engines-run:
	@echo "Linking all engines ($(SYNTH_ENGINES_ALL)) for the map, cap lifted for this measuring link only"
	@rm -f "$(MK66_BUILD)/obj/source/PlatformImpl.o"
	@$(MAKE) -C "$(CORE_DIR)" -j$(NPROC) build \
		TOOLCHAIN="$(TOOLCHAIN)" PLATFORM=MK66 PRODUCT=ORIGINAL POLYUTIL_DIR="$(UTIL_DIR)" POLYSYNTH_DIR="$(SYNTH_DIR)" \
		SYNTH_OPEN=1 SYNTH_OPEN_DIR="$(SYNTH_OPEN_DIR)" SYNTH_ENGINES="$(SYNTH_ENGINES_ALL)" SYNTH_TAG="$(SYNTH_TAG)" > /dev/null 2>&1 || { echo "core build failed (run make original SYNTH_OPEN=1 SYNTH_ENGINES=\"$(SYNTH_ENGINES_ALL)\" to see why)"; exit 1; }
	@$(MAKE) -C "$(MK66_DIR)" -j$(NPROC) build \
		TOOLCHAIN="$(TOOLCHAIN)" TRACKER_DIR="$(CORE_DIR)" CORE_BUILD_DIR="$(ALL_ENGINES_CORE_BUILD)" PRODUCT=ORIGINAL \
		TARGET_POSTFIX="budget" BUILD_ID_STR="budget" FLASH_IMG_MAX=16777216 SYNTH_OPEN=1 BUILD_DIR="build$(TRIM_TAG)" \
		LINK_EXTRA="$(LTO_LINK)-Xlinker --defsym=__flash_img_max=0x1000000 -Xlinker -Map=build$(TRIM_TAG)/PolyendTracker_budget.map" > /dev/null 2>&1 \
		|| { echo "measuring link failed"; exit 1; }
	@TOOLCHAIN="$(TOOLCHAIN)" $(BUDGET_TOOL) table --axf "$(MK66_BUILD)/PolyendTracker.axf" \
		--map "$(MK66_BUILD)/PolyendTracker_budget.map" --pick "$(SYNTH_ENGINES_SEL)" \
		--max $(FLASH_IMG_MAX) $(BUDGET_ENGINE_ARGS)
	@rm -f "$(MK66_BUILD)"/PolyendTracker_budget.* "$(MK66_BUILD)"/PolyendTracker_*_budget.*

.PHONY: synth-engines-run check-imx-gcc12-lib

check-imx-gcc12-lib:
	@sh "$(SYNTH_OPEN_DIR)/tools/check_polysynth_lib.sh" "$(SYNTH_DIR)/lib/libPolySynth.a" "$(IMX_GCC12_LIB_SHA256)"

plus:
	@echo "=================================================================="
	@echo " Building Tracker+ (IMX) - tracker-ff $(PLUS_VER_MAJOR).$(PLUS_VER_MINOR).$(PLUS_VER_PATCH) ($(BUILD_TAG))"
	@echo "=================================================================="
	@sh "$(SYNTH_OPEN_DIR)/tools/check_polysynth_lib.sh" "$(SYNTH_DIR)/lib/libPolySynth.a" "$(IMX_GCC12_LIB_SHA256)" || exit 1
	@sh "$(SYNTH_OPEN_DIR)/tools/imx_abi_stamp.sh" "$(TOOLCHAIN)" "$(SYNTH_DIR)/lib/libPolySynth.a" "$(CORE_DIR)/build-IMX-PLUS" "$(IMX_DIR)/build-PLUS"
	@rm -f "$(IMX_DIR)/build-PLUS/obj/source/PlatformImpl.o"
	$(MAKE) -C "$(CORE_DIR)" -j$(NPROC) build \
		TOOLCHAIN="$(TOOLCHAIN)" \
		PLATFORM=IMX PRODUCT=PLUS \
		POLYUTIL_DIR="$(UTIL_DIR)" \
		POLYSYNTH_DIR="$(SYNTH_DIR)"
	$(MAKE) -C "$(IMX_DIR)" -j$(NPROC) build \
		TOOLCHAIN="$(TOOLCHAIN)" \
		TRACKER_DIR="$(CORE_DIR)" \
		POLYUTIL_DIR="$(UTIL_DIR)" \
		POLYSYNTH_DIR="$(SYNTH_DIR)" \
		PRODUCT=PLUS \
		TARGET_POSTFIX="$(PLUS_POSTFIX)" \
		BUILD_ID_STR="$(BUILD_ID_STR)"
	@# No static constructor may touch the SDRAM: main() sets up the SEMC after them (2.0.0 beta 1 hung at "100 %", same as f563f27)
	python3 -I "$(SYNTH_OPEN_DIR)/tools/check_static_init.py" --toolchain "$(TOOLCHAIN)" --imx "$(IMX_DIR)/build-PLUS/TrackerPlus.axf" \
		|| { rm -f "$(IMX_DIR)/build-PLUS/TrackerPlus_$(PLUS_POSTFIX).ptf" "$(OUT_DIR)/TrackerPlus_$(PLUS_POSTFIX).ptf"; exit 1; }
	@mkdir -p "$(OUT_DIR)"
	@cp "$(IMX_DIR)/build-PLUS/TrackerPlus_$(PLUS_POSTFIX).ptf" "$(OUT_DIR)/"
	@echo "-> Output: $(OUT_DIR)/TrackerPlus_$(PLUS_POSTFIX).ptf"

mini:
	@echo "=================================================================="
	@echo " Building Tracker Mini (IMX) - tracker-ff $(MINI_VER_MAJOR).$(MINI_VER_MINOR).$(MINI_VER_PATCH) ($(BUILD_TAG))"
	@echo "=================================================================="
	@sh "$(SYNTH_OPEN_DIR)/tools/check_polysynth_lib.sh" "$(SYNTH_DIR)/lib/libPolySynth.a" "$(IMX_GCC12_LIB_SHA256)" || exit 1
	@sh "$(SYNTH_OPEN_DIR)/tools/imx_abi_stamp.sh" "$(TOOLCHAIN)" "$(SYNTH_DIR)/lib/libPolySynth.a" "$(CORE_DIR)/build-IMX-MINI" "$(IMX_DIR)/build-MINI"
	@rm -f "$(IMX_DIR)/build-MINI/obj/source/PlatformImpl.o"
	$(MAKE) -C "$(CORE_DIR)" -j$(NPROC) build \
		TOOLCHAIN="$(TOOLCHAIN)" \
		PLATFORM=IMX PRODUCT=MINI \
		POLYUTIL_DIR="$(UTIL_DIR)" \
		POLYSYNTH_DIR="$(SYNTH_DIR)"
	$(MAKE) -C "$(IMX_DIR)" -j$(NPROC) build \
		TOOLCHAIN="$(TOOLCHAIN)" \
		TRACKER_DIR="$(CORE_DIR)" \
		POLYUTIL_DIR="$(UTIL_DIR)" \
		POLYSYNTH_DIR="$(SYNTH_DIR)" \
		PRODUCT=MINI \
		TARGET_POSTFIX="$(MINI_POSTFIX)" \
		BUILD_ID_STR="$(BUILD_ID_STR)"
	@# No static constructor may touch the SDRAM: main() sets up the SEMC after them (2.0.0 beta 1 hung at "100 %", same as f563f27)
	python3 -I "$(SYNTH_OPEN_DIR)/tools/check_static_init.py" --toolchain "$(TOOLCHAIN)" --imx "$(IMX_DIR)/build-MINI/TrackerMini.axf" \
		|| { rm -f "$(IMX_DIR)/build-MINI/TrackerMini_$(MINI_POSTFIX).ptf" "$(OUT_DIR)/TrackerMini_$(MINI_POSTFIX).ptf"; exit 1; }
	@mkdir -p "$(OUT_DIR)"
	@cp "$(IMX_DIR)/build-MINI/TrackerMini_$(MINI_POSTFIX).ptf" "$(OUT_DIR)/"
	@echo "-> Output: $(OUT_DIR)/TrackerMini_$(MINI_POSTFIX).ptf"

ptfx:
	@mkdir -p "$(ROOT_DIR)/editor-fx-sdk/build/Effects"
	@for src in "$(ROOT_DIR)"/editor-fx-sdk/effects/*.c; do \
		base=$$(basename "$$src" .c); \
		python3 "$(ROOT_DIR)/editor-fx-sdk/ptfx_builder.py" "$$src" -o "$(ROOT_DIR)/editor-fx-sdk/build/Effects/$$base.ptfx" --toolchain "$(TOOLCHAIN)"; \
	done

# Builds the ot_*.c effects, then renders each through a host harness (clang, real libm)
# into build/ptfx-wav and checks the result. Host side only, nothing runs on the device.
ptfx-check:
	python3 -I "$(ROOT_DIR)/editor-fx-sdk/tools/ptfx_host_check.py"

clean:
	$(MAKE) -C "$(CORE_DIR)" clean PLATFORM=MK66 PRODUCT=ORIGINAL
	$(MAKE) -C "$(CORE_DIR)" clean PLATFORM=MK66 PRODUCT=ORIGINAL SYNTH_OPEN=1
	rm -rf $(CORE_DIR)/build-MK66-ORIGINAL-SYNTHOPEN-*
	$(MAKE) -C "$(CORE_DIR)" clean PLATFORM=IMX PRODUCT=PLUS
	$(MAKE) -C "$(CORE_DIR)" clean PLATFORM=IMX PRODUCT=MINI
	$(MAKE) -C "$(MK66_DIR)" clean PRODUCT=ORIGINAL
	rm -rf "$(MK66_DIR)/build-trim"
	$(MAKE) -C "$(IMX_DIR)" clean PRODUCT=PLUS
	$(MAKE) -C "$(IMX_DIR)" clean PRODUCT=MINI
	rm -rf "$(OUT_DIR)" "$(ROOT_DIR)/editor-fx-sdk/build"

version:
	@echo "Edition      : $(EDITION_NAME) (Build $(BUILD_TAG))"
	@echo "Original (MK66): $(EDITION_NAME) $(ORIGINAL_VER_MAJOR).$(ORIGINAL_VER_MINOR).$(ORIGINAL_VER_PATCH) -> PolyendTracker_$(ORIGINAL_POSTFIX).ptf"
	@echo "Tracker+ (IMX) : tracker-ff $(PLUS_VER_MAJOR).$(PLUS_VER_MINOR).$(PLUS_VER_PATCH) -> TrackerPlus_$(PLUS_POSTFIX).ptf"
	@echo "Mini     (IMX) : tracker-ff $(MINI_VER_MAJOR).$(MINI_VER_MINOR).$(MINI_VER_PATCH) -> TrackerMini_$(MINI_POSTFIX).ptf"

TARGET ?= all

bump-patch:
	@python3 -c 'import re, sys; t="$(TARGET)".upper(); p="version.mk"; s=open(p).read(); \
	targets = ["ORIGINAL", "PLUS", "MINI"] if t == "ALL" else [t]; \
	for k in targets: \
	    m = re.search(rf"{k}_VER_PATCH\s*:=\s*(\d+)", s); \
	    assert m, f"Unknown TARGET {t}"; \
	    v = int(m.group(1)) + 1; \
	    s = re.sub(rf"{k}_VER_PATCH\s*:=\s*\d+", f"{k}_VER_PATCH := {v}", s); \
	open(p, "w").write(s); print(f"Bumped patch version for {targets}")'

bump-minor:
	@python3 -c 'import re, sys; t="$(TARGET)".upper(); p="version.mk"; s=open(p).read(); \
	targets = ["ORIGINAL", "PLUS", "MINI"] if t == "ALL" else [t]; \
	for k in targets: \
	    m = re.search(rf"{k}_VER_MINOR\s*:=\s*(\d+)", s); \
	    assert m, f"Unknown TARGET {t}"; \
	    v = int(m.group(1)) + 1; \
	    s = re.sub(rf"{k}_VER_MINOR\s*:=\s*\d+", f"{k}_VER_MINOR := {v}", s); \
	    s = re.sub(rf"{k}_VER_PATCH\s*:=\s*\d+", f"{k}_VER_PATCH := 0", s); \
	open(p, "w").write(s); print(f"Bumped minor version for {targets} (patch reset to 0)")'
