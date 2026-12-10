# BaseOS

BaseOS is a small, fast operating system for Anbernic RG XX handhelds. It
handles the hardware and starts your choice of frontend:
[NextUI](https://nextui.loveretro.games), [Slot](https://slot-cfw.fyi),
[spruceOS](https://spruceui.github.io), or your own. It has no menu of its own.

**[Installation guide](https://github.com/pvaibhav/BaseOS/wiki/BaseOS-Install-Guide)**

## Startup time

![Total BaseOS startup time across releases, from about 6.7 seconds to 2.65 seconds in v1.6.0-pre](assets/boot-times.svg)

These times include kernel loading but not frontend loading. The dotted point is
the current v1.6.0 pre-release (`2.65 s` on RG SP, `2.56 s` on RG28XX).

v1.4.0 also loads NextUI about 0.7 seconds faster and Slot about 0.3 seconds
faster; v1.6.0-pre brings RG SP power-on to Slot's first frame down to 5.45 s.

## Features

- Display, sound, controls, Wi-Fi, HDMI, LEDs and deep sleep support.
- A small system with minimal background activity.
- Automatic expansion to use the full SD card on first boot.
- Updates by copying one file to your card. Games, saves and settings stay put.
- SSH/SFTP over Wi-Fi and adb over USB, enabled by default.
- USB storage mode to access your card from a computer.
- Optional startup sound: put `startup_sound.wav` at the root of TF1's BASEOS
  partition. Use a short WAV clip; other formats are not supported.

## Installation and updates

For a fresh install, [download your model's BaseOS release](https://github.com/pvaibhav/BaseOS/releases/latest),
unzip its `.img.zip` and flash the `.img` to TF1. Flashing erases the card.
Then add a frontend using TF1's visible `BASEOS` volume or a separate TF2 card.
**Do not reformat TF1 after flashing BaseOS.** A usable TF2 card takes priority.

Use one frontend per card. FAT32 works with all three frontends; NextUI also
supports exFAT on TF2. Follow the
[installation guide](https://github.com/pvaibhav/BaseOS/wiki/BaseOS-Install-Guide)
for one-card or two-card setup.

To update BaseOS, copy your model's `.bosupd` to the root of your frontend card
and restart. Keep power connected during the v1.4.0 update's one-time startup
optimisation, and let it finish without switching off. From v1.5.2, the new
boot method installs at any battery level. It takes a few seconds on the first
start after the update, while the screen shows "SPEEDING UP BOOT".

If startup looks wrong, check `baseos-boot.log` at the root of the card. It
says which startup ran and why.

### Frontends

BaseOS can manage several frontends without patching their source or payload.
For the multi-frontend selector, put each complete, already-installed frontend
tree in its own `Frontends/<id>/` directory, preserving hidden folders and the
original entry point. The directory ID is user-chosen and does not need to
match a known frontend name. BaseOS writes compatibility metadata under
`.baseos/compat/`, outside the frontend tree. Existing card-root installs
remain supported through the same structure-based adapter resolver.

Hold **L1 or R1** (either one; not both) while powering on to open the selector.
**MENU** retains priority for USB Mass Storage maintenance. The selector can
launch once, set the default, enable/disable, and safely uninstall packages.

Managed packages can share one program payload across independent profiles.
ROMs in `Games/` and battery saves in `Saves/` are shared; favourites,
recents, settings and save states are profile-private. See the
[RG34XX multi-frontend test guide](docs/RG34XX-MULTI-FRONTEND-TEST.md) for
package layout, compatibility rules and validation.

- **NextUI:** [official v6.15.0 and later](https://github.com/LoveRetro/NextUI/releases/latest)
  support H700 natively. Extract the `-base.zip` or `-all.zip` archive before
  placing it on the card. For multi-frontend use, put the complete installed
  tree under `Frontends/NextUI/`, including the hidden `.system/` directory.
  BaseOS does not run vendor-specific archive updaters during boot. You don't
  need a separate H700 fork or the stock-OS `dmenu.bin` setup.
  [NextUI installation guide](https://nextui.loveretro.games/getting-started/installation/).
- **Slot:** extract its [H700 release](https://github.com/BrandonKowalski/slot/releases/latest)
  and copy the contents of `slot-<version>` to the card root, including the
  complete `System/` folder. For multi-frontend use, keep that complete tree
  under `Frontends/Slot/`. The compatibility layer detects the AArch64 ELF
  payload by file signature, without relying on its filename. Put unzipped
  games in `Games/GB/`, `Games/GBC/` or `Games/GBA/`, and
  optional BIOS files in `BIOS/`. Update by replacing `System/` with the
  folder from the new release. [Slot guide](https://slot-cfw.fyi).
  For RetroAchievements, cheats and a few extra goodies, try
  [LUCKLUCK-SLOT](https://github.com/RetroGame66/LUCKLUCK-SLOT), based on
  [slot-cfw/slot](https://github.com/slot-cfw/slot). Both use the original
  `System/slot` entry point.
- **spruceOS:** extract the full [release archive](https://github.com/spruceUI/spruceOS/releases/latest)
  and copy all contents, including hidden folders, to the card root for a
  traditional single-frontend setup. For multi-frontend use, place the complete
  tree under `Frontends/spruceOS/`; the structure-based adapter recognises
  the generic `*/scripts/runtime.sh` entrypoint pattern and supplies
  card-root path aliases.
  The
  [spruceOS Installer](https://github.com/spruceUI/spruceOS-Installer/releases/latest)
  can set up a separate TF2 card; skip its TF1 image step if BaseOS is already
  installed. [spruceOS installation guide](https://github.com/spruceUI/spruceOS/wiki/01.-Installation-Instructions).
- **Your own frontend:** BaseOS first accepts standard package-root scripts
  such as `launch.sh`, then recognises structural layouts such as any
  `.system/h700/paks/<package>.pak/launch.sh`, `*/scripts/runtime.sh`, and
  AArch64 ELF payloads under `System/`. No product name or binary basename
  is required. Scripts run through `/bin/sh`; ELF files use the system loader.


For the RG34XX multi-frontend test build, see the [Chinese beta user guide](docs/RG34XX-MULTI-FRONTEND-USER-GUIDE.md) for installation, frontend setup, path mapping, and shared/private data rules.

## Settings

Edit `baseos.conf` at the root of TF1's visible partition, then restart.
Settings stay on TF1 even when your frontend is on TF2, and they survive OS
updates.

```ini
hostname=my-handheld
mdns=true
```

- **`hostname`**: your device's network name. Defaults to its model ID, such as
  `rg34xxsp`. Use 1–63 letters, digits or hyphens, with no hyphen at either end.
- **`mdns`**: connect using `<hostname>.local` over Wi-Fi. Enabled by default.
  Set `false` to disable it.
- **`ssh_password`**: set your SSH password. Defaults to `root` if omitted or
  empty. `baseos.conf` holds it as plain text, so don't reuse an
  important password. Write it without quotes. BaseOS trims surrounding spaces.
- **`headphone_pop_fix`**: set `true` to try the headphone exit-pop fix. It is
  off by default because it can use more battery while awake. The speaker pop fix is
  always enabled. See [audio support](docs/05-runtime-power-network.md#speaker-and-headphone-pop-repair).

Omitted settings use their defaults. Lines starting with `#` are comments, but
a `#` within an SSH password is part of the password.

## USB access

For adb, connect a data-capable USB-C cable before powering on. If adb stops
working after unplugging it, restart with the cable connected.

For USB storage, hold **MENU** while connecting the cable. If the handheld
doesn't start automatically, hold Power for 3–4 seconds. Release Power when it
starts, but keep holding MENU until you see **"USB STORAGE: EJECT BEFORE
RESTART"**.

Eject the drive on your computer before restarting the handheld. Restart
without holding MENU to return to normal.

## Supported devices

- Anbernic RG28XX
- Anbernic RG34XX
- Anbernic RG34XX SP
- Anbernic RG35XX Plus and RG35XX 2024
- Anbernic RG35XX H
- Anbernic RG35XX Pro
- Anbernic RG35XX SP
- Anbernic RG40XX H
- Anbernic RG40XX V
- Anbernic RG CubeXX
- Anbernic RG SP

## How it works

BaseOS uses Anbernic's bootloader, kernel and hardware drivers for H700
handhelds, with a minimal BusyBox-based system in place of the stock Ubuntu
userland. From version 1.3.0, BaseOS stores the kernel in compressed form to
reduce loading work. The kernel itself is unchanged.

Build instructions and technical documentation are in
[CONTRIBUTING.md](CONTRIBUTING.md).
