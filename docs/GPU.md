# GPU

Zygone shows whatever pictures it is given, and the guest decides who draws them: the CPU or the GPU. A desktop
that runs but feels slow is often drawn by the CPU. The GPU's settings go in drop-ins for the desktop's
service.

## Who draws now

In a terminal in the desktop:

```
eglinfo -B -p wayland | grep renderer     # Wayland programs
glxinfo -B | grep renderer                # X11 programs
```

| The renderer reads | Who draws |
|---|---|
| `llvmpipe (LLVM ...)` | The CPU. Fine for a desktop and 2D programs, slow for 3D |
| `virgl (Mali-G57 MC2)` | The phone's GPU through VirGL, named in the brackets. Seen on the Galaxy A16 |
| `FD610` | The Adreno 610 itself, through [lfdevs' Mesa](gpu/turnip/README.md). Seen on the Galaxy M14 |
| `zink Vulkan ...(...)` | OpenGL on top of the Vulkan driver in the brackets, such as PanVK on a Mali |

`libEGL warning: egl: failed to create dri2 screen` followed by `llvmpipe` means no GPU driver could start.
Nothing is broken: the guest has no way to the GPU yet.

Which GPU the phone has, in a root shell on the phone:

```
ls /dev | grep -E 'kgsl|mali|pvr'
```

`kgsl-3d0` is an Adreno, `mali0` a Mali, `pvrsrvkm` a PowerVR.

## Pick a path

| GPU | Path |
|---|---|
| Adreno (`kgsl-3d0`) | [Turnip](gpu/turnip/README.md): lfdevs' Mesa, any desktop on the GPU. |
| Mali (`mali0`) | [Mali, natively](gpu/mali/README.md): a Mesa fork and a patched kernel. Advanced. |
| Any, XFCE only | [VirGL or llvmpipe](#no-custom-mesa-xfce-on-virgl-or-llvmpipe), below. |

## No custom Mesa: XFCE on VirGL or llvmpipe

XFCE needs no Mesa of your own, on any GPU.

- **llvmpipe,** the CPU: nothing to do. Mesa uses it when it has no GPU driver.
- **VirGL:** a server on the Android side draws for the guest, on the phone's GPU.
  1. Install Termux and run Droidspaces' setup script in it, as in
     [its one-time setup](https://github.com/ravindu644/Droidspaces-OSS/blob/main/Documentation/Graphics-and-Audio.md#one-time-setup-on-android).
     The Termux:X11 app is not needed.
  2. Turn on
     [Configure VirGL 3D Acceleration](https://github.com/ravindu644/Droidspaces-OSS/blob/main/Documentation/Features.md#configure-virgl-3d-acceleration),
     leave Configure Termux:X11 off, and start the container.
  3. As root, add `/etc/systemd/system/zygone-xfce.service.d/virgl.conf`, then run
     `systemctl daemon-reload && systemctl restart zygone-xfce`. This drop-in was not run as written:

     ```ini
     [Service]
     Environment=GALLIUM_DRIVER=virpipe
     ```

  4. The renderer should read `virgl (` and your GPU's name. If it stays `llvmpipe`, see
     [Droidspaces' VirGL notes](https://github.com/ravindu644/Droidspaces-OSS/blob/main/Documentation/Graphics-and-Audio.md#virgl).

On the Galaxy A16 under XFCE, `glmark2` on VirGL against llvmpipe: 44 against 8 fps in `refract`, 21 against 3
in `terrain`. See [Devices](DEVICES.md#the-guests-gpu-is-the-guests-business).

---

Previous: [Desktops](DESKTOPS.md) | Next: [Touch, mouse and keyboard](INPUT.md)
