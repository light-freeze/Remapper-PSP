# Remapper configuration app -> EBOOT.PBP
# Requires the pspdev toolchain on PATH. See ../build.sh.

TARGET = remapper_app

OBJS = \
	src/main.o \
	src/gfx.o \
	src/input.o \
	src/iso.o \
	src/osk.o \
	src/scan.o \
	src/sfo.o \
	src/sound.o \
	src/store.o \
	src/ui.o \
	src/common_remap.o \
	stubs/user_stubs.o

INCDIR   = ../common
CFLAGS   = -O2 -G0 -Wall -Wextra -Wno-unused-parameter -std=gnu99
CXXFLAGS = $(CFLAGS) -fno-exceptions -fno-rtti
ASFLAGS  = $(CFLAGS)

LIBDIR  =
LDFLAGS =
LIBS    = -lintrafont -lpspgu -lpspgum -lz -llz4 -lpsputility -lpspaudio -lpsprtc -lpsppower -lpspumd -lm

EXTRA_TARGETS   = EBOOT.PBP
PSP_EBOOT_TITLE = Remapper
# 144x80 PNG. Its design source (icon0.afdesign) is kept outside this repo.
PSP_EBOOT_ICON  = ICON0.png

PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak

# Shared code, compiled with this target's flags into this target's tree.
src/common_remap.o: ../common/remap.c ../common/remap.h
	$(CC) $(CFLAGS) -c -o $@ $<

# Rebuild everything when a header changes (struct layouts are shared).
$(OBJS): ../common/remap.h ../common/version.h $(wildcard src/*.h include/*.h)

# Repack the EBOOT when the icon changes (build.mak does not track it).
EBOOT.PBP: $(PSP_EBOOT_ICON)
