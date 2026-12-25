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

On VirGL `glxinfo` ends with an X error: `glxgears -info` names the renderer there.

| The renderer reads | Who draws |
|---|---|
| `llvmpipe (LLVM ...)` | The CPU. Fine for a desktop and 2D programs, slow for 3D |
| `virgl (Mali-G57 MC2)` | The phone's GPU through [VirGL](gpu/virgl/README.md), named in the brackets |
| `FD610` | The Adreno itself, here an Adreno 610, through [lfdevs' Mesa](gpu/turnip/README.md) |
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
| Any | [VirGL](gpu/virgl/README.md): stock Mesa, for XFCE and single programs, not for Plasma itself. Seen on Mali and on older Adrenos. |

## No GPU setup

Mesa draws with the CPU, `llvmpipe`, when it has no GPU driver. XFCE and 2D programs are fine on it, and there is
nothing to do.

---

Previous: [Desktops](DESKTOPS.md) | Next: [Touch, mouse and keyboard](INPUT.md)
