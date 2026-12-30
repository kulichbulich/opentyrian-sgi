# Hardware-zoom spike. Standalone: builds two small IRIX binaries that have
# nothing to do with the game, so a broken Stage 1/1b cannot block them and they
# cannot break the game build.
#
#   make -C tools/spike            -> build/spike/zoom_irisgl, build/spike/zoom_gl
#   make -C tools/spike deploy     -> copies them next to the staged game
#
# See README.md here for what to run on the target and what to report back.

HERE        := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
PROJECT_ROOT := $(abspath $(HERE)/../..)

SGI_ROOT ?= $(abspath $(PROJECT_ROOT)/../..)
TOOL     ?= $(SGI_ROOT)/SGI_GCC/irix-gcc/irix-gcc65n32-cross
SYSROOT  ?= $(TOOL)/sysroot/usr

CC       = $(TOOL)/bin/mips-sgi-irix6n32-gcc
OUTDIR   = $(PROJECT_ROOT)/build/spike

# -std=gnu99, not iso9899:1999: <gl/gl.h> and the X headers here use constructs
# the strict mode rejects, and this is throwaway measurement code rather than
# something held to the game's build standards.
CFLAGS   = -mabi=n32 -std=gnu99 -O2 -g -Wall -Wextra -Wno-unused-parameter
CPPFLAGS = -I$(SYSROOT)/include -I$(HERE)
LDFLAGS  = -mabi=n32 -L$(SYSROOT)/lib32 -Wl,--allow-shlib-undefined

# libGL.so already pulls in libGLcore.so (readelf -d confirms), so -lGL is
# enough for the OpenGL entry points even though they live in the other file.
TARGETS  = $(OUTDIR)/zoom_irisgl $(OUTDIR)/zoom_gl

.PHONY: all clean deploy
all: $(TARGETS)

$(OUTDIR):
	@mkdir -p $(OUTDIR)

$(OUTDIR)/zoom_irisgl: zoom_irisgl.c zoom_common.h | $(OUTDIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< -lXext -lX11
	@echo "built $@"

$(OUTDIR)/zoom_gl: zoom_gl.c zoom_common.h | $(OUTDIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< -lGL -lXext -lX11
	@echo "built $@"

# Drop them into the staged deploy tree so they travel with the game rather
# than needing their own copy step.
deploy: all
	@mkdir -p $(PROJECT_ROOT)/build/deploy
	@cp -f $(TARGETS) $(PROJECT_ROOT)/build/deploy/
	@echo "staged into build/deploy/ -- run 'make sgi_deploy' from the project root"
	@echo "to push, or copy them to the target the same way as the game."

# The one spike that DOES link SDL: it exists to reproduce the game's
# initialisation order, so it has to be built the way the game is. It is written
# for SDL2 and needs the lib/ of release 1.1, so `all` leaves it out.
$(OUTDIR)/zoom_sdlorder: zoom_sdlorder.c | $(OUTDIR)
	$(CC) $(CPPFLAGS) -I$(PROJECT_ROOT)/lib/include -I$(PROJECT_ROOT)/lib/include/SDL2 \
	    -D_REENTRANT $(CFLAGS) $(LDFLAGS) -L$(PROJECT_ROOT)/lib/lib -o $@ $< \
	    -lSDL2 -lX11 -lXext -laudio -ldmedia -lpthread -lm -lsocket -lnsl
	@echo "built $@"

clean:
	rm -rf $(OUTDIR)
