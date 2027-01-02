# AIM — Amiga Image Manipulator Makefile
# Supports:
#   make test         -> Build & run native Linux unit + Int/FPU parity tests
#   make linux        -> Build native Linux SDL2 interactive preview
#   make amiga        -> Cross-compile AmigaOS 3 RTG binary via Podman/Docker (m68k-amigaos-gcc)
#   make test-amiga   -> Run m68k AmigaOS self-test under vamos (both 68020 no-FPU and 68020+FPU!)

CONTAINER_RUNTIME ?= podman
AMIGA_IMAGE       ?= docker.io/amigadev/crosstools:m68k-amigaos

CC       := gcc
CFLAGS   := -std=c99 -O2 -Wall -Wextra -Iinclude
SDL_CFLAGS := $(shell pkg-config --cflags sdl2 2>/dev/null)
SDL_LIBS   := $(shell pkg-config --libs sdl2 2>/dev/null)

CORE_INT_SRCS := \
	src/core/aim_math_int.c \
	src/core/aim_math_dispatch.c \
	src/core/aim_layer.c \
	src/core/aim_document.c \
	src/core/aim_tools.c \
	src/core/aim_text.c \
	src/core/aim_filters.c \
	src/core/aim_transform.c \
	src/core/aim_jpeg.c \
	src/core/aim_png.c \
	src/core/aim_ham.c \
	src/core/aim_palette.c \
	src/core/aim_formats.c \
	src/core/aim_icon.c \
	src/core/aim_io.c \
	src/core/aim_widgets.c \
	src/core/aim_ui_state.c \
	src/core/aim_script.c

CORE_FPU_SRC := src/core/aim_math_fpu.c

AMIGA_UI_SRCS := \
	src/amiga/main_amiga.c \
	src/amiga/amiga_screen.c \
	src/amiga/amiga_dropdown.c \
	src/amiga/amiga_colorwheel.c \
	src/amiga/amiga_canvas.c \
	src/amiga/amiga_panels.c \
	src/amiga/amiga_menus.c \
	src/amiga/amiga_dialogs.c \
	src/amiga/amiga_datatypes.c \
	src/amiga/amiga_text.c \
	src/amiga/amiga_arexx.c \
	src/amiga/amiga_clipboard.c \
	src/amiga/amiga_locale.c \
	src/amiga/amiga_studio.c

BUILD_LINUX := build/linux
BUILD_AMIGA := build/amiga

.PHONY: all test linux run-linux amiga amiga-inner test-amiga package clean

all: test linux

$(BUILD_LINUX):
	mkdir -p $(BUILD_LINUX)

test: $(BUILD_LINUX)
	$(CC) $(CFLAGS) $(CORE_INT_SRCS) $(CORE_FPU_SRC) tests/test_core.c -o $(BUILD_LINUX)/test_core
	./$(BUILD_LINUX)/test_core

linux: $(BUILD_LINUX)
	$(CC) $(CFLAGS) $(SDL_CFLAGS) $(CORE_INT_SRCS) $(CORE_FPU_SRC) src/linux/main_linux.c -o $(BUILD_LINUX)/aim_linux $(SDL_LIBS)

run-linux: linux
	./$(BUILD_LINUX)/aim_linux

# Cross-compile inside the amigadev/crosstools:m68k-amigaos container
amiga:
	$(CONTAINER_RUNTIME) run --rm -v "$(CURDIR):/work:Z" -w /work $(AMIGA_IMAGE) make amiga-inner

# Executed inside the m68k-amigaos container:
# - Compiled with -m68020-60 so the single binary runs cleanly on 68020/030/040/060
#   with ZERO 68040/060 FPSP (fmovecr/fintrz/transcendental) or 68060 ISP (64-bit mul/div) traps!
# - Non-FPU translation units compiled with -msoft-float (zero FPU opcodes!)
# - ONLY aim_math_fpu.c compiled with -m68881 (hardware FPU opcodes!)
AMIGA_CC         := m68k-amigaos-gcc
AMIGA_COMMON     := -std=c99 -O2 -Wall -Wextra -noixemul -Iinclude
AMIGA_INT_FLAGS  := $(AMIGA_COMMON) -m68020-60 -msoft-float
AMIGA_FPU_FLAGS  := $(AMIGA_COMMON) -m68020-60 -m68881

