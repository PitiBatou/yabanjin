# Changed for Yabanjin in 2026; the git history records each change and its date.
DEBUG = 0
DEBUG_ASAN = 0
DEBUG_UBSAN = 0
DEBUG_TSAN = 0
FASTMATH = 0
DYNAREC = 0
HAVE_THREADS = 1
USE_RGB_565 = 1
USE_RGB_888 = 1

ifeq ($(platform),)
	platform = unix
	ifeq ($(shell uname -a),)
		platform = win
	else ifneq ($(findstring MINGW,$(shell uname -a)),)
		platform = win
	endif
endif

# m68kmake's name where the shell is Windows'
ifeq ($(shell uname -a),)
	EXE_EXT = .exe
endif

ifneq (,$(findstring armv,$(platform)))
	override platform += unix
endif

CORE_DIR := .

TARGET_NAME = yabanjin
# DEV=1: a development build that installs next to the release one
# (yabanjin_dev_libretro.so, shown as "Yabanjin Dev", own settings and saves)
ifeq ($(DEV),1)
	TARGET_NAME = yabanjin_dev
	FLAGS += -DYABANJIN_DEV
endif
CC_AS ?= $(CC)
GIT_VERSION := " $(shell git rev-parse --short HEAD || echo unknown)"
ifneq ($(GIT_VERSION)," unknown")
	FLAGS += -DGIT_VERSION=\"$(GIT_VERSION)\"
endif

# Unix
ifneq (,$(findstring unix,$(platform)))
	TARGET := $(TARGET_NAME)_libretro.so
	fpic := -fPIC
	ifneq ($(findstring SunOS,$(shell uname -a)),)
		SHARED := -shared -z defs
	else
		SHARED := -shared -Wl,--no-undefined -Wl,--version-script=link.T
	endif
	ifneq (,$(findstring Haiku,$(shell uname -s)))
		LDFLAGS += -lroot
	else
		FLAGS += -pthread
		LDFLAGS += -pthread
	endif

	# ARM
	ifneq (,$(findstring armv,$(platform)))
		ifneq (,$(findstring cortexa8,$(platform)))
			FLAGS += -marm -mcpu=cortex-a8
		else ifneq (,$(findstring cortexa9,$(platform)))
			FLAGS += -marm -mcpu=cortex-a9
		endif
		FLAGS += -marm
		ifneq (,$(findstring neon,$(platform)))
			FLAGS += -mfpu=neon
		endif
		ifneq (,$(findstring softfloat,$(platform)))
			FLAGS += -mfloat-abi=softfp
		else ifneq (,$(findstring hardfloat,$(platform)))
			FLAGS += -mfloat-abi=hard
		endif
	endif

	# aarch64 (the compiler's target, so a cross build counts too): the ARM64 SH-2 recompiler
	ifneq ($(findstring aarch64,$(shell $(CC) -dumpmachine)),)
		DYNAREC = 4
	endif

	# x86-64 (likewise the compiler's target): the x86-64 SH-2 recompiler
	ifneq ($(findstring x86_64,$(shell $(CC) -dumpmachine)),)
		DYNAREC = 2
	endif

	# 32-bit ARM (the compiler's target): the 32-bit ARM SH-2 recompiler
	ifneq ($(findstring arm,$(shell $(CC) -dumpmachine)),)
		DYNAREC = 3
	endif

	# 32-bit x86, CC="gcc -m32" included (its -dumpmachine still says x86_64): the 32-bit x86
	# SH-2 recompiler
	ifneq ($(shell echo | $(CC) -dM -E - 2>/dev/null | grep -c __i386__),0)
		DYNAREC = 1
	endif

# The Anbernic RG ARC-S (Rockchip RK3566, four Cortex-A55), built with RikuGame's Buildroot
# toolchain (CC=... on the command line), its code tuned for the A55.
else ifeq ($(platform), arcs)
	TARGET := $(TARGET_NAME)_libretro.so
	fpic := -fPIC
	SHARED := -shared -Wl,--no-undefined -Wl,--version-script=link.T
	CC = aarch64-buildroot-linux-gnu-gcc
	CC_AS = aarch64-buildroot-linux-gnu-gcc
	AR = aarch64-buildroot-linux-gnu-ar
	FLAGS += -pthread -fomit-frame-pointer
	FLAGS += -mcpu=cortex-a55
	LDFLAGS += -pthread
	DYNAREC = 4

# Windows, with MinGW-w64 (CC=x86_64-w64-mingw32-gcc when cross-compiling). Linked statically, so
# the .dll needs only Windows' own libraries: no libwinpthread-1.dll beside it. It has no SH-2
# recompiler, so Makefile.common stops the build.
else
	TARGET := $(TARGET_NAME)_libretro.dll
	CC ?= gcc
	SHARED := -shared -Wl,--no-undefined -Wl,--version-script=link.T
	LDFLAGS += -static -static-libgcc -lwinmm
endif

include Makefile.common

OBJECTS_ASM := $(OBJECTS_S:.s=.s.o)
OBJECTS += $(OBJECTS_C) $(OBJECTS_ASM)

LDFLAGS += $(fpic) $(SHARED)
FLAGS += $(fpic)

INCFLAGS := $(foreach dir,$(INCLUDE_DIRS),-I$(dir))
FLAGS += $(INCFLAGS)

CFLAGS += $(FLAGS)

CFLAGS += -std=gnu99

