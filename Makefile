# Makefile — Stage 2: cross-compile OpenTyrian2000 for SGI (IRIX 6.5, N32 ABI).
#
# Prerequisite: run ./build-sdl2.sh first so that $(SDL2_STAGE) contains a
# cross-built libSDL2.a + headers.
#
# Modelled on Develop/test/Makefile (the proven N32 + X11 cross-build), extended
# to compile the whole game and link it against the freshly built IRIX SDL2.

# --- Paths (kept in sync with cross-env.sh) ----------------------------------
# Nothing here is hardcoded to one machine. PROJECT_ROOT is derived from the
# location of this Makefile, so the tree can be cloned anywhere; SGI_ROOT and
# TOOL are `?=` so a different layout can be supplied from the environment or
# the command line, e.g.
#
#   make TOOL=/opt/cross/irix-gcc65n32
#   SGI_ROOT=/srv/sgi make
#
# SGI_ROOT defaults to two levels up, which is this project's usual home at
# <SGI_ROOT>/Game/opentyrian-sgi. It is only used to locate things OUTSIDE this
# repository -- the cross toolchain and the emulator's shared directory -- and
# neither is needed unless you actually build or run `make sgi_deploy`.
PROJECT_ROOT := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
SGI_ROOT     ?= $(abspath $(PROJECT_ROOT)/../..)
TOOL         ?= $(SGI_ROOT)/SGI_GCC/irix-gcc/irix-gcc65n32-cross
SYSROOT       = $(TOOL)/sysroot/usr
CROSS         = $(TOOL)/bin/mips-sgi-irix6n32-
CC           = $(CROSS)gcc
OBJDUMP      = $(CROSS)objdump

# lib/   -> final build artifacts (staged SDL2 + SDL2_net from Stage 1/1b)
# build/ -> all intermediate/auxiliary build trees (never a final deliverable)
# data/  -> game data files staged on the host
SDL2_STAGE = $(PROJECT_ROOT)/lib
BUILD_ROOT = $(PROJECT_ROOT)/build
DATA_DIR   = $(PROJECT_ROOT)/data

# --- Game source tree --------------------------------------------------------
# Self-contained: the game source lives inside this project, not in a sibling
# Game/opentyrian2000-master directory.
# To build the ESP-variant gameplay sources instead, override on the command line:
#   make GAME_SRC=$(SGI_ROOT)/Game/opentyrian2000-master-esp/components/OpenTyrian
# (see PORTING.md for the caveats: esp-idf #ifdefs and SDL3_net must be excluded.)
GAME_SRC  ?= $(PROJECT_ROOT)/opentyrian2000-master/src

# --- Build type: release (default) or debug ----------------------------------
# `make debug` re-enters make with BUILD_TYPE=debug -- a target cannot change
# these variables, they are read long before any rule runs.
#
# The two builds get separate object directories and separate binary names, so
# switching back and forth costs no rebuild and a debug binary cannot be
# deployed by accident. Each OBJDIR carries its own .build-flags stamp, so the
# flag difference is handled by the mechanism that already exists.
#
# Debug drops -DNDEBUG, which does two visible things beyond enabling asserts in
# 19 of the game's source files: opentyr.c:844 wraps intro_logos() in
# `#ifdef NDEBUG`, so a debug build skips the intro and goes straight to the
# menu. That is upstream's deliberate choice, not a side effect of this split.
BUILD_TYPE ?= release

ifeq ($(BUILD_TYPE),debug)
TARGET     = opentyrian2000-debug.bin
OBJDIR     = $(BUILD_ROOT)/obj-debug
OPT_FLAGS  = -O0 -g3
else ifeq ($(BUILD_TYPE),release)
TARGET     = opentyrian2000.bin
OBJDIR     = $(BUILD_ROOT)/obj
# From opt-flags.sh, which the SDL scripts use too: -O3 with LTO where the compiler
# has it, else -O2. `make OPT_FLAGS="-O2 -g"` overrides.
OPT_FLAGS := $(shell $(PROJECT_ROOT)/opt-flags.sh $(CC)) -g
else
$(error BUILD_TYPE must be 'release' or 'debug', not '$(BUILD_TYPE)')
endif

LISTING    = $(TARGET:.bin=.lst)

# Where the game will look for its data files on the IRIX side, and where
# `make deploy` tells you to copy them to. (Host-side copy of the same data files
# lives in $(DEPLOY_DATA_DIR), see the deployment section below.)
TYRIAN_DIR ?= /usr/local/share/games/opentyrian2000

# Network multiplayer (SDL2_net). Build it first with ./build-sdl2_net.sh.
# Set WITH_NETWORK=0 to build a single-player-only binary.
WITH_NETWORK ?= 1

# Where opentyrian.cfg / tyrian.cfg / tyrian.sav / demos are read and written.
#   1 (default) = the directory the game is started from
#   0           = stock $XDG_CONFIG_HOME/$HOME behaviour
# Implemented in compat/sgi_compat.h, see the comment there for why.
CONFIG_IN_CWD ?= 1

# Print the detected graphics mode (depth, colour count, scaler) at startup.
# Implemented in compat/sgi_sdl_hooks.c, hooked in via compat/sgi_compat.h.
VIDEO_INFO ?= 1

# Create the render texture in the window's own pixel format instead of the
# hardcoded RGB888 in video.c's init_texture(). IRIX's 24-bit visual is BGR888,
# so the stock choice costs a per-pixel channel swap in every SDL_RenderCopy().
NATIVE_TEX_FORMAT ?= 1

# Audio output rate in Hz. loudness.c asks for 44100, and opl.c's OPL2 emulator
# synthesises every sample of it in the audio callback -- far more than the
# emulated Indy can do in real time (it starved the main thread until nothing
# was drawn at all). 0 leaves the rate alone and only reports it; 44100 is
# upstream's value. Implemented in compat/sgi_sdl_hooks.c.
AUDIO_RATE ?= 11025

# Skip the full-window SDL_RenderClear() in scale_and_flip() when the picture
# already covers every pixel (Center mode, window == scaler size). Saves a
# width*height*4 byte fill per frame. Implemented in compat/sgi_sdl_hooks.c.
SKIP_REDUNDANT_CLEAR ?= 1

