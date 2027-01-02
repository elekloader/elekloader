# SPDX-License-Identifier: GPL-2.0-or-later
"""Device profiles: everything elekloader knows about one Elektron product.

A profile names the stock releases it supports (by hash, so a file is
recognised by its content, not its name) and the facts the patcher,
the linker and the verifier need about that product's firmware:

  - the container: which section is the main OS, its load address, how it
    is stored, whether the file carries a trailer;
  - the bootloader: where it stages the main OS before unpacking it in
    place (the verifier simulates that), and the flash budget;
  - the CPU: which instruction decoder checks patch sites;
  - where mods may live at run time (the free memory areas), and where the
    linker puts their code and data.

To add a device, write a module here with a Device subclass and add it to
DEVICES (docs/DEVICES.md).
"""
from dataclasses import dataclass, field


class UnknownFirmware(ValueError):
    pass


@dataclass(frozen=True)
class Release:
    version: str                 # the OS version, as Elektron names it
    syx_sha256: str              # the stock .syx file
    main_sha256: str             # its main OS section, depacked
    main_len: int                # ... and that section's length
    bin_sha256: str = ''         # the stock card file (.bin), where the device has one
    sharc: dict = field(default_factory=dict)  # section-7 identity/limits; no ownership implied
    data_release: int = 0        # the OS release word of the data container's header (0: not known)
    prelink: tuple = ()          # ((lo, hi, kind, what), ...): main OS code (kind 1) and data (2) the
                                 # OS is done with before the +Drive boot link runs; a build descriptor
                                 # lists them so no +Drive site goes there (desc.py, ABI 1.2)


@dataclass(frozen=True)
class Converter:
    """Another product a device's builds are made for: a converter of someone
    else's turns the finished build into that product's firmware. Its build
    is the device's, with the converter's needs added (Device.for_converter)."""
    key: str                     # 'taktone'
    name: str                    # what the page and the log call it
    spans: dict                  # OS version -> ((address, bytes), ...): the main OS bytes the
                                 # converter rewrites; no mod byte may come within `guard` of one
    guard: int = 0               # ... the bytes either side the converter also wants stock
    allow: tuple = ()            # ((address, bytes), ...): spans the converter takes over from a
                                 # build (its startup call): exempt from the above
    ddr_top: int = 0             # the linker's areas end here at most (the converter's RAM above)
    update_max: int = None       # maximum decoded update bytes (8-byte preamble + container), or None
    convert: str = ''            # where the user converts the build, said to them
    recovery: str = ''           # how to get the converted unit back to stock (the device's own is not)
    url: str = ''
    notes: str = ''