# Every warning -Wall gives, less one guess: a path past PATH_MAX is cut short, then not found
CFLAGS += -Wall -Wno-format-truncation
# libchdr as upstream ships it: two FLAC helpers it never calls
$(LIBCHDR_DIR)/unity.c.o: CFLAGS += -Wno-unused-function

OBJOUT   = -o
LINKOUT  = -o 

LD = $(CC)

ifeq ($(DEBUG_ASAN), 1)
	DEBUG = 1
	DEBUG_UBSAN = 0
	FLAGS += -fsanitize=address
	LDFLAGS += -fsanitize=address
endif

ifeq ($(DEBUG_UBSAN), 1)
	DEBUG = 1
	FLAGS += -fsanitize=undefined
	LDFLAGS += -fsanitize=undefined
endif

ifeq ($(DEBUG_TSAN), 1)
	DEBUG = 1
	FLAGS += -fsanitize=thread
	LDFLAGS += -fsanitize=thread
endif

ifeq ($(FASTMATH), 1)
	FLAGS += -ffast-math
endif

# 32-bit x86 does its doubles in SSE2, not the x87's 80-bit registers, so a build repeats a run
# (x86-64 does so already)
ifneq ($(filter i386 i486 i586 i686,$(firstword $(subst -, ,$(shell $(CC) -dumpmachine)))),)
	FLAGS += -msse2 -mfpmath=sse
endif

ifeq ($(DEBUG), 1)
	CFLAGS += -O0 -g -DDEBUG
else
	CFLAGS += -O3 -DNDEBUG
endif

# A chip's own log lines (debug.h), to the frontend's log at its debug level:
# DEBUG_LOG="cd scsp vdp1 vdp2 smpc", or any of them. Meant with DEBUG=1.
DEBUG_LOG_FLAGS_cd   = -DCDDEBUG
DEBUG_LOG_FLAGS_scsp = -DSCSP_DEBUG
DEBUG_LOG_FLAGS_vdp1 = -DVDP1_DEBUG
DEBUG_LOG_FLAGS_vdp2 = -DVDP2_DEBUG
DEBUG_LOG_FLAGS_smpc = -DSMPC_DEBUG
CFLAGS += $(foreach c,$(DEBUG_LOG),$(DEBUG_LOG_FLAGS_$(c)))

# Link-time and profile-guided optimisation (GCC; off by default).
# LTO=1: whole-core optimisation at link time (LTO_JOBS parallel partitions).
# PGO=gen: an instrumented core that writes its profile (.gcda files) under PGO_DIR when the
# process exits; PGO=use: build with that profile. The .gcda names follow the object paths
# (PGO_DIR/../x.c.gcda for ../x.c.o, so they land in pgo-profile/); a use build finds them in
# any tree laid out like the gen build's, and stops (coverage-mismatch) when the source moved on.
# -fprofile-use also turns on loop unrolling, which changed a few pictures in one test state
# (unexplained); the use build keeps it off.
LTO_JOBS ?= 4
PGO_DIR ?= $(CURDIR)/pgo-profile/o
ifeq ($(PGO),gen)
	CFLAGS += -fprofile-generate=$(PGO_DIR) -fprofile-update=atomic
	LDFLAGS += -fprofile-generate=$(PGO_DIR)
else ifeq ($(PGO),use)
	CFLAGS += -fprofile-use=$(PGO_DIR) -fprofile-correction -fno-unroll-loops -fno-peel-loops
endif
ifeq ($(LTO),1)
	CFLAGS += -flto
	# code is generated at link time: the link gets the compile's -O/-f/-m flags
	LDFLAGS += $(filter -O% -f% -m%,$(CFLAGS)) -flto=$(LTO_JOBS) -fuse-linker-plugin
endif

all: $(TARGET)

generate-files:
	$(CC) -o $(SOURCE_DIR)/musashi/$(M68KMAKE_EXE) $(SOURCE_DIR)/musashi/m68kmake.c;\
	$(SOURCE_DIR)/musashi/$(M68KMAKE_EXE) $(SOURCE_DIR)/musashi/ $(SOURCE_DIR)/musashi/m68k_in.c

generate-files-clean:
	rm -f $(M68KMAKE_INC_SOURCES) $(SOURCE_DIR)/musashi/$(M68KMAKE_EXE)

$(TARGET): $(OBJECTS)
ifeq ($(STATIC_LINKING), 1)
	$(AR) rcs $@ $(OBJECTS)
else
	$(LD) $(LDFLAGS) $(LINKOUT)$@ $(OBJECTS)
endif

# Each C and .S object's header dependencies, in a .d file beside it: a changed header rebuilds
# the objects that include it
DEPFLAGS = -MMD -MP

%.S.o: %.S
	$(CC_AS) $(CFLAGS) $(DEPFLAGS) -c $< -o $@

%.s.o: %.s
	$(CC_AS) $(CFLAGS) -c $< -o $@

%.c.o: %.c
	$(CC) -c $(OBJOUT)$@ $< $(CFLAGS) $(DEPFLAGS)

-include $(OBJECTS:.o=.d)

# sh2_dynarec.c includes its backend (assem_*.c and assem_*.h)
$(SOURCE_DIR)/sh2_dynarec/sh2_dynarec.c.o: $(wildcard $(SOURCE_DIR)/sh2_dynarec/assem_*.c $(SOURCE_DIR)/sh2_dynarec/assem_*.h)

clean:
	rm -f $(TARGET) $(OBJECTS) $(OBJECTS:.o=.d) $(SOURCE_DIR)/musashi/$(M68KMAKE_EXE)

.PHONY: clean
