# pi-visualizer build
#
#   make          default for this machine (Mac: dev build, Linux: Pi build)
#   make mac      Mac dev build      -> build/vis-mac   (never installed on the Pi)
#   make pi       Pi build           -> build/vis
#   make test     unit tests (portable, no GPU or audio needed)
#   make check-pi compile-check the Pi-only code against Linux arm64 headers (Mac)
#   make clean

UNAME := $(shell uname -s)

CC      ?= cc
CFLAGS  ?= -O2 -g
WARN    := -Wall -Wextra -Wshadow -Wno-unused-parameter
INC     := -Isrc -Ibuild/gen -Ithird_party/kissfft -Ithird_party/cjson -Ithird_party/civetweb \
           -Ithird_party/stb -Ithird_party/minimp4 -Ithird_party/font8x8
BASE    := -std=gnu11 -MMD -MP $(INC)
LDLIBS  += -lm -lpthread

# Shared by every build. No platform headers allowed in these.
CORE_SRC := src/audio/ring.c src/audio/dsp.c src/audio/analyzer.c \
            src/config/config.c src/config/schema.c src/render/palette.c \
            src/media/library.c src/media/loader.c src/media/mp4probe.c \
            src/web/access.c src/web/web.c
RENDER_SRC := src/render/shader.c src/render/renderer.c src/render/ribbon.c src/render/effects.c \
              src/modes/modes.c src/modes/basic.c src/modes/extra.c src/modes/media_fx.c \
              src/main.c
# Third-party code, compiled without our warning flags.
EXT_SRC := third_party/kissfft/kiss_fft.c third_party/kissfft/kiss_fftr.c \
           third_party/cjson/cJSON.c third_party/civetweb/civetweb.c src/media/third_party_impl.c
CIVET_DEFS := -DNO_SSL -DNO_CGI -DNO_FILES -DUSE_WEBSOCKET -DNO_CACHING

MAC_SRC := src/platform/mac/plat_mac.c src/platform/mac/audio_mac.c src/platform/mac/video_ffmpeg.c
MAC_EXT := src/platform/mac/miniaudio_impl.c
PI_SRC  := src/platform/pi/plat_pi.c src/platform/pi/audio_pi.c src/platform/pi/video_v4l2.c

