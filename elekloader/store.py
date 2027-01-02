# SPDX-License-Identifier: GPL-2.0-or-later
"""Mod storage: the lockfile and the allocator (docs/ADAPTING.md, "Mod storage").

A core that keeps mod storage (core-ar2 0.2) imports `__store_gen`. Mods
declare fields in their mod.json:

    "storage": [{"sym": "my_accent", "scope": "track", "bits": 4}]

and the linker gives each field's symbol a descriptor: its scope in bits
28..31, its width in bits 22..27 and its bit offset in bits 0..21. Where a
field goes is decided here, from the build's lockfile, which keeps every
field where it was from one build to the next:

- a field keeps its place while its mod declares it with the same scope and
  width;
- a field no mod declares any more is freed: no other field is given its
  bits, so its values stay in the projects saved with it;
- a freed field back in the build with the same scope and width takes its
  old place again, with the values it had;
- any other new field, or one whose scope or width changed, takes bits no
  field of this lockfile has ever used, so it reads zero (its default)
  everywhere;
- when a scope's never-used bits run out, its generation goes up and its
  fields are packed again from bit 0: projects and library sounds from older
  generations load that scope at defaults;
- a scope's room can depend on the core's version (core-ar2 0.3 keeps 56
  bits a sound, 0.2 24; 0.3 is for OS 1.74 only, so a 1.73 build has 0.2's
  room): bits a newer core added come after the older
  core's, so its placements keep their meaning; a field that lies past what
  the build's core keeps repacks its scope;
- the tagged store's split (bytes per pattern track and per pattern) grows
  when its fields need it, which moves the store's regions after it, so the
  generations of the scopes that move go up (the patterns and the project;
  the pattern tracks too when their own size changes).

A layout's ID is a hash of the layout (layout_id): two lockfiles share an ID
only when they place every field and freed field alike, so the same mods
built from no lockfile always get the same layout and ID. Any change gives
the lockfile its new layout's ID and keeps the old one as an ancestor (the
newest 15). The core reads data written under its own ID or an ancestor's,
so a build that adds a mod still reads the projects of the build before it.

The lockfile is JSON:

    {"elekloader_store": 1, "device": "analog-rytm-mk2", "id": "0x5a17c0de",
     "ancestors": ["0x..."], "split": {"track": 2, "pattern": 4},
     "generation": {"sound": 1, ..., "project": 1},
     "next": {"sound": 0, ...},          the first never-used bit of each scope
     "fields": [{"mod", "sym", "scope", "offset", "bits"}],
     "freed": [{"mod", "sym", "scope", "offset", "bits"}]}

Lockable parameters (core-ar2 0.8). A sound-scope field declared with
`"lock": true` also gets a lock code, 42..127, the number stock-style lock
rows, the LFO destination list and NRPN MSB 4 know the parameter by. Codes
follow the fields: a field keeps its code while it keeps its place; a freed
field's code is kept for it (and comes back with it) until the never-used
codes run out, and only then given to another field; at most 86 fields can
be lockable. The lockfile keeps them in three more keys, written only once a
build has a lockable field (a lockfile without them has the same layout ID
as before):

     "codes": [{"mod", "sym", "code"}], "freed_codes": [{"mod", "sym", "code"}],
     "next_code": 42

The core reads them from the table core_lock_codes: {field descriptor, code}
for each lockable field.

MIDI CCs (core-ar2 0.8). A lockable field declared with `"cc": true` also
gets a CC from the device's pool (the CCs stock leaves unused on a track's
channel), which it keeps from one build to the next whatever happens to its
place or code: a CC is not stored data, so it is not part of the layout ID.
A field out of the build keeps its CC for when it comes back until the
never-used CCs run out; then the CC freed longest ago is given to another
field; when none is left a field gets no CC (a note says so) and is on
MIDI by its NRPN only. The lockfile keeps them in two more keys, written once
a build has such a field:

     "ccs": [{"mod", "sym", "cc"}], "freed_ccs": [{"mod", "sym", "cc"}]

The core reads them from the table core_lock_ccs: {field descriptor, CC}.

The LFO destination (core-ar2 0.8). A lockable field declared with
`"lfo": true` is also an LFO destination. Stock saves a sound's LFO
destination as an index into a table of its own parameters, which has no
entry for a lock code, so a core that keeps a mod parameter there imports
the field core_lfo_dst: in a build with an `"lfo"` field the linker places
it, as the core's own sound field of the device's `lock_dst` bits, and the
core keeps the code in it; in a build without one it is not placed (its
symbol is 0) and the mods have the whole room. The core reads the flag from
core_lock_codes: an `"lfo"` field's code has LFO_FLAG set. The flag is not
stored data, so it is not part of the layout ID.

Fields placed on request. A field declared `"on_request": true` is placed only in a build where a mod names it
in its top-level `"storage_requests"` (["mod-id:sym", ...]; parse_requests); otherwise the linker leaves it
out of the declarations (unrequested), as if no mod declared it, and its symbol is 0, like core_lfo_dst's.
A build with a Drive Loader (a mod that imports core_desc) places every such field: a mod loaded from the +Drive
may ask for it later, and the boot does not place a flashed mod's fields.
Placed, it is a field like any: left out again, it is freed and comes back in its place. It cannot be lockable.
The flashed linker also writes each request into the build descriptor, as an export '?mod:sym' of its module,
so the Drive Loader places a loaded mod's field a flashed module asks for (drive_store.Want).

The smoothed value (core-ar2 0.9). The core smooths a lockable parameter's
value as stock smooths its own; a lockable field declared `"smooth": false`
jumps (a type, a mode). Its code has SMOOTH_OFF set in core_lock_codes. Like
LFO_FLAG it is not stored data, so it is not part of the layout ID.

Velocity and aftertouch destinations (core-ar2 0.9). A lockable field
declared `"mod": true` is also a destination in each sound's VELOCITY MOD and
AFTERTOUCH lists (one flag for both: stock builds them with one routine). A
route keeps its destination as a code in its own byte, which the core's
code-to-file hook already passes, so the field needs no room. Its code has
ROUTE_FLAG set in core_lock_codes; not stored data either.

The FX track (core-ar2 0.9). A kit-scope field can be lockable too: it is a
parameter of the FX track (track 12), which the kit holds, with a lock code
from the same 42..127. It can have a CC, from the same pool less the CCs
stock maps on the FX channel (`fx_ccs_taken`), and be an LFO destination of
the FX LFO, but not a velocity or aftertouch destination: the FX track has
no routes. The FX LFO keeps its destination in a kit byte through a table
of the FX parameters, with no entry for a code either, so a core that keeps
a kit-scope "lfo" field there imports core_fx_lfo_dst: the linker places it,
as the core's own kit field of the device's `fx_lock_dst` bits, in a build
with a kit-scope "lfo" field (0 otherwise).

Lock codes per track kind (core-a4mk2 0.5, the Analog Four MKII). Stock keeps
a parameter table per track kind, so a code is numbered within its kind,
0x70..0x7f (112..127), 16 a kind: a sound field is the synth tracks'
parameter (kind "synth"), a kit field the FX track's ("fx"), or the CV
track's when it declares `"track": "cv"` ("cv"). Each code entry says its
kind, "next_code" gives the next never-used code of each kind, and a code
freed in one kind is given again only in that kind:

     "codes": [{"mod", "sym", "code", "kind"}], "freed_codes": [...],
     "next_code": {"synth": 112, "fx": 112, "cv": 112}

A field whose kind changes is a new parameter: its old code is freed. The
kind is part of the layout ID. On the A4 every modulation source can target
a mod parameter, so `"mod": true` there covers the LFOs too (no "lfo"), and
a kit field can have it. A CV field's code has CV_FLAG set in
core_lock_codes. A `"cc": true` field takes a CC from the A4's pool (core-a4mk2
0.5): the CCs no table of stock's maps on a track's channel; a kit field
(FX or CV) only those the FX and CV tables leave free too.

Field defaults (core-ar2 0.10). A field declared with `"init": N` (0 < N <
2**bits) reads N where its bits are zero: in a new project, after its scope
was reset, and in data saved by another layout. The core keeps a field's
value XOR its init (store bits = value ^ init), so every value round-trips
and everything that goes through core_store_get and core_store_set (p-locks,
scenes, MIDI, the smoothed value, RANDOMIZE and RELOAD PAGE) works on the
value. A field's init is part of where its data means what it says, so it is
kept with the field in the lockfile ("init", written only when not 0) and is
part of the layout ID: a field whose init changes is a new field, like one
whose width changed. The descriptor of a field with an init carries its slot
in core_field_inits (1..63, bits 16..21; 0 for none): no scope keeps more
than 2**16 bits, so the offset never needs those bits. A lockfile with an
init is format 2, which an older elekloader refuses instead of misreading.

Handles (core-ar2 0.11). A field declared `"handle": true` holds a mod's
handle on something kept elsewhere (for the Sidecar mods, a record on the
Pi), 0 for none. Nothing about its bits changes: it is placed, kept and read
like any field, it is not in the lockfile and not part of the layout ID, and
the same field with or without the mark links to the same bytes. The linker
gives the core the table core_handles, each handle field's descriptor in the
lockfile's order, which core_handle_fields walks over every item of the
project, so a mod can list every handle a project uses. A handle is not a
parameter (no "lock") and has no init (0 is none).

Knob ids (core-ar2 0.13). A mod that declares `"knobs": n` in its mod.json
gets a run of n knob ids from the device's first mod id up (555 on the
Analog Rytm MKII, the profile's param_ids), and the symbol `__knobs` is its
first. The ids are not stored data (the core keeps no lock of a mod-kept
knob, and saved locks name lock codes), so they are not part of the layout ID;
the lockfile keeps them only so screens and test sheets stay the same from
one build to the next, in three more keys written once a build has such a
mod:

     "knobs": [{"mod", "first", "count"}], "freed_knobs": [{"mod", "first", "count"}],
     "next_knob": 567

A mod keeps its run while it asks for the same count. A mod that leaves the
build keeps its run in "freed_knobs" and gets it back when it returns. A mod
whose count changes keeps its first id when the new run has room there, and
otherwise takes never-used ids from "next_knob" up, past the ids other mods
take (fixed ids in their entries included). Only when the never-used ids run
out are the freed runs given out again. A core that keeps no lockfile still
gets the same ids for the same mods: they are given out from the first id in
the order of the mods' ids.

Machine slots (core-ar2, from this branch's core on). A mod that declares
`"machine_knobs": [k0, k1, ...]` gets one machine slot for each entry, a slot with
records for at least that many knobs (from the first), and the symbol
`__machines` + i is its i-th slot (a relocation, not a sum: the linker writes
the slot). Unlike knob ids, a slot is stored data: every sound and kit saves
its machine's number, so an assignment must not move. The lockfile keeps it
in two more keys, written once a build has such a mod, outside the layout ID:

     "machines": [{"mod", "index", "slot", "knobs"}],
     "freed_machines": [{"mod", "index", "slot", "knobs"}]

A machine keeps its slot while the slot has its knobs. One whose mod leaves
the build, or that the mod no longer asks for, moves to "freed_machines" and
gets its slot back when it returns. New machines take never-used slots first,
the slot with the fewest knobs that has enough, then the lowest; only when
none is left are freed slots given out again. Slots a mod claims by number
(`machine:<n>`, a core_machines entry that names its slot) are never given
out, and a claim on a slot the lockfile gives a mod's machine in this build is
refused rather than moving that machine. Without a lockfile the slots are
given out the same way, in the order of the mods' ids.

Id pools (any device with a lockfile). A mod that declares `"id_pools":
{"name": [first, last]}` hands those ids out; a mod that declares
`"pool_ids": {"name": n}` gets n of them, and `__pool_<name>` + i is its i-th
(a relocation, not a sum). A pool's ids are stored data (a framework mod's
machine number in each sound, say), so an id must not move. The lockfile
keeps them outside the layout ID:

     "pool_ids": [{"pool", "mod", "index", "id"}],
     "freed_pool_ids": [{"pool", "mod", "index", "id"}]

An id stays with its mod while the mod asks for it. One the mod no longer
asks for (or whose mod leaves the build) moves to "freed_pool_ids" and comes
back when it returns; new ones take the lowest never-used id of the pool, and
only when none is left are freed ids given out again (lowest first). Without
a lockfile the ids are given out the same way, in the order of the mods' ids.
What the unit's +Drive holds of a pool (the "drive" key's "pool_ids", below)
a new id skips, and a freed id is given out again only when it is not one of
them; only when nothing else is left does a mod take one, with a note.
What the +Drive keeps (docs/DRIVE.md, "+Drive storage"). The Drive Loader
places +Drive mods' fields in the bits, lock codes and CCs the flashed build
leaves free, from the top down, and keeps where in the unit's /mods/.store. A
build given that file (`--drive-store`, drive_store.reserve) keeps it in one
more key, which later builds read too until another .store replaces it:

     "drive": {"id": "0x...", "low": {"sound": 56, ...}, "codes": [127], "ccs": [119],
               "pool_ids": {"smpl_machines": [29]}}

On a device that numbers lock codes per track kind (the Analog Four MKII),
"codes" gives them per kind: {"synth": [127], "fx": [], "cv": [126]}, and a
field skips only its own kind's.

"low" is each scope's low mark (the +Drive's lowest bit; nothing below it is
the +Drive's), "codes" and "ccs" the codes and CCs its fields and parked
fields hold, "pool_ids" (only where it holds any) the ids its mods hold and
freed in each id pool. A new lockable field's code skips the +Drive's codes, and a
code freed longest ago is given out again only when it is not one of them;
a CC likewise. Only when nothing else is left does a field take one, with a
note: the loader then gives the +Drive field another at its next boot. Bits
cannot be kept that way: the boot allocator reads the build's used bits as
one mark, so a build that grows past "low" (or repacks a scope the +Drive
keeps bits in) is placed as before, with a note naming the scope the loader
repacks at its next boot. The key is not stored data: it is not part of the
layout ID.

Extension storage (core-ar2 0.28). A core that imports `__ext_ram` keeps
records for each project in raw eMMC beside its slot, so the linker (place)
gives a field its item's spare bits or its scope's extension, "x" + scope
(xsound, xkit, xglobal, xtrack, xpattern, xproject), by its "inline": true,
false, or "prefer" (the default: the spare bits while they have room). Those
scopes are placed here like the others, with their own generation and next
bit (their room is the device's "ext" "room"), and a lockfile that holds
them is format 3; their keys appear with the first extension field, so a
lockfile without one keeps its layout ID. The core's own fields come with
them, inline, in every such build: a handle in each sound, kit and pattern
(EXT_HANDLES, the item's record; a pattern's record holds its tracks' parts
too) and the project's stamp (EXT_STAMP). ext_geometry
gives the records' sizes, counts and places, which the linker passes as
EXT_GEO_SYMS, and the RAM the loaded project's extension
takes after .bss. A core with the table MOVES_TABLE converts moved fields: the
lockfile's "moves" keep where each field was (_moves, move_entries).

Nothing here is random: the same lockfile (or none) and mods always link to
the same bytes.
"""
import copy
import hashlib
import json
import re

from .elemod import ModError, _int, version_key

