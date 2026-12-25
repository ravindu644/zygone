#!/bin/sh
# setup-debian.sh - everything a clean Debian 13 needs to build and test Zygone
# Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Run as root on an amd64 Debian 13 (trixie). CI runs this same file. After it,
# `make`, `make armhf`, `make check` and `make format` work with no settings.
# With the argument `tests` it leaves out the Android SDK and NDK, which
# `make check` and `make check-asan` do not need.
set -e
dir=/usr/local/bin
sdk=${ANDROID_HOME:-/opt/android-sdk}

# The cross gcc package names below exist only on an amd64 host
[ "$(dpkg --print-architecture)" = amd64 ] || { echo "Error: needs an amd64 Debian host" >&2; exit 1; }

dpkg --add-architecture arm64
dpkg --add-architecture armhf
apt-get update
# autoconf, automake and libtool make libffi's configure, which also wants a
# macro out of libltdl-dev. libwayland-bin is wayland-scanner. python3 and
# xwayland are for the tests, libx11-6 for test_x11.py. python3-yaml is for
# virglrenderer's list of formats, and libegl-dev for a header that libepoxy wants
apt-get install -y --no-install-recommends ca-certificates git make zip gcc libc6-dev \
	musl-dev:arm64 musl-dev:armhf gcc-aarch64-linux-gnu gcc-arm-linux-gnueabihf \
	linux-libc-dev:arm64 linux-libc-dev:armhf \
	autoconf automake libtool libltdl-dev libwayland-bin \
	openjdk-21-jdk-headless sdkmanager \
	clang-format python3 python3-yaml xwayland libx11-6 libegl-dev

# The musl cross compilers are Debian's own musl and cross gcc behind a
# <triplet>-gcc on PATH, as Droidspaces' debian-musl-cross.sh makes them.
# $1 our triplet, which is also Debian's musl lib dir, $2 Debian's gcc prefix
mk() {
	# musl ships no kernel headers. Give it the arch-independent ones plus this
	# arch's asm/, and never glibc's /usr/include, whose headers clash with musl's
	k=/usr/local/lib/zygone-kernel-headers/$1
	mkdir -p "$k"
	for d in linux asm-generic mtd rdma scsi sound video xen drm misc; do
		[ -d "/usr/include/$d" ] && ln -sfn "/usr/include/$d" "$k/$d"
	done
	ln -sfn "/usr/include/$2/asm" "$k/asm"
	printf '#!/bin/sh\nexec %s-gcc -specs /usr/lib/%s/musl-gcc.specs -idirafter %s "$@"\n' "$2" "$1" "$k" >"$dir/$1-gcc"
	# libffi's configure takes this machine's ranlib when it finds none for the phone
	for t in ar ranlib nm strip; do
		printf '#!/bin/sh\nexec %s-%s "$@"\n' "$2" "$t" >"$dir/$1-$t"
		chmod 755 "$dir/$1-$t"
	done
	chmod 755 "$dir/$1-gcc"
}
mk aarch64-linux-musl aarch64-linux-gnu
mk arm-linux-musleabihf arm-linux-gnueabihf

[ "${1:-}" != tests ] || exit 0

# The versions TOOLCHAINS.md names. The Makefile looks in /opt/android-sdk by itself.
ANDROID_HOME=$sdk sdkmanager --install "platforms;android-36" "build-tools;36.0.0" "ndk;27.2.12479018"
