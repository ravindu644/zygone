# VirGL

OpenGL on the phone's GPU with stock Mesa. The program in the container sends its OpenGL to Zygone, whose server draws
it with the phone's own driver, so it needs nothing special of the kernel. Seen on a Mali-G57, a Mali-G76, an
Adreno 505 and an Adreno 610.

Nothing to install or switch on: the server is part of Zygone, and starts with it. The container needs no GPU device,
so Droidspaces' [GPU Access](https://github.com/ravindu644/Droidspaces-OSS/blob/main/Documentation/Features.md#gpu-access)
can stay off.

`/data/local/zygone/bin/zygone check`, on the phone, names the GPU it draws with.

## XFCE

A drop-in, [virgl.conf](virgl.conf), for the desktop's service. In the container, as root:

```
curl -fL --create-dirs -o /etc/systemd/system/zygone-xfce.service.d/virgl.conf https://raw.githubusercontent.com/ravindu644/zygone/main/docs/gpu/virgl/virgl.conf
systemctl daemon-reload && systemctl restart zygone-xfce
```

Then, in a terminal in the desktop, `glxgears -info` says `GL_RENDERER = virgl (` and your GPU's name. `glxinfo -B`
ends with an X error on this driver, so it is no test. Delete the file and restart the desktop to go back.

## Plasma and Plasma Mobile

Not for the desktop's service: KWin showed no window with these variables. Give them to a program instead, which
then draws right inside KWin:

```
GALLIUM_DRIVER=virpipe VTEST_SOCKET_NAME=/run/zygone/virgl PROGRAM
```

## Good to know

- **It is for 3D.** Each finished picture is copied back to the container, so simple drawing can be faster on the CPU: one
  full-screen `es2gears_wayland` ran at 48 to 50 fps on VirGL and at 68 to 90 on the CPU. Heavy scenes gain, `refract`
  in `glmark2` from 8 to 49 fps. The numbers are in [Devices](../../DEVICES.md#the-guests-gpu-is-the-guests-business).
- **It is OpenGL 2.1, and OpenGL ES 3.1 or 3.2.** There is no Vulkan.
- **Not together with `LIBGL_ALWAYS_SOFTWARE=1`,** which asks Mesa for the CPU.
- **A program ends with `lost connection to rendering server`** when its server is gone. Mesa has no way back to the CPU
  then. See `/data/local/zygone/log` on the phone, and `logcat -s zygone`.
- **16 programs at a time.** The next one waits until one ends, and the log says so.

---

Back to [GPU](../../GPU.md)
