# Converters: builds for another product

Some products run another device's firmware through someone else's converter.
A device profile lists them in `converters` (`elekloader/devices/`), a
`Converter` each: the main OS spans the converter rewrites and the bytes either
side it wants stock (`spans`, `guard`, `allow` for the ones it takes over), the
top of the RAM it leaves the build (`ddr_top`), where the user converts the
build (`convert`, `url`) and how to get the converted unit back to stock
(`recovery`). `Device.for_converter(key, release)` gives the profile a build
for it links with: the spans protected, the linker's areas capped. The build
is otherwise the device's own: the same stock file, mods and cores.

`elekloader.patch --converter KEY` and `gui.LoaderModel.converter` build for
one; the manifest's `converter` says which, and the build says what to do
next. The TypeScript engine has the same (`forConverter` in
`js/src/devices.ts`).

On the web page ([WEB.md](WEB.md#how-it-works)) the converter is the profile's
choice: **Build for**, under the stock file, and the TELOS page's device list,
which offers the converter's unit beside its device. The check and the build
then use it (the bridge's `converter`). Pages with a pinned Taktone worker
finish the conversion locally. Older pages link to the standalone converter. `devices.json` and the bridge list
each device's `converters`; a page on an engine without them offers none.

## Taktone: Digitakt mk1 builds for an original Digitone

[Taktone](https://water-feature.github.io/taktone/) (water-feature/taktone)
converts a stock or modified Digitakt 1.53 or 1.54 firmware so it runs on an
original Digitone. It is the Digitakt mk1 profile's one converter
(`converters`, `TAKTONE` in `digitakt_mk1.py`): a build for it is a Digitakt
build (the same stock file, the same mods and cores), linked against
`Device.for_converter('taktone', release)`, and Taktone converts the result
using the original Digitakt OS and stock Digitone OS 1.43.
`elekloader.patch --converter taktone`, the window model's `converter` and the
web page's **Build for** build it.

### Browser builds and releases

The shared Shop page carries a reviewed Core source archive and a snapshot
description under `site/taktone/`. Updating Taktone itself has no effect on
either Elekloader site. The Taktone maintainer supplies changes by Shop PR.
Packaging reads only local data and never runs the Taktone builder. Run
`python packaging/taktone.py /path/to/shop/site` with Node 24 installed to
verify the archive hash, credits, protected areas, RAM and update limits.
CI rejects incompatible snapshots. Missing or invalid snapshots during
deployment leave the existing standalone conversion flow available.
A conversion failure at runtime never exposes a partial firmware download.

Selecting Taktone keeps the Digitakt input (including a SysEx extracted from
an Elektron ZIP) and asks for the factory Digitone 1.43 SysEx. The second
worker starts only after a successful Digitakt build and uses the same
Pyodide files as the primary worker. Both Core and the UI check the final
decoded update size (container plus eight bytes) against the 2 MiB limit. The two verified files
share the same application. Use `-install.syx` from stock or the startup
menu and `-update.syx` from running Taktone. Check sample storage after switching from stock. Format only if needed after backing up. The conversion report records the source commit
and intermediate hash. The CLI and desktop still produce intermediates.

### External payloads in format 2

In the SDK manifest, `ext_payload` names a file relative to the mod directory.
The built package stores its nonempty contents as base64. The linker accepts
one payload per build, aligns its start to four bytes after the linked image
and any storage trailer, and exposes `__ext_payload_src` and `__ext_payload_len`.
The layout records the address range with an exclusive end. The mod supplies
the startup code that copies the payload into its reserved runtime memory.

For a Taktone CPU 2 mod, set `"converter": "taktone"` and include `"cpu2"`
in `resources.names`. That name reserves CPU 2 and enables the Shop badge.
The payload itself does not select a converter or reserve a processor.

For packages requiring a `TKDN6` slot, verify that the snapshot or separate
converter supports donor injection. Check `dn_serial6_injected` in the
conversion report before using either receiver.

### Linker contract

What the converter profile adds, each found in Taktone's converter:

- **Its spans.** Taktone rewrites 29 runs of main OS bytes (buttons, LEDs,
  codec, autosave, the shutdown copy; `taktone-core/internal/patch-data-<os>.json`)
  and refuses a build that changes a byte within 32 of one. Each is a
  `protected` range with that guard, but its startup call at `0x40000538`,
  which Taktone chains: it calls its own stub, then core's `.boot`.
- **Its RAM.** Taktone copies a payload of about 1.2 KB to `0x47BE0000`, or
  past the build's RAM when that ends higher (its `mod_adapter.choose_ram`). A
  build for it keeps every mod, +Drive ones included, below `0x47BE0000`: the
  linker's area is `0x47BC0000-0x47BE0000`, 128 KB, with core 4.0 or later.
- **Its loader check.** Taktone accepts a build only when the code at its
  startup call is core's plain `.boot` copier, byte for byte: boot work a
  core adds goes in a site, not in `.boot`.

The Digitone-only keys (SYN2, KEYBOARD, T1 to T4) reach the Digitakt OS as
key 0 in Taktone's button table, so no mod can tell them apart yet. Recovery
is the Digitone's: FUNC at power-on, OS UPGRADE, the stock Digitone OS over
DIN MIDI. A successful conversion is not a hardware test (Taktone says the
same).

### TELOS on Taktone

TELOS for a Digitone on Taktone is the Digitakt mk1's file in a build for
Taktone ([TELOS.md](TELOS.md#devices-and-status)). The build descriptor a
build for Taktone carries tells TELOS's boot linker the same two things:

- the +Drive mods' area ends at `0x47BE0000` (48 KB beside core 4.5 and TELOS
  0.4.2, against 176 KB on a Digitakt);
- Taktone's spans, with their guard, are in its site map as taken, as the
  device's protected bytes are: a mod from the store with a site there is
  refused on the unit.

Taktone's converter also takes a TELOS build made for a Digitakt, and then
puts its payload at `0x47BE0000`, inside that build's +Drive area
(`0x47BD4000-0x47C00000`): the store's mods would be linked over it. Build
for Taktone.
