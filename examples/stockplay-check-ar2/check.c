/* SPDX-License-Identifier: GPL-2.0-or-later */
/* stockplay-check: one SMPL machine with SMPL_STOCK_PLAY (README.md).
 *
 * spc_check, for a probe's readback:
 *   +0  trigs   engine calls with trig 1, any track
 *   +4  sets    spans set (core_sample_span_set answered 0)
 *   +8  last    the last span's start frame
 *   +12 clears  spans cleared at ev_tick
 *   +16 drops   trigs dropped (OFS at 127: smpl_trig_drop)
 * spc_span[t]: 1 while this mod holds a span on track t. */
#include <stdint.h>
#include "analog-rytm-mk2/machines.h"
#include "analog-rytm-mk2/smpl.h"
#include "analog-rytm-mk2/samples.h"

#define OFS 4                   /* knob E: STA's record (index 21) */
#define OFS_FRAMES 8192
#define SPAN_FRAMES 22050
#define OFS_DROP 127            /* OFS at its top: the trig plays nothing */

SMPL_MACHINES;

volatile int32_t spc_check[5];
volatile uint8_t spc_span[12];

static void spc_engine(int32_t voice, int32_t track, const int16_t *words, int32_t trig)
{
    int32_t start;
    if (!trig || (uint32_t)track >= 12)
        return;
    spc_check[0]++;
    if (((words[OFS] >> 8) & 0x7f) == OFS_DROP) {
        smpl_trig_drop(voice);
        spc_check[4]++;
        return;
    }
    start = ((words[OFS] >> 8) & 0x7f) * OFS_FRAMES;
    if (core_sample_span_set(track, start, start + SPAN_FRAMES) == 0) {
        spc_span[track] = 1;
        spc_check[1]++;
        spc_check[2] = start;
    }
}

/* a short name: the SMPL MACH row draws it beside its label */
const struct smpl_machine spc_machine = {
    SMPL_MACHINE(0), "SPAN", "SPAN", 0xff, SMPL_FREE,
    SMPL_STOCK_PLAY | SMPL_WAVEFORM, 0, spc_engine,
    {{"TUN", 0, 0, 0, 0, 0, 0},
     {"FIN", 0, 0, 0, 0, 0, 0},
     {"SMP", 0, 0, 0, 0, 0, 0},
     {"BR", 0, 0, 0, 0, 0, 0},
     {"OFS", "Span offset", 0, 0, 127 << 8, 0, 0},
     {0, 0, 0, 0, 0, 0, 0},
     {"LOP", 0, 0, 0, 0, 0, 0},
     {"LEV", 0, 0, 0, 0, 0, 0}}};

/* UI task: a track that no longer runs the machine loses its span */
void spc_tick(void)
{
    int t;
    for (t = 0; t < 12; t++)
        if (spc_span[t] && smpl_track_machine(t) != &spc_machine) {
            core_sample_span_clear(t);
            spc_span[t] = 0;
            spc_check[3]++;
        }
}
