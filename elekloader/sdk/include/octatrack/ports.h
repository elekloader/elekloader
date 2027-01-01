/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Octatrack (core-ot 0.43): MIDI ports. The stock OS has one MIDI port, DIN. USB MIDI is
 * a mod (usb-midi-ot): what it receives goes into the DIN port's receive FIFO, and it sends a copy of
 * every DIN send. So core cannot tell the ports apart, and ev_midi_in, ev_sysex_in and ev_midi_out
 * report PORT_ANY. */
#ifndef ELEKLOADER_OT_PORTS_H
#define ELEKLOADER_OT_PORTS_H

#include <std1.h>

#define CORE_PORTS PORT_DIN

/* ev_midi_cc's flags; ev_midi_pc's are always 0 on the Octatrack */
#ifndef CORE_MIDI_CC_AUTO
#define CORE_MIDI_CC_AUTO  1u           /* it came on the auto channel: track is the panel's track */
#endif

#endif
