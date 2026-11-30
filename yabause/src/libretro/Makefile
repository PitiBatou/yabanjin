# Changed for Yabanjin in 2026; the git history records each change and its date.
DEBUG = 0
DEBUG_ASAN = 0
DEBUG_UBSAN = 0
DEBUG_TSAN = 0
HAVE_SSE = 1
FASTMATH = 0
DYNAREC = 0
HAVE_THREADS = 1
USE_RGB_565 = 1
HAVE_UWP = 0
HAVE_SYS_PARAM_H = 1
HAVE_FSEEKO = 0
ARCH_IS_LINUX = 0
ARCH_IS_WINDOWS = 0
# compression libraries
ENABLE_ZLIB = 1
ENABLE_CHD = 1

SPACE :=
SPACE := $(SPACE) $(SPACE)
BACKSLASH :=
BACKSLASH := \$(BACKSLASH)
filter_out1 = $(filter-out $(firstword $1),$1)
filter_out2 = $(call filter_out1,$(call filter_out1,$1))

ifeq ($(platform),)
	platform = unix
	ifeq ($(shell uname -a),)
		platform = win
	else ifneq ($(findstring MINGW,$(shell uname -a)),)
		platform = win
	endif
endif

# system platform
system_platform = unix
ifeq ($(shell uname -a),)
	EXE_EXT = .exe
	system_platform = win
else ifneq ($(findstring MINGW,$(shell uname -a)),)
	system_platform = win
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
	#DYNAREC = 2
	ifneq (,$(findstring Haiku,$(shell uname -s)))
		LDFLAGS += -lroot
	else
		FLAGS += -pthread
		LDFLAGS += -pthread
		ARCH_IS_LINUX = 1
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
			HAVE_NEON = 1
		endif
		ifneq (,$(findstring softfloat,$(platform)))
			FLAGS += -mfloat-abi=softfp
		else ifneq (,$(findstring hardfloat,$(platform)))
			FLAGS += -mfloat-abi=hard
		endif
		HAVE_SSE = 0
		FLAGS += -DARM
	endif

	# aarch64 (the compiler's target, so a cross build counts too): the ARM64 SH-2 recompiler
	ifneq ($(findstring aarch64,$(shell $(CC) -dumpmachine)),)
		HAVE_SSE = 0
		FLAGS += -DARM
		DYNAREC = 4
	endif

	# riscv64
	ifneq ($(findstring riscv64,$(shell uname -a)),)
		HAVE_SSE = 0
	endif
	
	# loong64
	ifneq ($(findstring loongarch64,$(shell uname -m)),)
		HAVE_SSE = 0
	endif

# The Anbernic RG ARC-S (Rockchip RK3566, four Cortex-A55), built with RikuGame's Buildroot
# toolchain (CC=... on the command line), its code tuned for the A55 (NOTES.md, Build flags).
else ifeq ($(platform), arcs)
	TARGET := $(TARGET_NAME)_libretro.so
	fpic := -fPIC
	SHARED := -shared -Wl,--no-undefined -Wl,--version-script=link.T
	CC = aarch64-buildroot-linux-gnu-gcc
	CXX = aarch64-buildroot-linux-gnu-g++
	CC_AS = aarch64-buildroot-linux-gnu-gcc
	AR = aarch64-buildroot-linux-gnu-ar
	FLAGS += -pthread -fomit-frame-pointer
	FLAGS += -mcpu=cortex-a55
	LDFLAGS += -pthread
	HAVE_SSE = 0
	DYNAREC = 4
	ARCH_IS_LINUX = 1

# Windows
else
	TARGET := $(TARGET_NAME)_libretro.dll
	CC ?= gcc
	CXX ?= g++
	SHARED := -shared -Wl,--no-undefined -Wl,--version-script=link.T
	LDFLAGS += -static-libgcc -static-libstdc++ -lwinmm
	HAVE_FSEEKO = 1
	ARCH_IS_WINDOWS = 1
	#DYNAREC = 2

endif

include Makefile.common

