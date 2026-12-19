# Notes on the Kobo Clara Colour

What I found while building ink, from one device on firmware 4.46.23852. It's not official, and other units or firmware may
differ. Paths and numbers are from that device. If you try anything here, remember that writing to these partitions can brick
yours.

## Hardware

| | |
|---|---|
| SoC | MediaTek MT8113T, on a board the device tree calls MT8110. Cortex-A53, with a 32-bit `armv7l` userspace on glibc 2.11 |
| Kernel | 4.9.77 |
| Screen | `/dev/fb0` (`hwtcon` driver), 1072 × 1448, 300 DPI, 32 bpp, stride 4288, byte order R, G, B, A |
| Touch | `/dev/input/event1`, `cyttsp5_mt`, multitouch protocol B. Raw space is 1448 × 1072, transposed from the screen |
| Power button | `/dev/input/event2` |
| Front light | `/sys/class/backlight/lm3630a_led/brightness`, 0 to 100 |
| Wi-Fi | `wlan0`, through `wpa_supplicant` and `wpa_cli`. Bring up `lo` as well: without Kobo's software it stays down, and anything talking to the device itself looks like a dead server |

## Partitions

On `/dev/mmcblk0`:

| | |
|---|---|
| p6 | Hardware config, read and written with `ntx_hwconfig`. Holds `BootPartNo`, the partition to boot next |
| p8 | Waveforms |
| p10 | Root filesystem, ext4 |
| p11 | Recovery root filesystem |
| p12 | Your storage, FAT32, mounted at `/mnt/onboard` |

## Waveforms

The refresh is two ioctls on `/dev/fb0`. The driver's own list is in `/sys/devices/platform/14000000.hwtcon/waveform_modes`, and
these numbers differ from other Kobos.

| Number | Name | Time | Notes |
|---|---|---|---|
| 1 | DU | 185 ms | Black and white only |
| 2 | GC16 | About 290 ms | Full greys. ink's default |
| 3 | GL16 | About 290 ms | Full greys |
| 4 | GLR16 | About 290 ms | Full greys. Left a small visible flicker after page turns |
| 6 | A2 | 114 ms | Black and white only, and it ghosts |
| 8 | GCK16 | About 360 ms | |
| 9 | GLKW16 | About 360 ms | |
| 10 | GCC16 | About 550 ms | Visibly stronger colour than the grey modes. ink uses it for any region with colour |
| 11 | GLRC16 | About 570 ms | Also stronger colour |

The controller also refuses to suspend for a few seconds after a refresh (`hwtcon_fb_suspend xon off timer pending`), so sleep
has to retry.

## How it boots

`/etc/init.d/rcS` does everything. Among other jobs, it checks storage with `dosfsck`, asks `pickel` whether to factory reset,
unpacks `.kobo/KoboRoot.tgz` if it's there, and starts Kobo's software, Nickel.

Three things can send it to the factory-reset screen:

1. `dosfsck` failing several times on storage.
2. `pickel` missing or empty.
3. **`pickel should-factory-reset`, which is a boot counter, not a health check.** Found by disassembling `pickel-mtk`: byte
   0x137 of eMMC sector 0 is an index, and the dword at 0x133 a magic number from a table. Each boot steps it from 0 to 4. The
   boot that finds 4 returns "reset" and goes back to 0. It behaves as if only a Nickel boot clears it, so **if you replace Nickel
   and leave this in, every sixth boot asks for a factory reset, on a healthy disk.** ink's patched rcS skips the check.

While unpacking an update, stock rcS sets the next boot to recovery as a guard, and sets it back afterwards. Recovery erases
everything, so a power cut in that window can wipe the device. rcS runs `/etc/init.d/upgrade-wifi.sh` right after unpacking,
which is the hook ink's installer uses. It first checks that `/bin/kobo_config.sh` reports `spaColour`. Only then does
it restore the normal boot target with `ntx_hwconfig -S 1 -p /dev/mmcblk0p6 BootPartNo 10`.

## Recovery

A factory reset boots p11, which reformats p10 and p12, unpacks `/upgrade/fs.tgz` and `db.tgz`, reflashes from
`/upgrade/mt8113t-ntx/<board>`, and powers off. `BootPartNo 11` starts one. It erases all your books.

## Power

- **Plain `reboot` does nothing** while a replacement UI runs under rcS, and `reboot -f` risks failing the next disk check. ink
  restarts by stopping its own work, remounting storage read-only, then rebooting.
- **Holding the power button for about 10 seconds forces the device off**, with nothing from software. It stays off, even after
  40 seconds of holding, until you press the button again. Storage was clean after this in my test, but a power cut during writes
  carries the same risk as any other.
- The screen keeps its last image with no power, which is why ink draws a picture before it powers off.

## Other things that cost me time

- `/tmp/nickel-hardware-status` is a FIFO with a backlog. Drain it at startup, or a stale `usb plug add` turns up later.
- `pickel` rotation: `pickel init` sets 1, but its `showpic` sets 3 and 32 bpp, so a replacement has to use rotation 3.
- Calibrate touch on targets inset to 15% and 85%, not the corners. Aiming at the physical edge turns a few millimetres of finger
  error into a large scale error.