# Frame rate counter: report fps to stdout every this many milliseconds.
# 0 disables it entirely. Implemented in compat/sgi_sdl_hooks.c.
FPS_COUNTER ?= 2000

# Hardware pixel replication via IRIS GL rectzoom(), on truecolor displays.
# Measured on an O2: 2x 22.9 -> 9.1 ms/frame, 4x 106.0 -> 20.4 ms/frame. Chosen
# at RUNTIME -- one binary covers machines with and without it, and an indexed
# desktop keeps the existing palette-direct path either way. 0 compiles the
# whole thing out. See compat/sgi_glzoom.c.
GL_ZOOM ?= 1

# Offer only the four integer zoom factors in Setup -> Graphics -> Scaler,
# instead of upstream's nine entries. Scale2x/Scale3x/hqNx interpolate colours,
# which is meaningless on an indexed Indy and disqualifies the hardware zoom
# path on a truecolor one. 0 restores the full list. See compat/sgi_scalers.c.
TRIM_SCALERS ?= 1

# Frame rate ceiling, in fps. The game's own Game Speed setting otherwise tops
# out at Pentium Hyper's 48.6 fps; this pins the fast modes to MAX_FPS instead
# and slows any mode that would exceed it. Because Tyrian drives gameplay off
# the same clock, this speeds the fastest mode UP -- see compat/sgi_timing.c.
# 0 restores the game's stock speeds.
MAX_FPS ?= 60

# Print the port version, build type and SDL revision at startup, right after
# the game's own welcome banner. Implemented in compat/sgi_version.c, which
# wraps the single SDL_Init() call in opentyr.c. 0 leaves both out.
VERSION_BANNER ?= 1

# --- Version, derived from git -----------------------------------------------
# All three fall back to "unknown" rather than failing, so an exported tarball
# with no .git still builds.
#
# --tags is REQUIRED, not decoration: without it `git describe` considers only
# *annotated* tags, and this project's tags are lightweight. Dropping it makes
# git report "no tag exactly matches <sha>" for a tag that plainly exists --
# which is exactly the sort of misleading failure this Makefile keeps trying to
# design out. The same applies to the check in the `release` target below.
#
# COMMIT_DATE is the commit's date (%cs), NOT the build date. A build timestamp
# would make every build differ, and this project's binaries are byte-identical
# across rebuilds of the same commit -- a property worth keeping, and one that
# has already been used to prove a large restructuring changed no code.
PORT_VERSION := $(shell git -C $(PROJECT_ROOT) describe --tags --always --dirty 2>/dev/null || echo unknown)
SDL_REVISION := $(shell git -C $(PROJECT_ROOT)/external/sdl2-irix describe --tags --always --dirty 2>/dev/null || echo unknown)
COMMIT_DATE  := $(shell git -C $(PROJECT_ROOT) log -1 --format=%cs 2>/dev/null || echo unknown)

