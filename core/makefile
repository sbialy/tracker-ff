# Variables to provide (example values):
# TOOLCHAIN=/usr/local/bin/arm-none-eabi-
# PLATFORM=MK66 (MK66 and IMX are valid values)
# DEBUG=1 (any value turns on)

# Target configuration
TARGET		:= libTracker.a

# Build environment setup
.DEFAULT_GOAL := build

# SYNTH_OPEN=1 (MK66 only): opt-in synth code path backed by the open shim in SYNTH_OPEN_DIR.
# It uses its own build dir so plain and synth objects never mix.
# SYNTH_TAG names a build variant: its objects live in their own dir, so changing the
# SYNTH_OPT_* flags below never reuses objects built with other flags.
ifeq ($(SYNTH_OPEN),1)
# Engine picker (SYNTH_ENGINES, synth-open/engines.mk): every engine set other than the default has its own dir
SYNTH_OPEN_DIR ?= ../synth-open
include $(SYNTH_OPEN_DIR)/engines.mk
# The flash trims (see below) are part of every SYNTH_OPEN build, the dir keeps its -trim suffix (a path contract: devtools renode-gate,
# emu-release.sh, ui_shot, flash_delta_ci.sh, emu_parity read build-trim)
TRIM_TAG := -trim
BUILD_DIR   := build-$(PLATFORM)-$(PRODUCT)-SYNTHOPEN$(SYNTH_TAG)$(SYNTH_ENGINES_TAG)$(TRIM_TAG)
else
BUILD_DIR   := build-$(PLATFORM)-$(PRODUCT)
endif
OBJ_DIR 	:= $(BUILD_DIR)/obj/
RM 			:= rm -rf

CPP_SRCS 	+= $(sort $(shell find ./source/ -name *.cpp))
CPP_SRCS 	+= $(sort $(shell find ./libs/ -name *.cpp))
CPP_SRCS 	+= $(sort $(shell find ./interface/ -name *.cpp))
CPP_SRCS 	+= $(sort $(shell find ./effector/ -name *.cpp))
CPP_SRCS 	+= $(sort $(shell find ./FileManager/ -name *.cpp))
CPP_SRCS 	+= $(sort $(shell find ./Exporter/ -name *.cpp))
CPP_SRCS 	+= $(sort $(shell find ./AudioEngine/ -name *.cpp))
CPP_SRCS 	+= $(sort $(shell find ./synth/ -name *.cpp))
ifeq ($(SYNTH_OPEN),1)
# Engine sources that live in core/ (Polyend's open Chiptune voice) are compiled only when their engine is picked, and CHIP is a
# plugin (chip.plg of tracker-engines-os) now, so a SYNTH_OPEN image never compiles it
CPP_SRCS 	:= $(filter-out $(addprefix ./,$(foreach e,$(filter-out $(SYNTH_ENGINES_SEL),$(SYNTH_ENGINES_ALL) CHIP),$(SYNTH_ENGINE_CORE_SRCS_$(e)))),$(CPP_SRCS))
endif
# Every SYNTH_OPEN build (FEATURE_EXT_HOOKS and FEATURE_MODIT_MODULE, no switch, stock keeps the three files in the image): MOD import, IT import
# and IT export are the card module /Plugins/Ext/modit.plg (synth-open/modit/, build_modit.sh), not part of the image. The three sources
# go to the module, FileManager/fileManagerModit.cpp is the image's side (the entry points forward through ext_hooks.modit).
ifeq ($(SYNTH_OPEN),1)
CPP_SRCS 	:= $(filter-out ./FileManager/fileManagerImportMod.cpp ./FileManager/fileManagerImportIt.cpp ./FileManager/fileManagerExportToMod.cpp ./source/mtSequencer_captureMod.cpp ./source/mtSequencer_captureFile.cpp ./source/ThemeManagerJson.cpp ./source/mtTest.cpp ./source/extrasTextsData.cpp ./source/mtRandomNameTabs.cpp ./source/ThemesExtra.cpp $(wildcard ./libs/fonts/LiberationSans-*.cpp),$(CPP_SRCS))
endif
# The Load Effect and file parameter picker and the text parameter keyboard of the sample editor are Tracker+ and Mini only: the original image
# (flash is full) keeps the .ptfx host ABI and the scan list of the effects folder, nothing of the picker
ifeq ($(PLATFORM),MK66)
CPP_SRCS 	:= $(filter-out ./effector/ptfx_picker.cpp ./interface/sampleEditor/fSampleEditPicker.cpp,$(CPP_SRCS))
endif
C_SRCS 	 	+= $(sort $(shell find ./libs/ -name *.c))

_CPP_OBJS	= $(patsubst ./%.cpp, %.o, $(CPP_SRCS))
_C_OBJS		= $(patsubst ./%.c, %.o, $(C_SRCS))

