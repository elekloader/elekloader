| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-dn1: project data (Digitone mk1, OS 1.43). ColdFire V4; assemble with
| -mcpu=54455. Beside core.s, params.s and pages.s.
|
| A project is saved as one block, projectStorage_v14_t (2782212 bytes): the
| firmware serializes the project in RAM into a storage buffer, and writes
| that buffer to the project's slot on the card (or to the temp area); a load
| reads a slot into a buffer and deserializes it. The block starts with a
| 32-byte header (0xBEEFBACE, version 14, the name, ...) and its first data
| record is at +0x200: the 480 bytes between are written and read with the
| rest, and the firmware neither fills nor reads them.
|
| From 2.1 mods keep data there, saved and loaded with the project. A mod
| contributes to the table core_projdata a pointer to a descriptor:
|   +0  tag      four characters, claimed as the resource projdata:<tag>
|   +4  size     bytes, a multiple of 4; from 4.2, with bit 31 set
|               (CORE_PROJDATA_VARIABLE) a block that saves only what it
|               holds: the rest is the most it may hold, and its data's
|               first long the bytes it holds now (that long included,
|               rounded up to 4; 0 or more than the most: all of it)
|   +8  data     the mod's copy in RAM, which it reads and writes
|   +12 loaded   void loaded(int found), or 0: after a project's data is
|               loaded into RAM; found 0 when the project has none for this
|               tag (a project saved without the mod, or a new one), when
|               data holds zeros and the mod sets its defaults
| Core puts each block in the gap after the project is serialized for a save
| (core_proj_save), and takes them out after a project is deserialized
| (core_proj_load) or a new one is made (core_proj_new). The gap holds
| 'ELKP', then per block its tag, its size and its bytes, then a zero tag.
| Blocks go in the table's order; one that does not fit in what is left is
| left out of that save. A variable block takes only the room it uses, so
| the blocks after it keep theirs; a load copies what was saved and zeroes
| the rest of the mod's copy, as for any block.
|
| From 5.5 the list starts at +0x1c and is shared: a save keeps the records
| of other tags (KitBank's KBLK, written from inside the serializer) and
| replaces only core_projdata's, and save and new project are hooked at
| each call of their routine, never at its entry, so a mod may patch those
| entries. The list itself is projlist.c's (core_pd_stamp, core_pd_extract).

        .section .run, "ax"

| core_proj_save: SERIALIZE(data, project, a, b, cb), by jsr at each of its
| five calls (5.5; until 5.4 by jmp at its entry, 0x4000eb10), then the
| blocks into data's gap. Every save goes through one of them: to a slot,
| to the temp area, and the working copy the OS keeps for power-up
| (written compressed at sectors 0x7a000/0x7c000, read back at boot).
| Keeps the result, and the d1/a0/a1 the routine left.
        .globl  core_proj_save
core_proj_save:
        move.l  20(%sp), -(%sp)
        move.l  20(%sp), -(%sp)
        move.l  20(%sp), -(%sp)
        move.l  20(%sp), -(%sp)
        move.l  20(%sp), -(%sp)
        jsr     SERIALIZE               | through any mod's patch of its entry
        lea     20(%sp), %sp
        lea     -16(%sp), %sp
        movem.l %d0-%d1/%a0-%a1, (%sp)
        move.l  20(%sp), -(%sp)         | data
        jsr     core_pd_stamp
        addq.l  #4, %sp
        movem.l (%sp), %d0-%d1/%a0-%a1
        lea     16(%sp), %sp
        rts

| core_proj_load: DESERIALIZE(project, data, cb) by jsr from the load of a
| slot (0x400acc40), then, if it loaded, the blocks out of data's gap.
        .globl  core_proj_load
core_proj_load:
        move.l  12(%sp), -(%sp)
        move.l  12(%sp), -(%sp)
        move.l  12(%sp), -(%sp)
        jsr     DESERIALIZE
        lea     12(%sp), %sp
        move.l  %d0, -(%sp)
        tst.b   %d0
        beq.s   1f
        move.l  12(%sp), -(%sp)         | data
        jsr     core_pd_extract
        addq.l  #4, %sp
1:      move.l  (%sp)+, %d0
        rts

| core_proj_import: the other load, of a storage block already in RAM
| (0x40010ca6: at boot and from SysEx), by jsr at 0x40010cfa in place of
| 'move.l d4,-(sp); jsr DESERIALIZE' (d4 the project, then on the stack the
| data and cb). Leaves the stack as those two did: d4 where its return
| address was, which waits in core_import_ret meanwhile.
        .globl  core_proj_import
core_proj_import:
        move.l  (%sp), core_import_ret
        move.l  %d4, (%sp)              | the move.l d4,-(sp) this replaced
        jsr     DESERIALIZE             | (project, data, cb)
        move.l  %d0, -(%sp)
        tst.b   %d0
        beq.s   1f
        move.l  8(%sp), -(%sp)          | data
        jsr     core_pd_extract
        addq.l  #4, %sp
1:      move.l  (%sp)+, %d0
        move.l  core_import_ret, -(%sp)
        rts

| core_proj_new: the new project's copy (MEMCPY(dst, src, n), by jsr at
| 0x400acbf4 in the load of slot -1), then every block's defaults.
        .globl  core_proj_new
core_proj_new:
        move.l  12(%sp), -(%sp)
        move.l  12(%sp), -(%sp)
        move.l  12(%sp), -(%sp)
        jsr     MEMCPY
        lea     12(%sp), %sp
        move.l  %d0, -(%sp)
        clr.l   -(%sp)                  | no data: defaults
        jsr     core_pd_extract
        addq.l  #4, %sp
        move.l  (%sp)+, %d0
        rts

| core_proj_init: INIT_PROJECT(project), the new project built in RAM (CREATE
| NEW and two more), by jsr at each of its three calls (5.5; until 5.4 by
| jmp at its entry, 0x4001570e), then every block's defaults.
        .globl  core_proj_init
core_proj_init:
        move.l  4(%sp), -(%sp)
        jsr     INIT_PROJECT            | through any mod's patch of its entry
        addq.l  #4, %sp
        move.l  %d0, -(%sp)
        clr.l   -(%sp)                  | no data: defaults
        jsr     core_pd_extract
        addq.l  #4, %sp
        jsr     core_lanes_new          | 5.1: no lanes in it (lanes.c)
        move.l  (%sp)+, %d0
        rts

        .balign 4
core_import_ret:
        .long   0