FORMAT = 5                                      # 2 for a field's init (core-ar2 0.10), 3 for extension fields (0.28),
                                                # 4 for cold blobs (0.29), 5 for a far scope at generation 0
                                                # (drive_store.carry: what a build with none of its fields has)
SCOPES = ('sound', 'kit', 'global', 'track', 'pattern', 'project')
# core-ar2 0.28: each scope's extension, records in raw eMMC beside the project ("Extension storage" above)
XSCOPES = tuple('x' + s for s in SCOPES)
SCOPE_NUM = {s: i + 1 for i, s in enumerate(SCOPES + XSCOPES)}
# core-ar2 0.29: cold blobs' scopes, the project's and a global slot's part of a cold area (mods/core-ar2/cold.c).
# Their numbers only order the lockfile: a cold field's FIELDS_TABLE entry carries its x scope's (KIND_COLD)
CSCOPES = ('cproject', 'cglobal')
COLD_OF = ('project', 'global')                 # the item scopes a field may be "cold" in
SCOPE_NUM.update({'cproject': 14, 'cglobal': 15})
EXT_SYM = '__ext_ram'                            # a core that keeps extension storage imports it (core-ar2 0.28)
# the core's own handle fields: the item's record in its scope's extension (a pattern's holds its tracks')
EXT_HANDLES = {'sound': 'core_xh_sound', 'kit': 'core_xh_kit', 'pattern': 'core_xh_pattern'}
EXT_HANDLE_OF = {'xsound': 'sound', 'xkit': 'kit', 'xtrack': 'pattern', 'xpattern': 'pattern'}
# the project's stamp: an ID and a save counter, inline in the project's bytes, which the extension's header repeats
EXT_STAMP = (('core_x_id', 32), ('core_x_count', 32))
# where the core's own extension fields sit: each handle at bit 0 of its scope, the stamp at the project's bits 0..63
EXT_PINS = {'core_xh_sound': 0, 'core_xh_kit': 0, 'core_xh_pattern': 0, 'core_x_id': 0, 'core_x_count': 32}
EXT_PAYLOAD = 504                                # each 512 B sector's bytes before its 8 B footer
EXT_RUN = 128                                    # sectors core-ar2 writes in one call (ext.h EXT_RUN): their staging after the clip
EXT_SECTORS = 4061                               # a slot's 2 MiB less its 2 header copies and 34 map sectors (ext.h EXT_SLOTSEC)
SCENE_ELEMS = 12                                 # (0.28) a scene- or perf-scope field's elements: one a scene or performance
SCENE_FLAG = 1 << 22                             # (0.28) in a FIELDS_TABLE entry: an array of a kit keyed by scene,
PERF_FLAG = 1 << 21                              # or by performance; the element width in bits 0..5
STEP_ELEMS = 64                                  # (core-a4mk2 0.14) a step-scope field's elements: one a step of its track
STEP_FLAG = 1 << 20                              # (core-a4mk2 0.14) in a FIELDS_TABLE entry: an array of a track keyed by step
SCENE_SCOPES = {'scene': SCENE_FLAG, 'perf': PERF_FLAG, 'step': STEP_FLAG}
MAX_SCENE_FIELDS = 32                            # (0.28) scene- and perf-scope fields a build keeps, each (scenekeep.c SK_MAX)
SCENE_SYM = 'core_scene_moved'                   # (0.28) a core that keeps scene- and perf-scope fields exports it
PERF_SYM = 'core_perf_moved'                     # (core-a4mk2 0.14) a core that keeps perf-scope fields only exports it
STEP_SYM = 'core_step_moved'                     # (core-a4mk2 0.14) a core that keeps step-scope fields exports it
COLD_PAYLOAD = 500                               # (0.29) a cold data sector's bytes before its 12 B footer
COLD_GEO_SYMS = ('__xcold1', '__xcold2')         # (0.29) the cold layout (symbols)
SAMPLE_SLOTS = 127                               # (0.30) a sample-scope field's elements: one a project sample slot
SAMPLE_FLAG = 1 << 23                            # (0.30) in a FIELDS_TABLE entry: the field is keyed by sample slot,
                                                 # an array's element width in bits 0..5
SAMPLE_IDS = 'core_sample_ids'                   # (0.30) the core's blob: a header, then each slot's 16-byte identity
SAMPLE_IDS_BYTES = 16 * (SAMPLE_SLOTS + 1)
MAX_ANCESTORS = 15
MAX_BITS = 32
MAX_COUNT = 1 << 16                             # an array's elements at most (core-ar2 0.28)
MAX_BLOB = 1 << 21                              # a byte blob's bytes at most: the 2 MiB (core-ar2 0.28)
GEN_SYMS = ('__store_gen', '__store_gen2')
IDS_TABLE = 'core_store_ids'
CODES_TABLE = 'core_lock_codes'
CCS_TABLE = 'core_lock_ccs'
LOCK_DST = 'core_lfo_dst'
FX_LOCK_DST = 'core_fx_lfo_dst'                 # core-ar2 0.9: the FX LFO's code, a kit field
LFO_FLAG = 0x100                                # in core_lock_codes: the field is an LFO destination
SMOOTH_OFF = 0x200                              # in core_lock_codes: the field's value jumps (core-ar2 0.9)
ROUTE_FLAG = 0x400                              # in core_lock_codes: a velocity/aftertouch destination (core-ar2 0.9)
CV_FLAG = 0x800                                 # in core_lock_codes: a kit field of the CV track (core-a4mk2 0.5)
FIRST_CODE, LAST_CODE = 42, 127                 # a device's codes unless its spec says others
INITS_TABLE = 'core_field_inits'                # core-ar2 0.10: the fields' inits, by slot
HANDLES_TABLE = 'core_handles'                  # core-ar2 0.11: the handle fields' descriptors
MOVES_TABLE = 'core_ext_moves'                  # core-ar2 0.28: where moved fields were (move_entries)
FIELDS_TABLE = 'core_ext_fields'                # core-ar2 0.28: the fields a descriptor can't place (field_entries)
SC_TABLE = 13                                   # a descriptor's scope for them: bits 0..15 index FIELDS_TABLE
WIDE = 1 << 16                                  # an extension field's first bit from here on is wide
MOVES_KEY = 'moves'                             # the lockfile's moves (_moves): not part of the layout
MAX_MOVES = 256
KNOB_TOP = 0xFFFF                               # the last knob id: page knob lists hold 16 bits (abs16)
MAX_INITS = 63                                  # slots 1..63, in the descriptor's bits 16..21
LOCK_SCOPES = ('sound', 'kit')
DRIVE_KEY = 'drive'                             # what the +Drive keeps (drive_store.reserve)
KIND_NAMES = {'synth': 'the synth tracks', 'fx': 'the FX track', 'cv': 'the CV track'}

# Per device: each scope's bits in its live home, and the tagged store.
DEVICES = {
    'analog-rytm-mk2': {
        'fixed': {'sound': 24, 'kit': 64, 'global': 40},
        'core_fixed': (('0.3', {'sound': 56}),),     # from that core's version on (0.3: OS 1.74 only)
        'live': {'track': 512, 'pattern': 512},     # the most the split can give an item
        'store': 4352 - 10,                          # bytes after the header
        'items': {'track': 129 * 13, 'pattern': 129},
        'split': {'track': 2, 'pattern': 4},         # a new lockfile's
        # the CCs no table of stock's maps on a track's channel and that are not
        # the performances' (0x401de1f4), in the order fields get them
        'ccs': (8, 9) + tuple(range(48, 64)) + tuple(range(65, 70)) + (84, 85) + tuple(range(110, 117)) + (119,),
        'lock_dst': 7,                              # core_lfo_dst: a code - 41, 0 for none
        'fx_lock_dst': 7,                           # core_fx_lfo_dst (core-ar2 0.9): the same, for the FX LFO
        # of the pool, the CCs stock maps on the FX channel (0x413dcb14): a kit field (the FX track's) gets none of them
        'fx_ccs_taken': (84, 85),
        # core-ar2 0.28: the extension, in raw eMMC beside each project slot (mods/core-ar2/ext.c). The
        # scopes share its 2 MiB, which is also a record's own limit (ext_geometry refuses a layout past it;
        # a field past a descriptor's 16-bit offset is a wide one, FIELDS_TABLE). The
        # handle's width per scope that has one, and the records it keeps (decided 2026-12-09): as many as a
        # project's items can name at once (mods/core-ar2/extio.c's scan): a sound in each of the 2 kit sets'
        # 128 kits' 12 tracks, the 128 pool sounds and a kit's 12 in each of the copy and the undo; the 2 kit
        # sets' kits and the copy's and undo's; the working pattern, the 128 and the copy's and undo's
        'ext': {'from': '0.28', 'tracks': 13, 'kit_sounds': 12, 'track_copies': 0,
                'room': {s: (EXT_SECTORS - 1) * EXT_PAYLOAD * 8 for s in ('xsound', 'xkit', 'xglobal', 'xtrack',
                                                                          'xpattern', 'xproject')},
                'handle_bits': {'sound': 12, 'kit': 9, 'pattern': 8},
                'records': {'sound': 2 * 128 * 12 + 128 + 2 * 12, 'kit': 2 * 128 + 2, 'pattern': 1 + 128 + 2}},
        # core-ar2 0.29: cold blobs, in an eMMC area of 1,256 data sectors per slot and working state
        # (mods/core-ar2/cold.h): the project's part is the first 1,000, each global slot's 64 of the rest
        'cold': {'from': '0.29', 'core': 'core-ar2', 'room': {'cproject': 1000 * COLD_PAYLOAD * 8, 'cglobal': 64 * COLD_PAYLOAD * 8}},
    },
    'analog-four-mk2': {                            # core-a4mk2 (mods/core-a4mk2/store.c)
        'fixed': {'sound': 32, 'kit': 128, 'global': 64},
        'live': {'track': 512, 'pattern': 512},
        'store': 4352 - 10,
        'items': {'track': 129 * 6, 'pattern': 129},
        'split': {'track': 2, 'pattern': 4},
        # core-a4mk2 0.5: codes per track kind (stock's synth, FX and CV parameter tables), 0x70..0x7f each;
        # every source is a destination of a "mod" field, so no "lfo"
        'codes': (0x70, 0x7f),
        'kinds': ('synth', 'fx', 'cv'),
        'no_lfo': True,
        # core-a4mk2 0.5: the CCs no table of stock's maps on a track's channel (the synth kind's and the controller
        # kinds' MISC, TRACK and PERF, nor bank select 0 and 32, from the records at 0x40186af4), those the FX and CV
        # kinds map first, so the synth tracks' fields take them before the CCs every kind leaves free
        'ccs': (12, 13, 14, 15, 28, 29, 30, 31, 35, 36, 37) + tuple(range(39, 48)) + (60, 61, 62, 63, 96, 97, 100, 101),
        # of the pool, the CCs the FX (12..14, 28..31) or CV (12..15) tables map: a kit field gets none of them
        'fx_ccs_taken': (12, 13, 14, 15, 28, 29, 30, 31),
        # core-a4mk2 0.14: the extension (its own ext.c, built with 6 tracks a pattern and an 11-bit sound handle:
        # the sound keeps 32 inline bits), each project slot's at 20000000 + n x 2 MiB; the scopes share it as on
        # the Rytm, and keep the records a project's items name at once: 4 sounds a kit. Its RAM keeps 2 track
        # records more: a copied track's and the record its paste replaced (extio.c's track copy and paste)
        'ext': {'from': '0.14', 'tracks': 6, 'kit_sounds': 4, 'track_copies': 2,
                'room': {s: (EXT_SECTORS - 1) * EXT_PAYLOAD * 8 for s in ('xsound', 'xkit', 'xglobal', 'xtrack',
                                                                          'xpattern', 'xproject')},
                'handle_bits': {'sound': 11, 'kit': 9, 'pattern': 8},
                'records': {'sound': 2 * 128 * 4 + 128 + 2 * 4, 'kit': 2 * 128 + 2, 'pattern': 1 + 128 + 2}},
        # core-a4mk2 0.15: cold blobs, in its own cold.c's areas from 30000000 (mods/core-a4mk2/cold.h): the same
        # area layout as core-ar2 0.29's, the project's part the first 1,000 data sectors, each global slot's 64
        'cold': {'from': '0.15', 'core': 'core-a4mk2',
                 'room': {'cproject': 1000 * COLD_PAYLOAD * 8, 'cglobal': 64 * COLD_PAYLOAD * 8}},
    },
}


def supports(dev_key):
    return dev_key in DEVICES


def lock_dst_bits(dev_key):
    """The bits of core_lfo_dst on the device, 0 where the core keeps none."""
    return _spec(dev_key).get('lock_dst', 0)


def fx_lock_dst_bits(dev_key):
    """The bits of core_fx_lfo_dst on the device, 0 where the core keeps none."""
    return _spec(dev_key).get('fx_lock_dst', 0)


def cc_pool(dev_key):
    """-> (the device's CC pool in the order fields get them, the CCs of it a kit field gets none of)."""
    sp = _spec(dev_key)
    return tuple(sp.get('ccs', ())), tuple(sp.get('fx_ccs_taken', ()))


def code_range(dev_key):
    """-> (first, last) lock code on the device."""
    return _spec(dev_key).get('codes', (FIRST_CODE, LAST_CODE))


def kinds(dev_key):
    """-> the device's track kinds that number codes apart, or () where one range serves every track."""
    return _spec(dev_key).get('kinds', ())


def kind_of(dev_key, scope, cv):
    """A lockable field's kind on the device: None where codes have no kinds."""
    if not kinds(dev_key):
        return None
    return 'synth' if base_scope(scope or '') == 'sound' else 'cv' if cv else 'fx'


def check_flags(dev_key, scopes, lfos=(), routes=(), cvs=(), ccs=()):
    """The lockable fields' flags the device can't take; scopes: {(mod, sym): scope}. Raises ModError
    '<mod>: storage field ...', as a declaration's own refusals read."""
    sp = _spec(dev_key)
    for k in sorted(lfos):
        if sp.get('no_lfo'):
            raise ModError('%s: storage field %r: on the %s every modulation source can target a "mod" field; '
                           '"lfo" is the Analog Rytm MKII\'s' % (k[0], k[1], dev_key))
    for k in sorted(routes):
        if base_scope(scopes.get(k) or '') == 'kit' and not kinds(dev_key):
            raise ModError('%s: storage field %r: a kit field (the FX track\'s) cannot be a velocity or aftertouch '
                           'destination: the FX track has no routes' % k)
    for k in sorted(cvs):
        if 'cv' not in kinds(dev_key):
            raise ModError('%s: storage field %r: the %s has no CV track' % (k[0], k[1], dev_key))
    for k in sorted(ccs):
        if not sp.get('ccs'):
            raise ModError('%s: storage field %r: the %s keeps no CCs for mod parameters' % (k[0], k[1], dev_key))


def _spec(dev_key):
    if dev_key not in DEVICES:
        raise ModError('the %s has no mod storage' % dev_key)
    return DEVICES[dev_key]


def ext_spec(dev_key, core=None):
    """The device's extension (core-ar2 0.28, core-a4mk2 0.14) with a core of that version (None: the newest),
    or None."""
    x = _spec(dev_key).get('ext')
    if x is None or core is not None and version_key(core) < version_key(x['from']):
        return None
    return x


