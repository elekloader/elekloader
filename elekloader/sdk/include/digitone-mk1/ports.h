/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Digitone mk1 (core-dn1 5.6, OS 1.43 and 1.44): MIDI ports. The PORT_* values are std1.h's;
 * this names which of them the Digitone reports:
 *   PORT_DIN    MIDI IN / OUT (the MIDI task's sources 8 and 0x10)
 *   PORT_USB    USB MIDI (sources 2 and 4)
 * ev_midi_out's port is a mask: PORT_DIN | PORT_USB when stock sends to both, PORT_ANY when it sends where
 * MIDI CONFIG says (the port switch's "default"). ev_seq_midi's buffer is the sequencer's MIDI engine's,
 * 0 or 1. PORT_PANEL is not reported. */
#ifndef ELEKLOADER_DN1_PORTS_H
#define ELEKLOADER_DN1_PORTS_H

#include <std1.h>

#define CORE_PORTS (PORT_DIN | PORT_USB)

/* ev_midi_cc's and ev_midi_pc's flags (core3.h's) */
#ifndef CORE_MIDI_CC_AUTO
#define CORE_MIDI_CC_AUTO  0x01u    /* it came on the auto channel */
#endif
#ifndef CORE_MIDI_PC_STOCK
#define CORE_MIDI_PC_STOCK 0x02u    /* ev_midi_pc: stock would apply it */
#endif

#endif
