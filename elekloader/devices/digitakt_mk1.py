# SPDX-License-Identifier: GPL-2.0-or-later
"""Digitakt (mk1): a ColdFire MCF54418; the main OS runs from DDR at
0x40000400. Measured on OS 1.53 (the digikit research notes). 1.54's file
differs from 1.53's only in the main OS (and the version string's
section): the same bootstrap, updater and coprocessor image, the same SRAM
operands, and nothing in its code near the DDR area, so what follows holds
for both:

- The container: sections 5, 2 (bootstrap), 3 (MAIN OS), 4 (updater), 8
  (the coprocessor). Section 3 is packed in the aPLib-shaped codec.
- No trailer. The file elektron-firmware-tool writes for mk1 (flashed on
  the owner's unit since CFW 1.5S) has the preamble's length at the
  16-aligned end of the last section, and zero padding to the last 101-byte
  data message.
- The bootstrap (0x800005fe) reads section 3 from flash to 0x40200000 and
  unpacks it from there to 0x40000400, over itself.
- Free at run time: the gap below the audio DMA ring (0x47BE0000-0x47C00000,
  above the sample pool) and two SRAM ranges the OS zeroes and never uses.
- From core 4.0 the mods run from 0x47BC0000-0x47C00000 instead (256 KB,
  twice the 128 KB above; core_ddr): the whole gap between the sample pool's
  end (0x47BAF640 in 1.53, 0x47BBF640 in 1.54, which the OS compares
  against) and the delay's line at 0x47C00000. Nothing else is free in
  the DDR: the OS's variables and its uncached buffers run from the heap to
  the pool's start (0x43BAF5F0 in 1.53), and the delay effect's line fills
  the last 4 MB (the OS clears 0x400000 bytes there and masks its index with
  0x7FFFF, 8 bytes a frame; DMA channel 42 writes it and 30 reads it back,
  each started by the render every block). No instruction operand points
  between the pool's end and the line, in 1.53 or 1.54, and in an emulator
  run (the pattern playing, pages changing) nothing writes from 0x47B00000
  to 0x48000000 but the boot stack's top page. The core's boot copier puts
  the mods wherever the linker laid them out, so only the area changes; an
  older core keeps 0x47BE0000.
- 'lend', the delay's line (0x47C00000-0x48000000, by its cached alias): core
  5.0 lends it to the one exclusive-audio owner (core_audio) while that has
  the audio, the engine stopped and its DMA with it, clearing it before and
  after (lent_areas). Regions there may overlap, one mod's with another's:
  only the owner of the moment uses them.
- +Drive mods: a mod that imports core_desc and links more mods on the
  unit (TELOS, github.com/elekloader/telos) gets what the flashed build
  leaves of core_ddr (drive_align): about 200 KB beside core alone. Core
  4.5 copies the OS image before it runs to the sample pool's top
  (0x47800000; the pool fills from its start, and no sample loads before
  ev_card_ready), where such a loader reads stock bytes.
"""
from . import Converter, Device, Release

# Taktone (water-feature/taktone, its converter at 306b930, 2026-11-23): runs a
# Digitakt 1.53 or 1.54 build on an original Digitone. It rewrites these main
# OS bytes (buttons, LEDs, codec, autosave, shutdown copy; taktone-core's
# patch-data-<os>.json) and refuses a build that changes a byte within 32 of
# one, but for its startup call at 0x40000538, which it chains: core's site
# stays. It puts its own payload at 0x47BE0000, or past the build's RAM if
# that ends higher (its mod_adapter.choose_ram), so a build for it keeps
# all mods (+Drive ones too) below 0x47BE0000. Its loader check takes core's
# plain .boot copier only (core 4.5's stock copy is a site for that reason).
_TT_COMMON = ((0x4000053b, 3), (0x40000fcd, 1), (0x40000fdb, 1), (0x40001fab, 1), (0x40001fad, 1),
              (0x40068f4c, 8), (0x40068f67, 1), (0x40068f6b, 3), (0x40068f71, 1), (0x40068f78, 2),
              (0x40068f7d, 1), (0x40068f87, 1), (0x40068f91, 1), (0x40068fba, 6), (0x40068fc2, 8),
              (0x4008d5ae, 3), (0x4008d5b2, 5), (0x4008d5b8, 8))
