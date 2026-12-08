/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 npp1993 and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* The name Modwerk's Analog Rytm MKII base gives an ev_fx_sends handler (its modwerk/fx-sends.h, by npp1993), so
 * a module written for that base builds on core-ar2 0.27 unchanged. core's side of the event:
 * analog-rytm-mk2/fx.h. */
#ifndef MODWERK_FX_SENDS_H
#define MODWERK_FX_SENDS_H

typedef void mw_fx_sends_fn(int *delay_send, int *reverb_send);

#endif