@dataclass
class Device:
    key: str                     # 'digitakt-mk1'
    name: str                    # 'Digitakt mk1'
    sysex_id: int                # the device byte of its SysEx messages
    releases: dict               # version -> Release
    main_section: int            # the container's main OS section id
    main_load: int               # where the main OS runs
    stage: int                   # where the bootloader stages it before unpacking in place;
                                 # None: unknown, so the in-place unpack is not simulated
    flash_at: int                # where the container starts in flash
    flash_limit: int             # where it must end
    trailer: str                 # None: no trailer (mk1); 'hmac': sealed (syx.seal_key)
    isa: str                     # 'coldfire'
    hmac_key_from: tuple = ()    # for 'hmac': (section id, seed string); the key is read from
                                 # the stock file's own section, never stored here (syx.seal_key)
    container: str = 'ele3'      # the file family: 'ele3', 'ele2' (syx.py) or 'elek' (elek.py)
    version_len: int = 4         # the characters of the version field the unit shows
    version_at: int = 0x14       # 'ele3': where that field is in the container header
    version_optional: bool = False   # True: a build given no version keeps stock's field
    protected: tuple = ()        # ((lo, hi, why), ...): main OS bytes no mod may change
    relocatable: tuple = ()      # ((lo, n, (ref, ...), what), ...): data in a protected range
                                 # the OS reaches only through the 4-byte operands at the refs,
                                 # and never writes, so a mod may serve its own copy instead
    keep: tuple = ()             # ((lo, hi, why), ...): main OS bytes that look free but the OS
                                 # reads: no site may write them (elemod.common_checks), and
                                 # every build leaves them stock (formats.verify)
    blob_max: int = None         # the most a whole build may append (None: the flash budget)
    areas: dict = field(default_factory=dict)   # name -> (lo, hi): free at run time
    lent_areas: dict = field(default_factory=dict)   # area name -> the core version that lends it:
                                 # memory the core lends one owner at a time (the Digitakt mk1's
                                 # 'lend', while an exclusive-audio owner has the audio), so the
                                 # mods' regions there may overlap, and need that core
    ddr: tuple = (0, 0)          # the linker's area for .run, tables and .bss
    core_ddr: tuple = ()         # ((core version, (lo, hi)), ...): from that core's version on,
                                 # the linker's area in place of ddr (the last that applies)
    slot_claims: tuple = ()      # ((table, at, count, prefix), ...): a contribution to `table` points
                                 # at a descriptor whose long at +`at` is a sound slot (0 to count - 1);
                                 # the mod claims `prefix:<slot>` for it (link.Mod2.implied_names)
    param_ids: tuple = ()        # (own, (lo, hi, what), ((table, own_only), ...)): a contribution
                                 # to `table` points at an entry whose first two longs are the ids it
                                 # answers for (first, last); none may take lo..hi, which the core
                                 # uses itself; ids from `own` up are a mod's own, so two mods' entries
                                 # may not share one; an own_only table's entries take only those
                                 # (link.Mod2.id_ranges, link.check)
    machine_slots: tuple = ()    # (table, ((core version, {slot: knobs}), ...)): the slots a mod's
                                 # "machine_knobs" are given from (link.py, store.machines), from that core
                                 # version on (the last that applies); knobs: how many knobs from the
                                 # first have a record there. `table`'s entries name their slot at the
                                 # offset its slot_claims gives
    page_ids: tuple = ()         # (first, ((table, at), ...)): a mod's "pages" are ids from `first` up,
                                 # past those a contribution to `table` names itself at +`at` (link.py)
    drive_knobs: tuple = ()      # (lo, hi): with param_ids, the knob ids +Drive mods' "knobs" runs
                                 # take (the boot linker's, desc.py's knob record); a flashed build's
                                 # runs stay below lo and no flashed entry may name them (link.check)
    table_limits: dict = field(default_factory=dict)   # table -> the most entries all mods together
                                 # may add to it: the OS uses no more (link.check)
    drive_align: int = 0         # a build descriptor's +Drive mods' area (desc.py): from the
                                 # flashed build's RAM end rounded up to this, to the top of
                                 # the core's linker area (ddr_for); 0: the device has none
    drive_shadow: bool = False   # the build descriptor carries the stock bytes the flashed build
                                 # writes (desc.py, "shadow"): its +Drive loader copies stock parts
                                 # from the running OS
    drive_early: tuple = ()      # ((lo, hi, why), ...): what the OS uses before a +Drive loader
                                 # links and not again before it matters; a site there is refused
                                 # (code 23, early): such a mod must be flashed
    data_family: int = 0         # the family id of the data container's header (0: not known)
    data_device: int = 0         # ... and its device id (0: not known)
    sram_code: tuple = (0, 0)    # the linker's area for .fast code
    fast_table: str = ''         # the table .fast sections are copied through
    image_free: tuple = ()       # ((lo, hi), ...): zero runs inside the main OS that
                                 # fixed code may take (sdk.build's "fixed")
    reserve: tuple = ()          # (unit, {name: (a, b)}): what a core needs to size its RAM
                                 # reserve to the mods (link.py): n = the units the mods' RAM
                                 # fills, at least 1, and each name = a + b*n (32 bits)
    dsp_payloads: dict = field(default_factory=dict)   # tag -> (address, length): DSP code the
                                 # main OS uploads at boot, as records (dsp.py walks them)
    dsp_areas: tuple = ()        # ((tag, lo, hi, name, what), ...): P words of a payload that a
                                 # mod frees by claiming `name`; the linker places DSP code there
    recovery: str = ''           # how to get back to stock, said to the user
    toolchain: dict = field(default_factory=dict)   # for the SDK: prefix, asflags, cflags
    notes: str = ''
    update_max: int = None       # maximum decoded update bytes (8-byte preamble + container)
    no_link: tuple = ()          # ((lo, hi, why), ...): firmware routines no mod may link to (a
                                 # symbol or relocation inside one is refused); ordinary calls only
    converters: dict = field(default_factory=dict)   # key -> Converter: products built through one
    converter: object = None     # the Converter this profile was made for (for_converter), or None

    def for_converter(self, key, release):
        """-> this profile as a build for converter `key` sees it: the converter's spans (and their
        guard) protected, the linker's areas below its RAM. The key, the releases and the mods
        that fit stay the device's own."""
        import dataclasses
        t = self.converters.get(key)
        if t is None:
            raise UnknownFirmware('%s builds are not made for %s (known: %s)'
                                  % (self.name, key, ', '.join(sorted(self.converters)) or 'none'))
        spans = t.spans.get(release.version)
        if spans is None:
            raise UnknownFirmware('%s takes %s OS %s, not %s'
                                  % (t.name, self.name, ', '.join(sorted(t.spans)), release.version))
        allow = set(t.allow)
        prot = tuple((a - t.guard, a + n + t.guard, '%s rewrites 0x%08x' % (t.name, a))
                     for a, n in spans if (a, n) not in allow)

        def cap(area):
            return (area[0], min(area[1], t.ddr_top)) if t.ddr_top else area
        update_max = (min(self.update_max, t.update_max)
                      if self.update_max is not None else t.update_max) \
            if t.update_max is not None else self.update_max
        return dataclasses.replace(
            self, protected=tuple(self.protected) + prot, ddr=cap(self.ddr),
            core_ddr=tuple((v, cap(a)) for v, a in self.core_ddr),
            areas={k: (cap(a) if k == 'ddr' else a) for k, a in self.areas.items()},
            update_max=update_max, converter=t)

    def release_for(self, syx_sha256=None, main_sha256=None):
        for r in self.releases.values():
            if syx_sha256 and syx_sha256 in (r.syx_sha256, r.bin_sha256):
                return r
            if main_sha256 and r.main_sha256 == main_sha256:
                return r
        return None

    def linkable(self):
        """Whether format-2 mods (a core, the linker's areas) exist for it."""
        return self.ddr[1] > self.ddr[0] or any(a[1] > a[0] for _v, a in self.core_ddr)

    def ddr_for(self, core_version):
        """The linker's area for .run, tables and .bss with a core of this version."""
        from ..elemod import version_key
        area = self.ddr
        for v, a in self.core_ddr:
            if version_key(core_version) >= version_key(v):
                area = a
        return area

    def machine_slots_for(self, core_version):
        """{slot: knobs} a mod's "machine_knobs" are given from with a core of this version ({}: none)."""
        from ..elemod import version_key
        out = {}
        for v, slots in (self.machine_slots[1] if self.machine_slots else ()):
            if version_key(core_version) >= version_key(v):
                out = slots
        return dict(out)

    def image_end(self, release):
        """Where an appended blob loads: the stock main OS's end."""
        return self.main_load + release.main_len

    def decoder(self):
        if self.isa == 'coldfire':
            from ..isa import coldfire
            return coldfire
        raise UnknownFirmware('no instruction decoder for %s' % self.isa)