def cold_spec(dev_key, core=None):
    """The device's cold blobs (core-ar2 0.29, core-a4mk2 0.15) with a core of that version (None: the newest), or
    None. 'core' names the device's core, for messages."""
    x = _spec(dev_key).get('cold')
    if x is None or core is not None and version_key(core) < version_key(x['from']):
        return None
    return x


def base_scope(scope):
    """An extension or cold scope's item scope ('xsound' -> 'sound', 'cproject' -> 'project'); an item scope as
    it is."""
    return scope[1:] if scope in XSCOPES or scope in CSCOPES else scope


def _scopes(gen):
    return SCOPES + (XSCOPES if 'xsound' in gen else ()) + (CSCOPES if 'cproject' in gen else ())


def scopes_of(lock):
    """The scopes a lockfile keeps: SCOPES, then XSCOPES once it holds extension fields, then CSCOPES once it holds
    cold blobs."""
    return _scopes(lock.get('generation', {}))


def _fixed(sp, core):
    fixed = dict(sp['fixed'])
    for v, f in sp.get('core_fixed', ()):
        if core is None or version_key(core) >= version_key(v):
            fixed.update(f)
    return fixed


def capacity(dev_key, split, core=None):
    """-> {scope: bits} for a split, with a core of that version (None: the
    newest core's room)."""
    sp = _spec(dev_key)
    cap = _fixed(sp, core)
    cap['track'] = 8 * split['track']
    cap['pattern'] = 8 * split['pattern']
    left = sp['store'] - sp['items']['track'] * split['track'] - sp['items']['pattern'] * split['pattern']
    cap['project'] = 8 * left
    if sp.get('ext'):
        cap.update(sp['ext']['room'])
    if sp.get('cold'):
        cap.update(sp['cold']['room'])
    return cap


def _room_core(dev_key, split, scope, core):
    """The oldest core after `core` that gives `scope` the newest core's room,
    for a message: a version that exists, so the message stays true on an OS
    that core is not made for (whose refusal then says so)."""
    most = capacity(dev_key, split)[scope]
    for v, _f in sorted(_spec(dev_key).get('core_fixed', ()), key=lambda c: version_key(c[0])):
        if version_key(v) > version_key(core) and capacity(dev_key, split, v)[scope] == most:
            return v
    return None


def _idstr(v):
    return '0x%08x' % v


def _idval(s, what):
    v = _int(s, 'lockfile: ' + what)
    if not 0 < v <= 0xFFFFFFFF:
        raise ModError('lockfile: %s %r is not a 32-bit ID other than 0' % (what, s))
    return v


def parse_locks(m):
    """A mod document's "storage" -> the syms of its lockable fields, in order.
    parse_decls checks the rest."""
    return [f['sym'] for f in m.get('storage', []) if isinstance(f, dict) and f.get('lock') is True]


def parse_lfos(m):
    """A mod document's "storage" -> the syms of its fields that are LFO destinations, in order."""
    return [f['sym'] for f in m.get('storage', []) if isinstance(f, dict) and f.get('lfo') is True]


def parse_rough(m):
    """A mod document's "storage" -> the syms of its fields declared "smooth": false, in order."""
    return [f['sym'] for f in m.get('storage', []) if isinstance(f, dict) and f.get('smooth') is False]


def parse_routes(m):
    """A mod document's "storage" -> the syms of its fields declared "mod": true (velocity and aftertouch
    destinations), in order."""
    return [f['sym'] for f in m.get('storage', []) if isinstance(f, dict) and f.get('mod') is True]


def parse_cvs(m):
    """A mod document's "storage" -> the syms of its fields declared "track": "cv" (core-a4mk2 0.5), in order."""
    return [f['sym'] for f in m.get('storage', []) if isinstance(f, dict) and f.get('track') == 'cv']


def parse_ccs(m):
    """A mod document's "storage" -> the syms of its fields with a CC, in order."""
    return [f['sym'] for f in m.get('storage', []) if isinstance(f, dict) and f.get('cc') is True]


def parse_inits(m):
    """A mod document's "storage" -> {sym: init} of its fields with an init other than 0.
    parse_decls checks the rest."""
    return {f['sym']: f['init'] for f in m.get('storage', []) if isinstance(f, dict) and f.get('init')}


def parse_offsets(m):
    """A mod document's "storage" -> {sym: offset} of its fields with an "offset" (their pinned first bit).
    parse_decls checks the rest."""
    return {f['sym']: f['offset'] for f in m.get('storage', []) if isinstance(f, dict) and 'offset' in f}


def parse_handles(m):
    """A mod document's "storage" -> the syms of its fields declared "handle": true, in order."""
    return [f['sym'] for f in m.get('storage', []) if isinstance(f, dict) and f.get('handle') is True]


PREFER = 'prefer'


def parse_inline(m):
    """A mod document's "storage" -> {sym: where it goes where the core keeps extension storage (core-ar2
    0.28)}: True, the item's own spare bits ("inline": true, refused without room); False, its extension
    record ("inline": false); PREFER, the spare bits while they have room, else the extension (the key
    absent, or "inline": "prefer"; place)."""
    return {f['sym']: f.get('inline', PREFER) for f in m.get('storage', []) if isinstance(f, dict)}


def parse_blobs(m):
    """A mod document's "storage" -> {sym: bytes} of its byte blobs ("bytes", core-ar2 0.28)."""
    return {f['sym']: f['bytes'] for f in m.get('storage', []) if isinstance(f, dict) and 'bytes' in f}


def parse_cold(m):
    """A mod document's "storage" -> [sym] of its cold blobs ("cold": true, core-ar2 0.29)."""
    return [f['sym'] for f in m.get('storage', []) if isinstance(f, dict) and f.get('cold') is True]


def parse_on_request(m):
    """A mod document's "storage" -> the syms of its fields placed only on request ("on_request": true), in order."""
    return [f['sym'] for f in m.get('storage', []) if isinstance(f, dict) and f.get('on_request') is True]


REQUEST = re.compile(r'([A-Za-z0-9][A-Za-z0-9_.-]*):([A-Za-z_][A-Za-z0-9_]*)')


def parse_requests(m):
    """A mod document's "storage_requests" -> [(mod id, sym)] of the "on_request" fields it asks for, each once, in
    order: "mod-id:sym" each. Raises ModError."""
    rq = m.get('storage_requests', [])
    if not isinstance(rq, list):
        raise ModError('"storage_requests" is a list of "mod-id:sym"')
    out = []
    for r in rq:
        g = REQUEST.fullmatch(r) if isinstance(r, str) else None
        if g is None:
            raise ModError('storage request %r: a request is "mod-id:sym", a mod\'s id and its field\'s C name' % (r,))
        if (g[1], g[2]) not in out:
            out.append((g[1], g[2]))
    return out


def unrequested(mods, flashed=()):
    """The "on_request" fields no mod asks for: mods [(mod id, [on_request syms], [(mod id, sym) requests])];
    flashed: more requests, the flashed build's (a +Drive set). -> {(mod id, sym)}. A request for a field that is
    not there, or not "on_request", asks for nothing."""
    asked = set(flashed)
    for _mid, _on, rq in mods:
        asked.update(rq)
    return {(mid, sym) for mid, on, _rq in mods for sym in on if (mid, sym) not in asked}


def gained(lock, new):
    """The ids of the mods with a field in the lockfile new that lock (None: no lockfile) has no live field for. Its bits
    may be ones the Drive Loader has given a loaded mod (docs/DRIVE-CARRY.md)."""
    had = {(f['mod'], f['sym']) for f in lock['fields']} if lock else set()
    return {f['mod'] for f in new['fields'] if (f['mod'], f['sym']) not in had} if new else set()


