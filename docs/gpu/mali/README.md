# Mali, natively (advanced)

The Galaxy S10 and the Galaxy A16 run Plasma, Plasma Mobile and XFCE on their Mali. Not for a stock phone.

## What it needs

- **Mesa** from [ravindu644/mesa-for-android-container, branch `zygone/wayland-dmabuf`](https://github.com/ravindu644/mesa-for-android-container/tree/zygone/wayland-dmabuf),
  built into `/opt/mali-mesa`: PanVK on the phone's kbase driver, Zink on top. In the CI's Debian tarball,
  change `library_path` in `usr/share/vulkan/icd.d/panfrost_icd.aarch64.json` to
  `/opt/mali-mesa/usr/lib/aarch64-linux-gnu/libvulkan_panfrost.so`, or Vulkan finds no GPU and KWin falls back
  to QPainter.
- **KWin 6.8 or newer needs [`7dda980`](https://github.com/ravindu644/mesa-for-android-container/commit/7dda9804f08795913192dfd437631c93a0de01b9) or later.** Older builds put Zink on the software EGL device and KWin
  turns its animations off: 11 effects with [`fdde9c0`](https://github.com/ravindu644/mesa-for-android-container/commit/fdde9c0320f0867b38262e0fba5ac50c971dae0c), 29 with [`7dda980`](https://github.com/ravindu644/mesa-for-android-container/commit/7dda9804f08795913192dfd437631c93a0de01b9)
  ([#144](https://github.com/lfdevs/mesa-for-android-container/issues/144)).
- **A build links the libraries of its day.** On Arch, install the newest build after a system upgrade:
  [`fdde9c0`](https://github.com/ravindu644/mesa-for-android-container/commit/fdde9c0320f0867b38262e0fba5ac50c971dae0c) needs `libdisplay-info.so.3`, Arch has only `.so.4`, which [`7dda980`](https://github.com/ravindu644/mesa-for-android-container/commit/7dda9804f08795913192dfd437631c93a0de01b9) links.
- **A kernel with kbase's dma-fence support,** and `vgem` for a render node. On the A16 the patched kbase and
  `vgem.ko` are swapped into the running kernel, and Android's UI restarts once. Patches and swap script:
  [mali-container-gpu](https://github.com/ravindu644/mali-container-gpu) (`raw/kernel/`,
  `raw/device/kbase-swap/`).
- **XFCE's OpenGL** on the S10 runs on Panfrost straight on kbase, from
  [ravindu644/tensor-g1-proot-gpu](https://github.com/ravindu644/tensor-g1-proot-gpu/tree/zygone/mediatek-atoms),
  built into `/opt/panfrost-kbase`.

## The drop-ins

These are the S10's (Mali-G76, Bifrost). Each desktop's service needs its own, or it draws with Debian's Mesa:
on the S10, Plasma Mobile glitched until its unit got a copy of Plasma's. Run the lines for your
desktop in the container, as root:

```
# Plasma
curl -fL --create-dirs -o /etc/systemd/system/zygone-plasma.service.d/mali.conf https://raw.githubusercontent.com/ravindu644/zygone/main/docs/gpu/mali/mali.conf
systemctl daemon-reload && systemctl restart zygone-plasma

# Plasma Mobile
curl -fL --create-dirs -o /etc/systemd/system/zygone-plasma-mobile.service.d/mali.conf https://raw.githubusercontent.com/ravindu644/zygone/main/docs/gpu/mali/mali.conf
systemctl daemon-reload && systemctl restart zygone-plasma-mobile

# XFCE: its programs on Panfrost, Xwayland without glamor
curl -fL --create-dirs -o /etc/systemd/system/zygone-xfce.service.d/mali.conf https://raw.githubusercontent.com/ravindu644/zygone/main/docs/gpu/mali/mali-xfce.conf
curl -fL --create-dirs -o /etc/systemd/system/zygone-x.service.d/mali-x.conf https://raw.githubusercontent.com/ravindu644/zygone/main/docs/gpu/mali/mali-x.conf
systemctl daemon-reload && systemctl restart zygone-xfce
```

The files: [mali.conf](mali.conf), [mali-xfce.conf](mali-xfce.conf), [mali-x.conf](mali-x.conf). Delete one
and restart the desktop to go back to Debian's Mesa.

A Valhall Mali, such as the A16's Mali-G57, runs the same `mali.conf` without its last two lines, which only
Bifrost needs. For Plasma, as root:

```
sed -i '/Bifrost only when asked/,/PAN_I_WANT_A_BROKEN_VULKAN_DRIVER/d' /etc/systemd/system/zygone-plasma.service.d/mali.conf
```

The A16's units start PipeWire instead of PulseAudio: see [Sound](../../sound/pipewire/README.md).

---

Back to [GPU](../../GPU.md)
