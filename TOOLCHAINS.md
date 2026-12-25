# Toolchains

What Zygone was built and tested with. The laptop's versions were read on 17 December 2026, Debian 13's on
18 December in a container. CI and the releases are built with Debian 13's.

| Tool | Laptop, Fedora 44 | Debian 13 | For |
|---|---|---|---|
| GCC | 16.2.1 | 14.2.0 | the tests |
| aarch64 musl GCC | 9.4.0, `MUSL_CC` to change it | 14.2.0 with musl 1.2.5 | `zygone` |
| armhf musl GCC | 9.4.0, `MUSL_CC32` to change it | 14.2.0 with musl 1.2.5 | `zygone-armhf` |
| Android NDK | 27.2.12479018, `NDK` to change it | the same | `libzygone.so` and `virgl-server` |
| Android build-tools, platform | 36.0.0, android-36 | the same | the jar and the app |
| JDK | 17.0.19 | 21.0.13 | the jar and the app |
| wayland-scanner | 1.26.0 | 1.23.1 | protocol code |
| autoconf, automake, libtool | 2.72, 1.18.1, 2.5.4 | 2.72, 1.17, 2.5.4 | libffi's configure |
| Python, PyYAML | 3.14.10, 6.0.3 | 3.13.5, not run there yet | VirGL's generated code |
| Xwayland | 24.1.15 | 24.1.6 | one of the tests, skipped without it |
| clang-format | 22.1.8 | 19.1.7 | `make format`. Both leave the tree as it is |

## Debian 13

On an amd64 Debian 13, one script installs the whole Debian column, and `make` needs no settings after it:

```
sudo scripts/setup-debian.sh
make module          # output/zygone, output/zygone-armhf, and the module zip of both
```

The musl compilers there are Debian's cross GCC with Debian's musl, behind an `aarch64-linux-musl-gcc` and
an `arm-linux-musleabihf-gcc` in `/usr/local/bin`. The SDK and NDK go to `/opt/android-sdk`, or to
`ANDROID_HOME` with `sudo ANDROID_HOME=... scripts/setup-debian.sh`: sudo does not pass on one that is only set.

Seen on 18 December: the script, `make all-tarball` (now `make module`), `make check`, `make check-asan` and `make format` on a
fresh clone in a Debian 13 container. That container had the compilers and the JDK from before, and the
laptop's SDK in `/opt/android-sdk`, so `sdkmanager` had nothing to fetch. A Debian 13 with nothing on it is
what CI starts from.

## Releases

`make bump NEW=x.y.z` sets `ZG_VERSION` in `src/include/zygone.h`, the only copy of the version. Commit it,
tag the commit `vx.y.z` and push the tag: `.github/workflows/ci.yml` builds it and publishes
the module zip of both programs, the companion app and their `SHA256SUMS`. `zygone help` names the commit, and its "Built on" is
the commit's time in UTC, so two builds of one commit print the same help. A tag that does not match `ZG_VERSION`
fails there.

## Submodules

Pinned, and fetched from copies in the [Droidspaces](https://github.com/Droidspaces) organization, so a build does not
need their own hosts. `.github/workflows/mirror.yml` updates the copies every day, never by force. A pinned commit's
hash is its content, so a copy cannot hand us anything else.

| Submodule | Version | Licence | Copied from |
|---|---|---|---|
| `external/wayland` | 1.26.0 | MIT | <https://gitlab.freedesktop.org/wayland/wayland> |
| `external/wayland-protocols` | 1.50 | MIT | <https://gitlab.freedesktop.org/wayland/wayland-protocols> |
| `external/libffi` | 3.8.3 | MIT | <https://github.com/libffi/libffi> |
| `external/virglrenderer` | 1.3.0 | MIT | <https://gitlab.freedesktop.org/virgl/virglrenderer> |
| `external/libepoxy` | 1.5.10 | MIT | <https://github.com/anholt/libepoxy> |
