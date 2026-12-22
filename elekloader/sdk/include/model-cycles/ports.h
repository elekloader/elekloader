/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Model:Cycles and the Model:Samples (core-mc and core-ms 0.5): MIDI ports. The PORT_*
 * values are std1.h's; this names which of them the Models report:
 *   PORT_DIN    MIDI IN / OUT
 *   PORT_USB    USB MIDI
 * The MIDI task's source codes (core's ev_midi_in and ev_sysex) are 8 or 0x10 for DIN and 2 or 4
 * for USB (0x10 and 4: the message came on the auto channel); core passes them as PORT_DIN and
 * PORT_USB. ev_midi_out's port is a mask of where the stock sends it: PORT_DIN | PORT_USB when it
 * sends to both, by the MIDI settings' output for a send to "the settings' output" and for the
 * real-time bytes. A send the stock would not make (no output chosen, or MIDI not up yet) is not
 * reported. */
#ifndef ELEKLOADER_MODELS_PORTS_H
#define ELEKLOADER_MODELS_PORTS_H

#include <std1.h>

#define CORE_PORTS (PORT_DIN | PORT_USB)

/* ev_midi_cc's flags; ev_midi_pc's are always 0 on the Models */
#ifndef CORE_MIDI_CC_AUTO
#define CORE_MIDI_CC_AUTO  1u           /* it came on the auto channel */
#endif

#endif