OBJS		+= $(addprefix $(OBJ_DIR)/, $(_CPP_OBJS))
OBJS		+= $(addprefix $(OBJ_DIR)/, $(_C_OBJS))

# DJ filter (core/AudioEngine/DjFilter.cpp): -O2 and no fused multiply add, a VFMA / VMLA takes 3 cycles on the M4F, a VMUL + VADD pair 2 (djf_cycles/run_bench.sh)
$(OBJ_DIR)/AudioEngine/DjFilter.o: EXTRA_OPT := -ffp-contract=off

ifeq ($(SYNTH_OPEN),1)
ifneq ($(PLATFORM),MK66)
$(error SYNTH_OPEN=1 is only valid for PLATFORM=MK66)
endif
# Shared shim and OpenTracker core files always, engine sources (engine_<name>.cpp, ot/audio/engines) only
# for the picked engines (synth-open/engines.mk)
SYNTH_OPEN_SRCS := $(filter-out $(SYNTH_OPEN_DIR)/engine_%.cpp,$(sort $(wildcard $(SYNTH_OPEN_DIR)/*.cpp))) $(sort $(wildcard $(SYNTH_OPEN_DIR)/ot/audio/*.cpp)) $(addprefix $(SYNTH_OPEN_DIR)/,$(SYNTH_ENGINE_SRCS))
SYNTH_OPEN_OBJS := $(patsubst $(SYNTH_OPEN_DIR)/%.cpp,$(OBJ_DIR)/synth-open/%.o,$(SYNTH_OPEN_SRCS))
OBJS		+= $(SYNTH_OPEN_OBJS)

# Per-file optimisation for flash fitting (appended after -O2, so the last -O wins), one value for every build: the release recipe.
# Engine DSP at -O2 (CPU: at -Os GCC keeps the per-sample helpers svfStep, limit and fastSine as calls, -O2 saves up to 28.7 points of a block at
# 4 voices for +14.9 KB, ref cpu-optimisation-plan item 1), without fused multiply add. FAT at -O2 costs about +120 B over -Os in the linked image,
# it stays at -O2 as long as text+data keeps clear of FLASH_IMG_MAX (0xFF000). FM4 and B-Type are plugins.
#   SYNTH_OPT_ENGINES  OpenTracker engines (synth-open/ot/audio/engines/*.cpp)
#   SYNTH_OPT_GUI      cold synth GUI and glue (SynthEditor, SynthPatchEditor, SynthMacros, Synth.cpp, adapters, registry)
#   SYNTH_OPT_FAT      FAT engine only
#   SYNTH_OPT_SHIM     the shim render path (synth-open/open_synth.cpp: instrument, voice pool, OpenPatch::effective), empty (-O2)
#   SYNTH_OPT_COLD     cold shim code (synth-open/open_cold.cpp, open_patchio.cpp, stub_fmt.cpp: metadata, value text, patch store, registry glue)
# Link time optimisation is the default of every SYNTH_OPEN build (the release image): the -Os objects only (UI, file manager, cold shim, platform).
# The -O2 audio objects (AudioEngine, libs/Audio, engines, open_synth) are compiled as before and stay out of the LTO set. The archive needs gcc-ar.
# Stock, Tracker+ and Mini builds are not LTO builds. There is no switch: the top Makefile links with -flto when SYNTH_OPEN=1.
LTO := $(if $(filter 1,$(SYNTH_OPEN)),-flto)
SYNTH_OPT_ENGINES := -O2 -ffp-contract=off
SYNTH_OPT_GUI := -Os
SYNTH_OPT_SHIM :=
SYNTH_OPT_COLD := -Os
SYNTH_OPT_FAT := -O2 -ffp-contract=off
SYNTH_GUI_OBJS := $(addprefix $(OBJ_DIR)/,interface/instrumentEditor/SynthEditor.o interface/instrumentEditor/SynthPatchEditor.o interface/instrumentEditor/SynthMacros.o interface/instrumentEditor/SynthAutomation.o synth/Synth.o synth/FileSystemAdapter.o synth/MidiAdapter.o synth/registry.o)
$(filter $(OBJ_DIR)/synth-open/ot/%,$(SYNTH_OPEN_OBJS)): EXTRA_OPT := $(SYNTH_OPT_ENGINES)
# PHZ: -O2 and no fused multiply add. On the Cortex-M4F a VFMA / VMLA takes 3 cycles, a VMUL + VADD pair 2, and that is
# worth 20 % of the voice (synth-open/tools/phz_cycles). Measured: worst case 5.8 % of a block at these flags, 7.3 % at -Os
$(SYNTH_GUI_OBJS): EXTRA_OPT := $(SYNTH_OPT_GUI) $(LTO)
$(OBJ_DIR)/synth-open/open_synth.o: EXTRA_OPT := $(SYNTH_OPT_SHIM)
# Dirt: FMA fusing costs 3 cycles on the M4F against 2 for a separate multiply and add, so no contraction
SYNTH_OPT_DIRT ?= -O2 -ffp-contract=off
$(OBJ_DIR)/synth-open/ff_dirt.o: EXTRA_OPT := $(SYNTH_OPT_DIRT)
$(OBJ_DIR)/synth-open/ff_dirt_ctl.o: EXTRA_OPT := -Os
# plugin host: the loader is cold (-Os), the insert's per block path as the .plg build
$(OBJ_DIR)/synth-open/plug_host.o $(OBJ_DIR)/synth-open/plug_nvm.o $(OBJ_DIR)/synth-open/plug_ui.o $(OBJ_DIR)/synth-open/track_ui.o $(OBJ_DIR)/synth-open/plug_synth.o: EXTRA_OPT := -Os $(LTO)
$(OBJ_DIR)/synth-open/ext_module.o: EXTRA_OPT := -Os
$(OBJ_DIR)/synth-open/plug_insert.o: EXTRA_OPT := -O2 -ffp-contract=off
# Tail pad (synth-open/ext_module.cpp): the top Makefile sizes it from the linked image and passes FF_TAIL_PAD. The stamp is named after the
# value, so ext_module.o is rebuilt exactly when the value changes (make does not track flags)
FF_TAIL_PAD ?= 0
TAILPAD_STAMP := $(OBJ_DIR)/synth-open/.tailpad-$(FF_TAIL_PAD)
$(OBJ_DIR)/synth-open/ext_module.o: COMPILER_OPTIONS += -DFF_TAIL_PAD=$(FF_TAIL_PAD)
$(OBJ_DIR)/synth-open/ext_module.o: $(TAILPAD_STAMP)
$(TAILPAD_STAMP):
	@mkdir -p $(dir $@)
	@rm -f $(dir $@).tailpad-*
	@touch $@
$(OBJ_DIR)/synth-open/open_cold.o $(OBJ_DIR)/synth-open/open_patchio.o $(OBJ_DIR)/synth-open/stub_fmt.o: EXTRA_OPT := $(SYNTH_OPT_COLD) $(LTO)
$(OBJ_DIR)/synth-open/ot/audio/engines/fat.o: EXTRA_OPT := $(SYNTH_OPT_FAT)
# engine_<name>.cpp: the parameter metadata of each built in engine (names, ranges, curves, labels), read when the editor opens, never per block
$(filter $(OBJ_DIR)/synth-open/engine_%.o,$(SYNTH_OPEN_OBJS)): EXTRA_OPT := $(SYNTH_OPT_COLD) $(LTO)
# FM4 and B-Type (-O3) are plugins built in tracker-engines-os.
# Our code under synth-open/ builds warning free with -Wall -Wextra on 12.3, so every warning there is an error, and only there
# (not core/, not the platform). The first six classes are named so they stay errors even if someone adds -Wno-error later: they found the
# real bugs in the stock code (wrapped unsigned clamps, a missing return, an uninitialised read). -Wstack-usage= stays a warning, the stack
# ratchet (synth-open/tools/stack_ratchet.py, make stack-ratchet) judges frame sizes against a committed baseline.
# A new compiler that adds a warning breaks the build here: fix the code, or demote the one class with -Wno-error=<class> below.
# make does not track flags: after changing this delete the core build dir of the SYNTH_TAG and platforms/mk66/build-trim.
SYNTH_OPEN_WERROR := -Werror=return-type -Werror=uninitialized -Werror=maybe-uninitialized -Werror=implicit-fallthrough -Werror=sign-compare -Werror=type-limits -Werror=unused-variable
SYNTH_OPEN_WERROR += -Werror -Wno-error=stack-usage=
$(SYNTH_OPEN_OBJS): COMPILER_OPTIONS += $(SYNTH_OPEN_WERROR)

# Flash trims, no feature loss, on in every SYNTH_OPEN build (there is no TRIM switch, synth-open/README.md, Flash trim).
#   -DFW_TRIM gates the source level trims: std::map registry, float math, PERC icons only with PERC.
#   OS_PATHS: -Os for the UI and cold dirs and core/source. Never AudioEngine/ or libs/Audio (DSP keeps -O2) and never
#   the engines (own per-engine flags above: explicit per-object EXTRA_OPT wins over these pattern rules).
#   The newlib-nano link and the platform at -Os are in platforms/mk66/makefile.
DEFINES += -DFW_TRIM
# -DFW_SE_PTFX: nine sample editor effects (Amplifier Overdrive Delay Bitcrusher Chorus Flanger Equalizer Limiter Compressor) are card
# files /Effects/se_*.ptfx (tracker-effects-os src/ptfx), their classes are not linked. The list rows stay, a row without its file reads
# "Missing: <name>". Stock builds (no SYNTH_OPEN) keep every effect built in.
DEFINES += -DFW_SE_PTFX
TRIM_OS_PATHS := interface FileManager libs/NewDisplay effector Exporter synth source
$(foreach d,$(TRIM_OS_PATHS),$(eval $$(OBJ_DIR)/$(d)/%.o: EXTRA_OPT := -Os $$(LTO)))
# Audio graph construction and the performance pad / note on glue run once at start or once per event, not per block: -Os frees flash
# for the idle-skip audio CPU work without touching a per-block path
# mtAudioSequencer holds the per step effect handlers (seqFx, endFx, fx*): they run once per sequencer step and effect, not per block (-3,056 B)
TRIM_OS_FILES := AudioEngine/AudioInput AudioEngine/MixerAndFxs AudioEngine/AudioVoice AudioEngine/AudioOutput AudioEngine/ExportQueues AudioEngine/mtAudioPerformanceMode AudioEngine/mtAudioNoteOnHandle AudioEngine/mtAudioSequencer
$(foreach f,$(TRIM_OS_FILES),$(eval $$(OBJ_DIR)/$(f).o: EXTRA_OPT := -Os))
endif

# Development console image (MK66, -DENABLE_DEV_CONSOLE): its sources come from a separate checkout (../devtools.mk). The objects
# keep the names they had under source/, so the sorted archive and the link order are the ones of a tree that still held them
ifeq ($(PLATFORM),MK66)
DEVTOOLS_WANT := $(if $(filter -DENABLE_DEV_CONSOLE -DENABLE_DEV_CONSOLE=%,$(CUSTOM_DEFINES)),1)
include ../devtools.mk
endif
DEVTOOLS_CORE_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/source/%.o,$(DEVTOOLS_CORE_SRCS))
OBJS		+= $(DEVTOOLS_CORE_OBJS)

# P5 plugin host core on Tracker+ and Mini (ref/ff-imx-port-plan.md R2.1b-d): plug_imx.cpp with plug_index.h and plug_load.h, the SDRAM
# code slots, the cache steps and the services table. No plug_nvm.cpp, plug_fccob.h or bank journal (FlexNVM is MK66 only). It reaches
# synth-open/ by relative includes, so the IMX core gets no synth-open include path. Until P6/P7 call it, no symbol of libcore.a's
# plug_imx.o is referenced and the link pulls nothing of it.
# P6 (H4) master insert host on IMX: FEATURE_PLUG_HOST with plug_host.cpp (both inserts in plug::imx::insertSlot, SDRAM), plug_insert.cpp
# and plug_ui.cpp (Inserts page, picker), -I synth-open and synth-open/plug for the core sites. The synth engine plugin side (plug_synth.cpp,
# plug_nvm.cpp, the FlexNVM bank) stays MK66 only: its core sites need FEATURE_PLUG_HOST && FEATURE_SYNTH_OPEN. plug_ui.cpp builds with
# -Wno-error=array-bounds: GCC 12.3 reports a false positive at plug_ui.cpp:144 (s_bound[col] after listAt(col), col is 0..6 there).
# Insert host SDRAM: 148,512 B, paid by the 144 KiB sample pool cut (core/source/mtStructs.h, user decision 2026-11-20).
ifeq ($(PLATFORM),IMX)
SYNTH_OPEN_DIR ?= ../synth-open
# ext_imx.cpp: the extension module loader (P10 H7), on with FEATURE_EXT_IMX (below). Its 48 KiB slot is borrowed from the sample pool in
# develop mode only (core/source/Tracker.cpp borrowExtSlot, user decision 2026-11-20): 0 B of static SDRAM
PLUG_IMX_SRCS := $(SYNTH_OPEN_DIR)/plug_imx.cpp $(SYNTH_OPEN_DIR)/plug_host.cpp $(SYNTH_OPEN_DIR)/plug_insert.cpp $(SYNTH_OPEN_DIR)/plug_ui.cpp $(SYNTH_OPEN_DIR)/track_ui.cpp $(SYNTH_OPEN_DIR)/ext_imx.cpp
PLUG_IMX_OBJS := $(patsubst $(SYNTH_OPEN_DIR)/%.cpp,$(OBJ_DIR)/synth-open/%.o,$(PLUG_IMX_SRCS))
OBJS		+= $(PLUG_IMX_OBJS)
$(PLUG_IMX_OBJS): COMPILER_OPTIONS += -Werror -Wno-error=stack-usage=
$(OBJ_DIR)/synth-open/plug_ui.o: COMPILER_OPTIONS += -Wno-error=array-bounds
endif
OBJS_SORTED := $(sort $(OBJS))
OBJ_DIRS	:= $(dir $(OBJS_SORTED))
DEPS		:= $(OBJS_SORTED:.o=.d)

INCLUDES=-I./include -I./config -I./source -I./synth -I./libs -I./libs/Audio -I./libs/ElapsedMillis -I./libs/SerialFlash -I./libs/SPI -I./libs/Audio/utility -I./libs/FT812 -I./libs/fonts -I./libs/NewDisplay -I./interface -I./effector -I./FileManager -I./Exporter -I./AudioEngine -I./libs/Audio/Polyverb -I./AudioEngine/ConstantValues -I./AudioEngine/MasterEnhancer -I${POLYUTIL_DIR}/include -I${POLYUTIL_DIR}/3rdparty -I${POLYSYNTH_DIR}/include  
INCLUDES+=$(DEVTOOLS_INC)
COMPILER_OPTIONS=-MMD -MP -fno-common -g -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard -mthumb -fstack-usage -specs=nano.specs -Wall -Wextra -c -ffunction-sections -fdata-sections -ffreestanding -fno-builtin 
# PATH_MAP_FLAGS (set by the top Makefile for make original): -ffile-prefix-map=<repo root>=. keeps __FILE__ strings independent of the checkout path
COMPILER_OPTIONS+=$(PATH_MAP_FLAGS)
ifdef DEBUG
COMPILER_OPTIONS+=-Og -DDEBUG
else
COMPILER_OPTIONS+=-O2 -DNDEBUG
endif

CPP_OPTIONS=-std=gnu++20 -felide-constructors -includecstdint -fno-rtti -fno-exceptions 
CC_OPTIONS=

DEFINES+=-DAUDIO_PERFORMANCE_INFO_ENABLED -DMEMORY_USAGE_INFO_ENABLED -D__NEWLIB__ -DKINETISK -D__MK66FX1M0__ -DF_CPU=180000000 -DUSB_MIDI -DTEENSYDUINO=142 -DARDUINO=10805 -DLAYOUT_US_ENGLISH -DCPU_MK66FX1M0VMD18
POLYUTIL_DIR ?= ../util
POLYSYNTH_DIR ?= ../synth
-include ../version.mk
DEFINES += $(FW_VERSION_DEFINES) $(CUSTOM_DEFINES)

ifeq ($(PLATFORM), MK66)
COMPILER_OPTIONS+=-mcpu=cortex-m4 -mfpu=fpv4-sp-d16 
# Crash-class warnings (crash class audit), warn only, 0 B of flash: the audio ISR and the main loop share one stack
# with no guard page, so a frame of 512 B or more (-Wstack-usage) or a VLA (-Wvla) deserves a look. The image already has about 30 hits,
# watch for NEW names. Not -Wconversion (4,951 lines), see the lint target below.
COMPILER_OPTIONS+=-Wstack-usage=512 -Wvla
ifeq ($(SYNTH_OPEN),1)
# Patch.h uses __fp16. FEATURE_SYNTH_OPEN also makes interfaceDefs.h set GUI_HANDLE_SYNTH=1.
COMPILER_OPTIONS+=-mfp16-format=ieee
DEFINES+=-DFEATURE_SYNTH -DFEATURE_SYNTH_OPEN $(SYNTH_ENGINE_DEFINES)
# Reverb: the hot line buffer E (32 KB, 70 percent of the reverb memory traffic) lives in SRAM, which costs that much heap (RAM left for malloc),
# see synth-open/README.md, Reverb in SRAM. The reverb code still reads FW_REVERB_SRAM as 0, 1 or 2.
DEFINES+=-DFW_REVERB_SRAM=1
INCLUDES+=-I$(SYNTH_OPEN_DIR) -I$(SYNTH_OPEN_DIR)/ot
# The built-in Dirt master bus entries (FEATURE_FF_DIRT) are off: dirt.plg replaces them, synth-open/plug_host.cpp loads a project
# saved with one as Inserts with Insert 1 = Dirt. ff_dirt.cpp and ff_dirt_ctl.cpp are still compiled (build_plugs.sh links
# them into dirt.plg as the reference), the linker drops them from the image.
# The runtime plugin host (FEATURE_PLUG_HOST, master insert host v1, synth-open/plug_*.cpp, plug/README.md) is part of every SYNTH_OPEN
# build, there is no PLUG_HOST switch. With the host these features are on, none of them has a switch of its own:
#   FEATURE_SAT_SOFTKNEE  the "Soft Knee" mixer saturation type (synth-open/sat_softknee.h), project value 10 (stock firmware loads it as Hard Clip)
#   FEATURE_PROJECT_STORE project.mtff, the FF settings of a project (core/FileManager/projectSidecar.h), a core store of its own that the file manager
#                         calls through ff_hooks.h (always on Tracker+ and Mini, the PLATFORM=IMX branch below)
#   FEATURE_PARTS         the Parts view of the Song screen, a song built from Parts kept in project.mtff (core/source/parts.h, ref/parts.md)
#   FEATURE_SEND_DUCK     send ducking, a chosen track or synth part pulls the delay and reverb returns down (core/libs/Audio/effect_duck.h)
# A define is not a make dependency: give each variant its own SYNTH_TAG.
# The runtime extension hooks (FEATURE_EXT_HOOKS, synth-open/ext_module.cpp) and the card modules of extras.plg come with every SYNTH_OPEN
# build (no switch, platforms/mk66/makefile defines FEATURE_EXT_HOOKS for the platform side). The simulator keeps its own EXTHOOKS knob.
DEFINES+=-DFEATURE_EXT_HOOKS -DFEATURE_MODIT_MODULE -DFEATURE_CAPTURE_MODULE -DFEATURE_THEME_MODULE -DFEATURE_SELFTEST_MODULE -DFEATURE_TEXT_MODULE
DEFINES+=-DFEATURE_PLUG_HOST -DFEATURE_FF_CORE -DFEATURE_SAT_SOFTKNEE -DFEATURE_PROJECT_STORE -DFEATURE_PARTS -DFEATURE_SEND_DUCK
INCLUDES+=-I$(SYNTH_OPEN_DIR)/plug
endif
# USB_MSC=1 (platforms/mk66/makefile has the same flag): the SD card as a USB drive in Drive mode (Config > USB > Storage,
# Config > Features > USB drive, off by default). The core side: the Storage row on MK66 and the Exit that reloads /Workspace.
# A define is not a make dependency: build it in a clean core build dir.
USB_MSC ?= 0
ifeq ($(USB_MSC),1)
DEFINES+=-DFEATURE_USB_MSC
endif
else ifeq ($(PLATFORM), IMX)
COMPILER_OPTIONS+=-mcpu=cortex-m7 -mfpu=fpv5-sp-d16 -mfp16-format=ieee
DEFINES+=-DPLATFORM_IMX -DFEATURE_SYNTH
# libPolySynth.a is GCC 10.3 ABI, the 12.3 build swaps the dynamic std::span fields at the lib boundary (core/synth/lib_span_abi.h,
# build/poly-imx-gcc12-study/REPORT.md). The header derives it from the compiler, there is no define.
# project.mtff on Tracker+ and Mini: the store without the plugin host, see the MK66 branch above. A build without the open synth stack takes the card
# file layer headers of synth-open (plug_sidecar_io.h, open_fileops.h) and the store's own stat.
SYNTH_OPEN_DIR ?= ../synth-open
DEFINES+=-DFEATURE_PROJECT_STORE
INCLUDES+=-I$(SYNTH_OPEN_DIR)
# FF core features on Tracker+ and Mini (FEATURE_FF_CORE): the project.mtff features that need no plugin host (core/FileManager/projectSidecar.cpp,
# FEATURE_PROJECT_STORE, owns the file): Project Settings page, FX3/FX4, Scale snap, Follow chord, Seed, Groove, the newer FF popup, Soft Knee, Parts. On the MK66
# the same define comes with every SYNTH_OPEN build (the plugin host).
# FEATURE_FF_FEATURES (core/source/feature_flags.h): Config > Features with the MIDI remote, Play stop lock and Chord names, the settings in /Features/<id>.cfg
DEFINES+=-DFEATURE_FF_CORE -DFEATURE_SAT_SOFTKNEE -DFEATURE_FF_FEATURES -DFEATURE_PLUG_HOST
# the extension module loader (synth-open/ext_imx.cpp, P10): /Plugins/Ext/module.plg in develop mode, slot borrowed from the sample pool
DEFINES+=-DFEATURE_EXT_IMX
# the master insert host's core sites (plug_host.h, plug_ui.h) and synth-open/plug for plug_api.h, P6
INCLUDES+=-I$(SYNTH_OPEN_DIR) -I$(SYNTH_OPEN_DIR)/plug
# P7 H5: the plugin synth engine adapter reads the OpenTracker engine interface (synth-open/ot/audio/synth_engine.h), that object only
$(filter %/synth/engines/PlugSynthVoice.o,$(OBJS)): INCLUDES += -I$(SYNTH_OPEN_DIR)/ot
# Send ducking on Tracker+ and Mini (P11): the settings are in project.mtff (core), the detector is wired in connectSendDuck
DEFINES+=-DFEATURE_SEND_DUCK -DFEATURE_PARTS
# P12: the Patch step FX and its bank of 16 patch slots per synth part over the stock polysynth:: patch API (core/synth/Synth.cpp, the bank's
# 17,160 B in SDRAM, paid by the IMX sample pool cut). The MK66 has the same FX inside FEATURE_SYNTH_OPEN
DEFINES+=-DFEATURE_SYNTH_PATCHFX
else 
$(error Invalid PLATFORM value $(PLATFORM))
endif

ifeq ($(PRODUCT), MINI)
DEFINES+=-DTRACKER_MINI
else ifeq ($(PRODUCT), ORIGINAL)
else ifeq ($(PRODUCT), PLUS)
else 
$(error Invalid PRODUCT value $(PRODUCT))
endif




# Build rules

$(OBJ_DIR)/%.o: %.cpp
	$(TOOLCHAIN)c++ $(DEFINES) $(INCLUDES) $(CPP_OPTIONS) $(COMPILER_OPTIONS) $(EXTRA_OPT) -o "$@" "$<"

$(OBJ_DIR)/synth-open/%.o: $(SYNTH_OPEN_DIR)/%.cpp
	$(TOOLCHAIN)c++ $(DEFINES) $(INCLUDES) $(CPP_OPTIONS) $(COMPILER_OPTIONS) $(EXTRA_OPT) -o "$@" "$<"

$(OBJ_DIR)/%.o: %.c
	$(TOOLCHAIN)gcc $(DEFINES) $(INCLUDES) $(CC_OPTIONS) $(COMPILER_OPTIONS) -o "$@" "$<"

ifneq ($(DEVTOOLS_CORE_OBJS),)
$(DEVTOOLS_CORE_OBJS): $(OBJ_DIR)/source/%.o: $(DEVTOOLS_CORE_DIR)/%.cpp
	$(TOOLCHAIN)c++ $(DEFINES) $(INCLUDES) $(CPP_OPTIONS) $(COMPILER_OPTIONS) $(EXTRA_OPT) -o "$@" "$<"
endif

# SYNTH_OPEN=1: the objects of modit.plg, built here with the image's own compiler line (same defines, same flags, -Os as the
# FileManager folder has it) and the forced include that gives the three sources the module's member names (synth-open/modit/modit_names.h).
# They are not archived into libTracker.a: synth-open/modit/build_modit.sh links them against the finished image. Their .su files sit in
# the build dir like every other one, so the stack ratchet reads the module's frames too.
ifeq ($(SYNTH_OPEN),1)
MODIT_OBJS := $(addprefix $(OBJ_DIR)/modit/,fileManagerImportMod.o fileManagerImportIt.o fileManagerExportToMod.o modit_dispatch.o modit_entry.o mtSequencer_captureMod.o mtSequencer_captureFile.o ThemeManagerJson.o mtTest.o extrasTextsData.o mtRandomNameTabs.o ThemesExtra.o $(patsubst libs/fonts/%.cpp,%.o,$(wildcard libs/fonts/LiberationSans-*.cpp)))
# -femit-class-debug-always: debug info only (the code is byte identical), it lists the data members of a class like Sequencer in every object so that
# the layout lock (synth-open/modit/ext_layout.def, EXT_FIELD offsets) can read them from the tenant objects
$(MODIT_OBJS): COMPILER_OPTIONS += -include $(abspath $(SYNTH_OPEN_DIR))/modit/modit_names.h -femit-class-debug-always
$(MODIT_OBJS): EXTRA_OPT := -Os
$(OBJ_DIR)/modit/fileManager%.o: FileManager/fileManager%.cpp
	@mkdir -p $(dir $@)
	$(TOOLCHAIN)c++ $(DEFINES) $(INCLUDES) $(CPP_OPTIONS) $(COMPILER_OPTIONS) $(EXTRA_OPT) -o "$@" "$<"
# the theme and self test tenants of extras.plg (EXT_SUB_THEME, EXT_SUB_SELFTEST): the custom theme JSON parser and the factory self test
$(OBJ_DIR)/modit/ThemeManagerJson.o: source/ThemeManagerJson.cpp
	@mkdir -p $(dir $@)
	$(TOOLCHAIN)c++ $(DEFINES) $(INCLUDES) $(CPP_OPTIONS) $(COMPILER_OPTIONS) $(EXTRA_OPT) -o "$@" "$<"
$(OBJ_DIR)/modit/mtTest.o: source/mtTest.cpp
	@mkdir -p $(dir $@)
	$(TOOLCHAIN)c++ $(DEFINES) $(INCLUDES) $(CPP_OPTIONS) $(COMPILER_OPTIONS) $(EXTRA_OPT) -o "$@" "$<"
# the Capture tenant of extras.plg (EXT_SUB_CAPTURE): the take logic, no renames (the image has no Sequencer::captureOp)
$(OBJ_DIR)/modit/mtSequencer_captureMod.o: source/mtSequencer_captureMod.cpp
	@mkdir -p $(dir $@)
	$(TOOLCHAIN)c++ $(DEFINES) $(INCLUDES) $(CPP_OPTIONS) $(COMPILER_OPTIONS) $(EXTRA_OPT) -o "$@" "$<"
# the text tenant (EXT_SUB_TEXTS): the data of the random names and the read only texts
$(OBJ_DIR)/modit/extrasTextsData.o: source/extrasTextsData.cpp
	@mkdir -p $(dir $@)
	$(TOOLCHAIN)c++ $(DEFINES) $(INCLUDES) $(CPP_OPTIONS) $(COMPILER_OPTIONS) $(EXTRA_OPT) -o "$@" "$<"
# the two alternate themes and the Liberation Sans font set (texts tenant, EXTRAS_TEXT_THEME_*, EXTRAS_TEXT_FONT2_*)
$(OBJ_DIR)/modit/ThemesExtra.o: source/ThemesExtra.cpp
	@mkdir -p $(dir $@)
	$(TOOLCHAIN)c++ $(DEFINES) $(INCLUDES) $(CPP_OPTIONS) $(COMPILER_OPTIONS) $(EXTRA_OPT) -o "$@" "$<"
$(OBJ_DIR)/modit/LiberationSans-%.o: libs/fonts/LiberationSans-%.cpp
	@mkdir -p $(dir $@)
	$(TOOLCHAIN)c++ $(DEFINES) $(INCLUDES) $(CPP_OPTIONS) $(COMPILER_OPTIONS) $(EXTRA_OPT) -o "$@" "$<"
$(OBJ_DIR)/modit/mtRandomNameTabs.o: source/mtRandomNameTabs.cpp
	@mkdir -p $(dir $@)
	$(TOOLCHAIN)c++ $(DEFINES) $(INCLUDES) $(CPP_OPTIONS) $(COMPILER_OPTIONS) $(EXTRA_OPT) -o "$@" "$<"
# the take file writer and reader, the second Capture tenant (EXT_SUB_TAKEFILE)
$(OBJ_DIR)/modit/mtSequencer_captureFile.o: source/mtSequencer_captureFile.cpp
	@mkdir -p $(dir $@)
	$(TOOLCHAIN)c++ $(DEFINES) $(INCLUDES) $(CPP_OPTIONS) $(COMPILER_OPTIONS) $(EXTRA_OPT) -o "$@" "$<"
$(OBJ_DIR)/modit/modit_%.o: $(SYNTH_OPEN_DIR)/modit/modit_%.cpp
	@mkdir -p $(dir $@)
	$(TOOLCHAIN)c++ $(DEFINES) $(INCLUDES) $(CPP_OPTIONS) $(COMPILER_OPTIONS) $(EXTRA_OPT) -o "$@" "$<"
$(TARGET): $(MODIT_OBJS)
endif

$(TARGET): $(OBJS)
	rm -f "$(BUILD_DIR)/$(TARGET)"
	$(TOOLCHAIN)$(if $(LTO),gcc-ar,ar) -r "$(BUILD_DIR)/$(TARGET)" $(OBJS_SORTED)
	$(MAKE) --no-print-directory post-build
	
# Main rules

build:
	$(MAKE) --no-print-directory pre-build
	$(MAKE) --no-print-directory main-build

main-build: $(TARGET)

ifeq ($(SYNTH_OPEN),1)
# Compile only the objects of the picked engines (no library, no link): make synth-engines uses it to size every engine
# without having to fit the sum into flash
ENGINE_OBJS := $(addprefix $(OBJ_DIR)/synth-open/,$(SYNTH_ENGINE_SRCS:.cpp=.o)) $(addprefix $(OBJ_DIR)/,$(foreach e,$(SYNTH_ENGINES_SEL),$(SYNTH_ENGINE_CORE_SRCS_$(e):.cpp=.o)))
engine-objs:
	$(MAKE) --no-print-directory pre-build
	$(MAKE) --no-print-directory $(ENGINE_OBJS)
.PHONY: engine-objs
endif

# make lint-original (top Makefile): the warnings the release flags hide, on the files that count, output to /dev/null, nothing is built.
# The release flags carry -ffreestanding -fno-builtin, which turn the format and string bound checks off, so lint runs with builtins on,
# plus -Wconversion scoped to the file manager, the sequencer file code and (SYNTH_OPEN=1) the plugin host and shim: narrowing into
# counts and indexes is where the device crashes came from (about 130 sites there, against 4,951 for the whole tree).
# Add -Wconversion to a single file for good with `#pragma GCC diagnostic error "-Wconversion"` after cleaning it.
LINT_SRCS := $(wildcard ./FileManager/*.cpp ./source/File*.cpp) $(if $(filter 1,$(SYNTH_OPEN)),$(wildcard $(SYNTH_OPEN_DIR)/plug*.cpp $(SYNTH_OPEN_DIR)/open_*.cpp))
LINT_OPTIONS := $(filter-out -c -g -MMD -MP -ffreestanding -fno-builtin -fstack-usage,$(COMPILER_OPTIONS)) -S -Wconversion -Wno-sign-conversion -Wformat-overflow=2 -Wformat-truncation=2 -Warray-bounds=2 -Wstringop-overflow=4 -Wnull-dereference
lint:
	@for f in $(LINT_SRCS); do $(TOOLCHAIN)c++ $(DEFINES) $(INCLUDES) $(CPP_OPTIONS) $(LINT_OPTIONS) $(EXTRA_OPT) -o /dev/null "$$f" || true; done
.PHONY: lint

pre-build:
	$(foreach dir,$(sort $(OBJ_DIRS)),mkdir -p $(dir);)
post-build: 

clean:
	-$(RM) $(BUILD_DIR)
	
-include $(DEPS)

.PHONY: build
