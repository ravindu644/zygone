# Adreno: Turnip

lfdevs' Mesa on an Adreno: Turnip for Vulkan, and a kgsl OpenGL driver the desktop draws with. Seen on an
Adreno 610.

## Install the Mesa

1. **Give the container the GPU.** In its configuration in the Droidspaces app, turn on
   [GPU Access](https://github.com/ravindu644/Droidspaces-OSS/blob/main/Documentation/Features.md#gpu-access)
   and restart it. `ls /dev/kgsl-3d0` in the container then finds the GPU.
2. **Install the Mesa.** In the container, as root, follow
   [mesa-for-android-container](https://github.com/lfdevs/mesa-for-android-container#installation) with its latest
   release for your distribution. The release that ran here is in
   [Devices](../../DEVICES.md#the-guests-mesa-settings-measured).
3. **Give the desktop its variables,** with the drop-in for your desktop below.

[A desktop that is not root](../../DESKTOPS.md#a-desktop-that-is-not-root) needs one more group for its user.

## Plasma and Plasma Mobile

Droidspaces' Environment Variables reach login shells only, not systemd services, so the variables go in a
drop-in, [turnip.conf](turnip.conf), for the desktop's service. Run the lines for your desktop
in the container, as root:

```
# Plasma
curl -fL --create-dirs -o /etc/systemd/system/zygone-plasma.service.d/turnip.conf https://raw.githubusercontent.com/ravindu644/zygone/main/docs/gpu/turnip/turnip.conf
systemctl daemon-reload && systemctl restart zygone-plasma

# Plasma Mobile
curl -fL --create-dirs -o /etc/systemd/system/zygone-plasma-mobile.service.d/turnip.conf https://raw.githubusercontent.com/ravindu644/zygone/main/docs/gpu/turnip/turnip.conf
systemctl daemon-reload && systemctl restart zygone-plasma-mobile
```

The [renderer](../../GPU.md#who-draws-now) then reads `FD` and the GPU's number, such as `FD610`.

- **`MESA_LOADER_DRIVER_OVERRIDE=kgsl`** picks that Mesa's kgsl OpenGL driver, which KWin draws with.
- **`MESA_DRI3_DISABLE_PRESENT_WAIT_FENCE=0`** makes programs wait for their own GPU work before handing a
  picture over. Without it KWin showed Firefox's old frames now and then.
- **`DMD_VA_BO_SYNC=0`** switches off a cache flush that gave every program under KWin every second refresh.
  The flush is there for that Mesa's video bridge, which was not tried with it off.

Measurements are in [Devices](../../DEVICES.md#the-guests-mesa-settings-measured).

### Zink instead

[turnip-zink.conf](turnip-zink.conf) puts the whole desktop on Zink, OpenGL over Turnip, in place of
`turnip.conf`. On an Adreno 610 KWin drew with "zink Vulkan 1.3 (Turnip Adreno 610)". Which of the two is faster
was not measured. For Plasma, as root:

```
rm /etc/systemd/system/zygone-plasma.service.d/turnip.conf
curl -fL --create-dirs -o /etc/systemd/system/zygone-plasma.service.d/turnip-zink.conf https://raw.githubusercontent.com/ravindu644/zygone/main/docs/gpu/turnip/turnip-zink.conf
systemctl daemon-reload && systemctl restart zygone-plasma
```

Its `MESA_VK_DEVICE_SELECT_FORCE_DEFAULT_DEVICE_DRI3=1` matters: without it Zink looks for the Vulkan device
of Zygone's display node, Turnip on kgsl has none, and KWin composites on llvmpipe with its animations off. On
Arch, lfdevs' Turnip `1:27.0.0-94` does not load: it needs `libdisplay-info.so.3`, and Arch has only `.so.4`
([#143](https://github.com/lfdevs/mesa-for-android-container/issues/143)). The kgsl driver does not need it.

## XFCE and other X11 programs

That Mesa marks its pictures for [Termux:X11](https://github.com/termux/termux-x11) only. Xwayland refuses
them, and an X11 OpenGL program on the kgsl driver dies with `X error: 11`
([#142](https://github.com/lfdevs/mesa-for-android-container/issues/142)). Until a fixed build is out:

- **XFCE:** give the kgsl driver to Xwayland, not to XFCE, with [turnip-x.conf](turnip-x.conf). XFCE's
  programs then run on Zink over Turnip. As root:

  ```
  curl -fL --create-dirs -o /etc/systemd/system/zygone-x.service.d/turnip.conf https://raw.githubusercontent.com/ravindu644/zygone/main/docs/gpu/turnip/turnip-x.conf
  systemctl daemon-reload && systemctl restart zygone-xfce
  ```

  Full-screen glxgears on an Adreno 610: 84 FPS, against 50 on llvmpipe. EGL-on-X11 programs such as `es2gears_x11`
  stay on llvmpipe.
- **Plasma and Plasma Mobile:** programs started from the desktop inherit the kgsl driver. Start an X11 OpenGL
  program without it, and it runs on Zink over Turnip (86 FPS in glxgears on an Adreno 610):

  ```
  env -u MESA_LOADER_DRIVER_OVERRIDE glxgears
  ```

---

Back to [GPU](../../GPU.md)
