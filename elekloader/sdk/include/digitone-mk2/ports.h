/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Digitone II (core-dn2 0.6, OS 1.12): MIDI ports. The PORT_* values are std1.h's; the II
 * reports:
 *   PORT_DIN    MIDI IN / OUT
 *   PORT_USB    USB MIDI
 * The MIDI task's source codes (core's ev_midi_in and ev_sysex) are 8 or 0x10 for DIN and 2 or 4
 * for USB (0x10 and 4: on the auto channel). ev_midi_out's port is the port switch's: 2 USB, 3 DIN,
 * 4 both (PORT_DIN | PORT_USB), 1 MIDI CONFIG's own choice, which core does not read: PORT_ANY. */
#ifndef ELEKLOADER_DN2_PORTS_H
#define ELEKLOADER_DN2_PORTS_H

#include <std1.h>

#define CORE_PORTS (PORT_DIN | PORT_USB)

/* ev_midi_cc's and ev_midi_pc's flags */
#ifndef CORE_MIDI_CC_AUTO
#define CORE_MIDI_CC_AUTO  1u           /* it came on the auto channel */
#endif
#ifndef CORE_MIDI_PC_STOCK
#define CORE_MIDI_PC_STOCK 2u           /* the stock would apply the program change */
#endif

#endif
