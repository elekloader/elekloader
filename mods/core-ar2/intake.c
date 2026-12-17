/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.23: ev_sample_intake (intake.s; analog-rytm-mk2/voice.h).
 * Every handler in order, each seeing what the ones before it changed. The
 * audio interrupt: no firmware calls, nothing that waits. */

#include <stdint.h>

typedef void (*ev_sample_intake_t)(uint32_t *masks);
extern const ev_sample_intake_t ev_sample_intake[];

void core_sample_intake(uint32_t *masks)
{
    const ev_sample_intake_t *f;
    for (f = ev_sample_intake; *f; f++)
        (*f)(masks);
}
