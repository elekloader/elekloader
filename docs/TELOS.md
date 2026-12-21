<!-- [OWNER] marks left (settle before publishing):
  - hardware status per device (the Devices table): which rows are "on hardware" after your runs;
  - the TELOS 0.4 release link (Install, and the file table);
  - the Discord thread link (Reporting a problem).
  What this page assumes is done first: elekloader v0.12.0 as Latest with every TELOS core, core-mc and
  core-ms 0.4 included (elekloader#442); telos#3 and telos#6 merged; every TELOS folder at 0.4; the web
  TELOS view (elekloader#450) merged and deployed; the shop's TELOS-ready pills (elekloader#451);
  telos#8 (the `telos` command, pip install) merged; the TELOS report form
  (telos `.github/ISSUE_TEMPLATE/telos-report.yml`, Reporting a problem) merged. -->

# TELOS, the elekloader OS

TELOS is a mod you flash once. After that, mods live on the unit itself.
You send `.elemod` files over USB, switch them on and off on the unit, and
the unit links the ones that are on at every boot. No new firmware is built
for each change.

A project remembers which mods were running when you saved it. When you
load it and the mods differ, the unit asks **LOAD PROJECT MODS?**.

TELOS lives in [elekloader/telos](https://github.com/elekloader/telos). It
uses elekloader's cores and its boot linker.

- [Devices and status](#devices-and-status)
- [Install](#install)
- [Sending mods](#sending-mods)
- [Switching mods on and off](#switching-mods-on-and-off)
- [Projects and LOAD PROJECT MODS?](#projects-and-load-project-mods)
- [Back to stock](#back-to-stock)
- [FAQ](#faq)
- [Reporting a problem](#reporting-a-problem)

> **Back to stock is always possible.** TELOS does not touch the
> bootloader. The stock OS file from Elektron puts the unit back:
> [Back to stock](#back-to-stock).

## Devices and status

| label | means |
|---|---|
| **on hardware** | run on a real unit by the maintainer, on the OS shown |
| **beta** | runs in an emulator, every step; not yet confirmed on a unit |
| **coming** | built, or a proof of concept; not in this release |

| Device | OS | TELOS file | Core | Status |
|---|---|---|---|---|
| Digitone mk1, Digitone Keys | 1.44 | `telos-0.4-dn1-1.44.elemod` | core-dn1 5.4 or newer | **on hardware** [OWNER: confirm with the 0.4 build] |
| Digitone mk1, Digitone Keys | 1.43 | `telos-0.4-dn1-1.43.elemod` | core-dn1 5.4 or newer | beta [OWNER: hardware] |
| Digitakt mk1 | 1.53 | `telos-0.4-dt1-1.53.elemod` | core 4.5 | beta [OWNER: hardware] |
| Digitakt mk1 | 1.54 | `telos-0.4-dt1-1.54.elemod` | core 4.5 | beta [OWNER: hardware] |
| Digitakt II | 1.17 | `telos-0.4-dt2-1.17.elemod` | core-dt2 1.2 | beta [OWNER: hardware] |
| Digitone II | 1.12 | `telos-0.4-dn2-1.12.elemod` | core-dn2 0.5 | beta [OWNER: hardware] |
| Model:Cycles | 1.13 | `telos-0.4-mc-1.13.elemod` | core-mc 0.4 | beta [OWNER: hardware] |
| Model:Samples | 1.13 | `telos-0.4-ms-1.13.elemod` | core-ms 0.4 | beta [OWNER: hardware] |
| Octatrack MKI, MKII | 1.40C | `telos-0.4-ot-1.40c.elemod` | core-ot 0.42, with settings-ot | beta [OWNER: hardware] |
| Analog Four MKII | 1.56 | `telos-0.4-a4mk2-1.56.elemod` | core-a4mk2 0.12 or newer | beta [OWNER: hardware] |
| Analog Rytm MKII | 1.74 | `telos-0.4-ar2-1.74.elemod` | core-ar2 0.24 or newer | beta [OWNER: hardware] |

On the Analog Four MKII and Analog Rytm MKII, TELOS is elekloader's Drive
Loader under its name, with the same SETTINGS row. It answers TELOS's SysEx
on `/mods`, the loader's own store in raw eMMC sectors, so `telos`, the web
page's TELOS view and `elekloader mods` drive them as the other boxes. There
is no `/mods` route (drive-loader-ar2 0.21, drive-loader-a4mk2 0.9): Elektron
Transfer and Elektroid neither see nor hold it. Their READMEs:
[a4mk2](https://github.com/elekloader/telos/blob/main/a4mk2/README.md),
[ar2](https://github.com/elekloader/telos/blob/main/ar2/README.md).

On an original Digitone running [Taktone](https://water-feature.github.io/taktone/),
which puts the Digitakt mk1's OS on it, TELOS is the Digitakt mk1's file in a
build **for Taktone**: pick Taktone on the TELOS page (or
`elekloader.patch --converter taktone`), then convert the `.syx` with
Taktone before you flash it. The mods have half the Digitakt's RAM there, the
unit answers USB as a Digitakt mk1 (`--device digitakt-mk1`), and back to
stock is the Digitone's startup menu over DIN MIDI. A TELOS build made for a
Digitakt is not for Taktone, though its converter takes it
([CONVERTERS.md](CONVERTERS.md#telos-on-taktone)).

## Install

You need:

- the **stock OS file** for your device, exactly as Elektron publishes it
  (the `.zip` works). Which file each device needs: [INSTALL.md](INSTALL.md);
- the **TELOS file** for your device and OS (the table above), from the
  [TELOS release](https://github.com/elekloader/telos/releases) [OWNER: link the v0.4 release];
- **Elektron Transfer**, to send the OS to the unit.

Then:

1. **Back up your projects.** Flashing is an OS update. Your projects stay,
   but keep a copy.
2. **Build.** Open the [Mod Shop's TELOS page](https://elekloader.github.io/shop/#telos),
   pick your device, drop in your stock OS file, and press **Add TELOS to
   your build**: it adds TELOS with the core it needs. (Or, in the
   [builder](https://elekloader.github.io/elekloader/), add the TELOS
   `.elemod` yourself; on the Octatrack settings-ot comes with it.) Build,
   then download the `.syx`. Your files are never uploaded.
   You can add other mods to the same build; those are flashed, not kept in
   TELOS's store.
3. **Flash.** Send the `.syx` with Elektron Transfer, as for any OS update.
   The Octatrack takes its `.bin` from the card
   ([BUILDING.md](BUILDING.md)).
4. **Check.** Open the MODS (TELOS) page
   ([Switching mods on and off](#switching-mods-on-and-off)). It is empty
   until you send mods.

## Sending mods

Close Elektron Transfer and Overbridge first: they hold the USB port. The
unit's USB setting must include MIDI.

**In the browser.** The web page's
[TELOS view](https://elekloader.github.io/elekloader/#telos) talks to the
unit over Web MIDI with SysEx, so it needs Chrome or Edge. The browser asks
for MIDI access the first time.

1. **Connect.** Pick the device and its MIDI port. A port named like a
   device picks both.
2. **Send.** Drop `.elemod` files on the view, or choose them. The first
   send formats the store (not on the A4 and Rytm, whose store is `/mods`). A file with the same name is replaced. "Send them
   switched off" sends them off.
3. **Restart the unit.** The mods load after the restart.

The list shows what the last boot did with each mod: loaded, refused with
its code `E<n>`, or dropped. Each row has an ON/off button for the next boot
and Remove. Give the view your build's `.syx` and it checks each file
against the build before sending; a file that would not load is refused
with its code, and nothing is sent. The view writes nothing but TELOS's
store.

On the Mod Shop's page the list also says which shop version each file is.
When the shop has a newer version for the same OS that TELOS takes, its row
gets **Update to v<n>**, and **Update all** does every one (the newest
file of the same mod for the same device and OS; one the shop's TELOS check
refuses or says needs a new flash is named, with why, and no button;
opt-in groups count, ticked or not). The
file is fetched from the site and checked against its sha256. The old file
is switched off, the new one goes on or off as the old one was, and the old
one is removed; a send that fails, or that the build would not load with,
puts the old one back on. On the A4 and
Rytm the old file stays only when its DELETE is refused with `S_IN_USE`:
the view has switched it off first, so that is a file whose payload ran
this boot. It stays, off, until the unit restarts: then connect again and
press **Remove old copies**. A file that ran this boot with no payload is
removed at once. The kept-copy case has not been tested on a unit (the test
mods have no payload). Restart the unit to use the new versions.

**From the command line.** The `telos` command does the same. It is one
file, `tools/telos.py` in the TELOS repo, and needs Python 3.8 or newer but
no elekloader:

```bash
pip install git+https://github.com/elekloader/telos
telos unit add MOD.elemod ...
telos unit restart
```

On Windows pip installs nothing else. On macOS and Linux it also installs
mido and python-rtmidi; where python-rtmidi has no wheel for your Python,
pip builds it, which needs a C++ compiler and the Python and ALSA headers.
Without pip, run the file as `python tools/telos.py unit ...` (with those
two packages on macOS and Linux).

- `list`, `on NAME`, `off NAME`, `remove NAME`, `clear`, `info` and
  `format` do the rest. `add --off` sends a mod switched off.
- `--port` picks the MIDI port by part of its name. Each unit's USB name is
  "Elektron" and the device's name ("Elektron Digitakt", "Elektron
  Model:Cycles").

| Device | after `unit`, add |
|---|---|
| Digitone mk1, Keys | nothing (the defaults: `--device digitone-mk1 --port Digitone`) |
| Digitakt mk1 | `--device digitakt-mk1 --port Digitakt` |
| Digitakt II | `--device digitakt-mk2 --port "Digitakt II"` |
| Digitone II | `--device digitone-mk2 --port "Digitone II"` |
| Model:Cycles | `--device model-cycles --port "Model:Cycles"` |
| Model:Samples | `--device model-samples --port "Model:Samples"` |
| Analog Four MKII | `--device analog-four-mk2 --port "Analog Four"` |
| Analog Rytm MKII | `--device analog-rytm-mk2 --port Rytm` |

With a Digitakt mk1 and a Digitakt II both connected, `--port Digitakt`
can find either: unplug the other.

**Octatrack:** no USB transfer. Copy the `.elemod` files to
`/ELEKLOADER/MODS/` on the CF card (USB DISK MODE or a card reader).
`telos E:/ add MOD.elemod` writes them and the `active`
list for you. See the
[Octatrack README](https://github.com/elekloader/telos/blob/main/octatrack/README.md).

**Analog Four MKII, Analog Rytm MKII:** the store is the loader's `/mods`,
in raw eMMC sectors beside the +Drive. Sending formats nothing and removes nothing first: a file of the
same name is replaced where it is, and a file the build would not load with
is sent but left off. On the A4, a file needs a free run of its size in the
store, even when it replaces one. TELOS's SysEx is the only way in from a
computer (`telos`, the TELOS view, `elekloader mods`).

The files go as published. The unit links them against its own OS at boot.
A mod in TELOS's store must be one the boot linker accepts. A mod that
needs another mod flashed with TELOS (a companion such as fxkit) needs that
mod in the build. The shop marks which mods load from the store
([FAQ](#faq)).

## Switching mods on and off

Where the page is:

- **Digitone mk1, Digitakt mk1, Digitakt II, Digitone II:** SETTINGS, then
  **MODS (TELOS)**, the last row.
- **Model:Cycles, Model:Samples:** **FUNCTION + SETTINGS** opens it over any
  screen.
- **Octatrack:** MAIN MENU > MODS.
- **Analog Four MKII, Analog Rytm MKII:** SETTINGS > GLOBAL, then **MODS
  (TELOS)**, the last row. It opens the Drive Loader's MODS page, a +Drive
  file browser and the build list (elekloader's
  `mods/drive-loader-a4mk2/PAGE.md`, `mods/drive-loader-ar2/PAGE.md`), not
  the page below.

On the page:

- One row per mod, its state on the right. The title bar shows how much of
  the store is used.
- UP, DOWN or a knob moves.
- YES switches a mod on or off for the next boot. RIGHT is on, LEFT is off.
  The change is written at once.
- **APPLY & RESTART** (the last row) restarts, and the boot links the new
  set.
- NO goes back.

On the Models: TRIG 14 and TRIG 15 (or a knob) move, FUNCTION switches a
mod or runs APPLY & RESTART, TRIG 13 and TRIG 16 switch it off and on, BACK
closes the page.

| state | means |
|---|---|
| `ON` | on and running |
| `+ON` | on from the next boot |
| `OFF` | off |
| `-OFF` | off from the next boot; still running until then |
| `E<n>` | on, but the boot refused it. `n` is the refusal code ([FORMAT.md](FORMAT.md), "+Drive refusal codes") |

On the Octatrack a refused mod shows `ERR`, and the menu checks a mod when
you tick it. Elsewhere a refusal shows only after the restart. For example,
two mods that write the same bytes: the later one gets `E21`.

## Projects and LOAD PROJECT MODS?

Each project saved under TELOS keeps a list of the mods that were running:
each mod's id and version. Saving records what runs at that moment.

When you load a project and its mods are not the ones running, the unit
asks **LOAD PROJECT MODS?** and lists what YES would do:

| mark | means |
|---|---|
| `+` | turn this mod on |
| `-` | turn this mod off |
| `~` | switch to the project's version (both are in the store) |
| `?` | the project's mod is not on this unit |
| `!` | another version than the project's, or the boot refused it |

- **YES** switches the store and restarts. On the Models, FUNCTION.
- **NO** keeps the mods you have. On the Models, BACK.
- After that restart the unit says only what is still not as the project
  had it.
- The unit asks to save the current project first, as stock does. TELOS
  adds no second question.
- The boot's own load of the last project says nothing. A project saved
  before TELOS has no list and also says nothing.

## Back to stock

TELOS never changes the bootloader. The stock OS file always restores the
unit.

**If the unit starts but a mod misbehaves:**

1. On the MODS (TELOS) page, switch the mod off, and APPLY & RESTART.
2. Or, from the computer: switch it off in the web page's TELOS view, or
   `telos unit off NAME`, then restart. `unit clear`
   empties the store.

**If a mod crashes the unit at boot:** TELOS sets a guard before it links
mods and clears it 10 seconds later. If the unit crashes before then, the
next boot links nothing and clears the guard. You get one safe boot to
switch the mod off. On the Octatrack, the Analog Four MKII and the Analog
Rytm MKII you can also hold **NO** while the unit starts to skip the mods
once.

**To put the stock OS back.** Send the stock OS file. Which way depends on
whether the custom OS still starts. From the startup menu every device
takes the OS over DIN MIDI only, from a MIDI interface into its MIDI IN:
USB does not work there. The Models' MIDI IN is a 3.5 mm TRS jack; the
TRS-to-DIN cable that comes with them takes the MIDI cable. In Transfer, choose "OS Upgrade via device startup
menu" on the SYSEX TRANSFER page.

| Device | The OS starts | The OS does not start: hold **FUNC** at power-on, then |
|---|---|---|
| Digitone mk1, Keys | SETTINGS > SYSTEM > OS UPGRADE, Transfer over USB | **TRIG 4** (OS UPGRADE), DIN MIDI |
| Digitakt mk1 | SETTINGS > SYSTEM > OS UPGRADE, Transfer over USB | **TRIG 4** (OS UPGRADE), DIN MIDI |
| Digitakt II | SETTINGS > SYSTEM > OS UPGRADE, Transfer over USB | **TRIG 4** (OS UPGRADE), DIN MIDI |
| Digitone II | SETTINGS > SYSTEM > OS UPGRADE, Transfer over USB | **TRIG 4** (OS UPGRADE), DIN MIDI |
| Model:Cycles, Model:Samples | CONFIG > UPGRADE, Transfer over USB | **TRIG 4** (OS UPGRADE), DIN MIDI through the TRS-to-DIN cable |
| Octatrack MKI, MKII | the stock `.bin` at the card's root (USB DISK MODE), then PROJECT > SYSTEM > OS UPGRADE | **TRIG 3** (MIDI UPGRADE), DIN MIDI |
| Analog Four MKII | GLOBAL SETTINGS > SYSTEM > OS UPGRADE, Transfer over USB | **TRIG 4** (OS UPGRADE), DIN MIDI |
| Analog Rytm MKII | GLOBAL SETTINGS > SYSTEM > OS UPGRADE, Transfer over USB | **TRIG 4** (OS UPGRADE), DIN MIDI |

More on recovery: [BUILDING.md](BUILDING.md#recovery).

**What stays after going back to stock:** TELOS's store stays on the unit.
Stock never reads it. If you flash TELOS again, the same mods are there. To
remove them, run `unit clear` before going back, or `unit format` after you
flash TELOS again. On the Digitakt mk1 and II and the Models the store is a
file on the +Drive (`/telos/store`); on the Octatrack, the files in
`/ELEKLOADER/MODS/`.

## FAQ

**Do I still build firmware?** Once, with TELOS in it. After that you add,
change and remove TELOS mods without a new build.

**Is any Elektron code shared?** No. You bring your own stock OS file. The
TELOS file and every mod carry only their authors' bytes and hashes of the
stock bytes they expect.

**Which mods work from the store?** Mods for your device's core that the
boot linker accepts: code, patches to the OS (checked against stock) and
memory regions. On the Digitone mk1, also parameter slots. In the
[Mod Shop](https://elekloader.github.io/shop/), a card's **TELOS-ready**
pill says the mod loads from its device's TELOS store. **TELOS + flash**
says it loads there once the mods its details name are flashed in the build
(fxkit for the pedals, say). A mod the store refuses has no pill, and its
details give the `E<n>` code the page would show.

**How many mods?** Up to 63 files in a 2 MB store, on every device that
takes mods over USB. The mods run from the memory the flashed build leaves:
of 1.25 MB on the Digitone mk1 (about 1.1 MB with core and TELOS alone),
and of the core's 256 KB on the Digitakt mk1, the Digitakt II, the
Digitone II and the Models (TELOS takes about 70 KB of it on the Models).
On the Octatrack, the mods' area is 2 MB.

**Does it change my projects?** Saving adds the mod list to the project's
mod data. Stock ignores it.

**Will FORMAT on the unit delete my mods?** On the Digitone mk1 and
Digitone II, no: the store is outside what FORMAT erases. On the Digitakt
mk1 and II and the Models the store is a file on the +Drive, so formatting
the +Drive deletes it.

**Can I send mods while a pattern plays?** Other MIDI input waits while the
store is written. This has not been tried on a unit; stop playback first.

**Is there a key to skip all mods at power-on?** On the Octatrack, the
Analog Four MKII and the Analog Rytm MKII, hold NO. On the other devices
there is none: the crash guard gives one safe boot instead.

## Reporting a problem

- **Bugs and failed boots:** the
  [TELOS report form](https://github.com/elekloader/telos/issues/new?template=telos-report.yml).
  It asks for the device, OS, TELOS version and the mods in your store.
- **Questions and results:** the TELOS thread on Discord [OWNER: link].

Please don't send reports by DM or email. A report in the open helps the
next person with the same problem.
