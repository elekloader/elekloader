/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.31: the audio routing, held by a mod, and the Overbridge
 * stream's last block with audio from the host (docs/ADAPTING.md,
 * "Routing holds (core-ar2 0.31, Analog Rytm MKII)";
 * mods/core-ar2/routehold.s). A mod that uses it asks for "core": "0.31".
 *
 * AUDIO ROUTING's ROUTE TO MAIN and SEND TO FX each leave tracks out: of
 * the main mix, and of the send to the effects. A mod may hold more tracks
 * out. While it does, the audio code uses stock's choice with the held
 * tracks added; the kit's routing and the global setting are not written,
 * and apply again alone when the mod lets go. A hold can only take tracks
 * out, never put one back that the user's routing leaves out. One mod
 * holds at a time.
 *
 * This is for a mod that takes a track's sound somewhere else and brings
 * it back, a processor on a USB host for example, and must not hear the
 * track twice. Such a mod must also not leave the track silent when the
 * way back fails: that is what core_route_bypass and
 * core_usb_stream_block are for.
 */
#ifndef ELEKLOADER_AR2_ROUTING_H
#define ELEKLOADER_AR2_ROUTING_H

#include <stdint.h>

/* a track's bit in a mask: track t (0..11, BD first) is 1 << t */
#define CORE_ROUTE_TRACK(t) (1u << (t))

/* Hold main_out out of the main mix and fx_out out of the send to the
 * effects, for who (any address of the mod's own, the same each call);
 * call it again to change the masks. UI task. 0 done; -1 refused: another
 * mod holds them, or who is 0. */
int32_t core_route_hold(const void *who, uint32_t main_out, uint32_t fx_out);
/* Let who's hold go. 0 done; -1 refused: who does not hold them. */
int32_t core_route_release(const void *who);
/* Who holds them, 0 while nobody does. */
const void *core_route_holder(void);

/* core-ar2 0.37: the two masks the audio code uses this block, the tracks
 * left out: stock's choice (the kit's routing when the kit has its own,
 * else the global setting) with the held masks added unless
 * core_route_bypass is set. For a mod that mixes a track itself and must
 * leave out what the main mix or the send leaves out (DAC SUM, for one).
 * Either pointer may be 0; returns the main mask. Any task or interrupt. */
uint32_t core_route_masks(uint32_t *main_out, uint32_t *fx_out);

/* While this is not 0 the held masks are left out and stock's routing
 * applies alone, whoever holds them. Any task or interrupt stores to it;
 * the audio interrupt reads it once a block, so a store from an
 * ev_render_in handler takes effect in the same block. */
extern volatile uint32_t core_route_bypass;

/* The last audio block (core_block's count, analog-rytm-mk2/load.h) in
 * which the unit took audio frames from an Overbridge host; 0 before the
 * first. USB CONFIG must be OVERBRIDGE: in the other modes it never
 * changes. A host's packets and the unit's blocks do not line up, so a
 * block or two without frames is ordinary while a stream runs;
 * core_block - core_usb_stream_block of 3 or more says the host has
 * stopped sending. The unit plays silence for what a host does not send. */
extern volatile uint32_t core_usb_stream_block;

#endif