def _all():
    from . import (analog_four_mk2, analog_rytm_mk2, digitakt_mk1, digitakt_mk2, digitone_mk1, digitone_mk2,
                   model_cycles, model_samples, octatrack, analog_rytm_mk1)
    return [digitakt_mk1.DEVICE, digitakt_mk2.DEVICE, digitone_mk1.DEVICE, octatrack.DEVICE,
            model_cycles.DEVICE, model_samples.DEVICE, analog_rytm_mk2.DEVICE, analog_four_mk2.DEVICE,
            digitone_mk2.DEVICE, analog_rytm_mk1.DEVICE]


DEVICES = None


def devices():
    global DEVICES
    if DEVICES is None:
        DEVICES = _all()
    return DEVICES


SYX_FAMILIES = ('ele3', 'ele2')   # the file families syx.py reads and writes


def version_at(sysex_id, container='ele3'):
    """-> where the version field of a syx.py file of this family with this device byte is."""
    for d in devices():
        if d.container == container and d.sysex_id == sysex_id:
            return d.version_at
    return 0x10 if container == 'ele2' else 0x14


def identify(syx_sha256):
    """-> (Device, Release) for a stock .syx, by its hash."""
    for d in devices():
        r = d.release_for(syx_sha256=syx_sha256)
        if r:
            return d, r
    raise UnknownFirmware('not a stock firmware elekloader knows (sha256 %s). Supported: %s'
                          % (syx_sha256, supported()))


def for_target(target):
    """-> (Device, Release) a .elemod's "target" names."""
    if not isinstance(target, dict):
        raise UnknownFirmware('no target')
    key = target.get('device')
    for d in devices():
        if key and d.key != key:
            continue
        r = d.release_for(syx_sha256=target.get('syx_sha256'))
        if r and r.main_sha256 == target.get('section3_sha256', r.main_sha256) \
                and r.main_len == target.get('section3_len', r.main_len):
            return d, r
    raise UnknownFirmware('made for a firmware elekloader does not know (%s %s)'
                          % (target.get('product', '?'), target.get('os', '?')))


def target_of(device, release):
    """-> the "target" object a .elemod for this firmware carries."""
    return {'device': device.key, 'product': device.name, 'os': release.version,
            'syx_sha256': release.syx_sha256, 'section3_sha256': release.main_sha256,
            'section3_len': release.main_len}


def supported():
    return ', '.join('%s %s' % (d.name, v) for d in devices() for v in d.releases)