AMIGA_CORE_OBJS := $(patsubst %.c,$(BUILD_AMIGA)/%.o,$(CORE_INT_SRCS)) $(BUILD_AMIGA)/src/core/aim_math_m68k.o
AMIGA_FPU_OBJ   := $(BUILD_AMIGA)/src/core/aim_math_fpu.o
AMIGA_UI_OBJS   := $(patsubst %.c,$(BUILD_AMIGA)/%.o,$(AMIGA_UI_SRCS))
AMIGA_TEST_OBJ  := $(BUILD_AMIGA)/tests/bench_amiga.o
ALL_HDRS        := $(wildcard include/*.h src/amiga/*.h)

$(BUILD_AMIGA)/%.o: %.c $(ALL_HDRS)
	@mkdir -p $(dir $@)
	$(AMIGA_CC) $(AMIGA_INT_FLAGS) -c $< -o $@

$(BUILD_AMIGA)/src/core/aim_math_m68k.o: src/core/aim_math_m68k.S
	@mkdir -p $(dir $@)
	$(AMIGA_CC) -m68020-60 -msoft-float -c $< -o $@

$(AMIGA_FPU_OBJ): $(CORE_FPU_SRC) $(ALL_HDRS)
	@mkdir -p $(dir $@)
	$(AMIGA_CC) $(AMIGA_FPU_FLAGS) -c $< -o $@

amiga-inner: $(AMIGA_CORE_OBJS) $(AMIGA_FPU_OBJ) $(AMIGA_UI_OBJS) $(AMIGA_TEST_OBJ)
	$(AMIGA_CC) -m68020-60 -msoft-float -noixemul -Wl,-u,___stkinit $(AMIGA_CORE_OBJS) $(AMIGA_FPU_OBJ) $(AMIGA_UI_OBJS) -o $(BUILD_AMIGA)/AIM
	$(AMIGA_CC) -m68020-60 -msoft-float -noixemul $(AMIGA_CORE_OBJS) $(AMIGA_FPU_OBJ) $(AMIGA_TEST_OBJ) -o $(BUILD_AMIGA)/AIM_Test
	@echo "Built $(BUILD_AMIGA)/AIM and $(BUILD_AMIGA)/AIM_Test"

test-amiga: amiga
	$(CONTAINER_RUNTIME) run --rm -v "$(CURDIR):/work:Z" -w /work $(AMIGA_IMAGE) sh -c "\
		echo '--- Verifying FPU opcode isolation & 040/060 trap-free codegen via objdump ---' && \
		for obj in build/amiga/src/core/*.o build/amiga/src/amiga/*.o; do \
			if [ \"\$$obj\" != \"build/amiga/src/core/aim_math_fpu.o\" ]; then \
				if m68k-amigaos-objdump -d \"\$$obj\" | grep -Eq '\tf(add|sub|mul|div|sqrt|move)'; then \
					echo \"FAIL: FPU opcode leaked into \$$obj\"; exit 1; \
				fi; \
			fi; \
			if m68k-amigaos-objdump -d \"\$$obj\" | grep -Eq '\t(mul[su]l|div[su]l)[[:space:]].*:[d%]'; then \
				echo \"FAIL: 68060 64-bit ISP trap opcode found in \$$obj\"; exit 1; \
			fi; \
		done && \
		if m68k-amigaos-objdump -d build/amiga/src/core/aim_math_fpu.o | grep -Eq '\t(fmovecr|fintrz|fsin|fcos|ftan|fatan|fetox|flog)'; then \
			echo 'FAIL: 68040/060 FPSP trap opcode found in aim_math_fpu.o'; exit 1; \
		fi && \
		echo 'OK: All objects have ZERO FPU leaks, ZERO 040/060 FPSP traps, and ZERO 060 64-bit ISP traps!' && \
		echo 'Sample hardware FPU opcodes in aim_math_fpu.o:' && \
		m68k-amigaos-objdump -d build/amiga/src/core/aim_math_fpu.o | grep -E '[[:space:]]f(add|sub|mul|div|sqrt|move)' | head -n 5 && \
		echo '--- Running m68k binary under vamos (68020, NO FPU) ---' && \
		vamos -C 68020 -m 8192 build/amiga/AIM_Test && \
		echo '--- Running m68k binary under vamos (68040, WITH FPU) ---' && \
		vamos -C 68040 -m 8192 build/amiga/AIM_Test"

package: amiga
	rm -rf dist/stage dist/AIM.lha dist/AIM.readme
	mkdir -p dist/stage/AIM/Samples
	cp build/amiga/AIM build/amiga/AIM_Test dist/stage/AIM/
	cp docs/AIM.guide docs/AIM.readme docs/AIM.cd LICENSE dist/stage/AIM/
	cp docs/AIM.readme dist/AIM.readme
	cp img/*.aim img/*.psd img/*.tga img/*.jpg Samples/*.rexx dist/stage/AIM/Samples/
	python3 scripts/make_amiga_icon.py img/aimLogo.tga dist/stage
	$(CONTAINER_RUNTIME) run --rm -v "$(CURDIR):/work:Z" -w /work/dist/stage $(AMIGA_IMAGE) sh -c "lha ao5 /work/dist/AIM.lha AIM.info AIM && lha t /work/dist/AIM.lha"
	@ls -lh dist/AIM.lha dist/AIM.readme dist/stage/AIM/AIM.info

clean:
	rm -rf build dist