TAKTONE = Converter(
    key='taktone',
    name='Taktone',
    spans={
        '1.53': _TT_COMMON + ((0x400d35d4, 4), (0x400d3762, 4), (0x400d377c, 4), (0x400d381c, 4),
                              (0x400d385a, 4), (0x400d387e, 4), (0x400d3922, 4), (0x400d3930, 4),
                              (0x400e64ee, 4), (0x400e67ba, 4), (0x4020db00, 4)),
        '1.54': _TT_COMMON + ((0x400d37fc, 4), (0x400d398a, 4), (0x400d39a4, 4), (0x400d3a44, 4),
                              (0x400d3a82, 4), (0x400d3aa6, 4), (0x400d3b4a, 4), (0x400d3b58, 4),
                              (0x400e6716, 4), (0x400e69e2, 4), (0x4020deb0, 4)),
    },
    guard=32,
    allow=((0x4000053b, 3),),
    ddr_top=0x47BE0000,
    update_max=0x200000,
    convert='convert the .syx with Taktone (it also needs the stock Digitakt OS of the same version '
            'and the Digitone OS 1.43); send its -recovery.syx to a Digitone on stock, its other .syx '
            'to one already on Taktone',
    recovery='hold FUNC while powering on the Digitone, press TRIG 4 (OS UPGRADE) and send the stock '
             'Digitone OS .syx over DIN MIDI',
    url='https://water-feature.github.io/taktone/',
    notes='Digitakt OS on an original Digitone',
)

DEVICE = Device(
    key='digitakt-mk1',
    name='Digitakt mk1',
    sysex_id=0x0A,
    releases={
        '1.53': Release(
            version='1.53',
            syx_sha256='9bdd44bb6102fb25c143cfab97bc92b7a89c463f795d3112dce89771e29bcc92',
            main_sha256='4b47a9507758ca5669ca02ab2c0374d2c04c98aece445408295cc1dcb265c5df',
            main_len=2475584),
        '1.54': Release(
            version='1.54',
            syx_sha256='f78ba80fa7b1da5fb0e1ff61ad61e9e71aafe79f4364fc49679f3651353e3cf6',
            main_sha256='5c58bf9e3949ef09977c5fc007a61e8d026931f67f1621238379dfb8ee4d31a2',
            main_len=2479680),
    },
    main_section=3,
    main_load=0x40000400,
    stage=0x40200000,
    flash_at=0x80000,
    flash_limit=0x380000,
    trailer=None,
    isa='coldfire',
    areas={
        'ddr': (0x47BE0000, 0x47C00000),          # below the delay's line
        'sram-tail': (0x8000F700, 0x80010000),    # the SRAM's free tail
        'sram-block': (0x80003360, 0x80008000),   # free SRAM (FAST AUDIO's copy)
        'lend': (0x47C00000, 0x48000000),         # the delay's line, lent by core 5.0 (above)
    },
    lent_areas={'lend': '5.0'},
    ddr=(0x47BE0000, 0x47C00000),
    core_ddr=(('4.0', (0x47BC0000, 0x47C00000)),),   # core 4.0: 256 KB (above)
    drive_align=0x1000,                       # +Drive mods' area (above): what the flashed build
                                              # leaves of core_ddr, from a 4 KB boundary
    drive_shadow=True,                        # TELOS copies stock parts from RAM (desc.py, "shadow")
    sram_code=(0x8000F700, 0x80010000),
    fast_table='fa_copies',
    slot_claims=(('core_machines', 0, 128, 'machine'),),   # a machine's descriptor names its id at +0
    table_limits={'sdk_alpha_machines': 32},   # machine-pages' SDK machines
    recovery='hold FUNC while powering on for the startup menu, then send the stock .syx',
    converters={'taktone': TAKTONE},
    toolchain={
        'prefix': 'm68k-linux-gnu-',                # binutils + gcc for m68k/ColdFire
        'asflags': ['-mcpu=54455'],                 # ColdFire V4 (the MCF54418's ISA)
        'cflags': ['-mcpu=54455', '-std=gnu17', '-O2', '-ffreestanding', '-fno-builtin', '-nostdlib',
                   '-fno-pic', '-fno-pie', '-fomit-frame-pointer', '-Wall'],
    },
)
