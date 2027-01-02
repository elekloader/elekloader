| SPDX-License-Identifier: GPL-2.0-or-later
| drive-loader (Analog Rytm MKII, OS 1.74): the /mods route's site, its
| RouteTypeHandler, the thunks between stock's calls and route.c, and the
| staging buffer's floor (STAGE.md).
|
| Stock passes a struct result's address in %a0 (hidden) and its arguments
| on the stack; a std::function's invoker gets the functor's address first.
| The thunks hand %a0 to route.c as an explicit first argument and give the
| result's address back in %d0 and %a0.

        .text
        .align  2
        .globl  dl_route_site, dl_list_inv, dl_entry_inv, dl_pre_inv, dl_hdr_inv, dl_call_a0

| 0x400a005e, in the resolver's getter (0x4009febc) after its handlers are
| added, over `moveq #1,%d0; move.b %d0,(0x419438c8).l` (8 bytes, the
| guard's set). %d0-%d1/%a0-%a1 are dead here.
dl_route_site:
        moveq   #1,%d0                          | the displaced guard set
        move.b  %d0,0x419438c8
        pea     dl_holder
        pea     0x419438cc                      | the resolver
        jsr     0x4002da4a                      | add(resolver, &shared_ptr): register_route, then a copy into the handler list
        addq.l  #8,%sp
        rts

| (functor, arg) -> C(result, functor, arg)
        .macro  thunk2 name, fn
\name:
        move.l  8(%sp),-(%sp)
        move.l  8(%sp),-(%sp)
        move.l  %a0,-(%sp)
        jsr     \fn
        lea     12(%sp),%sp
        movea.l %d0,%a0
        rts
        .endm

        thunk2  dl_list_inv, dl_list            | /mods: (functor, captures)
        thunk2  dl_entry_inv, dl_entry          | /mods/*: (functor, captures)
        thunk2  dl_pre_inv, dl_pre              | entry +0x1c: (functor, entry)
        thunk2  dl_hdr_inv, dl_hdr              | entry +0x6c: (functor, header)

| the handler's name and count (vtable +8): (this) -> %a0
dl_name_slot:
        move.l  %a0,-(%sp)
        jsr     dl_name
        addq.l  #4,%sp
        movea.l %d0,%a0
        rts

dl_nop:
        moveq   #0,%d0
        suba.l  %a0,%a0
        rts

| dl_call_a0(fn, result, a, b): call a stock routine that returns a struct
| through %a0, with two arguments
dl_call_a0:
        movea.l 8(%sp),%a0
        movea.l 4(%sp),%a1
        move.l  16(%sp),-(%sp)
        move.l  16(%sp),-(%sp)
        jsr     (%a1)
        addq.l  #8,%sp
        rts

        .data
        .align  4
| a RouteTypeHandler: its vtable {dtor, deleting dtor, name and count,
| register_route}; stock never destroys a handler
dl_vtable:
        .long   dl_nop, dl_nop, dl_name_slot, dl_register_route
        .long   dl_nop, dl_nop, dl_nop, dl_nop  | spare slots that return 0
| stock's add takes a shared_ptr<RouteTypeHandler> {object, control block};
| this one owns nothing (no control block), as the handler lives forever
dl_holder:
        .long   dl_handler, 0
dl_handler:
        .long   dl_vtable
        .space  0x44                            | zeros, as large as stock's ProjectHandler
| the Drive payload table's API version (analog-rytm-mk2/drivepay.h), a word: sidecar-core imports
| it weakly, so it reads 0 with no loader (core_zero) and 1 for drive_payload_count, _at, _find,
| _info and dl_payload_read
        .globl  drive_payload_abi
drive_payload_abi:
        .long   1

        .bss
        .align  16
        .globl  drive_staging
drive_staging:
        .space  0x10000                         | the floor (fs.h, DL_STAGING_SIZE)
        .globl  drive_staging_size
        .set    drive_staging_size, 0x10000
| the build descriptor's flags bit 0 (ABI 1.3): the boot reads each file into the +Drive area
| itself (dl.h, dl_stage_top), so host tools lay a set out as the boot does
        .globl  drive_stage_top
        .set    drive_stage_top, 1
| the build descriptor's flags bit 1: the boot stages each file without its .payload's hex
| (skip.h), so host tools stage, check and CRC files as it does
        .globl  drive_payload_skip
        .set    drive_payload_skip, 1
| the build descriptor's flags bit 2: the boot linker (dlink.c) takes abs16 relocations, so
| host tools take them too
        .globl  drive_abs16
        .set    drive_abs16, 1
| the build descriptor's flags bit 3: the boot maps a std1 mod's subscriptions through the core's
| std map, which the descriptor then carries (dlink.c, std_table)
        .globl  drive_std_map
        .set    drive_std_map, 1
| the build descriptor carries the shadow, stock's bytes of every range the flashed build wrote,
| and flags bit 6: the boot linker (dlink.c shadow_over) lays it over a +Drive mod's stock parts,
| which the running OS would give as the flashed build's bytes
        .globl  drive_stock_shadow
        .set    drive_stock_shadow, 1
| the build descriptor's flags bit 4: the boot linker links tables +Drive mods declare
| ("collections", dl.h DL_COLLECTIONS), so host tools check and lay out sets as it does
        .globl  drive_collections
        .set    drive_collections, 1
| the build descriptor's flags bit 5: the boot linker takes contributions' claims, checked against
| the site map, which then carries the flashed contributions' claims (dlink.c, scan_claims)
        .globl  drive_claims
        .set    drive_claims, 1
| the build descriptor's flags bit 7: the boot linker gives +Drive mods knob ids ("knobs", dl.h
| DL_KNOBS) and checks their entries' ids, so host tools check sets as it does
        .globl  drive_knobs
        .set    drive_knobs, 1
| The boot allocator places a storage field's "offset" (F_OFFSETS; dstore.c, DS_W_OFFSET).
        .globl  drive_offsets
        .set    drive_offsets, 1
| the build descriptor's flags bit 11: +Drive mods take back the places the build's lockfile keeps for them, which
| the descriptor's layout record lists (dlink.c o_layout, dstore.c home_of)
        .globl  drive_layout
        .set    drive_layout, 1
| the build descriptor's flags bit 9: the boot linker gives +Drive mods ids from id pools ("id_pools",
| "pool_ids"; dl.h DL_POOLS), and the descriptor lists the flashed pools and ids (claims of kinds 5, 6)
        .globl  drive_id_pools
        .set    drive_id_pools, 1
| the build descriptor's flags bit 10: the boot linker gives +Drive mods hidden machine slots ("machine_knobs";
| dl.h DL_MACHINES), and the descriptor lists the slots the flashed build leaves them (claims of kind 7)
        .globl  drive_machines
        .set    drive_machines, 1
| drive_payload_at(i) and drive_payload_find(id) for mods built with either gcc: the pointer in %d0 and %a0 (payload.c)
        .text
        .align  2
        .globl  drive_payload_at, drive_payload_find
drive_payload_at:
        move.l  4(%sp),-(%sp)
        jsr     drive_payload_at_in_d0
        addq.l  #4,%sp
        movea.l %d0,%a0
        rts
drive_payload_find:
        move.l  4(%sp),-(%sp)
        jsr     drive_payload_find_in_d0
        addq.l  #4,%sp
        movea.l %d0,%a0
        rts