# --- Sources / objects -------------------------------------------------------
SRCS  = $(wildcard $(GAME_SRC)/*.c)
OBJS  = $(patsubst $(GAME_SRC)/%.c,$(OBJDIR)/%.o,$(SRCS))

# Port add-ons that are real translation units rather than header shims. They
# are compiled without the -include of sgi_compat.h (they must see the genuine
# SDL entry points they wrap) but with -I$(GAME_SRC) so they can read the game's
# own externs.
COMPAT_SRCS = $(PROJECT_ROOT)/compat/sgi_sdl_hooks.c

# Replacements for libm functions the target may not have -- round/roundf, which
# SGI's own headers mark `#pragma optional` and an older 6.5's libm does not
# export. Unconditional: there is no knob, because a build without it is a build
# that dies on the deployment machine. See compat/sgi_libc.c.
COMPAT_SRCS += $(PROJECT_ROOT)/compat/sgi_libc.c

# The port's own command-line options, --fps and --modeswitch. params.c's option
# table is a local inside JE_paramCheck(), so it cannot be reached; the function
# can, by the same definition-renaming redirect as nn_32. Unconditional, so
# there is no knob whose toggling could leave a stale params.o behind.
COMPAT_SRCS += $(PROJECT_ROOT)/compat/sgi_args.c
$(OBJDIR)/params.o: CPPFLAGS += -D'JE_paramCheck(a,b)=sgi_stock_param_check(a,b)'

# --modeswitch: fullscreen in the smallest video mode the picture fits in. No
# build switch, because it does nothing unless the option is given.
COMPAT_SRCS += $(PROJECT_ROOT)/compat/sgi_modeswitch.c

# Hardware zoom through IRIS GL. Its own TU because it is the only place that
# touches libgl.so, and it does that with dlopen -- NOT -lgl, which makes this
# project's cross linker (GNU ld 2.20.1, the last binutils with IRIX support)
# segfault even on an empty main(). So there is deliberately no link change here.
ifeq ($(GL_ZOOM),1)
COMPAT_SRCS += $(PROJECT_ROOT)/compat/sgi_glzoom.c
endif

# Frame rate ceiling. Same redirect shape as FAST_NN_SCALER below and for the
# same reason: setDelaySpeed() is defined in the game's own sources, so the
# definition has to be renamed while every call goes to the wrapper. The macro
# in compat/sgi_compat.h is guarded on this -D not already being set, which is
# what keeps nortsong.c -- the one TU that sees both -- from getting two
# conflicting definitions of the name.
ifneq ($(MAX_FPS),0)
COMPAT_SRCS += $(PROJECT_ROOT)/compat/sgi_timing.c
$(OBJDIR)/nortsong.o: CPPFLAGS += -D'setDelaySpeed(s)=sgi_stock_set_delay_speed(s)'
endif

# The version banner is its own translation unit rather than another function in
# sgi_sdl_hooks.c, so that a new commit -- which changes PORT_VERSION -- recompiles
# one small file instead of the 450-line hooks TU.
ifeq ($(VERSION_BANNER),1)
COMPAT_SRCS += $(PROJECT_ROOT)/compat/sgi_version.c
endif

# Replace video_scale.c's nn_32() with the MIPS-tuned one in
# compat/sgi_video_scale.c (paired 64-bit stores, palette lookup hoisted out of
# the replication loop, both output rows written in one pass). In-guest
# profiling put stock nn_32 at 44% of gameplay instructions with the 2x scaler.
#
# The redirect is a function-like macro, so it rewrites video_scale.c's forward
# declaration and definition of nn_32 (both have a parameter list) but leaves
# the bare `nn_32` tokens in its scalers[] table alone -- so the table binds to
# the replacement and opentyrian2000-master/src stays untouched.
FAST_NN_SCALER ?= 1
ifeq ($(FAST_NN_SCALER),1)
COMPAT_SRCS += $(PROJECT_ROOT)/compat/sgi_video_scale.c
# The stock routine survives compilation under its new name and is then
# unreferenced; that is the intended outcome, not an oversight worth a warning.
$(OBJDIR)/video_scale.o: CPPFLAGS += -D'nn_32(a,b)=sgi_stock_nn_32(a,b)'
$(OBJDIR)/video_scale.o: CFLAGS   += -Wno-unused-function
endif

# Replace video_scale.c's scalers[] table with the four integer zoom factors.
#
# Object-like macros this time, not function-like: `scalers` and `scalers_count`
# are data, so there is no parameter list to distinguish a definition from a
# use, and every mention of them inside video_scale.c (including the extern
# declarations it picks up from video_scale.h) is meant to be renamed.
# set_scaler_by_name is function-like for the usual reason -- it has to be
# rewritten in both the header's declaration and the file's definition, which
# both carry a parameter list.
#
# Only video_scale.o gets these, so every other translation unit -- the menu in
# opentyr.c, config.c, video.c -- still resolves `scalers` to the table in
# compat/sgi_scalers.c.
ifeq ($(TRIM_SCALERS),1)
COMPAT_SRCS += $(PROJECT_ROOT)/compat/sgi_scalers.c
$(OBJDIR)/video_scale.o: CPPFLAGS += -Dscalers=sgi_stock_scalers \
                                     -Dscalers_count=sgi_stock_scalers_count \
                                     -D'set_scaler_by_name(n)=sgi_stock_set_scaler_by_name(n)'
endif

COMPAT_OBJS = $(patsubst $(PROJECT_ROOT)/compat/%.c,$(OBJDIR)/compat_%.o,$(COMPAT_SRCS))

# --- Flags -------------------------------------------------------------------
ABIFLAGS   = -mabi=n32
SDL_CFLAGS = -I$(SDL2_STAGE)/include -I$(SDL2_STAGE)/include/SDL2 -D_REENTRANT

# -include'd into every translation unit: the sysroot's stdio.h declares no
# snprintf/vsnprintf at all (symbols exist in libc.so, prototype is just
# missing). See compat/sgi_compat.h for details.
COMPAT_INC = -include $(PROJECT_ROOT)/compat/sgi_compat.h

CPPFLAGS   = -DTARGET_UNIX \
             -DTYRIAN_DIR='"$(TYRIAN_DIR)"' \
             -I$(SYSROOT)/include \
             $(SDL_CFLAGS) \
             $(COMPAT_INC)

# Release only. Besides disabling assert() in 19 of the game's files, NDEBUG
# gates intro_logos() at opentyr.c:844 -- so a debug build skips the intro.
ifeq ($(BUILD_TYPE),release)
CPPFLAGS  += -DNDEBUG
endif

ifeq ($(CONFIG_IN_CWD),1)
CPPFLAGS  += -DSGI_CONFIG_IN_CWD
endif

ifeq ($(VIDEO_INFO),1)
CPPFLAGS  += -DSGI_VIDEO_INFO
endif

ifeq ($(NATIVE_TEX_FORMAT),1)
CPPFLAGS  += -DSGI_NATIVE_TEX_FORMAT
endif

CPPFLAGS  += -DSGI_AUDIO_RATE=$(AUDIO_RATE)

ifeq ($(SKIP_REDUNDANT_CLEAR),1)
CPPFLAGS  += -DSGI_SKIP_REDUNDANT_CLEAR
endif

ifneq ($(FPS_COUNTER),0)
CPPFLAGS  += -DSGI_FPS_COUNTER=$(FPS_COUNTER)
endif

ifneq ($(MAX_FPS),0)
CPPFLAGS  += -DSGI_MAX_FPS=$(MAX_FPS)
endif

ifeq ($(GL_ZOOM),1)
CPPFLAGS  += -DSGI_GL_ZOOM
endif

# Declares the replacement scaler for the scalers[] table's bare `nn_32` tokens,
# which the -D redirect above deliberately does not rewrite. See the
# FAST_NN_SCALER block near COMPAT_SRCS and compat/sgi_compat.h.
ifeq ($(FAST_NN_SCALER),1)
CPPFLAGS  += -DSGI_FAST_NN_SCALER
endif

ifeq ($(VERSION_BANNER),1)
CPPFLAGS  += -DSGI_VERSION_BANNER
endif

# Nothing reads this; it is here so that toggling TRIM_SCALERS shows up in
# .build-flags. The -D that does the work is per-object (video_scale.o only), and
# per-object flags are not in the stamp -- so without this line `make
# TRIM_SCALERS=0` would relink a stale video_scale.o against the trimmed table
# and produce two definitions' worth of confusion. See stale-build trap #1.
ifeq ($(TRIM_SCALERS),1)
CPPFLAGS  += -DSGI_TRIM_SCALERS
endif

# Same flags, minus the force-included compat header (see COMPAT_SRCS), plus
# -I$(OBJDIR) so sgi_version.c finds the generated sgi_version.h.
COMPAT_CPPFLAGS = $(filter-out $(COMPAT_INC),$(CPPFLAGS)) -I$(GAME_SRC) -I$(OBJDIR)

ifeq ($(WITH_NETWORK),1)
CPPFLAGS  += -DWITH_NETWORK
# libSDL2_net is static and calls into IRIX sockets -> -lsocket -lnsl
NET_LIBS   = -lSDL2_net -lsocket -lnsl
endif

CFLAGS     = $(ABIFLAGS) -std=iso9899:1999 $(OPT_FLAGS) \
             -Wall -Wextra \
             -Wno-format-truncation -Wno-missing-field-initializers

# --- Deployment (host side) --------------------------------------------------
# `make deploy` builds, then stages everything the target Indy needs. Layout:
#   $(DEPLOY_TARGET_DIR)/opentyrian2000.bin   the game
#   $(DEPLOY_TARGET_DIR)/opentyrian.cfg       active config (from $(DEPLOY_CFG))
#   $(DEPLOY_TARGET_DIR)/config/              all config variants, for A/B testing
#   $(DEPLOY_TARGET_DIR)/data/                game data files, flat
# opentyrian2000.lst is deliberately not deployed: 38 MB of host-side disassembly
# that is of no use inside IRIX.
#
# Staged inside the project rather than inside the emulator's machine directory:
# the emulator is only one of the ways to reach a target (the real Indy being the
# other), so the deliverables belong with the project that builds them. Point
# whatever transport is in use at this directory -- for iris, set
#   shared_dir = "<project>/build"
# in the machine's iris.toml, which then makes it /shared/deploy in the guest and
# matches DEPLOY_GUEST_DIR below. `make clean` leaves this alone.
DEPLOY_TARGET_DIR ?= $(BUILD_ROOT)/deploy

# The same directory as seen from inside IRIX, i.e. the NFS mount point plus
# whatever part of DEPLOY_TARGET_DIR lies below the exported shared_dir. Used
# only for the copy-paste instructions `make deploy` prints at the end.
DEPLOY_GUEST_DIR ?= /shared/$(notdir $(DEPLOY_TARGET_DIR))

# Which staged data set to ship. Must be the *Tyrian 2000* files -- a Tyrian 2.1
# set has only 29 entries in tyrian.snd where the game expects SFX_COUNT 31, and
# aborts at startup with "Unexpected data was read from a file."
DEPLOY_DATA_DIR ?= $(DATA_DIR)/tyrian2000

# Which config/*.cfg lands as the active opentyrian.cfg (config is read from the
# directory the game is started from -- see CONFIG_IN_CWD above).
#
# Default is B (2x, 640x400), which is what an O2 with hardware zoom should be
# given: measured there at 31.6 fps against 24.9 without it. On the *emulator*,
# where there is no hardware zoom, A is faster (32.4 fps against B's ~18) -- so
# to get a 640x400 picture in iris, do the magnifying in the emulator instead;
# it is free for the guest and pixel-exact. In the machine's iris.toml:
#     scale = 2
#     [graphics]
#     resolution = "1024x768"
# The 1024x768 mode is not cosmetic: iris only uses its unfiltered integer
# texelFetch shader at exactly 1x and 2x, and a 2x window for the Indy's default
# 1280x1024 desktop needs 2*(1024+16) = 2080 px of host display height.
DEPLOY_CFG ?= $(PROJECT_ROOT)/config/opentyrian-B-2x-center.cfg

# Static SDL2 must be followed by every library it depends on, in order:
#   dmedia audio -> -laudio -ldmedia ; x11 video -> -lX11 -lXext ; threads -> -lpthread
LDFLAGS    = $(ABIFLAGS) -L$(SDL2_STAGE)/lib -L$(SYSROOT)/lib32
# SDL2_net must precede SDL2 (it uses SDL_malloc/SDL_GetError from it).
LDLIBS     = $(NET_LIBS) -lSDL2 -lX11 -lXext -laudio -ldmedia -lpthread -lm

# -----------------------------------------------------------------------------
.PHONY: all clean check-sdl2 check-submodule deploy sgi_deploy debug release

all: check-submodule check-sdl2 $(TARGET)

# Re-enter make rather than setting variables here: OBJDIR, TARGET and the flags
# are all read before any rule body runs, so a target cannot change them.
debug:
	@$(MAKE) --no-print-directory BUILD_TYPE=debug all

# Say so when the SDL2 the build is about to use is not the SDL2 this repository
# records. See "Stale-build traps" #5 in CLAUDE.md; this is that trap, caught.
#
# THE TEST IS THE COMMIT, NOT THE BRANCH NAME, and that is not a detail. A fresh
# clone and `git submodule update` both leave the submodule in **detached HEAD**,
# which is the correct state and has no branch at all -- a branch-name check
# would reject exactly the setup that is right, and pass a stale commit on the
# expected branch. What matters is only whether HEAD equals the recorded gitlink.
#
# A WARNING, NOT AN ERROR, by default, because the disagreement is a normal part
# of this project's workflow: edit the submodule, build, deploy, run it on the
# real machine, and only then commit -- SDL fix A7 took three such rounds. An
# error here would make the tree unbuildable during the only workflow it has.
# `make release` does refuse, which is where refusing belongs; a build that
# nobody can reproduce is only a problem once it leaves this machine.
#
#   SUBMODULE_CHECK=error   fail instead of warning
#   SUBMODULE_CHECK=off     say nothing
SUBMODULE_CHECK ?= warn

check-submodule:
ifneq ($(SUBMODULE_CHECK),off)
	@# Silent when there is no git or no submodule checkout: an exported tarball
	@# has neither, and must still build.
	@if git -C "$(SDL2_SUBMODULE)" rev-parse HEAD >/dev/null 2>&1 && \
	    git -C "$(PROJECT_ROOT)" rev-parse HEAD >/dev/null 2>&1; then \
	  recorded=$$(git -C "$(PROJECT_ROOT)" ls-tree HEAD external/sdl2-irix 2>/dev/null | awk '{print $$3}'); \
	  actual=$$(git -C "$(SDL2_SUBMODULE)" rev-parse HEAD); \
	  branch=$$(git -C "$(SDL2_SUBMODULE)" branch --show-current); \
	  dirty=$$(git -C "$(SDL2_SUBMODULE)" status --porcelain); \
	  bad=0; \
	  if [ -n "$$recorded" ] && [ "$$recorded" != "$$actual" ]; then \
	    bad=1; \
	    echo "$(SUBMODULE_CHECK): the SDL2 submodule is not at the commit this repository records."; \
	    echo "         recorded $$(echo $$recorded | cut -c1-7)  <- what a fresh clone would build"; \
	    echo "         checked out $$(echo $$actual | cut -c1-7)$${branch:+ on branch '$$branch'}  <- what THIS build uses"; \
	    echo "         Commit the pointer here, or: git submodule update"; \
	  fi; \
	  if [ -n "$$dirty" ]; then \
	    bad=1; \
	    echo "$(SUBMODULE_CHECK): the SDL2 submodule has uncommitted changes; this build includes"; \
	    echo "         them and a fresh clone would not:"; \
	    git -C "$(SDL2_SUBMODULE)" status --short | sed 's/^/           /'; \
	  fi; \
	  if [ $$bad = 1 ] && [ "$(SUBMODULE_CHECK)" = error ]; then exit 1; fi; \
	fi
endif

check-sdl2:
	@test -f "$(SDL2_STAGE)/lib/libSDL2.a" || { \
	  echo "ERROR: $(SDL2_STAGE)/lib/libSDL2.a not found."; \
	  echo "       Run ./build-sdl2.sh first (Stage 1)."; exit 1; }
ifeq ($(WITH_NETWORK),1)
	@test -f "$(SDL2_STAGE)/lib/libSDL2_net.a" || { \
	  echo "ERROR: $(SDL2_STAGE)/lib/libSDL2_net.a not found."; \
	  echo "       Run ./build-sdl2_net.sh (Stage 1b), or build with WITH_NETWORK=0."; exit 1; }
endif

# Link against the Stage 1/1b archives *by dependency*, not just by -l.
#
# libSDL2.a is statically linked in, so a rebuilt SDL2 changes this binary --
# but make cannot know that from `-lSDL2` alone. Without these prerequisites,
# re-running build-sdl2.sh and then `make` leaves the old binary in place,
# because no .o got newer: the fix appears to have been built and deployed while
# the running binary still contains the old SDL. Third variant of this trap in
# this project (see also the .build-flags stamp below), and the most misleading,
# since Stage 1 takes minutes and looks like it did something.
SDL2_LINK_LIBS = $(SDL2_STAGE)/lib/libSDL2.a
ifeq ($(WITH_NETWORK),1)
SDL2_LINK_LIBS += $(SDL2_STAGE)/lib/libSDL2_net.a
endif

$(TARGET): $(OBJS) $(COMPAT_OBJS) $(SDL2_LINK_LIBS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJS) $(COMPAT_OBJS) $(LDLIBS)
	$(OBJDUMP) -D $@ > $(LISTING)

# Objects depend on the exact flags they were compiled with.
#
# Every knob in this file is a -D, and make tracks files, not flags. Depending on
# the Makefile alone is not enough, because knobs are normally toggled on the
# command line (`make FAST_NN_SCALER=0`), which modifies no file at all -- make
# then relinks objects built with the *previous* flags and the change silently
# does nothing. That failure mode has already cost two debugging rounds here, and
# it is particularly nasty because the build succeeds and the binary looks fine.
#
# So: record the flags in a stamp file, rewritten only when they actually differ,
# and hang every object off it.
FLAGS_STAMP = $(OBJDIR)/.build-flags

.PHONY: flags-check
flags-check:
	@mkdir -p $(OBJDIR)
	@echo '$(CPPFLAGS) | $(CFLAGS) | $(COMPAT_CPPFLAGS)' > $(FLAGS_STAMP).new
	@if cmp -s $(FLAGS_STAMP).new $(FLAGS_STAMP); then \
	  rm -f $(FLAGS_STAMP).new; \
	else \
	  mv $(FLAGS_STAMP).new $(FLAGS_STAMP); \
	  echo "build flags changed -- rebuilding all objects"; \
	fi

$(FLAGS_STAMP): flags-check ;

# --- Generated version header ------------------------------------------------
# The version reaches the binary through a generated *header*, not a -D.
#
# That is deliberate. Every knob here is a -D recorded in .build-flags above, so
# putting the version in CPPFLAGS would mean recompiling all ~50 game objects on
# every single commit, since PORT_VERSION changes with each one. A header is a
# file, which make already tracks properly, so only the one TU that includes it
# is rebuilt.
#
# Written via .new + cmp for the same reason as the flags stamp: rewriting it
# unconditionally would make its mtime move on every `make` and recompile that TU
# every time, for nothing.
VERSION_H = $(OBJDIR)/sgi_version.h

.PHONY: version-check
version-check:
	@mkdir -p $(OBJDIR)
	@{ echo '/* Generated by make -- do not edit, do not commit. */'; \
	   echo '#ifndef SGI_VERSION_H'; \
	   echo '#define SGI_VERSION_H'; \
	   echo '#define SGI_PORT_VERSION "$(PORT_VERSION)"'; \
	   echo '#define SGI_BUILD_TYPE   "$(BUILD_TYPE)"'; \
	   echo '#define SGI_SDL_REVISION "$(SDL_REVISION)"'; \
	   echo '#define SGI_COMMIT_DATE  "$(COMMIT_DATE)"'; \
	   echo '#endif'; \
	 } > $(VERSION_H).new
	@if cmp -s $(VERSION_H).new $(VERSION_H); then \
	  rm -f $(VERSION_H).new; \
	else \
	  mv $(VERSION_H).new $(VERSION_H); \
	  echo "version: $(PORT_VERSION) ($(BUILD_TYPE)), SDL $(SDL_REVISION), $(COMMIT_DATE)"; \
	fi

