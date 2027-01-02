# Takeover: the phone as a Linux computer

In a takeover Android goes away, the [Droidspaces](https://github.com/ravindu644/Droidspaces-OSS) container
boots, and its desktop has the screen, the touchscreen and the network. Android comes back after it. Get a
desktop running with Android's UI on first ([Getting started](INSTALL.md)). As root on the phone:

```
/data/local/zygone/bin/zygone takeover -n "Debian 13"
```

`takeover` starts the daemon if none runs. With `-n` it is refused while another container's desktop is shown.
Without `-n` nothing is started: the desktop that is shown, or the next one to connect, gets the phone. Every
answer it can give is under [takeover](USAGE.md#takeover).

> [!WARNING]
> Every open app closes. There are no calls, notifications or mobile data until Android is back.

## What happens

Going in, Android's UI and `netd` stop, Android's firewall and routing rules are emptied, and the container
(re)boots with Zygone's folder bound to `/run/zygone`. The screen is black until `droidspaces start` has
returned, up to 45 seconds, and then the start screen shows.

The start screen says "Starting" and the container's name, and waits 90 seconds for a first window. If the
desktop's connection ends, it comes back saying "Waiting for" the container: if the container is not running
again within 40 seconds Android comes back, and if it is, its desktop gets the 90 seconds again. After the last
window closes, a desktop has 10 seconds to show a new one.

Without `-n` Zygone knows no container, so it neither waits for one that restarts nor stops one: Android comes
back when the desktop ends.

A guest reboot, from its desktop or its shell, falls under the same 40 seconds: the rebooted container gets
the same folder, and its desktop connects to the socket that was there all along. Logging out of the desktop
ends the visit.

## Going back

- Hold Volume Down for 5 seconds, any time from the start screen on. While the screen is still black nobody
  reads the keys: press it again once the start screen shows.
- Back to Android, on the Android tab of [Zygone's menu](INPUT.md#zygones-menu).
- `/data/local/zygone/bin/zygone stop`, or the desktop ends.

The container named with `-n` stops, what it left in the network is emptied, and `netd` and Android start again.
The daemon stays and shows the next desktop that connects. Android asks for the PIN, pattern or password again,
as after a restart.

If `zygone` dies, a watcher process that outlives it does every step of coming back. If the screen process
dies, `zygone` brings Android back itself.

## The refresh rate

Android steers the panel's refresh rate, and in a takeover it is gone. So on Android 12 and later Zygone holds one rate
until Android is back: the fastest that Android let apps draw at, or the one you pick with Refresh rate in
[Zygone's menu](INPUT.md#zygones-menu) or [`zygone refresh`](USAGE.md#refresh). Any rate the panel has can be picked,
also one above Android's own limit. It is kept for the next takeover, and the desktop is told the new rate.

## What the container needs

- **A privileged container with host networking.** It runs the Wi-Fi itself, for example with NetworkManager.
  Trust it: its root can change the phone's whole network. Without host networking `zygone` warns that
  nothing joins a network while Android is gone.
- **[A desktop that starts at boot](DESKTOPS.md#install-a-desktop),** once `/run/zygone/wayland-0` is there. The
  takeover gives the container [the screen](DESKTOPS.md#give-the-container-the-screen) itself, if it does not have it.
- **Network programs that stay off while Android is up,** or NetworkManager and Android fight over the Wi-Fi.
  This check tells them apart. As root in the container, put it at
  `/etc/systemd/system/NetworkManager.service.d/zygone.conf`, then run `systemctl daemon-reload`:

  ```ini
  [Service]
  ExecCondition=/bin/sh -c "! ip rule | grep -q '^32000:.*unreachable'"
  ```

Wi-Fi goes down within two seconds of Android's UI ending. After the return Android joins it again by itself,
about 25 seconds after it starts, up to 50 in one test.

Keys and touch during a takeover are on [Touch, mouse and keyboard](INPUT.md#the-phones-own-keys).

## What keeps Android from taking this for a broken phone

Android's RescueParty answers five starts of its UI in ten minutes with a reboot, and its last step is a
factory reset. A second guard rolls back system updates after five crashes of a system service.

- Zygone refuses a takeover when RescueParty has already acted. On Android 15 and newer it reads
  `/metadata/watchdog/mitigation_count.txt` and refuses for an hour after RescueParty acted, or when it
  cannot read the file. The messages are in [Troubleshooting](TROUBLESHOOTING.md).
- On the way back Zygone resets the count of starts, and clears the second guard's flag if a service
  crashed. On Android 10 that flag is read-only and stays until a reboot.

---

Previous: [Sound](SOUND.md) | Next: [Command line reference](USAGE.md)