SHADERS := $(sort $(wildcard shaders/*.glsl))
WEBFILES := $(sort $(wildcard web/*))
GEN := build/gen/shaders.h build/gen/webassets.h

obj = $(patsubst %.c,build/obj/$(1)/%.o,$(2))

ifeq ($(UNAME),Darwin)
default: mac
else
default: pi
endif

# ---- generated headers --------------------------------------------------------
build/gen/shaders.h: $(SHADERS) tools/embed.sh
	@mkdir -p $(dir $@)
	sh tools/embed.sh $@ shader $(SHADERS)
build/gen/webassets.h: $(WEBFILES) tools/embed.sh
	@mkdir -p $(dir $@)
	sh tools/embed.sh $@ web $(WEBFILES)

# ---- Mac dev build ------------------------------------------------------------
GLFW_PREFIX := $(shell brew --prefix glfw 2>/dev/null)
MAC_FLAGS   := $(CFLAGS) $(BASE) -I$(GLFW_PREFIX)/include -Ithird_party/miniaudio
MAC_LDFLAGS := -L$(GLFW_PREFIX)/lib -lglfw -framework OpenGL -framework CoreAudio \
               -framework AudioToolbox -framework CoreFoundation
MAC_OBJ := $(call obj,mac,$(CORE_SRC) $(RENDER_SRC) $(MAC_SRC)) $(call obj,macx,$(EXT_SRC) $(MAC_EXT))

mac: build/vis-mac
build/vis-mac: $(MAC_OBJ)
	$(CC) -o $@ $^ $(MAC_LDFLAGS) $(LDLIBS)

build/obj/mac/%.o: %.c | $(GEN)
	@mkdir -p $(dir $@)
	$(CC) $(MAC_FLAGS) $(WARN) -c $< -o $@
build/obj/macx/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(MAC_FLAGS) $(CIVET_DEFS) -w -c $< -o $@

# ---- Pi build -----------------------------------------------------------------
PI_PKGS  := libdrm gbm egl glesv2 alsa
PI_FLAGS := $(CFLAGS) $(BASE) $(shell pkg-config --cflags $(PI_PKGS) 2>/dev/null)
PI_LIBS  := $(shell pkg-config --libs $(PI_PKGS) 2>/dev/null)
PI_OBJ := $(call obj,pi,$(CORE_SRC) $(RENDER_SRC) $(PI_SRC)) $(call obj,pix,$(EXT_SRC))

pi: build/vis
build/vis: $(PI_OBJ)
	$(CC) -o $@ $^ $(PI_LIBS) $(LDLIBS) -ldl

build/obj/pi/%.o: %.c | $(GEN)
	@mkdir -p $(dir $@)
	$(CC) $(PI_FLAGS) $(WARN) -c $< -o $@
build/obj/pix/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(PI_FLAGS) $(CIVET_DEFS) -w -c $< -o $@

# ---- Pi compile check from the Mac ---------------------------------------------
# Syntax-checks the Pi-only sources (and everything shared) against Debian arm64
# headers in build/sysroot, fetched by tools/fetch-sysroot.sh. No linking.
SYSROOT := build/sysroot
check-pi: $(GEN)
	@test -d $(SYSROOT)/usr/include || sh tools/fetch-sysroot.sh $(SYSROOT)
	@for f in $(CORE_SRC) $(RENDER_SRC) $(PI_SRC); do \
		echo "check $$f"; \
		clang --target=aarch64-linux-gnu --sysroot=$(SYSROOT) -fsyntax-only $(filter-out -MMD -MP,$(BASE)) $(WARN) \
			-isystem $(SYSROOT)/usr/include/aarch64-linux-gnu -isystem $(SYSROOT)/usr/include/libdrm \
			-D__linux__ $$f || exit 1; \
	done
	@echo "Pi sources compile cleanly against arm64 Linux headers."

# ---- tests --------------------------------------------------------------------
TEST_FLAGS := $(CFLAGS) $(BASE) $(WARN)
build/obj/test/%.o: %.c | $(GEN)
	@mkdir -p $(dir $@)
	$(CC) $(TEST_FLAGS) -c $< -o $@
build/obj/testx/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(BASE) -w -c $< -o $@

KISS_T := $(call obj,testx,third_party/kissfft/kiss_fft.c third_party/kissfft/kiss_fftr.c)
CJSON_T := $(call obj,testx,third_party/cjson/cJSON.c)
build/test_ring: $(call obj,test,tests/test_ring.c src/audio/ring.c)
	$(CC) -o $@ $^ $(LDLIBS)
build/test_dsp: $(call obj,test,tests/test_dsp.c src/audio/dsp.c) $(KISS_T)
	$(CC) -o $@ $^ $(LDLIBS)
build/test_config: $(call obj,test,tests/test_config.c src/config/config.c src/config/schema.c \
                   src/render/palette.c src/audio/dsp.c) $(KISS_T) $(CJSON_T)
	$(CC) -o $@ $^ $(LDLIBS)
build/test_access: $(call obj,test,tests/test_access.c src/web/access.c)
	$(CC) -o $@ $^ $(LDLIBS)
build/test_media: $(call obj,test,tests/test_media.c src/media/library.c src/media/mp4probe.c \
                  src/config/config.c src/config/schema.c src/render/palette.c src/audio/dsp.c) \
                  $(KISS_T) $(CJSON_T) $(call obj,testx,src/media/third_party_impl.c)
	$(CC) -o $@ $^ $(LDLIBS)

CIVET_T := $(call obj,testcw,third_party/civetweb/civetweb.c)
build/obj/testcw/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(BASE) $(CIVET_DEFS) -w -c $< -o $@
build/test_web: $(call obj,test,tests/test_web.c src/web/web.c src/web/access.c src/media/library.c \
                src/media/mp4probe.c src/config/config.c src/config/schema.c src/render/palette.c \
                src/audio/dsp.c src/audio/analyzer.c src/audio/ring.c) \
                $(KISS_T) $(CJSON_T) $(CIVET_T) $(call obj,testx,src/media/third_party_impl.c)
	$(CC) -o $@ $^ $(LDLIBS) -ldl

TESTS := build/test_ring build/test_dsp build/test_config build/test_access build/test_media build/test_web
test: $(TESTS)
	@for t in $(TESTS); do echo "== $$t"; ./$$t || exit 1; done

# ---- tools --------------------------------------------------------------------
build/gen_test_audio: tools/gen_test_audio.c
	@mkdir -p build
	$(CC) -O2 -Wall -o $@ $< -lm

# 30 s synthetic track covering the whole spectrum, for `build/vis-mac --file`.
build/test-track.wav: build/gen_test_audio
	./build/gen_test_audio $@ 30

test-audio: build/test-track.wav

clean:
	rm -rf build/obj build/gen build/vis build/vis-mac build/test_* build/gen_test_audio

.PHONY: default mac pi test test-audio check-pi clean
-include $(shell find build/obj -name '*.d' 2>/dev/null)
