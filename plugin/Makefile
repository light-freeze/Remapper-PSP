# Remapper kernel plugin -> remapper.prx
# Requires the pspdev toolchain (psp-gcc, psp-config) on PATH. See ../build.sh.

TARGET = remapper

OBJS = \
	src/main.o \
	src/config.o \
	src/sysbtn.o \
	src/notice.o \
	src/gameid.o \
	src/hooks.o \
	src/kfmt.o \
	src/log.o \
	src/common_remap.o \
	stubs/SystemCtrlForKernel.o

INCDIR   = include ../common
CFLAGS   = -Os -G0 -Wall -Wextra -Wno-unused-parameter -fno-pic -fno-strict-aliasing -std=gnu99 -fno-builtin-printf
CXXFLAGS = $(CFLAGS) -fno-exceptions -fno-rtti
ASFLAGS  = $(CFLAGS)

# Kernel-mode PRX: link *_driver libraries, no newlib. String/memory
# functions come from SysclibForKernel (in libpspkernel); use src/kfmt.h
# instead of snprintf/vsnprintf, which Sysclib doesn't export.
BUILD_PRX       = 1
PRX_EXPORTS     = exports.exp
USE_KERNEL_LIBS = 1

LIBDIR  =
LDFLAGS = -nostartfiles
LIBS    =

PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build_prx.mak

# Shared code, compiled with this target's flags into this target's tree.
src/common_remap.o: ../common/remap.c ../common/remap.h
	$(CC) $(CFLAGS) -c -o $@ $<

# Rebuild everything when a header changes (struct layouts are shared).
$(OBJS): ../common/remap.h ../common/version.h $(wildcard src/*.h include/*.h)
