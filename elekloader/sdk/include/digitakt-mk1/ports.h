/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Digitakt mk1 (core 5.1): MIDI ports. The PORT_* values are std1.h's; this names
 * which of them the Digitakt reports:
 *   PORT_DIN    MIDI IN / OUT
 *   PORT_USB    USB MIDI
 * The MIDI task's source codes (core 5.0's ev_midi_in and ev_sysex) are 8 for DIN and 2 or 4 for
 * USB; core passes them as PORT_DIN and PORT_USB. ev_midi_out's port is a mask of where the stock
 * sends it: PORT_DIN | PORT_USB when it sends to both, by MIDI CONFIG's OUTPUT TO for a send to
 * "the settings' output" and for the real-time bytes. A send the stock would not make (no output
 * chosen, or MIDI not up yet) is not reported. */
#ifndef ELEKLOADER_DT1_PORTS_H
#define ELEKLOADER_DT1_PORTS_H

#include <std1.h>

#define CORE_PORTS (PORT_DIN | PORT_USB)

/* ev_midi_cc's flags (core 4.3's, core3.h); ev_midi_pc's are always 0 on the Digitakt */
#ifndef CORE_MIDI_CC_AUTO
#define CORE_MIDI_CC_AUTO  1u           /* it came on the auto channel */
#endif

#endif