ifeq ($(HAVE_SYS_PARAM_H), 1)
	FLAGS += -DHAVE_SYS_PARAM_H
endif

ifeq ($(HAVE_FSEEKO), 1)
	FLAGS += -DHAVE_FSEEKO
endif

OBJECTS_ASM := $(OBJECTS_S:.s=.s.o)
OBJECTS += $(OBJECTS_C) $(OBJECTS_CXX) $(OBJECTS_ASM)

LDFLAGS += $(fpic) $(SHARED)
FLAGS += $(fpic)

INCFLAGS := $(foreach dir,$(INCLUDE_DIRS),-I$(dir))

WARNINGS :=
FLAGS += $(INCFLAGS) $(ENDIANNESS_DEFINES) -DSIZEOF_DOUBLE=8 $(WARNINGS)

CXXFLAGS += $(FLAGS)
CFLAGS += $(FLAGS)

CFLAGS += -std=gnu99

CXXFLAGS += -std=gnu++99

OBJOUT   = -o
LINKOUT  = -o 

LD = $(CXX)

ifeq ($(DEBUG_ASAN), 1)
	DEBUG = 1
	DEBUG_UBSAN = 0
	FLAGS += -lasan -fsanitize=address
	LDFLAGS += -lasan -fsanitize=address
endif

ifeq ($(DEBUG_UBSAN), 1)
	DEBUG = 1
	FLAGS += -lubsan -fsanitize=undefined
	LDFLAGS += -lubsan -fsanitize=undefined
endif

ifeq ($(DEBUG_TSAN), 1)
	DEBUG = 1
	FLAGS += -ltsan -fsanitize=thread
	LDFLAGS += -ltsan -fsanitize=thread
endif

ifeq ($(FASTMATH), 1)
	FLAGS += -ffast-math
endif

ifeq ($(HAVE_SSE),1)
	FLAGS += -mfpmath=sse
endif

# The memory helpers (memory.h: T1/T2/T3 reads and writes) read byte buffers as
# 16- and 32-bit words; without this, -O3 and LTO may assume they can't alias
FLAGS += -fno-strict-aliasing

ifeq ($(DEBUG), 1)
	CFLAGS += -O0 -g -DDEBUG
	CXXFLAGS += -O0 -g -DDEBUG
else
	CFLAGS += -O3 -DNDEBUG
	CXXFLAGS += -O3 -DNDEBUG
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
	CXXFLAGS += -fprofile-generate=$(PGO_DIR) -fprofile-update=atomic
	LDFLAGS += -fprofile-generate=$(PGO_DIR)
else ifeq ($(PGO),use)
	CFLAGS += -fprofile-use=$(PGO_DIR) -fprofile-correction -fno-unroll-loops -fno-peel-loops
	CXXFLAGS += -fprofile-use=$(PGO_DIR) -fprofile-correction -fno-unroll-loops -fno-peel-loops
endif
ifeq ($(LTO),1)
	CFLAGS += -flto
	CXXFLAGS += -flto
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
	$(LD) $(LDFLAGS) $(LINKOUT)$@ $(OBJECTS) $(LIBS)
endif

%.S.o: %.S
	$(CC_AS) $(CFLAGS) -c $^ -o $@

%.s.o: %.s
	$(CC_AS) $(CFLAGS) -c $^ -o $@

%.cpp.o: %.cpp
	$(CXX) -c $(OBJOUT)$@ $< $(CXXFLAGS)

%.c.o: %.c
	$(CC) -c $(OBJOUT)$@ $< $(CFLAGS)

# sh2_dynarec.c includes its backend (assem_*.c and assem_*.h)
$(SOURCE_DIR)/sh2_dynarec/sh2_dynarec.c.o: $(wildcard $(SOURCE_DIR)/sh2_dynarec/assem_*.c $(SOURCE_DIR)/sh2_dynarec/assem_*.h)

clean:
	rm -f $(TARGET) $(OBJECTS) $(SOURCE_DIR)/musashi/$(M68KMAKE_EXE)

.PHONY: clean
