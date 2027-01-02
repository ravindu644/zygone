# Zygone build system
# Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

OUT := output
comma := ,
NPROC := $(shell nproc 2>/dev/null || echo 4)
# scripts/setup-debian.sh puts the SDK in /opt/android-sdk
ANDROID_HOME ?= $(firstword $(wildcard $(HOME)/Android/Sdk /opt/android-sdk))
NDK ?= $(lastword $(sort $(wildcard $(ANDROID_HOME)/ndk/*)))
NDK_BIN := $(NDK)/toolchains/llvm/prebuilt/linux-x86_64/bin
MUSL_CC ?= $(firstword $(shell command -v aarch64-linux-musl-gcc) $(HOME)/toolchains/aarch64-linux-musl-cross/bin/aarch64-linux-musl-gcc)
MUSL_CC32 ?= $(firstword $(shell command -v arm-linux-musleabihf-gcc) $(HOME)/toolchains/arm-linux-musleabihf-cross/bin/arm-linux-musleabihf-gcc)
# ZG_VERSION in zygone.h is the one place the version lives; `make bump` rewrites it
VERSION := $(shell sed -n 's/^\#define ZG_VERSION "\(.*\)"/\1/p' src/include/zygone.h)

# The commit the build came from, for `zygone help`, as Droidspaces has it. A fixed length, because
# git's default grows with the object count.
GIT_REV := $(or $(shell git rev-parse --short=12 HEAD 2>/dev/null),unknown)
# The help's "Built on" is __DATE__ and __TIME__, which the compilers take from SOURCE_DATE_EPOCH, in
# UTC, when it is set. With the commit's time, one commit in one folder always gives the same file. In
# another folder only the build ID differs, which hashes the folder's name.
SOURCE_DATE_EPOCH ?= $(shell git log -1 --format=%ct 2>/dev/null)
ifneq ($(SOURCE_DATE_EPOCH),)
  export SOURCE_DATE_EPOCH
endif

WARN := -Wall -Wextra -Werror
CFLAGS ?= -O2 -g

# Where each part runs. host: this machine, for the tests. static64: the zygone program, on the
# phone. static32: the same for a phone whose kernel is 32-bit ARM.
# android64 and android32: the library app_process loads.
PLATFORMS := host static64 static32 android64 android32
CC_host := cc
CC_static64 := $(MUSL_CC)
CC_static32 := $(MUSL_CC32)
# API 29 is Android 10. A call that came later then fails to build here, and not to load there.
CC_android64 := $(NDK_BIN)/aarch64-linux-android29-clang
CC_android32 := $(NDK_BIN)/armv7a-linux-androideabi29-clang
TRIPLET_static64 := aarch64-linux-musl
TRIPLET_static32 := arm-linux-musleabihf
TRIPLET_android64 := aarch64-linux-android
TRIPLET_android32 := armv7a-linux-androideabi
AR_host := ar
AR_static64 := $(patsubst %gcc,%ar,$(MUSL_CC))
AR_static32 := $(patsubst %gcc,%ar,$(MUSL_CC32))
AR_android64 := $(NDK_BIN)/llvm-ar
AR_android32 := $(NDK_BIN)/llvm-ar
PIC_android64 := -fPIC
PIC_android32 := -fPIC
FLAGS_android64 = $(PIC_android64)
FLAGS_android32 = $(PIC_android32)
# What payload.c packs in
FLAGS_static64 = -DZG_JAR='"$(OUT)/zygone.jar"' -DZG_LIB64='"$(OUT)/android64/libzygone.so"' \
	-DZG_LIB32='"$(OUT)/android32/libzygone.so"' -DZG_VIRGL64='"$(OUT)/android64/virgl-server"' \
	-DZG_VIRGL32='"$(OUT)/android32/virgl-server"' \
	-DZG_SENSORS64='"$(OUT)/android64/sensors.so"' -DZG_SENSORS32='"$(OUT)/android32/sensors.so"'
# Both libraries here too: a 64-bit kernel runs this program as well, under a 64-bit Android
FLAGS_static32 = $(FLAGS_static64)

WAYLAND := external/wayland
WAYLAND_VERSION := $(shell sed -n "s/^\tversion: '\(.*\)',/\1/p" $(WAYLAND)/meson.build)
GEN := $(OUT)/gen
XDG_SHELL := external/wayland-protocols/stable/xdg-shell/xdg-shell.xml
DMABUF := external/wayland-protocols/stable/linux-dmabuf/linux-dmabuf-v1.xml
PRESENTATION := external/wayland-protocols/stable/presentation-time/presentation-time.xml
VIEWPORTER := external/wayland-protocols/stable/viewporter/viewporter.xml
FRACTIONAL := external/wayland-protocols/staging/fractional-scale/fractional-scale-v1.xml
SINGLE_PIXEL := external/wayland-protocols/staging/single-pixel-buffer/single-pixel-buffer-v1.xml
CONSTRAINTS := external/wayland-protocols/unstable/pointer-constraints/pointer-constraints-unstable-v1.xml
GESTURES := external/wayland-protocols/unstable/pointer-gestures/pointer-gestures-unstable-v1.xml
WAYLAND_XML := $(WAYLAND)/protocol/wayland.xml
GENERATED := $(addprefix $(GEN)/,config.h wayland-version.h wayland-protocol.c wayland-client-protocol.h \
	wayland-server-protocol.h xdg-shell-protocol.c xdg-shell-client-protocol.h xdg-shell-server-protocol.h \
	linux-dmabuf-protocol.c linux-dmabuf-client-protocol.h linux-dmabuf-server-protocol.h \
	presentation-time-protocol.c presentation-time-client-protocol.h presentation-time-server-protocol.h \
	viewporter-protocol.c viewporter-client-protocol.h viewporter-server-protocol.h \
	fractional-scale-v1-protocol.c fractional-scale-v1-client-protocol.h fractional-scale-v1-server-protocol.h \
	single-pixel-buffer-v1-protocol.c single-pixel-buffer-v1-client-protocol.h single-pixel-buffer-v1-server-protocol.h \
	pointer-constraints-unstable-v1-protocol.c pointer-constraints-unstable-v1-client-protocol.h \
	pointer-constraints-unstable-v1-server-protocol.h pointer-gestures-unstable-v1-protocol.c \
	pointer-gestures-unstable-v1-client-protocol.h pointer-gestures-unstable-v1-server-protocol.h)

SERVER_SRCS := $(addprefix src/server/,server.c surface.c shell.c seat.c pointer.c touchpad.c keyboard.c output.c dmabuf.c kgsl.c direct.c presentation.c viewporter.c fractional.c single_pixel.c constraints.c gestures.c data.c settings.c draw.c menu.c menu_page.c osk.c render.c ring.c) src/clawd/splash.c
SERVER_LIB := $(addprefix $(WAYLAND)/src/,wayland-server.c event-loop.c connection.c \
	wayland-os.c wayland-util.c) $(GEN)/wayland-shm.c $(GEN)/wayland-protocol.c $(GEN)/xdg-shell-protocol.c $(GEN)/linux-dmabuf-protocol.c $(GEN)/presentation-time-protocol.c \
	$(GEN)/viewporter-protocol.c $(GEN)/fractional-scale-v1-protocol.c $(GEN)/single-pixel-buffer-v1-protocol.c $(GEN)/pointer-constraints-unstable-v1-protocol.c \
	$(GEN)/pointer-gestures-unstable-v1-protocol.c
CLIENT_LIB := $(addprefix $(WAYLAND)/src/,wayland-client.c connection.c wayland-os.c wayland-util.c) \
	$(GEN)/wayland-protocol.c $(GEN)/xdg-shell-protocol.c $(GEN)/linux-dmabuf-protocol.c $(GEN)/presentation-time-protocol.c \
	$(GEN)/viewporter-protocol.c $(GEN)/fractional-scale-v1-protocol.c $(GEN)/single-pixel-buffer-v1-protocol.c $(GEN)/pointer-constraints-unstable-v1-protocol.c \
	$(GEN)/pointer-gestures-unstable-v1-protocol.c

.PHONY: all help check check-asan clean format bump
all: zygone

# What a failed command wrote is not a target: the next make would go on with half a file.
.DELETE_ON_ERROR:

help:
	@echo "Zygone v$(VERSION)"
	@echo "make          build output/zygone, the one file for the phone"
	@echo "make armhf    build output/zygone-armhf, for a phone with a 32-bit ARM kernel"
	@echo "make app      build the companion app, output/zygone-app-v$(VERSION)-COMMIT.apk"
	@echo "make module        both, as a Magisk/KernelSU zip, output/zygone-v$(VERSION)-COMMIT.zip"
	@echo "make host     build the tests for this machine"
	@echo "make check    build and run the tests"
	@echo "make check-asan   the same with the sanitizers"
	@echo "make format   clang-format over our sources"
	@echo "make bump NEW=x.y.z   set the version (zygone.h)"
	@echo "make clean"

# Generated sources

# Only pattern rules ask for them, so make would take the headers for its own leftovers, delete them at
# the end, and build everything again the next time.
.SECONDARY: $(GENERATED)

$(GEN)/config.h: src/include/wayland_config.h | $(GEN)/up
	cp $< $@
$(GEN)/wayland-version.h: $(WAYLAND)/src/wayland-version.h.in $(WAYLAND)/meson.build | $(GEN)/up
	sed -e 's/@WAYLAND_VERSION@/$(WAYLAND_VERSION)/' \
		-e 's/@WAYLAND_VERSION_MAJOR@/$(word 1,$(subst ., ,$(WAYLAND_VERSION)))/' \
		-e 's/@WAYLAND_VERSION_MINOR@/$(word 2,$(subst ., ,$(WAYLAND_VERSION)))/' \
		-e 's/@WAYLAND_VERSION_MICRO@/$(word 3,$(subst ., ,$(WAYLAND_VERSION)))/' $< > $@
# libwayland 1.26 forgets that a wl_buffer went while a wl_shm_buffer_ref() is held, and gives its
# error about memory that was cut short to the freed object. Drop this once a release has it.
$(GEN)/wayland-shm.c: $(WAYLAND)/src/wayland-shm.c | $(GEN)/up
	sed 's/^\tshm_buffer_unref(buffer, false);/\tbuffer->resource = NULL;\n&/' $< > $@
	@grep -c 'buffer->resource = NULL;' $@ | grep -qx 1 || { echo "$@: libwayland changed"; rm -f $@; false; }
$(GEN)/wayland-protocol.c: $(WAYLAND_XML) | $(GEN)/up
	wayland-scanner private-code $< $@
$(GEN)/wayland-%-protocol.h: $(WAYLAND_XML) | $(GEN)/up
	wayland-scanner $*-header $< $@
$(GEN)/xdg-shell-protocol.c: $(XDG_SHELL) | $(GEN)/up
	wayland-scanner private-code $< $@
$(GEN)/xdg-shell-%-protocol.h: $(XDG_SHELL) | $(GEN)/up
	wayland-scanner $*-header $< $@
$(GEN)/linux-dmabuf-protocol.c: $(DMABUF) | $(GEN)/up
	wayland-scanner private-code $< $@
$(GEN)/linux-dmabuf-%-protocol.h: $(DMABUF) | $(GEN)/up
	wayland-scanner $*-header $< $@
$(GEN)/presentation-time-protocol.c: $(PRESENTATION) | $(GEN)/up
	wayland-scanner private-code $< $@
$(GEN)/presentation-time-%-protocol.h: $(PRESENTATION) | $(GEN)/up
	wayland-scanner $*-header $< $@
$(GEN)/viewporter-protocol.c: $(VIEWPORTER) | $(GEN)/up
	wayland-scanner private-code $< $@
$(GEN)/viewporter-%-protocol.h: $(VIEWPORTER) | $(GEN)/up
	wayland-scanner $*-header $< $@
$(GEN)/fractional-scale-v1-protocol.c: $(FRACTIONAL) | $(GEN)/up
	wayland-scanner private-code $< $@
$(GEN)/fractional-scale-v1-%-protocol.h: $(FRACTIONAL) | $(GEN)/up
	wayland-scanner $*-header $< $@
$(GEN)/single-pixel-buffer-v1-protocol.c: $(SINGLE_PIXEL) | $(GEN)/up
	wayland-scanner private-code $< $@
$(GEN)/single-pixel-buffer-v1-%-protocol.h: $(SINGLE_PIXEL) | $(GEN)/up
	wayland-scanner $*-header $< $@
$(GEN)/pointer-constraints-unstable-v1-protocol.c: $(CONSTRAINTS) | $(GEN)/up
	wayland-scanner private-code $< $@
$(GEN)/pointer-constraints-unstable-v1-%-protocol.h: $(CONSTRAINTS) | $(GEN)/up
	wayland-scanner $*-header $< $@
$(GEN)/pointer-gestures-unstable-v1-protocol.c: $(GESTURES) | $(GEN)/up
	wayland-scanner private-code $< $@
$(GEN)/pointer-gestures-unstable-v1-%-protocol.h: $(GESTURES) | $(GEN)/up
	wayland-scanner $*-header $< $@
$(GEN)/up:
	mkdir -p $@

# libffi's own build system, once per platform. Its configure comes from autotools.

# configure.ac holds libffi's version, so a newer submodule is copied and built again
$(OUT)/libffi-src/configure: external/libffi/configure.ac
	mkdir -p $(OUT)
	rm -rf $(OUT)/libffi-src
	cp -r external/libffi $(OUT)/libffi-src
	cd $(OUT)/libffi-src && rm -f .git && ./autogen.sh >autogen.log 2>&1 || \
		{ tail -20 autogen.log; false; }

define platform
$(OUT)/$(1)/libffi.a: $(OUT)/libffi-src/configure
	rm -rf $(OUT)/$(1)/ffi && mkdir -p $(OUT)/$(1)/ffi
	cd $(OUT)/$(1)/ffi && $(CURDIR)/$(OUT)/libffi-src/configure $$(if $(TRIPLET_$(1)),--host=$(TRIPLET_$(1))) \
		--disable-shared --enable-static --disable-docs --disable-multi-os-directory \
		CC="$(CC_$(1))" AR="$(AR_$(1))" CFLAGS="-O2 $(PIC_$(1))" >configure.log 2>&1 || \
		{ tail -20 configure.log; false; }
	$(MAKE) -C $(OUT)/$(1)/ffi -j$(NPROC) libffi.la >$(OUT)/$(1)/ffi/make.log 2>&1 || \
		{ tail -20 $(OUT)/$(1)/ffi/make.log; false; }
	cp $(OUT)/$(1)/ffi/.libs/libffi.a $$@

# $(GEN)/up: wayland includes ../config.h
INC_$(1) := -I$(GEN) -I$(GEN)/up -I$(WAYLAND)/src -I$(OUT)/$(1)/ffi/include -Isrc/include

# Not ours, so no -Werror
$(OUT)/$(1)/ext/%.o: %.c $(GENERATED) $(OUT)/$(1)/libffi.a
	@mkdir -p $$(dir $$@)
	$(CC_$(1)) $(CFLAGS) $(FLAGS_$(1)) -MMD -MP -DZG_WAYLAND_VERSION='"$(WAYLAND_VERSION)"' $$(INC_$(1)) -c $$< -o $$@

$(OUT)/$(1)/our/%.o: %.c $(GENERATED) $(OUT)/$(1)/libffi.a
	@mkdir -p $$(dir $$@)
	$(CC_$(1)) $(CFLAGS) $(WARN) $(FLAGS_$(1)) -MMD -MP -D_GNU_SOURCE -DZG_GIT_REV='"$(GIT_REV)"' $$(INC_$(1)) -c $$< -o $$@

-include $(shell find $(OUT)/$(1)/our $(OUT)/$(1)/ext -name '*.d' 2>/dev/null)
endef
$(foreach p,$(PLATFORMS),$(eval $(call platform,$(p))))

ext = $(patsubst %.c,$(OUT)/$(1)/ext/%.o,$(2))
our = $(patsubst %.c,$(OUT)/$(1)/our/%.o,$(2))

# The phone's side: the layer and the server, which app_process loads

BUILD_TOOLS := $(lastword $(sort $(wildcard $(ANDROID_HOME)/build-tools/*)))
ANDROID_JAR := $(ANDROID_HOME)/platforms/android-36/android.jar

$(OUT)/zygone.jar: $(wildcard java/zygone/*.java)
	rm -rf $(OUT)/classes && mkdir -p $(OUT)/classes
	javac -source 8 -target 8 -Xlint:-options -cp $(ANDROID_JAR) -d $(OUT)/classes $^
	$(BUILD_TOOLS)/d8 --release --min-api 29 --lib $(ANDROID_JAR) --output $@ $(OUT)/classes/zygone/*.class

define android_lib
$(OUT)/$(1)/libzygone.so: $(call our,$(1),$(SERVER_SRCS) src/server/android.c src/server/layer.c src/server/speaker.c src/server/tilt.c) $(call ext,$(1),$(SERVER_LIB))
	$(CC_$(1)) $(CFLAGS) -shared $$^ $(OUT)/$(1)/libffi.a -landroid -lnativewindow -lEGL -lGLESv2 -laaudio -llog -lm -Wl,--no-undefined -o $$@
	$(NDK_BIN)/llvm-strip $$@
# Preloaded into a program of Android's, so with nothing of a C++ library's
$(OUT)/$(1)/sensors.so: src/android/sensors.cc
	@mkdir -p $$(dir $$@)
	$(CC_$(1))++ $(CFLAGS) $(WARN) -Wno-return-type-c-linkage -fPIC -shared -nostdlib++ -fno-exceptions -fno-threadsafe-statics $$< \
		-Wl,-z,max-page-size=16384 -Wl,--no-undefined -o $$@
	$(NDK_BIN)/llvm-strip $$@
endef
$(foreach p,android64 android32,$(eval $(call android_lib,$(p))))

.PHONY: android
android: $(OUT)/zygone.jar $(OUT)/android64/libzygone.so $(OUT)/android32/libzygone.so

# The VirGL server, which draws a guest's OpenGL with the phone's driver: virglrenderer, and libepoxy, which
# looks up the driver's functions. Both want meson, for what virgl_config.h says and three generated files.

VIRGL := external/virglrenderer
EPOXY := external/libepoxy
VIRGL_VERSION := $(subst ., ,$(shell sed -n "s/^ *version: '\(.*\)',/\1/p" $(VIRGL)/meson.build))
VUTIL := $(VIRGL)/src/gallium/auxiliary/util
# Of its own: wayland has a config.h too
VGEN := $(GEN)/virgl
VIRGL_GEN := $(addprefix $(VGEN)/,config.h virgl-version.h u_format_gen.h u_format_table.c vrend_winsys.c vrend_formats.c \
	vrend_renderer.c dispatch_common.c epoxy/gl_generated.h epoxy/egl_generated.h gl_generated_dispatch.c egl_generated_dispatch.c)
.SECONDARY: $(VIRGL_GEN)

$(VGEN)/config.h: src/include/virgl_config.h | $(VGEN)/epoxy
	cp $< $@
$(VGEN)/virgl-version.h: $(VIRGL)/src/virgl-version.h.meson $(VIRGL)/meson.build | $(VGEN)/epoxy
	sed -e 's/@VIRGL_MAJOR_VERSION@/$(word 1,$(VIRGL_VERSION))/' -e 's/@VIRGL_MINOR_VERSION@/$(word 2,$(VIRGL_VERSION))/' \
		-e 's/@VIRGL_MICRO_VERSION@/$(word 3,$(VIRGL_VERSION))/' $< > $@
$(VGEN)/u_format_gen.h: $(VUTIL)/u_format.yaml | $(VGEN)/epoxy
	python3 $(VUTIL)/u_format_table.py $< --enums > $@
$(VGEN)/u_format_table.c: $(VUTIL)/u_format.yaml | $(VGEN)/epoxy
	python3 $(VUTIL)/u_format_table.py $< > $@
# It opens EGL only through gbm, which Android does not have.
$(VGEN)/vrend_winsys.c: $(VIRGL)/src/vrend/vrend_winsys.c | $(VGEN)/epoxy
	sed 's/^      (void)preferred_fd;$$/&\n      egl = virgl_egl_init(NULL, flags \& VIRGL_RENDERER_USE_SURFACELESS, flags \& VIRGL_RENDERER_USE_GLES);\n      if (!egl)\n         return -1;\n      use_context = CONTEXT_EGL;\n      return 0;/' $< > $@
	@grep -c 'virgl_egl_init(NULL, ' $@ | grep -qx 1 || { echo "$@: virglrenderer changed"; rm -f $@; false; }
# On OpenGL ES it gives these back with red and blue swapped, and Mesa takes one where the compositor has it,
# as KWin does. Drop this once vrend_format_is_bgra() knows them.
$(VGEN)/vrend_formats.c: $(VIRGL)/src/vrend/vrend_formats.c | $(VGEN)/epoxy
	@grep -c '^  add_formats(gles_bit10_formats);$$' $< | grep -qx 1 || { echo "$@: virglrenderer changed"; false; }
	sed '/^  add_formats(gles_bit10_formats);$$/d' $< > $@
# Where OpenGL ES has dual-source blending it asks for that in every fragment shader, and Adreno then links none that
# has more than one output, which is any with gl_FragColor. Mali has no such extension, and draws without it.
# A finished picture goes back to the guest as BGRA, and it read RGBA into new memory, swapped red and blue there one
# pixel at a time and copied that. The driver can give BGRA right where the guest has it.
$(VGEN)/vrend_renderer.c: $(VIRGL)/src/vrend/vrend_renderer.c | $(VGEN)/epoxy
	@grep -c '"GL_ARB_blend_func_extended", "GL_EXT_blend_func_extended" ),$$' $< | grep -qx 1 || { echo "$@: virglrenderer changed"; false; }
	sed -e 's/"GL_ARB_blend_func_extended", "GL_EXT_blend_func_extended" ),$$/"GL_ARB_blend_func_extended" ),/' \
		-e 's|^   /\* if we are asked to invert and reading from a front.*|   bool swizzle = vrend_state.use_gles \&\& vrend_format_is_bgra(fmt);\n   if (swizzle \&\& epoxy_has_gl_extension("GL_EXT_read_format_bgra")) {\n      format = GL_BGRA;\n      swizzle = false;\n   }\n&|' \
		-e 's/^   if (vrend_state.use_gles && vrend_format_is_bgra(res->base.format))/   if (swizzle)/' \
		-e 's/^      if (format != GL_RGBA && /&format != GL_BGRA \&\& /' $< > $@
	@grep -c '^   if (swizzle)' $@ | grep -qx 2 || { echo "$@: virglrenderer changed"; rm -f $@; false; }
# The driver's libraries by a variable, for src/virgl/server.c to take Android's ANGLE. Four lines, one of them for
# macOS.
$(VGEN)/dispatch_common.c: $(EPOXY)/src/dispatch_common.c | $(VGEN)/epoxy
	sed -e '1i extern const char *epoxy_egl_lib, *epoxy_gles_lib;' -e 's/^#define EGL_LIB "libEGL.so"$$/#define EGL_LIB epoxy_egl_lib/' \
		-e 's/^#define \(GLX_LIB\|GLES2_LIB\) "libGLESv2.so"$$/#define \1 epoxy_gles_lib/' $< > $@
	@grep -c '^#define .*_LIB epoxy_.*_lib$$' $@ | grep -qx 4 || { echo "$@: libepoxy changed"; rm -f $@; false; }
$(VGEN)/epoxy/%_generated.h: $(EPOXY)/registry/%.xml $(EPOXY)/src/gen_dispatch.py | $(VGEN)/epoxy
	python3 $(EPOXY)/src/gen_dispatch.py --header --no-source --outputdir=$(@D) $<
$(VGEN)/%_generated_dispatch.c: $(EPOXY)/registry/%.xml $(EPOXY)/src/gen_dispatch.py | $(VGEN)/epoxy
	python3 $(EPOXY)/src/gen_dispatch.py --source --no-header --outputdir=$(@D) $<
$(VGEN)/epoxy:
	mkdir -p $@

VIRGL_SRCS := $(addprefix $(VIRGL)/src/,virgl_context.c virgl_fence.c virgl_resource.c virgl_util.c virglrenderer.c) \
	$(addprefix $(VIRGL)/src/vrend/,iov.c vrend_blitter.c vrend_debug.c vrend_decode.c vrend_object.c \
	vrend_shader.c vrend_tweaks.c vrend_winsys_egl.c) \
	$(addprefix $(VIRGL)/src/gallium/auxiliary/,cso_cache/cso_cache.c cso_cache/cso_hash.c tgsi/tgsi_build.c tgsi/tgsi_dump.c \
	tgsi/tgsi_info.c tgsi/tgsi_iterate.c tgsi/tgsi_parse.c tgsi/tgsi_sanity.c tgsi/tgsi_scan.c tgsi/tgsi_strings.c \
	tgsi/tgsi_text.c tgsi/tgsi_util.c util/u_debug_describe.c util/u_format.c util/u_hash_table.c util/u_texture.c) \
	$(addprefix $(VIRGL)/src/mesa/util/,anon_file.c bitscan.c hash_table.c os_file.c os_misc.c ralloc.c u_cpu_detect.c \
	u_debug.c u_math.c) $(addprefix $(VIRGL)/vtest/,util.c vtest_shm.c vtest_renderer.c threadpool.c) $(EPOXY)/src/dispatch_egl.c \
	$(filter %.c,$(VIRGL_GEN)) src/virgl/server.c
# -isystem: server.c takes in vtest_server.c, whose warnings are not ours.
VIRGL_FLAGS := -std=gnu11 -fPIC -fno-strict-aliasing -ffunction-sections -fdata-sections -fvisibility=hidden -DNDEBUG \
	-DHAVE_CONFIG_H=1 -imacros $(VGEN)/config.h -isystem $(VGEN) -isystem $(EPOXY)/include -isystem $(EPOXY)/src \
	$(addprefix -isystem $(VIRGL)/,vtest src src/vrend src/mesa src/mesa/compat src/mesa/pipe src/mesa/util src/gallium/include \
	src/gallium/auxiliary src/gallium/auxiliary/util src/drm src/drm/drm-uapi src/venus src/proxy .)

define virgl_server
$(OUT)/$(1)/virgl/%.o: %.c $(VIRGL_GEN)
	@mkdir -p $$(dir $$@)
	$(CC_$(1)) $(CFLAGS) $$(if $$(filter src/%,$$<),$(WARN),-w) $(VIRGL_FLAGS) $$(VIRGL_CFLAGS) -MMD -MP -c $$< -o $$@
$(OUT)/$(1)/virgl-server: $(patsubst %.c,$(OUT)/$(1)/virgl/%.o,$(VIRGL_SRCS))
	$(CC_$(1)) $(CFLAGS) $$^ -Wl,--gc-sections $(2) -o $$@
	$(if $(filter android%,$(1)),$(NDK_BIN)/llvm-strip $$@)
-include $(shell find $(OUT)/$(1)/virgl -name '*.d' 2>/dev/null)
endef
# 16384: a kernel with bigger pages than 4 KB
$(foreach p,android64 android32,$(eval $(call virgl_server,$(p),-Wl$(comma)-z$(comma)max-page-size=16384 -llog -lm -ldl)))
$(eval $(call virgl_server,host,-lm -ldl -lpthread))
# As Android's own it wants a header that the NDK does not have
$(foreach p,android64 android32,$(OUT)/$(p)/virgl/$(VIRGL)/src/mesa/util/os_misc.o): VIRGL_CFLAGS := -U__ANDROID__

# The zygone program, with the phone's side packed into it

ZYGONE_SRCS := src/main.c src/cli/check.c src/cli/options.c src/core/proc.c src/core/payload.c src/target/container.c \
	src/android/screen.c src/android/takeover.c src/android/floor.c src/input/input.c src/session/session.c src/session/virgl.c src/session/owner.c src/clawd/clawd.c src/clawd/show.c src/clawd/splash.c

# A change of flags is not tracked, so a stamp that is written only when the commit changes makes
# main.o and the menu's, which say GIT_REV, build again
$(OUT)/git-rev: FORCE
	@mkdir -p $(OUT) && echo $(GIT_REV) | cmp -s - $@ || echo $(GIT_REV) > $@
FORCE:

$(foreach p,$(PLATFORMS),$(call our,$(p),src/server/menu.c)): $(OUT)/git-rev

define zygone
$(call our,$(1),src/main.c): $(OUT)/git-rev
$(call our,$(1),src/core/payload.c): $(OUT)/zygone.jar $(foreach p,android64 android32,$(OUT)/$(p)/libzygone.so $(OUT)/$(p)/virgl-server $(OUT)/$(p)/sensors.so)
$(2): $(call our,$(1),$(ZYGONE_SRCS)) $(call ext,$(1),$(CLIENT_LIB))
	$(CC_$(1)) $(CFLAGS) -static $$^ $(OUT)/$(1)/libffi.a -lm -o $$@
	$(patsubst %gcc,%strip,$(CC_$(1))) $$@
endef
$(eval $(call zygone,static64,$(OUT)/zygone))
$(eval $(call zygone,static32,$(OUT)/zygone-armhf))

.PHONY: zygone armhf module FORCE
zygone: $(OUT)/zygone
armhf: $(OUT)/zygone-armhf

# A Magisk and KernelSU module with both programs: customize.sh keeps the one
# the kernel runs. Unzipped, either is the program for a phone without one.
VERSION_CODE := $(shell echo $(VERSION) | awk -F. '{print $$1 * 10000 + $$2 * 100 + $$3}')
MODULE := zygone-v$(VERSION)-$(shell git rev-parse --short HEAD).zip
module: zygone armhf
	rm -rf $(OUT)/module && mkdir -p $(OUT)/module/bin
	cp $(OUT)/zygone $(OUT)/zygone-armhf $(OUT)/module/bin/
	cp module/module.prop module/customize.sh module/uninstall.sh module/post-fs-data.sh $(OUT)/module/
	sed -i 's/^version=.*/version=v$(VERSION)/; s/^versionCode=.*/versionCode=$(VERSION_CODE)/' $(OUT)/module/module.prop
	rm -f $(OUT)/$(MODULE) && cd $(OUT)/module && zip -qr9 ../$(MODULE) .

# The companion app: its icon and its Quick Settings tile run `zygone show`. An update installs only over
# an app of the same key, so a release needs KEYSTORE_PASSWORD, and KEY_PASSWORD when the key has its own, for
# droidspaces.keystore here or the file KEYSTORE names. Without a password the key is one made here.

APP := $(OUT)/zygone-app-v$(VERSION)-$(shell git rev-parse --short HEAD).apk
ifndef KEYSTORE
KEYSTORE := $(if $(KEYSTORE_PASSWORD),droidspaces.keystore,$(OUT)/throwaway.keystore)
endif
$(OUT)/throwaway.keystore: export KEYSTORE_PASSWORD ?= throwaway
$(OUT)/throwaway.keystore:
	@mkdir -p $(OUT)
	keytool -genkeypair -keystore $@ -storepass:env KEYSTORE_PASSWORD -alias zygone -dname CN=throwaway -keyalg RSA -keysize 2048 -validity 10000

.PHONY: app
app: export KEYSTORE_PASSWORD ?= throwaway
app: $(KEYSTORE)
	rm -rf $(OUT)/app && mkdir -p $(OUT)/app/classes
	$(BUILD_TOOLS)/aapt2 compile --dir app/res -o $(OUT)/app/res.zip
	$(BUILD_TOOLS)/aapt2 link -I $(ANDROID_JAR) --manifest app/AndroidManifest.xml --java $(OUT)/app/gen \
		--min-sdk-version 29 --target-sdk-version 36 --version-code $(VERSION_CODE) --version-name $(VERSION) \
		-o $(OUT)/app/app.zip $(OUT)/app/res.zip
	javac -source 8 -target 8 -Xlint:all,-options -Werror -cp $(ANDROID_JAR) -d $(OUT)/app/classes \
		$(wildcard app/java/com/zygone/app/*.java) $(OUT)/app/gen/com/zygone/app/R.java
	$(BUILD_TOOLS)/d8 --release --min-api 29 --lib $(ANDROID_JAR) --output $(OUT)/app $(OUT)/app/classes/com/zygone/app/*.class
	cd $(OUT)/app && zip -q app.zip classes.dex
	$(BUILD_TOOLS)/zipalign -f 4 $(OUT)/app/app.zip $(OUT)/app/aligned.apk
	rm -f $(OUT)/zygone-app-*.apk
	$(BUILD_TOOLS)/apksigner sign --ks $(KEYSTORE) --ks-pass env:KEYSTORE_PASSWORD $(if $(KEY_PASSWORD),--key-pass env:KEY_PASSWORD) --v4-signing-enabled false --out $(APP) $(OUT)/app/aligned.apk

# Tests, on this machine

$(OUT)/host/fake-panel: $(call our,host,$(SERVER_SRCS) tests/fake_panel.c) $(call ext,host,$(SERVER_LIB))
	$(CC_host) $(CFLAGS) $^ $(OUT)/host/libffi.a -pthread -lm -o $@
$(OUT)/host/clawd: $(call our,host,src/clawd/clawd.c src/clawd/show.c src/clawd/splash.c tests/clawd_main.c) $(call ext,host,$(CLIENT_LIB))
	$(CC_host) $(CFLAGS) $^ $(OUT)/host/libffi.a -pthread -lm -o $@

$(OUT)/host/hostile: $(call our,host,tests/hostile.c) $(call ext,host,$(CLIENT_LIB))
	$(CC_host) $(CFLAGS) $^ $(OUT)/host/libffi.a -pthread -lm -o $@

$(OUT)/host/scaled: $(call our,host,src/server/menu_page.c tests/scaled.c) $(call ext,host,$(CLIENT_LIB))
	$(CC_host) $(CFLAGS) $^ $(OUT)/host/libffi.a -pthread -lm -o $@

$(OUT)/host/ahead: $(call our,host,tests/ahead.c) $(call ext,host,$(CLIENT_LIB))
	$(CC_host) $(CFLAGS) $^ $(OUT)/host/libffi.a -pthread -lm -o $@

$(OUT)/host/clipboard: $(call our,host,tests/clipboard.c) $(call ext,host,$(CLIENT_LIB))
	$(CC_host) $(CFLAGS) $^ $(OUT)/host/libffi.a -pthread -lm -o $@

$(OUT)/host/render: $(call our,host,$(SERVER_SRCS) tests/render.c) $(call ext,host,$(SERVER_LIB))
	$(CC_host) $(CFLAGS) $^ $(OUT)/host/libffi.a -pthread -lm -o $@

$(OUT)/host/floor: $(call our,host,src/android/floor.c tests/floor.c)
	$(CC_host) $(CFLAGS) $^ -o $@

$(OUT)/host/glyphs: $(call our,host,src/clawd/splash.c tests/glyphs.c)
	$(CC_host) $(CFLAGS) $^ -lm -o $@

$(OUT)/host/shapes: $(call our,host,src/server/draw.c src/clawd/splash.c tests/shapes.c)
	$(CC_host) $(CFLAGS) $^ -lm -o $@

$(OUT)/host/kept: $(call our,host,src/server/menu.c src/server/menu_page.c src/server/osk.c src/server/ring.c src/server/draw.c src/clawd/splash.c tests/kept.c)
	$(CC_host) $(CFLAGS) $^ -lm -o $@

$(OUT)/host/show: $(call our,host,src/clawd/show.c tests/show.c)
	$(CC_host) $(CFLAGS) $^ -o $@

$(OUT)/host/owner: $(call our,host,src/session/owner.c tests/owner.c)
	$(CC_host) $(CFLAGS) $^ -o $@

$(OUT)/host/container: $(call our,host,tests/container.c)
	$(CC_host) $(CFLAGS) $^ -o $@

$(OUT)/host/daemon: $(call our,host,src/session/owner.c tests/daemon.c)
	$(CC_host) $(CFLAGS) $^ -o $@

$(OUT)/host/monitor: $(call our,host,src/core/proc.c tests/monitor.c)
	$(CC_host) $(CFLAGS) $^ -o $@

$(OUT)/host/keys: $(call our,host,src/input/input.c tests/keys.c)
	$(CC_host) $(CFLAGS) $^ -o $@

$(OUT)/host/tilt: $(call our,host,tests/tilt.c)
	$(CC_host) $(CFLAGS) $^ -lm -o $@

.PHONY: host
host: $(addprefix $(OUT)/host/,fake-panel clawd hostile scaled ahead clipboard render floor glyphs shapes kept show owner container daemon monitor keys tilt virgl-server)

# For a phone, never released: a client whose picture is in a dma-heap's memory
$(OUT)/phone/heap-client: $(call our,static64,tests/heap_client.c) $(call ext,static64,$(CLIENT_LIB))
	@mkdir -p $(dir $@)
	$(CC_static64) $(CFLAGS) -static $^ $(OUT)/static64/libffi.a -o $@

.PHONY: phone-tests
phone-tests: $(OUT)/phone/heap-client

check: host
	tests/run.sh $(OUT)/host

# The same with ASan and UBSan. Slower, and it finds what merely looks fine.
check-asan:
	$(MAKE) check OUT=$(OUT)/asan CFLAGS="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer"

# Fuzzers, with clang's libFuzzer: tests/fuzz/README.md. FUZZ_FLAGS="-fprofile-instr-generate
# -fcoverage-mapping" with another OUT gives what llvm-cov reads.

FUZZ := $(OUT)/fuzz
FUZZ_CC ?= clang
FUZZ_FLAGS ?= -fsanitize=fuzzer-no-link,address,undefined,float-cast-overflow -fno-sanitize-recover=all \
	-fsanitize-ignorelist=tests/fuzz/ignore.txt
FUZZ_LINK ?= -fsanitize=fuzzer,address,undefined
FUZZ_CFLAGS := -O2 -g -fno-omit-frame-pointer -D_GNU_SOURCE -DZG_GIT_REV='"$(GIT_REV)"' $(INC_host)
FUZZERS := $(addprefix $(FUZZ)/,wayland bytes settings input daemon)

$(FUZZ)/ext/%.o: %.c tests/fuzz/shim.h $(GENERATED) $(OUT)/host/libffi.a
	@mkdir -p $(dir $@)
	$(FUZZ_CC) $(FUZZ_CFLAGS) $(FUZZ_FLAGS) -DZG_WAYLAND_VERSION='"$(WAYLAND_VERSION)"' -DFUZZ_LIBWAYLAND -Wno-macro-redefined -include tests/fuzz/shim.h -c $< -o $@
$(FUZZ)/our/%.o: %.c tests/fuzz/shim.h src/server/internal.h $(GENERATED) $(OUT)/host/libffi.a
	@mkdir -p $(dir $@)
	$(FUZZ_CC) $(FUZZ_CFLAGS) $(FUZZ_FLAGS) $(WARN) -include tests/fuzz/shim.h -c $< -o $@
$(FUZZ)/test/%.o: tests/fuzz/%.c $(wildcard tests/fuzz/*.[ch]) src/server/internal.h $(GENERATED) $(OUT)/host/libffi.a
	@mkdir -p $(dir $@)
	$(FUZZ_CC) $(FUZZ_CFLAGS) -fsanitize=address $(WARN) -c $< -o $@

# It takes in the sources it tries
$(FUZZ)/test/daemon.o: FUZZ_CFLAGS += $(FUZZ_FLAGS)

FUZZ_WORLD := $(addprefix $(FUZZ)/test/,shim.o world.o) $(patsubst %.c,$(FUZZ)/our/%.o,$(SERVER_SRCS)) $(patsubst %.c,$(FUZZ)/ext/%.o,$(SERVER_LIB))
$(FUZZERS): $(FUZZ)/%: $(FUZZ)/test/%.o $(FUZZ_WORLD)
	$(FUZZ_CC) -g $(FUZZ_FLAGS) $(FUZZ_LINK) $^ $(OUT)/host/libffi.a -lm -o $@

.PHONY: fuzz
fuzz: $(FUZZERS)

bump:
	@echo "$(NEW)" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+$$' || { echo "Usage: make bump NEW=x.y.z"; exit 1; }
	@sed -i 's/define ZG_VERSION ".*"/define ZG_VERSION "$(NEW)"/' src/include/zygone.h
	@echo "[+] Version $(VERSION) -> $(NEW). Commit zygone.h, then tag v$(NEW) to release."

format:
	clang-format -i $(shell find src tests -name '*.c' -o -name '*.h' | grep -vE 'wayland_config|virgl_config|cantarell|poses')

clean:
	rm -rf $(OUT)
