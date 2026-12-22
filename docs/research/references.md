# References and fact-check

Status: ✅ seen in the source or on the phone. ⚠️ reported by a project about itself, not tested here.
❌ not confirmed.

| Claim | Status | Source |
|---|---|---|
| Composer service holds `/dev/dri/card0`, SurfaceFlinger does not | ✅ | A16, `/proc/<pid>/fd` |
| App-less layer visible at 90 fps, `DEVICE` | ✅ | A16, seen on the panel, `research/a16_sf_visible_run.txt` |
| Black with the UI stopped | ✅ | A16, two runs, `research/a16_sf_black_run.txt`, `research/*dmesg*` |
| Why it is black: lost backlight level | ✅ | `mcd_panel_adapter.c`, `leds-mtk.c`, `research/fix_dmesg.txt`, seen on the panel |
| Composer versions by vendor level | ✅ | `research/aosp/cm_level_*.xml`, `ComposerHal_pie-release.cpp` |
| SurfaceFlinger power-cycles the display when the window manager dies | ✅ | `research/aosp/sf_SurfaceFlinger_15.cpp`, and the A16 logs |
| `stop` with no arguments also stops SurfaceFlinger | ✅ | `research/aosp/start_android14-release.cpp` |
| AOSP recovery uses DRM, then fbdev | ✅ | `research/aosp/minui_graphics.cpp` |
| Panel brightness path on the A16 | ✅ | your `samsung_kernel_a166p` tree, `mcd_panel_adapter.c`, `lcm_setbacklight_cmdq()` |
| asoft draws with `system_server` stopped on S24/S25 Ultra | ⚠️ | its spec and display README |
| About 100 s watchdog panic on some Samsungs | ⚠️ | asoft spec, R-6.23 |
| Lenovo tablets on stock Android, Sway at 90 Hz | ⚠️ | the project's README |
| AndroidSurfaceImgui works on Android 5 to 16 | ⚠️ | its README |
| Anland `stride = 0` and `EGL_BAD_ALLOC` reports | ⚠️ | Anland issues 126 and 77 |
| KDE's reasons for removing the backend | ✅ | commit [`7e5c1698`](https://invent.kde.org/plasma/kwin/-/commit/7e5c16989e706af65ffc4635688e9499824077a3), message read |
| libhybris `composer3` merged 19 January 2026 | ✅ | PR 578 |
| Nobody has built this exact tool | ❌ | a search cannot prove it. GitHub search was rate limited. |

## Not reached

- Droidian's issue tracker on GitLab was not searched.
- The Flick and Lindroid DRM shims were not checked in depth.

## Saved sources

- AOSP files, fetched one at a time on 17 December 2026: `research/aosp/`
- Composer HAL projects: `research/pages/agent-1/`
- SurfaceFlinger projects: `research/pages/agent-2/`
- Android docs on GSI, composer HAL and vendor matrices: `research/pages/*.html`