$(VERSION_H): version-check ;

$(OBJDIR)/compat_sgi_version.o: $(VERSION_H)

# -MMD -MP: emit a .d file listing every header each object really used, and
# give each of those headers a dummy rule so that DELETING one is not a hard
# error. Without this, editing a header rebuilt nothing at all -- objects
# depended on their .c file, the Makefile and the flags stamp, and on no header
# whatsoever. Changing compat/sgi_compat.h, which is force-included into every
# game translation unit, therefore produced a link against stale objects and an
# "undefined reference" to a function that had just been renamed. That is the
# sixth entry in CLAUDE.md's stale-build traps and the only one the build can
# fix for itself rather than merely warn about.
#
# System headers are left out (-MMD rather than -MD): the sysroot does not change
# under us, and listing it would add hundreds of lines to every .d file.
$(OBJDIR)/%.o: $(GAME_SRC)/%.c $(PROJECT_ROOT)/Makefile $(FLAGS_STAMP)
	@mkdir -p $(OBJDIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<

$(OBJDIR)/compat_%.o: $(PROJECT_ROOT)/compat/%.c $(PROJECT_ROOT)/Makefile $(FLAGS_STAMP)
	@mkdir -p $(OBJDIR)
	$(CC) $(COMPAT_CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<

# Pull in what the last build discovered. Wildcard, not $(OBJS:.o=.d): on a
# clean tree there are none yet, and that is not an error -- everything is being
# compiled anyway.
-include $(wildcard $(OBJDIR)/*.d)

deploy: all
	@test -d "$(DEPLOY_DATA_DIR)" || { \
	  echo "ERROR: DEPLOY_DATA_DIR does not exist: $(DEPLOY_DATA_DIR)"; exit 1; }
	@test -f "$(DEPLOY_DATA_DIR)/tyrian1.lvl" || { \
	  echo "ERROR: no tyrian1.lvl in $(DEPLOY_DATA_DIR) -- not a Tyrian data directory."; exit 1; }
	@test -f "$(DEPLOY_DATA_DIR)/tyrian5.lvl" || { \
	  echo "ERROR: no tyrian5.lvl in $(DEPLOY_DATA_DIR) -- that is a Tyrian 2.1 data set."; \
	  echo "       OpenTyrian2000 needs the Tyrian 2000 files (5 episodes, 31 sound"; \
	  echo "       effects) or it dies at startup in loadSndFile()."; exit 1; }
	@test -f "$(DEPLOY_CFG)" || { \
	  echo "ERROR: DEPLOY_CFG does not exist: $(DEPLOY_CFG)"; exit 1; }
	@$(CROSS)readelf -h $(TARGET) | grep -q "big endian" || { \
	  echo "ERROR: $(TARGET) is not a big-endian ELF -- built with the wrong toolchain?"; exit 1; }
	mkdir -p "$(DEPLOY_TARGET_DIR)/data" "$(DEPLOY_TARGET_DIR)/config"
	cp -f "$(TARGET)" "$(DEPLOY_TARGET_DIR)/"
	cp -f "$(DEPLOY_CFG)" "$(DEPLOY_TARGET_DIR)/opentyrian.cfg"
	cp -Rf "$(PROJECT_ROOT)/config/." "$(DEPLOY_TARGET_DIR)/config/"
	cp -Rf "$(DEPLOY_DATA_DIR)/." "$(DEPLOY_TARGET_DIR)/data/"
	@echo
	@echo "Deployed to $(DEPLOY_TARGET_DIR):"
	@echo "  $(TARGET)  $$(du -h "$(TARGET)" | cut -f1)"
	@echo "  opentyrian.cfg      $$(basename "$(DEPLOY_CFG)")"
	@echo "  config/             $$(ls -1 "$(DEPLOY_TARGET_DIR)/config" | wc -l) file(s)"
	@echo "  data/               $$(ls -1 "$(DEPLOY_TARGET_DIR)/data" | wc -l) file(s), $$(du -sh "$(DEPLOY_TARGET_DIR)/data" | cut -f1)"
	@# Skipped when sgi_deploy or release is what was asked for: each copies or
	@# packs this tree elsewhere and reports its own, correct paths. Two
	@# conflicting sets of instructions in one run is worse than none.
	@#
	@# release cannot be spotted via MAKECMDGOALS -- it re-enters make, so down
	@# here the goal is plainly "deploy" -- hence the explicit RELEASE_STAGING
	@# flag it passes in.
	@case " $(MAKECMDGOALS) "/"$(RELEASE_STAGING)" in \
	  *" sgi_deploy "*|*/1) ;; \
	  *) echo; \
	     echo "Then inside IRIX:"; \
	     echo "  mkdir -p /shared && mount 192.168.0.1:/ /shared"; \
	     echo "  mkdir -p $(TYRIAN_DIR)"; \
	     echo "  cp $(DEPLOY_GUEST_DIR)/$(TARGET) $(DEPLOY_GUEST_DIR)/opentyrian.cfg $(DEPLOY_GUEST_DIR)/data/* $(TYRIAN_DIR)/"; \
	     echo "  cd $(TYRIAN_DIR) && chmod +x $(TARGET) && ./$(TARGET)";; \
	esac

# Push the staged tree on to the iris emulator's NFS share.
#
# Split from `deploy` on purpose: staging into build/deploy/ is transport- and
# target-agnostic (the real Indy is reached some other way entirely), so it must
# not require the emulator to be set up. This target is the emulator-specific
# half. The alternative is to point iris's own shared_dir at build/ and skip this
# step -- see CLAUDE.md "Deploying and running".
#
# Copies rather than mirrors: anything else already in SGI_DEPLOY_DIR is left
# alone, since it is not this Makefile's to delete. Stale files there are
# reported instead.
SGI_DEPLOY_DIR ?= $(SGI_ROOT)/SGI_Emu/sgi_irix_machine/host_shared/opentyrian

sgi_deploy: deploy
	@test -d "$(dir $(patsubst %/,%,$(SGI_DEPLOY_DIR)))" || { \
	  echo "ERROR: the parent of SGI_DEPLOY_DIR does not exist:"; \
	  echo "         $(SGI_DEPLOY_DIR)"; \
	  echo "       That is usually a typo, or the emulator's machine directory moved."; \
	  echo "       Override with: make sgi_deploy SGI_DEPLOY_DIR=/path/to/host_shared/..."; \
	  exit 1; }
	mkdir -p "$(SGI_DEPLOY_DIR)"
	cp -Rf "$(DEPLOY_TARGET_DIR)/." "$(SGI_DEPLOY_DIR)/"
	@echo
	@echo "Copied $(DEPLOY_TARGET_DIR)"
	@echo "    -> $(SGI_DEPLOY_DIR)"
	@echo "  $(TARGET)  $$(du -h "$(SGI_DEPLOY_DIR)/$(TARGET)" | cut -f1)"
	@echo "  opentyrian.cfg      $$(basename "$(DEPLOY_CFG)")"
	@echo "  config/             $$(ls -1 "$(SGI_DEPLOY_DIR)/config" | wc -l) file(s)"
	@echo "  data/               $$(ls -1 "$(SGI_DEPLOY_DIR)/data" | wc -l) file(s)"
	@stale=$$(cd "$(SGI_DEPLOY_DIR)" && ls -1 2>/dev/null | while read f; do \
	    test -e "$(DEPLOY_TARGET_DIR)/$$f" || echo "    $$f"; done); \
	  if [ -n "$$stale" ]; then \
	    echo; echo "  Not from this build, left untouched:"; echo "$$stale"; fi
	@echo
	@echo "Then inside IRIX:"
	@echo "  mkdir -p /shared && mount 192.168.0.1:/ /shared"
	@echo "  mkdir -p $(TYRIAN_DIR)"
	@echo "  cp /shared/$(notdir $(patsubst %/,%,$(SGI_DEPLOY_DIR)))/$(TARGET) \\"
	@echo "     /shared/$(notdir $(patsubst %/,%,$(SGI_DEPLOY_DIR)))/opentyrian.cfg \\"
	@echo "     /shared/$(notdir $(patsubst %/,%,$(SGI_DEPLOY_DIR)))/data/* $(TYRIAN_DIR)/"
	@echo "  cd $(TYRIAN_DIR) && chmod +x $(TARGET) && ./$(TARGET)"

# Deliberately does not touch $(DEPLOY_TARGET_DIR): a deployed tree is the thing
# the guest (or the real Indy) is currently running from, and blowing it away as
# a side effect of rebuilding would be a nasty surprise. Remove it by hand.
# --- Release packaging --------------------------------------------------------
# Build a tagged release and pack it three times, game data included: a .zip, a
# .tar.gz with the same files for unpacking on the SGI itself, because IRIX comes
# with gzip and tar but without unzip, and a .tardist for inst. There used to be a zip without the data;
# its name is only still mentioned below so that a leftover of the same version
# gets cleared away.
#
# Strict on purpose. A release is a thing other people will hold on to, so it
# must be reproducible from a name: HEAD has to sit exactly on a tag, the tree
# has to be clean, and the SDL2 submodule has to be both clean and at the commit
# this repository records. That last one matters more than it looks -- shipping a
# binary built from an uncommitted submodule state means nobody, including you
# later, can rebuild it.
#
# ALLOW_DIRTY=1 skips the checks for dry runs. The version then carries git's own
# "-dirty" suffix, so a test archive can never be mistaken for a real one.
#
# The finished archives land in release/ while the staging tree they are built
# from stays under build/. That split follows this project's own rule that
# build/ holds disposable working state and never a final deliverable -- the
# archives are the deliverables, so they belong outside it.
#
# release/ therefore holds both tracked templates (*.in) and
# generated archives; .gitignore covers the latter by pattern.
RELEASE_DIR       = $(PROJECT_ROOT)/release
RELEASE_STAGE_DIR = $(BUILD_ROOT)/release

# v-prefixed, with any v the tag already carries stripped first, so a tag of
# either "0.2" or "v0.2" yields exactly one v and never "vv0.2".
RELEASE_VERSION = v$(patsubst v%,%,$(PORT_VERSION))
RELEASE_NAME    = opentyrian2000_$(RELEASE_VERSION)
RELEASE_STAGE   = $(RELEASE_STAGE_DIR)/$(RELEASE_NAME)

release:
ifneq ($(BUILD_TYPE),release)
	@echo "ERROR: release must be built with BUILD_TYPE=release, not '$(BUILD_TYPE)'."; exit 1
endif
ifneq ($(ALLOW_DIRTY),1)
	@# --tags is load-bearing: without it git only considers *annotated* tags and
	@# reports "no tag exactly matches <sha>" for a lightweight tag that is right
	@# there, which reads as "you forgot to tag" when you did not.
	@git -C $(PROJECT_ROOT) describe --exact-match --tags HEAD >/dev/null 2>&1 || { \
	  echo "ERROR: HEAD is not tagged -- a release needs a name, not just a hash."; \
	  echo "       Current version would be: $(PORT_VERSION)"; \
	  echo "       Tag it first, e.g.:  git tag -a 0.2 -m 'release 0.2'"; \
	  echo "       Or, for a dry run:   make release ALLOW_DIRTY=1"; exit 1; }
	@test -z "$$(git -C $(PROJECT_ROOT) status --porcelain)" || { \
	  echo "ERROR: working tree is not clean -- the release would not match the tag."; \
	  git -C $(PROJECT_ROOT) status --short | sed 's/^/         /'; \
	  echo "       Commit or stash, or:  make release ALLOW_DIRTY=1"; exit 1; }
	@test -z "$$(git -C $(SDL2_SUBMODULE) status --porcelain)" || { \
	  echo "ERROR: the SDL2 submodule has uncommitted changes."; \
	  echo "       The binary would be unbuildable by anyone else, including you."; \
	  git -C $(SDL2_SUBMODULE) status --short | sed 's/^/         /'; exit 1; }
	@test "$$(git -C $(PROJECT_ROOT) ls-tree HEAD external/sdl2-irix | awk '{print $$3}')" \
	    = "$$(git -C $(SDL2_SUBMODULE) rev-parse HEAD)" || { \
	  echo "ERROR: the recorded submodule pointer is not where the submodule stands."; \
	  echo "       recorded: $$(git -C $(PROJECT_ROOT) ls-tree HEAD external/sdl2-irix | awk '{print $$3}')"; \
	  echo "       actual:   $$(git -C $(SDL2_SUBMODULE) rev-parse HEAD)"; \
	  echo "       Commit the submodule pointer in this repository first."; exit 1; }
endif
	@rm -rf "$(RELEASE_STAGE)"
	@rm -f "$(RELEASE_DIR)/$(RELEASE_NAME).zip" "$(RELEASE_DIR)/$(RELEASE_NAME)-nodata.zip" \
	       "$(RELEASE_DIR)/$(RELEASE_NAME).tar" "$(RELEASE_DIR)/$(RELEASE_NAME).tar.gz"
	@mkdir -p "$(RELEASE_DIR)"
	@$(MAKE) --no-print-directory deploy DEPLOY_TARGET_DIR="$(RELEASE_STAGE)" RELEASE_STAGING=1
	@sed -e 's|@VERSION@|$(RELEASE_VERSION)|g' \
	     -e 's|@COMMIT_DATE@|$(COMMIT_DATE)|g' \
	     -e 's|@SDL_REVISION@|$(SDL_REVISION)|g' \
	     -e 's|@TYRIAN_DIR@|$(TYRIAN_DIR)|g' \
	     $(RELEASE_DIR)/INSTALL.txt.in > "$(RELEASE_STAGE)/INSTALL.txt"
	@cp -f $(PROJECT_ROOT)/opentyrian2000-master/COPYING "$(RELEASE_STAGE)/COPYING"
	@# Packed from the staging dir's parent so each archive carries a single
	@# top-level directory -- unpacking must not scatter 80 files into someone's
	@# cwd. The archives are written to RELEASE_DIR with an absolute path.
	@cd "$(RELEASE_STAGE_DIR)" && zip -q -r "$(RELEASE_DIR)/$(RELEASE_NAME).zip" "$(RELEASE_NAME)"
	@# Plain ustar, which IRIX tar reads. Owner 0:0 because root's tar on IRIX
	@# restores the recorded owner, and the uid of whoever built this means nothing
	@# there. gzip runs on its own rather than in a pipe, where make would not see
	@# tar fail.
	@tar --format=ustar --sort=name --owner=0 --group=0 --numeric-owner \
	     --mode='u=rwX,go=rX' -C "$(RELEASE_STAGE_DIR)" \
	     -cf "$(RELEASE_DIR)/$(RELEASE_NAME).tar" "$(RELEASE_NAME)"
	@gzip -9 -n "$(RELEASE_DIR)/$(RELEASE_NAME).tar"
	@# For IRIX's own installer. Made from the zip above, so that all three carry
	@# the same files.
	@$(PROJECT_ROOT)/tools/mktardist-irix.py -f --tyrian-dir "$(TYRIAN_DIR)" \
	     "$(RELEASE_DIR)/$(RELEASE_NAME).zip" >/dev/null
	@echo
	@echo "Release $(RELEASE_VERSION) ($(COMMIT_DATE), SDL $(SDL_REVISION)) in release/:"
	@echo "  $(RELEASE_NAME).zip     $$(du -h "$(RELEASE_DIR)/$(RELEASE_NAME).zip" | cut -f1)"
	@echo "  $(RELEASE_NAME).tar.gz  $$(du -h "$(RELEASE_DIR)/$(RELEASE_NAME).tar.gz" | cut -f1)"
	@echo "  $(RELEASE_NAME).tardist $$(du -h "$(RELEASE_DIR)/$(RELEASE_NAME).tardist" | cut -f1)"

#
# Removes BOTH build types, not just the one BUILD_TYPE currently names --
# `make clean` after `make debug` should not leave the release tree behind, and
# vice versa. That would be a stale artefact nobody goes looking for.
clean:
	rm -rf $(BUILD_ROOT)/obj $(BUILD_ROOT)/obj-debug \
	       opentyrian2000.bin opentyrian2000.lst \
	       opentyrian2000-debug.bin opentyrian2000-debug.lst

# --- SDL2 patch series (generated on demand, NOT committed) -------------------
# Write patches/sdl2-irix/ from the submodule's branch. The output is
# gitignored: run this when you actually need the files, e.g. to send A2/A4/A5
# upstream.
#
# Note the direction: these patches are an OUTPUT, never an input. Nothing
# applies them -- the submodule already carries the changes as commits, and
# `git rebase` is what moves them onto a newer upstream. Deleting the output
# directory affects neither the build nor a rebase.
#
# They are deliberately not committed. A generated artefact checked into a
# repository goes stale the first time someone commits to the submodule and
# forgets to regenerate -- which is the exact flaw that made SDL-CHANGES.md's
# hand-written grep checklist untrustworthy. Better to have no copy than a
# copy that quietly disagrees with the submodule.
#
# A2, A4 and A5 are generic X11 backend bugs and are the upstream candidates;
# B (diagnostics) sits at the tip so it can be left out in one step, and C1/C2
# are IRIX-specific and belong to nobody else.
SDL2_SUBMODULE = $(PROJECT_ROOT)/external/sdl2-irix
PATCH_DIR      = $(PROJECT_ROOT)/patches/sdl2-irix

.PHONY: sdl-patches
sdl-patches:
	@# -e, not -d: in a checked-out submodule .git is a *file* holding a
	@# "gitdir:" pointer into the superproject's .git/modules/.
	@test -e $(SDL2_SUBMODULE)/.git || { \
	  echo "ERROR: submodule not checked out:"; \
	  echo "         git submodule update --init external/sdl2-irix"; \
	  exit 1; }
	@git -C $(SDL2_SUBMODULE) rev-parse --verify -q upstream/main >/dev/null || { \
	  echo "ERROR: no upstream/main in the submodule. Add the remote and fetch:"; \
	  echo "         git -C external/sdl2-irix remote add upstream \\"; \
	  echo "             https://codeberg.org/IRIXNet-Development/sdl2-irix.git"; \
	  echo "         git -C external/sdl2-irix fetch upstream"; \
	  exit 1; }
	@rm -f $(PATCH_DIR)/*.patch
	@mkdir -p $(PATCH_DIR)
	@git -C $(SDL2_SUBMODULE) format-patch --no-signature -o $(PATCH_DIR) \
	     upstream/main..HEAD | sed 's|^|  |'
	@echo "regenerated $(PATCH_DIR)"
