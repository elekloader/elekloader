[elekloader docs](README.md) › Build, flash and recover

# Build, flash and recover

## In the app

1. **Your stock OS file**: the first time, elekloader asks for it (a `.syx`,
   a `.bin` or Elektron's `.zip`); **Change stock firmware...** (top right)
   picks another. The header then shows the device and OS version with a
   tick. Mods made for another device or OS version are hidden unless you
   tick **Show mods for other firmware**.
2. **+ Install from file...**: add the `.elemod` files of the mods you want.
   They are copied into your library.
3. **Tick the mods** (or double-click them). Each mod's status shows as you
   go: Enabled, Conflict, Needs another mod, or made for other firmware.
   The check below the list says when the set combines: "No conflicts ...
   Ready to build".
4. **OS version shown**: what the unit will show as its OS version: 4
   characters on the Digitakt mk1, the Digitone mk1, the Analog Rytm MKII
   and the Analog Four MKII, 1 to 10 on the Octatrack.
5. **BUILD FIRMWARE**: choose where to save the `.syx`. elekloader builds it,
   verifies it ([below](#what-a-build-guarantees)), and shows its sha256. For the Octatrack it also
   writes the card file, the `.bin` beside it.

The details pane shows each mod's description, every change it makes
(patch sites, the events it handles, its memory) and what it requires.
On an Analog Rytm MKII or Analog Four MKII, a mod that ran from the +Drive
and is now in the build keeps what it saved if you give the unit's `.store`
([DRIVE-CARRY.md](DRIVE-CARRY.md), "In the app and on the web page").
Profiles save a set of ticked mods. Your library, profiles and the stock
file you chose last are kept in `%APPDATA%\elekloader` (Windows) or
`~/.elekloader`.

The web page works the same way: [WEB.md](WEB.md).

## On the command line

From source ([INSTALL.md](INSTALL.md#from-source-on-any-system)), name the
stock file, the core and the mods:

```bash
python -m elekloader.patch --stock Digitakt_OS1.53.syx --mod core-2.1.elemod --mod a.elemod --out custom.syx --version 2.0a
python -m elekloader.patch --stock Digitakt_OS1.53.syx --mod core-2.1.elemod --mod a.elemod --check
```

`--check` only checks that the mods combine; with `--out` it builds and
verifies the file. With `pip install .` the command is `elekpatch`.

## Flash it

Send the `.syx` to the unit the way Elektron describes for OS updates
([How to update your device](https://support.elektron.se/support/solutions/articles/43000662890-how-to-update-your-device)).
For the Digitakt mk1, the Digitakt II, the Digitone mk1, the Analog Rytm
MKII, the Analog Four MKII and the Digitone II:
1. Connect it over USB and open Elektron Transfer.
2. Select the unit and **Connect**.
3. Drag the `.syx` onto **Drop files here**.
4. Press **YES** on the unit.

Don't turn the unit off until the upgrade is done.

On the Digitone II, stock 1.12 and core/DigiHealth builds have flashed over
USB. The six UI events, remote input and screen readback have been checked
on a unit; longer project/audio qualification remains pending.
The verifier caps the decoded update
(8-byte preamble plus container, including its seal) at 2 MiB, based on a
measured USB stall with larger builds. This conservative cap has not been
located in the firmware code ([device evidence](DEVICES.md#the-digitone-ii-112)).

For the Octatrack, from the card (back it up first):
1. **PROJECT > SYSTEM > USB DISK MODE**, and copy the `.bin` to the root of
   the card.
2. Eject the card on the computer, then leave USB DISK MODE on the unit.
3. **PROJECT > SYSTEM > OS UPGRADE**, and confirm.
4. When it restarts, power-cycle it once more before judging anything.

## Recovery

The bootloader is never changed, so the stock OS file always
restores the unit. If a custom OS will not start, use the startup menu:

| Device | Startup menu | Then | MIDI IN |
|---|---|---|---|
| Digitakt mk1, Digitakt II, Digitone mk1/Keys, Digitone II, Analog Four MKII, Analog Rytm MKII | hold **FUNC** while powering on | **TRIG 4**, OS UPGRADE | 5-pin DIN |
| Model:Cycles, Model:Samples | hold **FUNC** while powering on | **TRIG 4**, OS UPGRADE | 3.5 mm TRS jack, with the included TRS-to-DIN cable |
| Octatrack MKI, MKII | hold **FUNC** while powering on | **TRIG 3**, MIDI UPGRADE | 5-pin DIN |

Then send the stock `.syx` over **DIN MIDI** from a MIDI interface into the
unit's MIDI IN, with Transfer's "OS Upgrade via device startup menu" mode.
The Models have no DIN socket: their MIDI IN is a 3.5 mm TRS jack, and the
TRS-to-DIN cable that comes with them takes a standard MIDI cable. The
manuals say USB MIDI does not work from the startup menu, on every device. The Digitone
II's recovery was checked on a unit with stock 1.12 (23 Oct 2026).

While the OS still starts, the stock file goes over USB as any OS update:
Transfer, with SETTINGS > SYSTEM > OS UPGRADE (Digitakt, Digitone), GLOBAL
SETTINGS > SYSTEM (Analog Four, Analog Rytm) or CONFIG > UPGRADE (the
Models). On the Octatrack, the stock `.bin` goes at the card's root, then
PROJECT > SYSTEM > OS UPGRADE.

## What a build guarantees

The output is refused unless every one of these holds:

- It is your stock file with only the main OS section changed, and for a
  Digitone II SHARC mod section 7. The other sections, bootloader
  included, are byte for byte stock. The header
  differs only in its 4-character version field; the framing only in its
  message count.
- Every message checksum, counter and the content checksum are right, and
  the container fits the device's flash budget and any known update-size cap.
- The main OS unpacks to exactly the patched image, simulated the way the
  bootloader does it: in place, over its own staged copy.

For the Digitakt mk1, the writer produces the same bytes as
elektron-firmware-tool when given the same main OS stream. For the Digitone
mk1 (the same file family, with seven sections), it reproduces the stock
file from its own main OS stream.

The Analog Rytm MKII's files are the Digitakt mk1's family, with five
sections and no seal. From its own main OS stream, the writer reproduces the
stock 1.73 and 1.74 files byte for byte. So are the Analog Four MKII's,
whose stock 1.56 file the writer reproduces the same way.

The Digitakt II's and the Digitone II's files are sealed: the container ends in an HMAC-SHA256 of
the rest, which its bootstrap checks before it flashes anything. elekloader
derives the key from your stock file's bootstrap, as the unit does, seals
the output, and checks the seal again. From its own main OS stream, the
writer reproduces the stock file byte for byte.

The Octatrack's files are checked the same way: the container header
differs only in its 10-character version field, every SysEx message's
checksum and the card file's checksum are right, and the `.syx` and `.bin`
carry the same container. The copy of the bootloader that the OS can
re-flash (0x400de1e0-0x400e21e0) must stay stock. The in-place unpack is
not simulated there: where its bootloader stages the image is not known
yet. From their own main OS stream, the writer reproduces Elektron's
`.syx` and `.bin` byte for byte.
