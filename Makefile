# pi-visualizer build
#
#   make          default for this machine (Mac: dev build, Linux: Pi build)
#   make mac      Mac dev build      -> build/vis-mac   (never installed on the Pi)
#   make pi       Pi build           -> build/vis       (milestone 3+)
#   make test     unit tests (portable, no GPU or audio needed)
#   make clean

UNAME := $(shell uname -s)

CC      ?= cc
CFLAGS  ?= -O2 -g
CFLAGS  += -std=gnu11 -Wall -Wextra -Wshadow -Wno-unused-parameter -MMD -MP \
           -Isrc -Ibuild/gen -Ithird_party/kissfft
LDLIBS  += -lm -lpthread

# Shared by every build: no platform headers allowed in these.
CORE_SRC := src/audio/ring.c src/audio/dsp.c src/audio/analyzer.c \
            third_party/kissfft/kiss_fft.c third_party/kissfft/kiss_fftr.c
RENDER_SRC := src/render/shader.c src/render/palette.c src/render/testpattern.c src/main.c

MAC_SRC := src/platform/mac/plat_mac.c src/platform/mac/audio_mac.c \
           src/platform/mac/miniaudio_impl.c

SHADERS := $(sort $(wildcard shaders/*.glsl))
SHADERS_H := build/gen/shaders.h

obj = $(patsubst %.c,build/obj/$(1)/%.o,$(2))

ifeq ($(UNAME),Darwin)
default: mac
else
default: pi
endif

# ---- generated shader header -------------------------------------------------
$(SHADERS_H): $(SHADERS) tools/embed.sh
	@mkdir -p $(dir $@)
	sh tools/embed.sh $@ $(SHADERS)

# ---- Mac dev build -----------------------------------------------------------
GLFW_PREFIX := $(shell brew --prefix glfw 2>/dev/null)
MAC_CFLAGS  := $(CFLAGS) -I$(GLFW_PREFIX)/include -Ithird_party/miniaudio
MAC_LDFLAGS := -L$(GLFW_PREFIX)/lib -lglfw -framework OpenGL -framework CoreAudio \
               -framework AudioToolbox -framework CoreFoundation
MAC_OBJ := $(call obj,mac,$(CORE_SRC) $(RENDER_SRC) $(MAC_SRC))

mac: build/vis-mac
build/vis-mac: $(MAC_OBJ)
	$(CC) -o $@ $^ $(MAC_LDFLAGS) $(LDLIBS)

build/obj/mac/%.o: %.c | $(SHADERS_H)
	@mkdir -p $(dir $@)
	$(CC) $(MAC_CFLAGS) -c $< -o $@

# miniaudio is third-party: build it without our warning flags.
build/obj/mac/src/platform/mac/miniaudio_impl.o: src/platform/mac/miniaudio_impl.c
	@mkdir -p $(dir $@)
	$(CC) -O2 -g -Ithird_party/miniaudio -w -c $< -o $@

# ---- Pi build ----------------------------------------------------------------
pi:
	@echo "The Pi backend (KMS/GBM/EGL + ALSA) arrives in milestone 3. Try 'make test'."
	@false

# ---- tests -------------------------------------------------------------------
TEST_OBJ := $(call obj,test,src/audio/ring.c src/audio/dsp.c \
            third_party/kissfft/kiss_fft.c third_party/kissfft/kiss_fftr.c)

build/obj/test/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

build/test_dsp: build/obj/test/tests/test_dsp.o $(TEST_OBJ)
	$(CC) -o $@ $^ $(LDLIBS)
build/test_ring: build/obj/test/tests/test_ring.o build/obj/test/src/audio/ring.o
	$(CC) -o $@ $^ $(LDLIBS)

test: build/test_ring build/test_dsp
	./build/test_ring
	./build/test_dsp

# ---- tools -------------------------------------------------------------------
build/gen_test_audio: tools/gen_test_audio.c
	@mkdir -p build
	$(CC) -O2 -Wall -o $@ $< -lm

# 30 s synthetic track covering the whole spectrum, for `build/vis-mac --file`.
build/test-track.wav: build/gen_test_audio
	./build/gen_test_audio $@ 30

test-audio: build/test-track.wav

clean:
	rm -rf build

.PHONY: default mac pi test test-audio clean
-include $(shell find build/obj -name '*.d' 2>/dev/null)