def expand_samples(m):
    """A mod document -> (a copy whose "storage" has each sample-scope field ("scope": "sample", core-ar2 0.30)
    as the project-scope field it is laid out as: "bits" an array of 127 ("count"), "bytes" a blob of 127 times
    its bytes, slot n's element or part at n - 1; [sym] of those fields). The document itself when it has none.
    Raises ModError."""
    st = m.get('storage') if isinstance(m, dict) else None
    if not isinstance(st, list) or not any(isinstance(f, dict) and f.get('scope') == 'sample' for f in st):
        return m, []
    out, syms = [], []
    for f in st:
        if not isinstance(f, dict) or f.get('scope') != 'sample':
            out.append(f)
            continue
        if any(k in f for k in ('count', 'lock', 'handle', 'offset')) or f.get('inline') is True:
            raise ModError('storage field %r: a sample-scope field ("scope": "sample") has one element a sample slot: '
                           'no "count" or "offset", not lockable, a handle or inline' % (f.get('sym'),))
        g = dict(f, scope='project')
        if 'bytes' in f:
            if not _whole(f['bytes']) or not 1 <= f['bytes'] <= MAX_BLOB // SAMPLE_SLOTS:
                raise ModError('storage field %r: a sample-scope blob has "bytes" (1 to %d a slot)'
                               % (f.get('sym'), MAX_BLOB // SAMPLE_SLOTS))
            g['bytes'] = f['bytes'] * SAMPLE_SLOTS
        else:
            g['count'] = SAMPLE_SLOTS
        out.append(g)
        syms.append(f.get('sym'))
    return dict(m, storage=out), syms


def _steps_alias(f):
    """A storage field with "steps": true (a track field, or one with no scope) -> the same field as
    "scope": "step", which it is an alias of; any other field unchanged. Raises ModError."""
    if not isinstance(f, dict) or 'steps' not in f:
        return f
    if f['steps'] is not True or f.get('scope', 'track') not in ('track', 'step'):
        raise ModError('storage field %r: "steps": true is "scope": "step" (a track field, one element a step)'
                       % f.get('sym'))
    return dict({k: v for k, v in f.items() if k != 'steps'}, scope='step')


def expand_scenes(m):
    """A mod document -> (a copy whose "storage" has each scene-, perf- or step-scope field ("scope": "scene" or
    "perf", core-ar2 0.28; "step", core-a4mk2 0.14) as the array it is laid out as: a kit array of 12, scene or
    performance n's element at n, or a track array of 64, step n's element at n; {sym: 'scene', 'perf' or
    'step'} of those fields). The document itself when it has none. Raises ModError."""
    st = m.get('storage') if isinstance(m, dict) else None
    if isinstance(st, list):
        st = [_steps_alias(f) for f in st]
    if not isinstance(st, list) or not any(isinstance(f, dict) and f.get('scope') in SCENE_SCOPES for f in st):
        return m, {}
    out, syms = [], {}
    for f in st:
        if not isinstance(f, dict) or f.get('scope') not in SCENE_SCOPES:
            out.append(f)
            continue
        if any(k in f for k in ('count', 'bytes', 'lock', 'handle', 'offset')) or f.get('inline') is True:
            raise ModError('storage field %r: a %s-scope field ("scope": "%s") has one element a %s: no "count", '
                           '"bytes" or "offset", not lockable, a handle or inline'
                           % (f.get('sym'), f['scope'], f['scope'],
                              {'scene': 'scene', 'perf': 'performance', 'step': 'step'}[f['scope']]))
        if f['scope'] == 'step':
            out.append(dict(f, scope='track', count=STEP_ELEMS))
        else:
            out.append(dict(f, scope='kit', count=SCENE_ELEMS))
        syms[f.get('sym')] = f['scope']
    return dict(m, storage=out), syms


def parse_counts(m):
    """A mod document's "storage" -> {sym: elements} of its arrays ("count", core-ar2 0.28)."""
    return {f['sym']: f['count'] for f in m.get('storage', []) if isinstance(f, dict) and 'count' in f}


def parse_decls(m):
    """A mod document's "storage" -> [(sym, scope, bits)]. Raises ModError."""
    out, seen = [], set()
    st = m.get('storage', [])
    if not isinstance(st, list):
        raise ModError('"storage" is a list of fields')
    for f in st:
        if not isinstance(f, dict) or set(f) - {'sym', 'scope', 'bits', 'lock', 'cc', 'lfo', 'smooth', 'mod', 'track', 'init',
                                                'handle', 'offset', 'inline', 'count', 'bytes', 'cold', 'on_request'}:
            raise ModError('a storage field is {"sym", "scope", "bits"}, and "lock" for a lockable one')
        for k in ('lock', 'cc', 'lfo', 'smooth', 'mod', 'handle', 'inline', 'cold', 'on_request'):
            if k in f and not isinstance(f[k], bool) and not (k == 'inline' and f[k] == PREFER):
                raise ModError('storage field %r: "%s" is true or false%s'
                               % (f.get('sym'), k, ', or "prefer"' if k == 'inline' else ''))
        if f.get('cc') and not f.get('lock'):
            raise ModError('storage field %r: only a lockable field ("lock": true) can have a CC'
                           % (f.get('sym'),))
        if f.get('lfo') and not f.get('lock'):
            raise ModError('storage field %r: only a lockable field ("lock": true) can be an LFO destination'
                           % (f.get('sym'),))
        if f.get('mod') and not f.get('lock'):
            raise ModError('storage field %r: only a lockable field ("lock": true) can be a velocity or aftertouch '
                           'destination' % (f.get('sym'),))
        if 'smooth' in f and not f.get('lock'):
            raise ModError('storage field %r: only a lockable field ("lock": true) is smoothed'
                           % (f.get('sym'),))
        if f.get('on_request') and f.get('lock'):
            raise ModError('storage field %r: a field placed on request ("on_request": true) is not lockable'
                           % (f.get('sym'),))
        if f.get('handle') and f.get('lock'):
            raise ModError('storage field %r: a handle ("handle": true) is not a parameter: it cannot be lockable'
                           % (f.get('sym'),))
        if f.get('handle') and f.get('init'):
            raise ModError('storage field %r: a handle ("handle": true) has no init: 0 is none'
                           % (f.get('sym'),))
        if f.get('lock') and f.get('scope') not in LOCK_SCOPES:
            raise ModError('storage field %r: only %s fields can be lockable'
                           % (f.get('sym'), ' and '.join(LOCK_SCOPES)))
        if 'track' in f and (f['track'] != 'cv' or f.get('scope') != 'kit' or not f.get('lock')):
            raise ModError('storage field %r: "track" is "cv", on a lockable kit field (the CV track\'s)'
                           % (f.get('sym'),))
        sym, scope, bits = f.get('sym'), f.get('scope'), f.get('bits')
        if f.get('cold') and ('bytes' not in f or scope not in COLD_OF):
            raise ModError('storage field %r: a cold blob ("cold": true) is a byte blob ("bytes") in %s scope'
                           % (sym, ' or '.join(COLD_OF)))
        if 'bytes' in f:                # a byte blob (core-ar2 0.28): bytes, not bits
            if 'bits' in f or not _whole(f['bytes']) or not 1 <= f['bytes'] <= MAX_BLOB:
                raise ModError('storage field %r: a byte blob has "bytes" (1 to %d) and no "bits"'
                               % (sym, MAX_BLOB))
            if any(k in f for k in ('lock', 'handle', 'init', 'count')) or f.get('inline') is True:
                raise ModError('storage field %r: a byte blob ("bytes") is kept in the extension record of its item, '
                               'and has no init, count or lock and is not a handle' % (sym,))
            if 'offset' in f and _whole(f['offset']) and f['offset'] % 8:
                raise ModError('storage field %r: the offset of a byte blob is on a byte (a multiple of 8)' % (sym,))
            bits = 8
        if not isinstance(sym, str) or not re.fullmatch(r'[A-Za-z_][A-Za-z0-9_]*', sym):
            raise ModError('storage field %r: "sym" is a C name' % (sym,))
        if scope not in SCOPES:
            raise ModError('storage field %s: scope %r (%s)' % (sym, scope, ', '.join(SCOPES)))
        if not _whole(bits) or not 1 <= bits <= MAX_BITS:
            raise ModError('storage field %s: bits %r (1 to %d)' % (sym, bits, MAX_BITS))
        if 'init' in f and (not _whole(f['init']) or not 0 <= f['init'] < 1 << bits):
            raise ModError('storage field %s: init %r (0 to %d, what its %d bits hold)'
                           % (sym, f['init'], (1 << bits) - 1, bits))
        if 'count' in f and (not _whole(f['count']) or not 1 <= f['count'] <= MAX_COUNT):
            raise ModError('storage field %s: count %r (the elements of an array, 1 to %d)' % (sym, f['count'], MAX_COUNT))
        if 'count' in f and (f.get('lock') or f.get('handle') or f.get('inline') is True):
            raise ModError('storage field %s: an array ("count") is kept in the extension record of its item, and is '
                           'not lockable or a handle' % sym)
        if 'offset' in f and (not _whole(f['offset']) or f['offset'] < 0):
            raise ModError('storage field %s: offset %r (its first bit in the scope, 0 or more)'
                           % (sym, f['offset']))
        if sym in seen:
            raise ModError('storage field %s is declared twice' % sym)
        seen.add(sym)
        out.append((sym, scope, bits))
    return out


def _field_key(f):
    return (SCOPE_NUM[f['scope']], f['offset'], f['bits'], f['mod'], f['sym'])


def layout_id(lock):
    """A layout's ID: the first 4 bytes of a SHA-256 of everything that says
    where data sits (not the ID or the ancestors), other than 0. Freed fields
    count: their bits still hold their values, which a field coming back
    reads."""
    sc = scopes_of(lock)                # the extension's scopes count only where there are any: older IDs stay
    what = [lock['elekloader_store'], lock['device'], [lock['split']['track'], lock['split']['pattern']],
            [lock['generation'][s] for s in sc], [lock['next'][s] for s in sc]]
    for k in ('fields', 'freed'):       # a field's init counts only where there is one: older IDs stay
        what.append([[f['scope'], f['offset'], f['bits'], f['mod'], f['sym']] + ([f['init']] if f.get('init') else [])
                     + ([['count', f['count']]] if f.get('count') else [])
                     + ([['bytes', f['bytes']]] if f.get('bytes') else []) for f in sorted(lock[k], key=_field_key)])
    if lock.get('codes') or lock.get('freed_codes'):   # a lockfile with no codes keeps its ID
        if isinstance(lock['next_code'], dict):         # codes per track kind (core-a4mk2 0.5): the kind counts
            ks = kinds(lock['device'])
            what.append([[lock['next_code'][k] for k in ks]]
                        + [[c['code'], c['mod'], c['sym'], c['kind']] for k in ('codes', 'freed_codes')
                           for c in sorted(lock[k], key=lambda c: (ks.index(c['kind']), c['code']))])
        else:
            what.append([lock['next_code']] + [[c['code'], c['mod'], c['sym']] for k in ('codes', 'freed_codes')
                                               for c in sorted(lock[k], key=lambda c: c['code'])])
    return int(hashlib.sha256(json.dumps(what).encode('ascii')).hexdigest()[:8], 16) or 1


def fresh(dev_key):
    sp = _spec(dev_key)
    lock = {'elekloader_store': 1, 'device': dev_key, 'id': None,
            'ancestors': [], 'split': dict(sp['split']),
            'generation': {s: 1 for s in SCOPES}, 'next': {s: 0 for s in SCOPES},
            'fields': [], 'freed': []}
    lock['id'] = _idstr(layout_id(lock))
    return lock


def check_lock(lock, dev_key):
    """Validate a lockfile's shape. Raises ModError."""
    if not isinstance(lock, dict):
        raise ModError('lockfile: not a JSON object')
    v = lock.get('elekloader_store')
    if not _whole(v):
        raise ModError('lockfile: not an elekloader storage lockfile')
    if v > FORMAT:
        raise ModError('lockfile: format %d is newer than this elekloader (%d): update elekloader'
                       % (v, FORMAT))
    if v < 1:
        raise ModError('lockfile: format %r' % v)
    if lock.get('device') != dev_key:
        raise ModError('lockfile: made for the %s, not the %s' % (lock.get('device'), dev_key))
    _idval(lock.get('id'), 'id')
    anc = lock.get('ancestors', [])
    if not isinstance(anc, list):
        raise ModError('lockfile: "ancestors" is a list')
    for a in anc:
        _idval(a, 'ancestor')
    sp = lock.get('split')
    if not isinstance(sp, dict) or set(sp) != {'track', 'pattern'} or \
            not all(_whole(sp[k]) and sp[k] >= 0 for k in sp):
        raise ModError('lockfile: "split" gives bytes per track and per pattern')
    cap = capacity(dev_key, sp)
    if cap['project'] < 0 or 8 * sp['track'] > _spec(dev_key)['live']['track'] or \
            8 * sp['pattern'] > _spec(dev_key)['live']['pattern']:
        raise ModError('lockfile: the split %d/%d does not fit the store' % (sp['track'], sp['pattern']))
    sc = _scopes(lock['generation']) if isinstance(lock.get('generation'), dict) else SCOPES
    if any(s in XSCOPES for s in sc) and (v < 3 or not _spec(dev_key).get('ext')):
        raise ModError('lockfile: extension scopes in a lockfile of format %d, or for a device with no extension'
                       % v)
    if any(s in CSCOPES for s in sc) and (v < 4 or not _spec(dev_key).get('cold')):
        raise ModError('lockfile: cold scopes in a lockfile of format %d, or for a device with no cold blobs' % v)
    for k in ('generation', 'next'):
        d = lock.get(k)
        if not isinstance(d, dict) or set(d) != set(sc) or \
                not all(_whole(d[s]) for s in sc):
            raise ModError('lockfile: "%s" gives a number per scope' % k)
    for s in sc:
        if not (0 if v >= 5 and s in XSCOPES + CSCOPES else 1) <= lock['generation'][s] <= 255:
            raise ModError('lockfile: generation %r of %s' % (lock['generation'][s], s))
        if not 0 <= lock['next'][s] <= cap[s]:
            raise ModError('lockfile: next bit %r of %s' % (lock['next'][s], s))
    for k in ('fields', 'freed'):
        fs = lock.get(k)
        if not isinstance(fs, list):
            raise ModError('lockfile: "%s" is a list' % k)
        for f in fs:
            if not isinstance(f, dict) or set(f) - {'init', 'count', 'bytes'} != {'mod', 'sym', 'scope', 'offset', 'bits'} \
                    or 'count' in f and (f['scope'] not in XSCOPES or not _whole(f['count']) or f['count'] < 1
                                         or f['count'] > MAX_COUNT) \
                    or f['scope'] in CSCOPES and 'bytes' not in f \
                    or 'bytes' in f and (f['scope'] not in XSCOPES + CSCOPES or not _whole(f['bytes']) or f['bytes'] < 1
                                         or f['bytes'] > MAX_BLOB or f['bits'] != 8 or 'count' in f or 'init' in f
                                         or not _whole(f['offset']) or f['offset'] % 8) \
                    or not isinstance(f['mod'], str) or not isinstance(f['sym'], str) \
                    or f['scope'] not in sc or not _whole(f['offset']) or f['offset'] < 0 \
                    or not _whole(f['bits']) or not 1 <= f['bits'] <= MAX_BITS \
                    or 'init' in f and (v < 2 or not _whole(f['init']) or not 0 < f['init'] < 1 << f['bits']):
                raise ModError('lockfile: a bad entry in "%s"' % k)
            if k == 'fields' and not 0 <= f['offset'] <= lock['next'][f['scope']] - _span(f):
                raise ModError('lockfile: field %s of %s lies past its scope\'s used bits'
                               % (f['sym'], f['mod']))
    if any(k in lock for k in ('codes', 'freed_codes', 'next_code')):
        first, last = code_range(dev_key)
        ks = kinds(dev_key)
        nc = lock.get('next_code')
        if ks:                          # one range a track kind (core-a4mk2 0.5)
            if not isinstance(nc, dict) or set(nc) != set(ks) or \
                    not all(_whole(nc[k]) and first <= nc[k] <= last + 1 for k in ks):
                raise ModError('lockfile: "next_code" %r' % (nc,))
        elif not _whole(nc) or not first <= nc <= last + 1:
            raise ModError('lockfile: "next_code" %r' % (nc,))
        seen = set()
        for k in ('codes', 'freed_codes'):
            cs = lock.get(k)
            if not isinstance(cs, list):
                raise ModError('lockfile: "%s" is a list' % k)
            for c in cs:
                if not isinstance(c, dict) or set(c) != ({'mod', 'sym', 'code', 'kind'} if ks else {'mod', 'sym', 'code'}) \
                        or not isinstance(c['mod'], str) or not isinstance(c['sym'], str) \
                        or (ks and c['kind'] not in ks) or not _whole(c['code']) \
                        or not first <= c['code'] < (nc[c['kind']] if ks else nc) \
                        or (c.get('kind'), c['code']) in seen:
                    raise ModError('lockfile: a bad entry in "%s"' % k)
                seen.add((c.get('kind'), c['code']))
        placed = {(f['mod'], f['sym']): base_scope(f['scope']) for f in lock['fields']
                  if base_scope(f['scope']) in LOCK_SCOPES}
        if any((c['mod'], c['sym']) not in placed for c in lock['codes']):
            raise ModError('lockfile: a code for a field that is not a placed sound or kit field')
        if ks and any((placed[(c['mod'], c['sym'])] == 'sound') != (c['kind'] == 'synth') for c in lock['codes']):
            raise ModError('lockfile: a code of a kind its field\'s scope does not have')
    if 'ccs' in lock or 'freed_ccs' in lock:
        pool, seen = _spec(dev_key).get('ccs', ()), set()
        for k in ('ccs', 'freed_ccs'):
            cs = lock.get(k)
            if not isinstance(cs, list):
                raise ModError('lockfile: "%s" is a list' % k)
            for c in cs:
                if not isinstance(c, dict) or set(c) != {'mod', 'sym', 'cc'} \
                        or not isinstance(c['mod'], str) or not isinstance(c['sym'], str) \
                        or not _whole(c['cc']) or c['cc'] not in pool or c['cc'] in seen:
                    raise ModError('lockfile: a bad entry in "%s"' % k)
                seen.add(c['cc'])
        kits = {(f['mod'], f['sym']) for f in lock['fields'] if base_scope(f['scope']) == 'kit'}
        if any((c['mod'], c['sym']) in kits and c['cc'] in _spec(dev_key).get('fx_ccs_taken', ())
               for c in lock['ccs']):
            raise ModError('lockfile: a kit field with a CC stock uses on the FX channel')
        coded = {(c['mod'], c['sym']) for c in lock.get('codes', [])}
        if any((c['mod'], c['sym']) not in coded for c in lock['ccs']):
            raise ModError('lockfile: a CC for a field that has no lock code')
    if DRIVE_KEY in lock:
        check_drive(lock[DRIVE_KEY], dev_key)
    if MOVES_KEY in lock:
        ms = lock[MOVES_KEY]
        if v < 3 or not isinstance(ms, list) or len(ms) > MAX_MOVES:
            raise ModError('lockfile: "%s" is a list of at most %d, in format 3' % (MOVES_KEY, MAX_MOVES))
        for m in ms:
            if not isinstance(m, dict) or set(m) != {'mod', 'sym', 'scope', 'offset', 'bits', 'generation', 'split'}                     or not isinstance(m['mod'], str) or not isinstance(m['sym'], str) or m['scope'] not in SCOPES                     or not _whole(m['offset']) or not 0 <= m['offset'] < 1 << 16                     or not _whole(m['bits']) or not 1 <= m['bits'] <= MAX_BITS                     or not _whole(m['generation']) or not 1 <= m['generation'] <= 255                     or not isinstance(m['split'], dict) or set(m['split']) != {'track', 'pattern'}                     or not all(_whole(m['split'][k]) and 0 <= m['split'][k] <= 255 for k in m['split']):
                raise ModError('lockfile: a bad entry in "%s"' % MOVES_KEY)
    _check_knobs(lock)
    _check_machines(lock)
    _check_pool_ids(lock)


def _check_machines(lock):
    if not any(k in lock for k in ('machines', 'freed_machines')):
        return
    seen, slots = set(), set()
    for k in ('machines', 'freed_machines'):
        ms = lock.get(k)
        if not isinstance(ms, list):
            raise ModError('lockfile: "%s" is a list' % k)
        for r in ms:
            if not isinstance(r, dict) or set(r) != {'mod', 'index', 'slot', 'knobs'} \
                    or not isinstance(r['mod'], str) or not all(_whole(r[x]) for x in ('index', 'slot', 'knobs')) \
                    or k == 'machines' and ((r['mod'], r['index']) in seen or r['slot'] in slots):
                raise ModError('lockfile: a bad entry in "%s"' % k)
            if k == 'machines':
                seen.add((r['mod'], r['index']))
                slots.add(r['slot'])


def _check_pool_ids(lock):
    if not any(k in lock for k in ('pool_ids', 'freed_pool_ids')):
        return
    seen, ids = set(), set()
    for k in ('pool_ids', 'freed_pool_ids'):
        rs = lock.get(k)
        if not isinstance(rs, list):
            raise ModError('lockfile: "%s" is a list' % k)
        for r in rs:
            if not isinstance(r, dict) or set(r) != {'pool', 'mod', 'index', 'id'} \
                    or not isinstance(r['pool'], str) or not isinstance(r['mod'], str) \
                    or not all(_whole(r[x]) for x in ('index', 'id')) \
                    or k == 'pool_ids' and ((r['pool'], r['mod'], r['index']) in seen
                                            or (r['pool'], r['id']) in ids):
                raise ModError('lockfile: a bad entry in "%s"' % k)
            if k == 'pool_ids':
                seen.add((r['pool'], r['mod'], r['index']))
                ids.add((r['pool'], r['id']))


def pool_ids(lock, pool, want, span, taken=(), avoid=(), down=False):
    """Give each mod in want ({mod id: n}) n ids of the pool named pool, span = [first, last],
    in lock (changed in place; {} for a build without a lockfile). Never an id in taken (the ids
    flashed modules hold, for the +Drive's); a new id skips those in avoid (the unit's +Drive's,
    for a flashed build) until no other is left. down: new ids from the top down (the +Drive's).
    -> ({mod id: [id, ...]}, [notes]). Raises ModError, with .mod the mod that got none."""
    first, last = span
    taken = frozenset(taken)
    avoid = frozenset(avoid) - taken
    ids = range(last, first - 1, -1) if down else range(first, last + 1)
    mine = [r for r in lock.get('pool_ids', []) if r['pool'] == pool]
    freed0 = [r for r in lock.get('freed_pool_ids', []) if r['pool'] == pool]
    if not want and not mine and not freed0:
        return {}, []
    notes, held, freed = [], [], []
    for r in mine:
        if r['index'] < want.get(r['mod'], 0) and first <= r['id'] <= last and r['id'] not in taken:
            held.append(dict(r))
        elif r['id'] in taken:
            notes.append('%s: id %d of pool %s given up: a flashed mod holds it' % (r['mod'], r['id'], pool))
        else:
            freed.append(dict(r))
            notes.append('%s: id %d of pool %s freed, kept for it until the unused ids run out'
                         % (r['mod'], r['id'], pool))
    freed += [dict(r) for r in freed0 if first <= r['id'] <= last and r['id'] not in taken]
    kept = {(r['mod'], r['index']) for r in held}
    hint = ', which the +Drive holds: the Drive Loader gives its mod another'
    for mod in sorted(want):
        for i in range(want[mod]):
            if (mod, i) in kept:
                continue
            held_ids = {r['id'] for r in held} | taken
            back = [r for r in freed if (r['mod'], r['index']) == (mod, i) and r['id'] not in held_ids]
            freed = [r for r in freed if (r['mod'], r['index']) != (mod, i)]
            if back:
                at = back[-1]['id']
                notes.append('%s: id %d of pool %s back%s' % (mod, at, pool, hint if at in avoid else ''))
            else:
                busy = held_ids | avoid | {r['id'] for r in freed}
                fit = [v for v in ids if v not in busy]
                if not fit and freed:
                    notes.append('pool %s: ids freed by %s given out again'
                                 % (pool, ', '.join(sorted({r['mod'] for r in freed}))))
                    freed = []
                    fit = [v for v in ids if v not in held_ids | avoid]
                if not fit:
                    fit = [v for v in ids if v not in held_ids]
                    if fit:
                        notes.append('%s: id %d of pool %s%s; no other is left' % (mod, fit[0], pool, hint))
                if not fit:
                    e = ModError('%s asks for more ids from the pool %s than it has free (%d..%d)'
                                 % (mod, pool, first, last))
                    e.mod = mod                 # the +Drive linker refuses that mod (drive.py)
                    raise e
                at = fit[0]
                if not avoid or at not in avoid:
                    notes.append('%s: id %d of pool %s' % (mod, at, pool))
            held.append({'pool': pool, 'mod': mod, 'index': i, 'id': at})
    lock['pool_ids'] = sorted([r for r in lock.get('pool_ids', []) if r['pool'] != pool] + held,
                              key=lambda r: (r['pool'], r['id']))
    lock['freed_pool_ids'] = [r for r in lock.get('freed_pool_ids', []) if r['pool'] != pool] + freed
    out = {}
    for r in sorted(held, key=lambda r: (r['mod'], r['index'])):
        out.setdefault(r['mod'], []).append(r['id'])
    return out, notes


def machines(lock, want, slots, direct=(), avoid=()):
    """Give each machine a mod asks for (want: {mod id: [knobs, ...]}) a slot of slots
    ({slot: the knobs it has records for}) in lock (changed in place; {} for a build without a
    lockfile), never one of direct (slots mods claim by number). A new machine skips the slots in
    avoid (the unit's +Drive's, for a flashed build) until no other is left. -> ({mod id: [slot,
    ...]}, [notes]). Raises ModError, with .mod the mod whose machine got none."""
    had, freed0 = lock.get('machines', []), lock.get('freed_machines', [])
    if not want and not had and not freed0:
        return {}, []
    direct = set(direct)
    avoid = set(avoid) - direct
    hint = ', which the +Drive holds: the Drive Loader gives its machine another'
    notes, held, freed = [], [], []

    def asked(r):
        ks = want.get(r['mod'], [])
        return r['index'] < len(ks)
    for r in had:
        if asked(r) and r['slot'] in direct:
            raise ModError('machine slot %d is claimed by number, and the lockfile gives it to %s\'s machine %d '
                           '(saved sounds name the slot): give the claim another slot'
                           % (r['slot'], r['mod'], r['index']))
        k = want[r['mod']][r['index']] if asked(r) else None
        if k is None and r['slot'] in direct:
            notes.append('slot %d, freed by %s, is claimed by number' % (r['slot'], r['mod']))
            continue
        if k is not None and r['slot'] in slots and slots[r['slot']] >= k:
            held.append(dict(r, knobs=k))
            continue
        freed.append(dict(r))
        if k is not None:
            notes.append('%s: machine %d needs %d knobs, which slot %d has not: it moves, and sounds saved '
                         'with it load another machine' % (r['mod'], r['index'], k, r['slot']))
        else:
            notes.append('%s: machine %d freed slot %d, kept for it until the unused slots run out'
                         % (r['mod'], r['index'], r['slot']))
    for r in freed0:
        if r['slot'] in direct:
            notes.append('slot %d, freed by %s, is claimed by number' % (r['slot'], r['mod']))
        else:
            freed.append(dict(r))
    kept = {(r['mod'], r['index']) for r in held}
    for mod in sorted(want):
        for i, k in enumerate(want[mod]):
            if (mod, i) in kept:
                continue
            taken = direct | {r['slot'] for r in held}
            back = [r for r in freed if (r['mod'], r['index']) == (mod, i)
                    and r['slot'] not in taken and slots.get(r['slot'], -1) >= k]
            freed = [r for r in freed if (r['mod'], r['index']) != (mod, i)]
            if back:
                at = back[-1]['slot']
                notes.append('%s: machine %d back in slot %d%s' % (mod, i, at, hint if at in avoid else ''))
            else:
                at = None
                for again in (False, True):
                    if again:
                        if not freed:
                            break
                        notes.append('machine slots freed by %s given out again'
                                     % ', '.join(sorted({r['mod'] for r in freed})))
                        freed = []
                    busy = taken | avoid | {r['slot'] for r in freed}
                    fit = sorted((slots[s], s) for s in slots if s not in busy and slots[s] >= k)
                    if fit:
                        at = fit[0][1]
                        break
                if at is None and avoid:        # only the +Drive's are left
                    busy = taken | {r['slot'] for r in freed}
                    fit = sorted((slots[s], s) for s in slots if s not in busy and slots[s] >= k)
                    if fit:
                        at = fit[0][1]
                        notes.append('%s: machine %d in slot %d%s; no other is left' % (mod, i, at, hint))
                if at is None:
                    e = ModError('%s asks for a machine with %d knobs, and no machine slot with that many is free'
                                 % (mod, k))
                    e.mod, e.knobs = mod, k     # the +Drive linker refuses that mod (drive.py)
                    raise e
                if at not in avoid:
                    notes.append('%s: machine %d in slot %d' % (mod, i, at))
            held.append({'mod': mod, 'index': i, 'slot': at, 'knobs': k})
    lock['machines'] = sorted(held, key=lambda r: r['slot'])
    lock['freed_machines'] = freed
    out = {}
    for r in sorted(held, key=lambda r: (r['mod'], r['index'])):
        out.setdefault(r['mod'], []).append(r['slot'])
    return out, notes


def check_drive(d, dev_key):
    """Validate what the +Drive keeps (the lockfile's "drive"). Raises ModError."""
    first, last = code_range(dev_key) if supports(dev_key) else (0, -1)
    pool = _spec(dev_key).get('ccs', ())
    if not isinstance(d, dict) or set(d) - {'pool_ids', 'machines'} != {'id', 'low', 'codes', 'ccs'}:
        raise ModError('lockfile: "drive" gives id, low, codes and ccs (and pool_ids, machines)')
    _idval(d['id'], 'drive id')
    low = d['low']
    if not isinstance(low, dict) or set(low) != set(SCOPES) or \
            not all(_whole(low[s]) and 0 <= low[s] <= 0xFFFF for s in SCOPES):
        raise ModError('lockfile: "drive" "low" gives a bit per scope')
    ks = kinds(dev_key)

    def sorted_in(v, ok):
        return isinstance(v, list) and all(_whole(c) and ok(c) for c in v) and v == sorted(set(v))
    codes = d['codes']
    if ks:
        if not isinstance(codes, dict) or set(codes) != set(ks) or \
                not all(sorted_in(codes[k], lambda c: first <= c <= last) for k in ks):
            raise ModError('lockfile: "drive" "codes" gives a sorted list of the device\'s codes per track kind '
                           '(%s): the %s numbers them per kind' % (', '.join(ks), dev_key))
    elif not sorted_in(codes, lambda c: first <= c <= last):
        raise ModError('lockfile: "drive" "codes" is a sorted list of the device\'s codes')
    if not sorted_in(d['ccs'], lambda c: c in pool):
        raise ModError('lockfile: "drive" "ccs" is a sorted list of the device\'s ccs')
    if 'pool_ids' in d and (not isinstance(d['pool_ids'], dict) or not all(
            isinstance(k, str) and sorted_in(v, lambda c: 0 <= c <= 0xFFFF) for k, v in d['pool_ids'].items())):
        raise ModError('lockfile: "drive" "pool_ids" maps a pool\'s name to a sorted list of ids')
    if 'machines' in d and not sorted_in(d['machines'], lambda c: 0 <= c <= 255):
        raise ModError('lockfile: "drive" "machines" is a sorted list of machine slots')


def drive_codes(d):
    """What the +Drive keeps (the lockfile's "drive") -> how many lock codes it holds, of every kind."""
    c = d['codes']
    return sum(len(v) for v in c.values()) if isinstance(c, dict) else len(c)


def _check_knobs(lock):
    if not any(k in lock for k in ('knobs', 'freed_knobs', 'next_knob')):
        return
    nk = lock.get('next_knob')
    if not _whole(nk) or not 0 <= nk <= KNOB_TOP + 1:
        raise ModError('lockfile: "next_knob" %r' % (nk,))
    seen = set()
    for k in ('knobs', 'freed_knobs'):
        ks = lock.get(k)
        if not isinstance(ks, list):
            raise ModError('lockfile: "%s" is a list' % k)
        for r in ks:
            if not isinstance(r, dict) or set(r) != {'mod', 'first', 'count'} \
                    or not isinstance(r['mod'], str) or not _whole(r['first']) or not _whole(r['count']) \
                    or r['count'] < 1 or r['first'] < 0 or r['first'] + r['count'] > nk \
                    or k == 'knobs' and r['mod'] in seen:
                raise ModError('lockfile: a bad entry in "%s"' % k)
            if k == 'knobs':
                seen.add(r['mod'])
    runs = sorted((r['first'], r['first'] + r['count'] - 1) for r in lock['knobs'])
    if any(b[0] <= a[1] for a, b in zip(runs, runs[1:])):
        raise ModError('lockfile: two mods\' knob ids overlap')


def knobs(lock, want, first, fixed=(), top=KNOB_TOP):
    """Give each mod in want ({mod id: count}) a run of knob ids from first up, in lock
    (changed in place; a dict, {} for a build without a lockfile), past the runs in fixed
    ([(first, last)]: ids mods' entries name themselves). Not part of the layout ID.
    -> ({mod id: its first id}, [notes]). Raises ModError."""
    had, freed0 = lock.get('knobs', []), lock.get('freed_knobs', [])
    if not want and not had and not freed0:
        return {}, []
    fixed = [(a, b) for a, b in fixed if b >= first]
    nxt = max(first, lock.get('next_knob', first))
    notes, runs, freed = [], [], [dict(r) for r in freed0]

    def clash(a, n, taken):
        return [y for x, y in taken if a <= y and x <= a + n - 1]

    def span(r):
        return (r['first'], r['first'] + r['count'] - 1)
    for r in had:
        hit = clash(r['first'], r['count'], fixed)
        if want.get(r['mod']) == r['count'] and not hit:
            runs.append(dict(r))
            continue
        freed.append(dict(r))
        if r['mod'] not in want:
            notes.append('%s: knob ids %d..%d freed, and kept for it until the unused ids run out'
                         % ((r['mod'],) + span(r)))
    for mod in sorted(set(want) - {r['mod'] for r in runs}):
        n = want[mod]
        taken = fixed + [span(r) for r in runs] + [span(r) for r in freed if r['mod'] != mod]
        at = next((r['first'] for r in reversed([r for r in freed if r['mod'] == mod])
                   if r['first'] + n - 1 <= top and not clash(r['first'], n, taken)), None)
        freed = [r for r in freed if r['mod'] != mod]
        if at is not None:
            notes.append('%s: back with knob ids %d..%d' % (mod, at, at + n - 1))
        else:
            for again in (False, True):
                if again:              # the never-used ids are gone: give the freed runs out again
                    if not freed:
                        at = None
                        break
                    notes.append('knob ids freed by %s given out again' % ', '.join(sorted({r['mod'] for r in freed})))
                    freed = []
                    taken = fixed + [span(r) for r in runs]
                at = first if again else nxt
                while True:
                    hit = clash(at, n, taken)
                    if not hit:
                        break
                    at = max(hit) + 1
                if at + n - 1 <= top:
                    break
                at = None
            if at is None:
                e = ModError('%s asks for %d knob ids, and ids %d..%d have no run that long free'
                             % (mod, n, first, top))
                e.mod = mod                    # the +Drive linker refuses that mod (drive.py)
                raise e
            notes.append('%s: knob ids %d..%d' % (mod, at, at + n - 1))
        runs.append({'mod': mod, 'first': at, 'count': n})
        nxt = max(nxt, at + n)
    lock['knobs'] = sorted(runs, key=lambda r: r['first'])
    lock['freed_knobs'] = freed
    lock['next_knob'] = max([nxt] + [r['first'] + r['count'] for r in runs + freed])
    return {r['mod']: r['first'] for r in runs}, notes


def _whole(v):
    return isinstance(v, int) and not isinstance(v, bool)


def _bump(g):
    return 1 if g >= 255 else g + 1


def _span_of(bits, count=0):
    """The bits a field takes: its width, or for an array of count elements (core-ar2 0.28) as many to a sector's
    payload as fit, each payload's run from its first bit (no element crosses a sector)."""
    if not count:
        return bits
    per = 8 * EXT_PAYLOAD // bits
    return (count - 1) // per * 8 * EXT_PAYLOAD + ((count - 1) % per + 1) * bits


def _span(f):
    return 8 * f['bytes'] if f.get('bytes') else _span_of(f['bits'], f.get('count', 0))


def _shape(f):
    """What a field is, beyond where: (scope, bits, init, count, bytes), as allocate's want."""
    return (f['scope'], f['bits'], f.get('init', 0), f.get('count', 0), f.get('bytes', 0))


def _want_span(w):
    return 8 * w[4] if w[4] else _span_of(w[1], w[3])


def _fit(taken, f, cap, page):
    """_first_fit for a field: a byte blob (core-ar2 0.28) on a byte and across sectors, anything else inside
    page."""
    if f.get('bytes'):
        return _first_fit(taken, _span(f), cap, None, 8)
    return _first_fit(taken, _span(f), cap, page)


def _spans(fs):
    return sorted((f['offset'], f['offset'] + _span(f)) for f in fs)


def _first_fit(taken, bits, cap, page=None, align=1):
    """The lowest bit where `bits` bits lie clear of the spans taken and inside cap, or None; with a page, inside
    one page of that many bits (an extension field never crosses a sector)."""
    at = 0
    if page:
        while True:
            if bits > page:             # an array past a sector's payload: from a payload's first bit
                at = -(-at // page) * page
            elif at // page != (at + bits - 1) // page:
                at = (at // page + 1) * page
            hit = [b for a, b in taken if at < b and a < at + bits]
            if not hit:
                break
            at = max(hit)
        return at if at + bits <= cap else None
    for a, b in sorted(taken):
        if at + bits <= a:
            break
        at = -(-max(at, b) // align) * align
    return at if at + bits <= cap else None


def _page(scope):
    """The bits an extension scope's field stays inside: a sector's payload (core-ar2 0.28). A cold blob crosses
    sectors (core-ar2 0.29)."""
    return 8 * EXT_PAYLOAD if scope in XSCOPES else None


def _pack(fs, pins, cap, page=None):
    """Place fields from bit 0: the pinned ones at their offsets, then the others in (mod id, symbol) order,
    each at the lowest bits clear of those placed; where that leaves one out, the others widest first.
    -> {(mod id, sym): offset}, or None where they don't fit in cap bits. With no pins, this is the order
    and the bits the allocator has always packed."""
    free = [f for f in fs if (f['mod'], f['sym']) not in pins]
    for order in (lambda f: (f['mod'], f['sym']), lambda f: (-_span(f), f['mod'], f['sym'])):
        out, taken = {}, []
        for f in fs:
            k = (f['mod'], f['sym'])
            if k in pins:
                out[k] = pins[k]
                taken.append((pins[k], pins[k] + _span(f)))
        for f in sorted(free, key=order):
            at = _fit(taken, f, cap, page)
            if at is None:
                break
            out[(f['mod'], f['sym'])] = at
            taken.append((at, at + _span(f)))
        else:
            return out
    return None


def _ext_decls(decls, core_id, dev_key):
    """decls with the core's own inline fields: a handle in each sound, kit and pattern and the project's
    stamp, in every build whose core keeps extension storage (decided 2026-12-09), so a +Drive mod's
    extension fields find them however the flashed mods placed theirs."""
    out = list(decls)
    for scope, sym in sorted(EXT_HANDLES.items()):
        out.append((core_id, sym, scope, _spec(dev_key)['ext']['handle_bits'][scope]))
    return out + [(core_id, sym, 'project', bits) for sym, bits in EXT_STAMP]


def ext_pins(decls, pins, core_id):
    """pins with the core's own extension fields on their fixed bits: each handle at its scope's bit 0, the
    stamp at the project's bits 0..63, so another mod's fields never move them."""
    out = dict(pins or {})
    out.update({(core_id, d[1]): EXT_PINS[d[1]] for d in decls if d[0] == core_id and d[1] in EXT_PINS})
    return out


def place(lock, decls, where, dev_key, core_id, core=None, cold=(), **kw):
    """Where a build whose core keeps extension storage (core-ar2 0.28) puts each field: decls [(mod id, sym,
    scope, bits)] with each field's own scope; where {(mod id, sym): parse_inline's True, False or PREFER}
    (absent: PREFER); kw as allocate takes them. A field kept in the lockfile stays where it is; a new PREFER
    field goes inline while its scope's spare bits take it without moving another field, else to the extension;
    a PREFER field already inline goes to the extension when an "inline": true field needs its bits (a move,
    converted at load); cold: [(mod id, sym)] of the cold blobs (core-ar2 0.29), each in "c" + scope. -> (decls
    with each field's scope, "x" + scope for the extension, "c" + scope for a cold blob, and the core's own fields;
    [notes])."""
    old = {(f['mod'], f['sym']): f for f in (lock or {}).get('fields', [])}
    freed = {}                                  # the freed places: a field back takes one, wherever it is
    for f in (lock or {}).get('freed', []):
        freed[(f['mod'], f['sym'], base_scope(f['scope']), f['bits'], f.get('init', 0))] = f
    inits = kw.get('inits') or {}
    x = {}
    for mid, sym, scope, bits in decls:
        k, w = (mid, sym), where.get((mid, sym), PREFER)
        if w is not PREFER and w != PREFER:
            x[k] = not w
        elif k in old and base_scope(old[k]['scope']) == scope and old[k]['bits'] == bits:
            x[k] = old[k]['scope'] != scope         # where the lockfile has it
        elif k not in old and k + (scope, bits, inits.get(k, 0)) in freed:
            old[k] = freed[k + (scope, bits, inits.get(k, 0))]
            x[k] = old[k]['scope'] != scope
        else:
            x[k] = None                             # new: inline if it fits
    fresh_ = sorted(k for k in x if x[k] is None)
    for k in fresh_:
        x[k] = False
    notes, sticky = [], {k for k in x if where.get(k, PREFER) == PREFER and k not in fresh_}

    cold = set(cold)

    def build():
        return _ext_decls([(mid, sym, 'c' + scope if (mid, sym) in cold else 'x' + scope if x[(mid, sym)] else scope,
                            bits) for mid, sym, scope, bits in decls], core_id, dev_key)

    def bumped(res, s):
        return lock is not None and s in lock['generation'] and res['generation'][s] != lock['generation'][s]

    scope_of = {(d[0], d[1]): d[2] for d in decls}
    bits_of = {(d[0], d[1]): d[3] for d in decls}
    for _ in range(4 * len(decls) + 4):
        d = build()
        try:
            res, _n = allocate(lock, d, dev_key, core, **dict(kw, pins=ext_pins(d, kw.get('pins'), core_id)))
        except ModError:
            cap = capacity(dev_key, (lock or fresh(dev_key))['split'], core)
            over = [s for s in SCOPES if sum(e[3] for e in d if e[2] == s) > cap[s]]
            mv = [k for k in fresh_ if not x[k] and scope_of[k] in over]
            if mv:                                  # a new field the spare bits can't take
                x[mv[-1]] = True
                continue
            ev = sorted((k for k in sticky if not x[k] and scope_of[k] in over),
                        key=lambda k: (-old[k]['offset'], k))
            if ev:                                  # an "inline": true field needs its bits
                x[ev[0]] = True
                notes.append('%s %s: to its %s extension record, for the bits an "inline": true field needs; '
                             'older items are converted at load' % (ev[0][0], ev[0][1], scope_of[ev[0]]))
                continue
            raise
        # new fields inline must not repack a scope the lockfile already had: they go to the extension instead
        rep = [s for s in SCOPES if bumped(res, s) and any(not x[k] and scope_of[k] == s for k in fresh_)]
        if not rep:
            break
        trial = dict(x)
        for k in fresh_:
            if scope_of[k] in rep:
                trial[k] = True
        keep = x
        x = trial
        try:
            d = build()
            res2, _n = allocate(lock, d, dev_key, core, **dict(kw, pins=ext_pins(d, kw.get('pins'), core_id)))
        except ModError:
            x = keep
            break
        if any(bumped(res2, s) for s in rep):
            x = keep                                # repacked anyway: not for them
        break
    for k in fresh_:
        if x[k]:
            notes.append('%s %s: %d bits in its %s extension record (the item\'s spare bits have no room)'
                         % (k[0], k[1], bits_of[k], scope_of[k]))
    return build(), notes


def allocate(lock, decls, dev_key, core=None, locks=(), ccs=(), inits=None, cvs=(), drive=None, pins=None,
             moves=False, counts=None, blobs=None, carried=False):
    """lock: a lockfile (dict) or None for a new one; decls: [(mod id, sym,
    scope, bits)]; core: the build's core's version (None: the newest core's
    room); locks: [(mod id, sym)] of the lockable fields; ccs: those of them
    with a CC; inits: {(mod id, sym): init} of the fields with an init other
    than 0 (core-ar2 0.10); cvs: those declared "track": "cv" (core-a4mk2 0.5);
    drive: what the unit's +Drive keeps (drive_store.reserve), None to keep the
    lockfile's, False to drop it; pins: {(mod id, sym): offset} of the fields
    declared with an "offset", placed at that bit and nowhere else; moves:
    the core converts moved fields (core-ar2 0.28, MOVES_TABLE), so the
    lockfile keeps where each field it moves was ("moves"); counts: {(mod id,
    sym): elements} of the arrays (core-ar2 0.28, extension scopes only), each
    element the field's bits; blobs: {(mod id, sym): bytes} of the byte blobs
    (core-ar2 0.28, extension scopes only: on a byte, across sectors).
    carried: the lockfile is drive_store.carry's, whose ID is the unit's +Drive's: it gets its own.
    -> (the new lockfile, [notes]). The lockfile given is not changed."""
    inits = {k: v for k, v in (inits or {}).items() if v}
    counts = {k: v for k, v in (counts or {}).items() if v}
    blobs = {k: v for k, v in (blobs or {}).items() if v}
    pins = dict(pins or {})
    notes = []
    if lock is None:
        lock = fresh(dev_key)
        new = True
    else:
        check_lock(lock, dev_key)
        lock = copy.deepcopy(lock)
        new = False
    if drive is False:
        lock.pop(DRIVE_KEY, None)
    elif drive is not None:
        check_drive(drive, dev_key)
        lock[DRIVE_KEY] = copy.deepcopy(drive)
    dr = lock.get(DRIVE_KEY)
    if any(d[2] in XSCOPES for d in decls) and 'xsound' not in lock['generation']:
        if not _spec(dev_key).get('ext'):
            raise ModError('the %s keeps no extension storage' % dev_key)
        for s in XSCOPES:               # the first extension field: its scopes start fresh
            lock['generation'][s], lock['next'][s] = 1, 0
    if any(d[2] in CSCOPES for d in decls) and 'cproject' not in lock['generation']:
        if not _spec(dev_key).get('cold'):
            raise ModError('the %s keeps no cold blobs' % dev_key)
        for s in CSCOPES:               # the first cold blob (core-ar2 0.29): its scopes start fresh
            lock['generation'][s], lock['next'][s] = 1, 0
    gen0, next0 = dict(lock['generation']), dict(lock['next'])
    split0, was = dict(lock['split']), {(f['mod'], f['sym']): dict(f) for f in lock['fields']}
    want = {}
    for mid, sym, scope, bits in decls:
        if any(k[1] == sym for k in want):
            raise ModError('the storage field %s is declared by two mods' % sym)
        if counts.get((mid, sym)) and scope not in XSCOPES:
            raise ModError('the storage field %s is an array, which only an extension scope keeps' % sym)
        if blobs.get((mid, sym)) and scope not in XSCOPES + CSCOPES:
            raise ModError('the storage field %s is a byte blob, which only an extension scope keeps' % sym)
        if scope in CSCOPES and not blobs.get((mid, sym)):
            raise ModError('the storage field %s: only a byte blob is cold' % sym)
        if blobs.get((mid, sym)) and (mid, sym) in pins and pins[(mid, sym)] % 8:
            raise ModError('the storage field %s is a byte blob: its offset is on a byte' % sym)
        want[(mid, sym)] = (scope, bits, inits.get((mid, sym), 0), counts.get((mid, sym), 0), blobs.get((mid, sym), 0))
    pins = {k: v for k, v in pins.items() if k in want}
    # pinned fields of a scope must lie apart: nothing the allocator does can move one off the other
    for s in scopes_of(lock):
        ps = sorted((pins[k], pins[k] + _want_span(want[k]), k) for k in pins if want[k][0] == s)
        for (a0, a1, ka), (b0, b1, kb) in zip(ps, ps[1:]):
            if b0 < a1:
                raise ModError('the storage fields %s (%s, bits %d..%d) and %s (%s, bits %d..%d) are both pinned '
                               'on bits %d..%d of %s storage' % (ka[1], ka[0], a0, a1 - 1, kb[1], kb[0], b0, b1 - 1,
                                                                 b0, min(a1, b1) - 1, s))

    def pin_ok(f):
        k = (f['mod'], f['sym'])
        return k not in pins or pins[k] == f['offset']
    kept, gone = [], []
    for f in lock['fields']:
        if want.get((f['mod'], f['sym'])) == _shape(f) and pin_ok(f):
            kept.append(f)
        else:
            gone.append(f)
    have = {(f['mod'], f['sym']) for f in kept}
    added = [dict({'mod': mid, 'sym': sym, 'scope': want[(mid, sym)][0], 'offset': None,
                   'bits': want[(mid, sym)][1]}, **({'init': want[(mid, sym)][2]} if want[(mid, sym)][2] else {}),
                  **({'count': want[(mid, sym)][3]} if want[(mid, sym)][3] else {}),
                  **({'bytes': want[(mid, sym)][4]} if want[(mid, sym)][4] else {}))
             for mid, sym in sorted(want) if (mid, sym) not in have]
    # a freed field back with the same scope and width takes its old place: no
    # field was given those bits since, so its values are still there
    back = set()
    for f in added:
        same = [g for g in lock['freed'] if (g['mod'], g['sym']) + _shape(g) == (f['mod'], f['sym']) + _shape(f)
                and pin_ok(g)]
        if same:
            f['offset'] = same[-1]['offset']
            lock['freed'].remove(same[-1])
            back.add((f['mod'], f['sym']))
    for f in gone:
        lock['freed'].append(dict(f))
    fields = kept + added
    cap = capacity(dev_key, lock['split'], core)
    repacked = set()

    def repack(scope):
        repacked.add(scope)
        lock['generation'][scope] = _bump(lock['generation'][scope])
        lock['freed'] = [f for f in lock['freed'] if f['scope'] != scope]
        fs = [f for f in fields if f['scope'] == scope]
        at = _pack(fs, pins, cap[scope], _page(scope))     # without pins or pages, need() checked it fits
        if at is None and _page(scope):
            raise ModError('the mods\' %s fields do not fit in the %d bits of %s storage the %s has, each inside '
                           'one sector\'s %d bits' % (scope, cap[scope], scope, dev_key, 8 * EXT_PAYLOAD))
        if at is None:
            raise ModError('the mods\' %s fields do not fit in the %d bits of %s storage the %s has, their pinned '
                           'fields at their offsets' % (scope, cap[scope], scope, dev_key))
        for f in fs:
            f['offset'] = at[(f['mod'], f['sym'])]
        lock['next'][scope] = max([0] + [f['offset'] + _span(f) for f in fs])
        notes.append('%s storage repacked (generation %d): older projects and sounds load it '
                     'at defaults' % (scope, lock['generation'][scope]))

    def need(scope):
        """The bits the scope's fields take packed: their sum, or with pins where the packing ends (a repack
        refuses pinned fields that don't fit)."""
        fs = [f for f in fields if f['scope'] == scope]
        if not any((f['mod'], f['sym']) in pins for f in fs):
            return sum(_span(f) for f in fs)
        at = _pack(fs, pins, 1 << 30)
        return max([0] + [at[(f['mod'], f['sym'])] + _span(f) for f in fs])

    def pending(scope):
        return [f for f in added if f['scope'] == scope and f['offset'] is None]

    # the split first: if the tracks or the patterns can't fit even packed, grow it
    sp = _spec(dev_key)
    split = dict(lock['split'])
    for k in ('track', 'pattern'):
        n = need(k)
        if n > sp['live'][k]:
            raise ModError('the mods need %d bits per %s; the %s keeps at most %d'
                           % (n, k, dev_key, sp['live'][k]))
        fits = lock['next'][k] + sum(_span(f) for f in pending(k)) <= 8 * split[k]
        if not fits and n > 8 * split[k]:
            split[k] = -(-n // 8)
    if split != lock['split']:
        # the pattern tracks come first in the store: they move only when their own size changes
        moved = ('track', 'pattern', 'project') if split['track'] != lock['split']['track'] \
            else ('pattern', 'project')
        lock['split'] = split
        cap = capacity(dev_key, split, core)
        if cap['project'] < need('project'):
            raise ModError('the mods need %d bytes of pattern-track, pattern and project storage; '
                           'the %s has %d' % ((sp['items']['track'] * split['track']
                                              + sp['items']['pattern'] * split['pattern']
                                              + -(-need('project') // 8)), dev_key, sp['store']))
        notes.append('the tagged store now keeps %d B per pattern track and %d B per pattern'
                     % (split['track'], split['pattern']))
        for k in moved:
            repack(k)
    for k in sorted(pins):
        s, bits = want[k][0], _want_span(want[k])
        if pins[k] + bits > cap[s]:
            more = capacity(dev_key, lock['split'])[s]
            raise ModError('%s: storage field %s: offset %d with %d bits ends past the %d bits of %s storage '
                           'the %s keeps for mods%s'
                           % (k[0], k[1], pins[k], bits, cap[s], s, dev_key,
                              ' with core %s (%d with core %s)' % (core, more, _room_core(dev_key, lock['split'], s, core))
                              if more > cap[s] and pins[k] + bits <= more else ''))
    leave = {f['scope'] for f in gone if want.get((f['mod'], f['sym']), ('',))[0] == 'x' + f['scope']}
    for s in scopes_of(lock):
        if sum(_span(f) for f in fields if f['scope'] == s) > cap[s]:
            more = capacity(dev_key, lock['split'])[s]
            raise ModError('the mods need %d bits of %s storage; the %s has %d%s'
                           % (sum(_span(f) for f in fields if f['scope'] == s), s, dev_key, cap[s],
                              ' with core %s (%d with core %s)'
                              % (core, more, _room_core(dev_key, lock['split'], s, core))
                              if more > cap[s] else ''))
        if any(f['offset'] is not None and f['offset'] + _span(f) > cap[s]
               for f in fields if f['scope'] == s):
            repack(s)                   # placed by a newer core, past what this one keeps
            continue
        if s in leave and s not in repacked:
            repack(s)                   # (0.28) a field left for its extension: older items are converted
            continue
        pend = pending(s)
        if not pend:
            continue
        # bits a field holds or held (a freed one's values are still there) are taken; the gaps pinned fields
        # leave below the used bits never held anything, so a new field may take them
        taken = _spans([f for f in fields if f['scope'] == s and f['offset'] is not None]
                       + [f for f in lock['freed'] if f['scope'] == s])
        placed, ok = [], True
        for f in sorted(pend, key=lambda f: (f['mod'], f['sym']) not in pins):    # pinned first, in order
            k = (f['mod'], f['sym'])
            if k in pins:
                at = pins[k]
                if any(at < b and a < at + _span(f) for a, b in taken):
                    ok = False          # a field's bits, or a freed one's values: the scope is packed again
                    break
            else:
                at = _fit(taken, f, cap[s], _page(s))
                if at is None:
                    ok = False
                    break
            placed.append((f, at))
            taken.append((at, at + _span(f)))
        if ok:
            for f, at in placed:
                f['offset'] = at
                lock['next'][s] = max(lock['next'][s], at + _span(f))
        else:
            repack(s)
    for f in gone:
        w = want.get((f['mod'], f['sym']))
        if moves and w and f['scope'] in SCOPES and w[1:] == (f['bits'], f.get('init', 0), 0, 0):
            continue                    # a move: _moves notes it, and the core converts it
        if w or f['scope'] in repacked:
            notes.append('%s %s (%s): %s, its data is dropped'
                         % (f['mod'], f['sym'], f['scope'],
                            'no longer in the build' if w is None
                            else 'moved to its offset' if w == _shape(f)
                            else 'changed its init' if w[:2] == (f['scope'], f['bits']) and w[3:] == _shape(f)[3:]
                            else 'changed size'))
        else:
            notes.append('%s %s (%s): no longer in the build; its bits are kept, so it gets its '
                         'values back if it returns' % (f['mod'], f['sym'], f['scope']))
    for f in added:
        if (f['mod'], f['sym']) in back and f['scope'] not in repacked:
            notes.append('%s %s: back at bit %d of %s storage, with the values it had'
                         % (f['mod'], f['sym'], f['offset'], f['scope']))
        else:
            notes.append('%s %s: %s of %s storage at bit %d'
                         % (f['mod'], f['sym'], '%d bytes' % f['bytes'] if f.get('bytes') else
                            '%d bits' % f['bits'] if not f.get('count') else
                            '%d elements of %d bits (%d bits)' % (f['count'], f['bits'], _span(f)),
                            f['scope'], f['offset']))
    lock['fields'] = sorted(fields, key=lambda f: (SCOPE_NUM[f['scope']], f['offset']))
    if moves:
        _moves(lock, was, gen0, split0, notes)
    else:
        lock.pop(MOVES_KEY, None)
    if dr:
        _drive_bits(lock, dr, gen0, next0, cap, notes)
    # format 2 from the first init: an older elekloader refuses it rather than reading the inits' fields as 0;
    # 3 from the first extension field, which an older elekloader would read as no scope
    if any(f.get('init') for k in ('fields', 'freed') for f in lock[k]):
        lock['elekloader_store'] = max(lock['elekloader_store'], 2)
    if 'xsound' in lock['generation']:
        lock['elekloader_store'] = max(lock['elekloader_store'], 3)
    if 'cproject' in lock['generation']:     # 4 from the first cold blob (core-ar2 0.29)
        lock['elekloader_store'] = max(lock['elekloader_store'], 4)
    scope_of = {(f['mod'], f['sym']): f['scope'] for f in fields}
    cvs = set(cvs)
    recoded = _codes(lock, {k: kind_of(dev_key, scope_of.get(k), k in cvs) for k in locks},
                     {(f['mod'], f['sym']) for f in kept},
                     {(f['mod'], f['sym']) for f in added if (f['mod'], f['sym']) in back}, notes, dev_key,
                     dr['codes'] if dr else ())
    _ccs(lock, set(ccs), _spec(dev_key).get('ccs', ()), notes,
         {(f['mod'], f['sym']) for f in fields if base_scope(f['scope']) == 'kit'},
         _spec(dev_key).get('fx_ccs_taken', ()),
         dr['ccs'] if dr else ())
    if new:
        lock['id'] = _idstr(layout_id(lock))
        notes.insert(0, 'a new lockfile, layout ID %s: projects and sounds saved by builds with '
                        'other layouts load their mod data at defaults' % lock['id'])
    elif gone or added or repacked or recoded or carried:  # a repack alone (a field past an older core's room) moves fields too
        old = lock['id']
        lock['id'] = _idstr(layout_id(lock))
        seen, anc = {_idval(lock['id'], 'id')}, []
        for a in [old] + lock['ancestors']:        # a layout can come back: no ID twice
            v = _idval(a, 'ancestor')
            if v not in seen:
                seen.add(v)
                anc.append(_idstr(v))
        lock['ancestors'] = anc[:MAX_ANCESTORS]
        notes.append('layout ID %s (from %s, whose projects it still reads)' % (lock['id'], old))
    ext_geometry(lock, dev_key)                 # (core-ar2 0.28) the scopes share the extension: refuses past 2 MiB
    return lock, notes


def _moves(lock, was, gen0, split0, notes):
    """Each field this allocation moved (its scope or offset changed, or its scope was repacked) with its
    width and init the same: where it was, under its scope's generation then, into lock[MOVES_KEY], so the
    core reads it from an item that generation saved (core-ar2 0.28). The moves an earlier build kept stay
    while their field still has their width; the newest MAX_MOVES are kept."""
    now = {(f['mod'], f['sym']): f for f in lock['fields']}
    out = []
    for k, f0 in sorted(was.items(), key=lambda kv: _field_key(kv[1])):
        f1 = now.get(k)
        if f1 is None or f0['scope'] not in SCOPES or f1['bits'] != f0['bits'] or f1.get('count') or f1.get('bytes') or                 f1.get('init', 0) != f0.get('init', 0):
            continue
        if (f1['scope'], f1['offset']) == (f0['scope'], f0['offset']) and                 lock['generation'][f0['scope']] == gen0[f0['scope']]:
            continue
        out.append({'mod': k[0], 'sym': k[1], 'scope': f0['scope'], 'offset': f0['offset'], 'bits': f0['bits'],
                    'generation': gen0[f0['scope']], 'split': dict(split0)})
        notes.append('%s %s: moved from bit %d of %s storage (generation %d) to %s; the core converts it '
                     'when it loads an item saved before' % (k[0], k[1], f0['offset'], f0['scope'],
                                                             gen0[f0['scope']], f1['scope']))
    seen = {(m['mod'], m['sym'], m['scope'], m['generation']) for m in out}
    for m in lock.get(MOVES_KEY, []):
        f1 = now.get((m['mod'], m['sym']))
        if f1 is None or f1['bits'] != m['bits'] or (m['mod'], m['sym'], m['scope'], m['generation']) in seen                 or lock['generation'][m['scope']] == m['generation']:
            continue                    # its field gone or resized, or its scope's generation back in use
        seen.add((m['mod'], m['sym'], m['scope'], m['generation']))
        out.append(m)
    if len(out) > MAX_MOVES:
        notes.append('%d moves from older layouts dropped: items those layouts saved load them at defaults'
                     % (len(out) - MAX_MOVES))
    if out:
        lock[MOVES_KEY] = out[:MAX_MOVES]
    else:
        lock.pop(MOVES_KEY, None)


def move_entries(lock):
    """-> the table core_ext_moves' entries (core-ar2 0.28), 12 bytes each: where a field was (its scope,
    width and offset as a descriptor with no init), its scope's generation then with the split then (bits
    24..31, 8..15 and 0..7), and the field's descriptor now."""
    desc = descriptors(lock)
    out = []
    for m in lock.get(MOVES_KEY, []):
        d = desc.get((m['mod'], m['sym']))
        if d is None:
            continue
        old = SCOPE_NUM[m['scope']] << 28 | m['bits'] << 22 | m['offset']
        at = m['generation'] << 24 | m['split']['track'] << 8 | m['split']['pattern']
        out.append(old.to_bytes(4, 'big') + at.to_bytes(4, 'big') + d.to_bytes(4, 'big'))
    return out


def _drive_bits(lock, dr, gen0, next0, cap, notes):
    """Notes for each scope where the build meets the +Drive's bits: it grew past the +Drive's low mark, or
    repacked a scope the +Drive keeps bits in. The boot allocator then repacks the scope."""
    for s in SCOPES:
        low = dr['low'][s]
        if low >= cap[s] or next0[s] > low:
            continue                    # the +Drive keeps nothing here, or it already repacks
        if lock['generation'][s] != gen0[s]:
            why = 'the build repacked it'
        elif lock['next'][s] > low:
            why = 'the build takes bits %d..%d, which the +Drive keeps' % (low, lock['next'][s] - 1)
        else:
            continue
        notes.append('+Drive %s storage (from bit %d): %s, so the Drive Loader repacks it at the next boot, '
                     'and items saved before load %s storage at defaults' % (s, low, why, s))


def _codes(lock, want, kept, back, notes, dev_key, reserved=()):
    """Give each lockable field (mod, sym) in want ({field: kind}, kind None
    where the device has no kinds) its lock code, in lock (changed in
    place). kept: the fields that kept their place; back: freed fields that
    came back to theirs; reserved: the codes the +Drive's fields hold ({kind:
    [code]} where the device has kinds), given out only when nothing else is
    left. -> whether any code changed."""
    had = lock.get('codes', []), lock.get('freed_codes', [])
    if not want and not had[0] and not had[1]:
        return False                    # a lockfile that never had a lockable field stays as it was
    first, last = code_range(dev_key)
    ks = kinds(dev_key)
    codes, freed = [], [dict(c) for c in had[1]]
    if ks:
        nxt = dict(lock.get('next_code') or {k: first for k in ks})
    else:
        nxt = {None: lock.get('next_code', first)}

    def of(k):                          # a note's ' (FX track)'
        return ' (%s)' % KIND_NAMES[k][4:] if k else ''
    changed = False
    for c in had[0]:
        k = (c['mod'], c['sym'])
        if k in want and k in kept and c.get('kind') == want[k]:
            codes.append(dict(c))
        else:
            freed.append(dict(c))
            changed = True
            notes.append('%s %s: lock code %d%s %s' % (c['mod'], c['sym'], c['code'], of(c.get('kind')),
                         'kept for it while it is out of the build' if k not in want or k not in kept
                         else 'freed'))
    have = {(c['mod'], c['sym']) for c in codes}
    for k in sorted(set(want) - have):
        kind = want[k]
        held = set(reserved.get(kind, ()) if isinstance(reserved, dict) else reserved)
        mine = [c for c in freed if c.get('kind') == kind]
        same = [c for c in mine if (c['mod'], c['sym']) == k]
        while nxt[kind] <= last and nxt[kind] in held:
            nxt[kind] += 1              # the +Drive's: skipped, never given out later as never-used
        spare = [c for c in mine if c['code'] not in held]
        taken = {c['code'] for c in codes + freed if c.get('kind') == kind}
        gap = next((x for x in range(first, nxt[kind]) if x not in taken and x not in held), None)
        if same and k in back:          # back in its old place: its old code, with its rows
            c = same[-1]
            freed.remove(c)
            notes.append('%s %s: back with lock code %d%s%s' % (k[0], k[1], c['code'], of(kind),
                         ', which a +Drive field holds: the Drive Loader gives that field another'
                         if c['code'] in held else ''))
        elif nxt[kind] <= last:
            c = {'mod': k[0], 'sym': k[1], 'code': nxt[kind]}
            if kind:
                c['kind'] = kind
            nxt[kind] += 1
            notes.append('%s %s: lock code %d%s' % (k[0], k[1], c['code'], of(kind)))
        elif gap is not None:           # below the highest, never used: the +Drive's were at the top (carry)
            c = {'mod': k[0], 'sym': k[1], 'code': gap}
            if kind:
                c['kind'] = kind
            notes.append('%s %s: lock code %d%s' % (k[0], k[1], gap, of(kind)))
        elif spare or (mine and not held - taken):  # the never-used codes are gone: the oldest freed one
            old = (spare or mine)[0]
            freed.remove(old)
            c = {'mod': k[0], 'sym': k[1], 'code': old['code']}
            if kind:
                c['kind'] = kind
            notes.append('%s %s: lock code %d%s (was %s %s\'s)%s' % (k[0], k[1], c['code'], of(kind),
                                                                     old['mod'], old['sym'],
                         ', which a +Drive field holds too: the Drive Loader gives that field another'
                         if c['code'] in held else ''))
        elif held - taken:              # only the +Drive's are left: the lowest
            code = min(held - taken)
            c = {'mod': k[0], 'sym': k[1], 'code': code}
            if kind:
                c['kind'] = kind
            notes.append('%s %s: lock code %d%s, which a +Drive field holds: no other is left, so the Drive '
                         'Loader gives that field another' % (k[0], k[1], code, of(kind)))
        else:
            raise ModError('the mods have more than %d lockable parameters%s'
                           % (last - first + 1, ' on %s' % KIND_NAMES[kind] if kind else ''))
        for d in [d for d in freed if (d['mod'], d['sym']) == k]:
            freed.remove(d)             # a field has one code
        codes.append(c)
        changed = True
    lock['codes'] = sorted(codes, key=lambda c: (ks.index(c['kind']) if ks else 0, c['code']))
    lock['freed_codes'] = freed
    lock['next_code'] = nxt if ks else nxt[None]
    return changed


def _ccs(lock, want, pool, notes, kits=(), fx_taken=(), reserved=()):
    """Give each field (mod, sym) in want its CC from pool, in lock (changed
    in place); a field in kits (the FX track's) none in fx_taken; one in
    reserved (the +Drive's) only when nothing else is left. Not part of the
    layout ID: a CC says nothing of where data is."""
    had = lock.get('ccs', []), lock.get('freed_ccs', [])
    if not want and not had[0] and not had[1]:
        return
    ccs, freed = [], [dict(c) for c in had[1]]
    for c in had[0]:
        if (c['mod'], c['sym']) in want and not ((c['mod'], c['sym']) in kits and c['cc'] in fx_taken):
            ccs.append(dict(c))
        else:
            freed.append(dict(c))
            notes.append('%s %s: CC %d freed, and kept for it until the unused CCs run out'
                         % (c['mod'], c['sym'], c['cc']))
    used = {c['cc'] for c in ccs} | {c['cc'] for c in freed}
    held = set(reserved)
    unused = [cc for cc in pool if cc not in used and cc not in held]
    drives = [cc for cc in pool if cc not in used and cc in held]
    have = {(c['mod'], c['sym']) for c in ccs}
    hint = ', which a +Drive field holds: the Drive Loader gives that field another'
    for k in sorted(want - have):
        ok = (lambda cc: cc not in fx_taken) if k in kits else (lambda cc: True)
        same = [c for c in freed if (c['mod'], c['sym']) == k and ok(c['cc'])]
        new = [cc for cc in unused if ok(cc)]
        old = [c for c in freed if ok(c['cc']) and c['cc'] not in held] \
            or [c for c in freed if ok(c['cc'])]
        last = [cc for cc in drives if ok(cc)]
        if same:
            c = same[-1]
            freed.remove(c)
            notes.append('%s %s: back with CC %d%s' % (k[0], k[1], c['cc'], hint if c['cc'] in held else ''))
        elif new:
            unused.remove(new[0])
            c = {'mod': k[0], 'sym': k[1], 'cc': new[0]}
            notes.append('%s %s: CC %d' % (k[0], k[1], c['cc']))
        elif old and (old[0]['cc'] not in held or not last):  # the never-used CCs are gone: the one freed longest ago
            old = old[0]
            freed.remove(old)
            c = {'mod': k[0], 'sym': k[1], 'cc': old['cc']}
            notes.append('%s %s: CC %d (was %s %s\'s)%s' % (k[0], k[1], c['cc'], old['mod'], old['sym'],
                                                            hint if c['cc'] in held else ''))
        elif last:                      # only the +Drive's are left
            drives.remove(last[0])
            c = {'mod': k[0], 'sym': k[1], 'cc': last[0]}
            notes.append('%s %s: CC %d%s; no other is left' % (k[0], k[1], c['cc'], hint))
        else:
            notes.append('%s %s: no CC left (all %d are taken); it is on MIDI by its NRPN only'
                         % (k[0], k[1], len(pool)))
            continue
        ccs.append(c)
    lock['ccs'] = sorted(ccs, key=lambda c: c['cc'])
    lock['freed_ccs'] = freed


def _inited(lock):
    """-> the placed fields with an init, in their slots' order (slot 1 first). Raises ModError."""
    out = [f for f in lock['fields'] if f.get('init')]
    if len(out) > MAX_INITS:
        raise ModError('the mods give %d storage fields an init; the core keeps at most %d'
                       % (len(out), MAX_INITS))
    return out


def _wide(lock):
    """-> the placed fields a descriptor can't place: an extension field from bit WIDE, past its 16-bit offset,
    and every array, in the lockfile's order: FIELDS_TABLE's entries 0.. (core-ar2 0.28)."""
    return [f for f in lock['fields'] if f['offset'] >= WIDE or f.get('count') or f.get('bytes')]


def descriptors(lock):
    """-> {(mod, sym): descriptor} of the placed fields: scope in bits 28..31,
    width in 22..27, the init's slot in 16..21 (0: none), the offset in
    0..15; a wide field (_wide) has scope SC_TABLE and its FIELDS_TABLE
    index in 0..15."""
    slot = {(f['mod'], f['sym']): i + 1 for i, f in enumerate(_inited(lock))}
    wide = {(f['mod'], f['sym']): i for i, f in enumerate(_wide(lock))}
    out = {}
    for f in lock['fields']:
        k = (f['mod'], f['sym'])
        out[k] = (SC_TABLE << 28 | wide[k] if k in wide else SCOPE_NUM[f['scope']] << 28 | f['offset'])             | (0 if f.get('bytes') else f['bits']) << 22 | slot.get(k, 0) << 16
    return out


KIND_FIELD, KIND_ARRAY, KIND_BLOB, KIND_COLD = 0, 1, 2, 3      # FIELDS_TABLE's kinds (KIND_COLD: core-ar2 0.29)


def field_entries(lock, samples=(), scenes=None):
    """-> the table FIELDS_TABLE's entries (core-ar2 0.28), 12 bytes each, by index: the field's scope in
    bits 28..31 and its kind in 24..27 (KIND_FIELD, KIND_ARRAY, KIND_BLOB, KIND_COLD); SAMPLE_FLAG for a
    sample-scope field (samples: [(mod, sym)], core-ar2 0.30) with an array's element width in bits 0..5, or
    SCENE_FLAG, PERF_FLAG or STEP_FLAG for a scene-, perf- or step-scope field (scenes: {(mod, sym): 'scene',
    'perf' or 'step'}) with its element width in bits 0..5; its first bit; an array's elements, a blob's bytes,
    else 0. A cold blob's scope is its x scope's number, its first bit in the cold area's part of that scope."""
    samples = set(samples)
    scenes = scenes or {}

    def kind(f):
        return KIND_COLD if f['scope'] in CSCOPES else KIND_BLOB if f.get('bytes') else KIND_ARRAY if f.get('count') \
            else KIND_FIELD

    def num(f):
        return SCOPE_NUM['x' + base_scope(f['scope']) if f['scope'] in CSCOPES else f['scope']]

    def smp(f):
        return SAMPLE_FLAG | (f['bits'] if f.get('count') else 0) if (f['mod'], f['sym']) in samples else 0

    def per(f):
        k = (f['mod'], f['sym'])
        return SCENE_SCOPES[scenes[k]] | f['bits'] if k in scenes and f.get('count') else 0
    return [(num(f) << 28 | kind(f) << 24 | smp(f) | per(f)).to_bytes(4, 'big')
            + f['offset'].to_bytes(4, 'big')
            + (f.get('bytes') or f.get('count', 0)).to_bytes(4, 'big') for f in _wide(lock)]


def init_entries(lock):
    """-> the table core_field_inits' entries: each init, 4 bytes, by slot."""
    return [f['init'].to_bytes(4, 'big') for f in _inited(lock)]


def handle_entries(lock, handles=()):
    """-> the table core_handles' entries: the descriptor of each placed field in handles
    ((mod, sym)), 4 bytes each, in the lockfile's order."""
    desc, handles = descriptors(lock), set(handles)
    return [desc[(f['mod'], f['sym'])].to_bytes(4, 'big') for f in lock['fields']
            if (f['mod'], f['sym']) in handles]


def symbols(lock, dev_key):
    """-> ({name: value}, [table entries as bytes]) for the linker."""
    g, sp = lock['generation'], lock['split']
    out = {
        '__store_gen': g['sound'] << 24 | g['kit'] << 16 | g['global'] << 8 | g['track'],
        '__store_gen2': g['pattern'] << 24 | g['project'] << 16 | sp['track'] << 8 | sp['pattern'],
    }
    for (mod, sym), d in descriptors(lock).items():
        out[sym] = d
    geo = ext_geometry(lock, dev_key)
    if geo is not None:                 # core-ar2 0.28: the extension's record sizes and generations
        z, xg = geo['size'], lock['generation']
        out.update({
            '__xsz1': z['xsound'] << 16 | z['xkit'], '__xszg': z['xglobal'], '__xszp': z['xproject'],
            '__xsz3': z['xtrack'] << 16 | z['xpattern'],
            '__xgen1': xg['xsound'] << 24 | xg['xkit'] << 16 | xg['xglobal'] << 8 | xg['xtrack'],
            '__xgen2': xg['xpattern'] << 24 | xg['xproject'] << 16 | geo['sectors'],
        })
    cg = cold_geometry(lock)
    if cg is not None:                  # core-ar2 0.29: the cold layout (mods/core-ar2/cold.c, cold_layout_from)
        out.update({'__xcold1': cg['cproject'],
                    '__xcold2': g['cproject'] << 24 | g['cglobal'] << 16 | cg['cglobal']})
    ids = [_idval(lock['id'], 'id')] + [_idval(a, 'ancestor') for a in lock['ancestors']]
    return out, [i.to_bytes(4, 'big') for i in ids]


EXT_GEO_SYMS = ('__xsz1', '__xszg', '__xszp', '__xsz3', '__xgen1', '__xgen2')
EXT_ORDER = ('project', 'global', 'sound', 'kit', 'pattern', 'track')


def _ext_sectors(rec, count):
    """The sectors count records of rec bytes take: as many as fit in a sector's payload each, or a record
    over several."""
    if not rec or not count:
        return 0
    if rec <= EXT_PAYLOAD:
        return -(-count // (EXT_PAYLOAD // rec))
    return count * -(-rec // EXT_PAYLOAD)


def ext_geometry(lock, dev_key, limit=True):
    """The extension a lockfile's fields need (core-ar2 0.28), or None where it has none: {'size': {xscope:
    bytes of an item's record part}, 'count': {scope: records}, 'at': {scope: first payload byte}, 'record':
    {scope: bytes a record}, 'sectors': the header sector and the payload's, 'clip': bytes the core keeps the
    clipboard's records in across a load (its largest item: a sound, a kit and its sounds, or a pattern and its
    tracks), 'packed': the records' bytes in RAM, 'ram': packed and the sector map (2 bytes a sector) each rounded
    to 16, then clip's and the device's 'track_copies' track records, each rounded to 16, then EXT_RUN sectors'
    (the write runs')}. On the card the payload runs over
    each sector's first EXT_PAYLOAD bytes from sector 1: the project's record, the 4 global slots', the sounds',
    the kits', the patterns' and their tracks' (the device's tracks a pattern, under the pattern's handle), each scope from a
    sector of its own. No record smaller than a sector's payload crosses one, and a larger one starts a sector,
    so no field crosses a sector (_page). In RAM the records run back to back with none of the card's filler
    (core-ar2's ext.c, place). Only what the fields need is kept: a scope with no field has no records. Raises
    ModError when it passes 2 MiB."""
    if 'xsound' not in lock.get('generation', {}):
        return None
    x = _spec(dev_key)['ext']
    size = {s: -(-lock['next'][s] // 8) for s in XSCOPES}
    if not any(size.values()):
        return None
    rec = {'project': size['xproject'], 'global': size['xglobal'], 'sound': size['xsound'], 'kit': size['xkit'],
           'pattern': size['xpattern'], 'track': size['xtrack']}
    count = {'project': 1, 'global': 4}
    for s in ('sound', 'kit', 'pattern'):
        count[s] = x['records'][s]
    count['track'] = count['pattern'] * x['tracks']
    at, p = {}, 0
    for s in EXT_ORDER:
        if not rec[s]:
            count[s] = 0
        at[s] = p
        p += EXT_PAYLOAD * _ext_sectors(rec[s], count[s])
    sectors = 1 + p // EXT_PAYLOAD
    if sectors > EXT_SECTORS and limit:          # limit False: the geometry all the same (the boot allocator's fit)
        raise ModError('the mods\' extension fields need %d sectors of a project\'s extension; it has %d'
                       % (sectors, EXT_SECTORS))
    clip = max(rec['sound'], rec['kit'] + x['kit_sounds'] * rec['sound'], rec['pattern'] + x['tracks'] * rec['track'])
    packed = sum(rec[s] * count[s] for s in EXT_ORDER)
    return {'size': size, 'count': count, 'at': at, 'record': rec, 'sectors': sectors, 'clip': clip,
            'packed': packed,
            'ram': (packed + 15 & ~15) + (2 * sectors + 15 & ~15) + (clip + 15 & ~15)
            + x['track_copies'] * (rec['track'] + 15 & ~15) + 512 * EXT_RUN}


def cold_geometry(lock):
    """The cold blobs a lockfile's fields need (core-ar2 0.29): {'cproject': bytes of the project's part of a cold
    area, 'cglobal': of a global slot's}, or None where it has none."""
    if 'cproject' not in lock.get('generation', {}):
        return None
    out = {s: -(-lock['next'][s] // 8) for s in CSCOPES}
    return out if any(out.values()) else None


def code_entries(lock, lfos=(), rough=(), routes=()):
    """-> the table core_lock_codes' entries: {field descriptor, code}, 8 bytes
    each, by code (by kind, then code, where codes have kinds); the code of
    a field in lfos ((mod, sym)) has LFO_FLAG set, of one in rough
    SMOOTH_OFF, of one in routes ROUTE_FLAG, of a CV field CV_FLAG."""
    desc = descriptors(lock)
    lfos, rough, routes = set(lfos), set(rough), set(routes)
    return [desc[(c['mod'], c['sym'])].to_bytes(4, 'big')
            + (c['code'] | (LFO_FLAG if (c['mod'], c['sym']) in lfos else 0)
               | (SMOOTH_OFF if (c['mod'], c['sym']) in rough else 0)
               | (ROUTE_FLAG if (c['mod'], c['sym']) in routes else 0)
               | (CV_FLAG if c.get('kind') == 'cv' else 0)).to_bytes(4, 'big')
            for c in lock.get('codes', [])]


def cc_entries(lock):
    """-> the table core_lock_ccs' entries: {field descriptor, CC}, 8 bytes
    each, by CC."""
    desc = descriptors(lock)
    return [desc[(c['mod'], c['sym'])].to_bytes(4, 'big') + c['cc'].to_bytes(4, 'big')
            for c in lock.get('ccs', [])]


def dumps(lock):
    return json.dumps(lock, indent=1) + '\n'


TRAILER = b'ELKSTORE'


def trailer(lock):
    """The lockfile as the build carries it, after the mods' image: TRAILER, its
    length (4 bytes, big-endian), then dumps(lock). Nothing reads it on the unit:
    it is there so the lockfile can be taken back out of the build (from_image)."""
    text = dumps(lock).encode('ascii')
    return TRAILER + len(text).to_bytes(4, 'big') + text


def from_image(image):
    """A built main OS image -> the lockfile it carries (a dict), or None."""
    at = bytes(image).rfind(TRAILER)
    if at < 0:
        return None
    n = int.from_bytes(image[at + 8:at + 12], 'big')
    try:
        lock = json.loads(bytes(image[at + 12:at + 12 + n]).decode('ascii'))
    except (ValueError, UnicodeDecodeError):
        raise ModError('the build\'s lockfile cannot be read')
    check_lock(lock, lock.get('device') if isinstance(lock, dict) else None)
    return lock
