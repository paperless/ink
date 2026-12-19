# Installing ink

> **Read this first: this could brick your Kobo.** ink replaces your Kobo's software and changes how it starts.
> **The installer has never been run from start to finish on a stock Kobo.** ink was developed on a single device, and I
> don't have another one to try this on. At best you might need a factory reset, which erases your books. At worst your
> Kobo may not start again. There's no warranty, so only try this on a Kobo you can afford to lose.

## Before you start

You need:
- A **Kobo Clara Colour**. The installer checks, and backs out on anything else.
- A computer with a USB cable.
- Your Kobo set up and working, with **a copy of your books somewhere else**.

You'll lose access to these while ink is installed: the Kobo store, Kobo account sync, Overdrive, and books with DRM.
Firmware updates also stop.

## Get the installer

Build it. See [Build](README.md#build) for what you need.

```sh
zig build package
```

That makes `zig-out/KoboRoot.tgz`.

## Install

1. Connect your Kobo with USB, and tap **Connect** on its screen.
2. Run this, from the `ink` folder:
   ```sh
   sh tools/install.sh
   ```
   If it can't find your Kobo, pass its path: `sh tools/install.sh /Volumes/KOBOeReader`.
3. **Eject the Kobo safely** and unplug it.
4. Wait. The Kobo shows an update screen and restarts, which takes about a minute. It then starts ink.
   **Don't power it off during that first minute, and start with a charged battery.** While Kobo's updater unpacks files, a
   power cut can make the next start erase the device.

The script checks that the Kobo is a Clara Colour before it copies anything, and the Kobo checks again before it changes
how it starts. Neither check can vouch for every firmware version.

**If you see the normal Kobo screen afterwards**, nothing was changed. `ink-install.log`, on the Kobo's storage, says why.

## First steps

- **Wi-Fi:** Settings > Wi-Fi.
- **Time zone:** Settings > General > Time zone. The clock runs on UTC until you choose.
- **Books:** Settings > USB storage, then copy DRM-free EPUB, KEPUB, TXT, Markdown, PDF or CBZ files to a Books folder.
  See the [reader guide](docs/reading.md) for OPDS, navigation and notes.
- **AI features (optional):** connect USB, then put your key in a text file in the `ink` folder on the Kobo:
  `anthropic-key.txt` for Claude, or `openai-key.txt` for OpenAI. When you eject, ink moves the key into the Kobo's system, where
  a computer can't read it, and deletes the file. To remove a key, tap it in Settings > AI. **Each use is charged to your own account.**

## If something goes wrong

- **ink freezes:** hold the power button for about 10 seconds. The Kobo turns off, and pressing the button again turns it back on.
- **ink fails to start 3 times:** the Kobo opens a rescue screen. It turns on USB, so you can copy your files off.
- **The storage check fails:** the same rescue screen, instead of Kobo's offer to erase everything.
- **Start Kobo's software once:** connect USB, create an empty file called `skip-once` in the hidden `.kobo-ng` folder, and restart. This needs Kobo's software still on the device.

## Updating ink

Build the new version, open Settings > USB storage on the Kobo, then run this from the `ink` folder:

```sh
sh tools/update.sh
```

Eject the Kobo, then restart it with Settings > Restart or power off. Your books, highlights, settings and keys stay. New
versions also bring new CA certificates, so update now and then even if nothing seems wrong.

## Uninstall

1. In ink, open Settings > USB storage, and connect your computer.
2. Create an empty file called `uninstall` in the hidden `.kobo-ng` folder. On a Mac or Linux:
   ```sh
   touch /Volumes/<your Kobo>/.kobo-ng/uninstall
   ```
3. Eject, unplug, and restart with Settings > Restart or power off.

The Kobo removes ink and restarts into Kobo's software. Your books stay. So do your highlights, in the `ink` folder.

**If you've removed Kobo's software** (below), it can't come back this way. Use a factory reset instead.

## Removing Kobo's software (optional)

ink leaves Kobo's software on the device, unused, which makes uninstalling easy. To remove it, about 300 MB including your Kobo
account data on the device and any Kobo store books downloaded to it, see `tools/remove-kobo.sh`. It works in stages, and it's
reversible until the last one. **After that, the only way back to Kobo's software is a factory reset, which erases your books.**

## Factory reset

Settings > General > Factory reset. **It erases all your books, notes and settings**, then reinstalls what the Kobo's recovery
partition holds: Kobo's original software, on a normal install. The Kobo powers off when it's finished.

If ink won't start, the rescue screen turns on USB: create an empty file called `factory-reset` in the hidden `.kobo-ng` folder,
eject, and press the power button.

## What the installer changes

- **Adds** `/usr/local/ink`: the program, fonts and data.
- **Patches** `/etc/init.d/rcS`, the boot script, so that it starts ink. The original is kept as `rcS.ink-backup`, and if
  the script isn't one ink recognises, the installer refuses and changes nothing.
- **Removes** `/etc/init.d/upgrade-wifi.sh`, which it uses as its one-time hook. A Kobo firmware update restores it.
- **Turns off** on the Kobo: the boot-time factory-reset check, which would otherwise offer a wipe on every sixth start
  ([details](tools/boot-patch.sh)), and installing updates from storage.
- **Doesn't turn on SSH**, including on the rescue screen, and sends nothing anywhere unless you use AI features or book sync.

## Trusting the computers you connect to

ink runs from the Kobo's storage, as root. **Any computer you connect it to can replace ink with its own program**, which would
then control the Kobo, including your Wi-Fi password and API keys. Only connect it to computers you trust, and don't leave it
plugged in to one on the rescue screen, which turns on USB by itself.
