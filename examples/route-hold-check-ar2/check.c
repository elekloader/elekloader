/* SPDX-License-Identifier: GPL-2.0-or-later */
/* route-hold-check: core-ar2's routing holds on the Analog Rytm MKII
 * (OS 1.74), on screen.
 *
 *   - At the first tick, with nobody holding, eight checks of the hold's
 *     rules; each that passes adds 1 to C (C8 is all of them):
 *       1 a hold by A is taken                 5 a hold by 0 is refused
 *       2 the holder is A                      6 A changes its masks
 *       3 a hold by B is refused, A still holds 7 A's release is taken
 *       4 B's release is refused               8 nobody holds, and a
 *                                                second release is refused
 *   - PLAYMODE (taken) steps the hold: 0 none, 1 track 1 (BD) out of the
 *     main mix, 2 track 1 out of the send to the effects, 3 both, 4 both
 *     with core_route_bypass set (so the track is back in both), 0 again.
 *   - A bottom bar (rows 56..63, inverted): "RT M<step> B<bypass>
 *     C<checks> U<blocks>", U the audio blocks since an Overbridge host
 *     last sent audio (999 for none since boot or longer ago). Only on
 *     the main screen with nothing over it (core_stock_overlay 0), so a
 *     menu's rows (AUDIO ROUTING's) stay readable. Then (0.2, core 0.37)
 *     "<main>/<fx>": core_route_masks, the tracks the audio code leaves
 *     out of each, in hex (track 1 is 001).
 */
#include <stdint.h>
#include "analog-rytm-mk2/routing.h"
#include "analog-rytm-mk2/load.h"
#include "analog-rytm-mk2/screen.h"

#define K_PLAYMODE 0xb5
#define KEY(ev) (*(const int32_t *)((const uint8_t *)(ev) + 12))
#define FLAGS(ev) (*(const int32_t *)((const uint8_t *)(ev) + 16))
#define DOWN 1

static const char A = 'A', B = 'B';
static int checked, passed, mode;

void rh_tick(void *ctrl)
{
    (void)ctrl;
    if (checked)
        return;
    checked = 1;
    passed += core_route_hold(&A, 0, 0) == 0;
    passed += core_route_holder() == &A;
    passed += core_route_hold(&B, 0, 0) == -1 && core_route_holder() == &A;
    passed += core_route_release(&B) == -1;
    passed += core_route_hold(0, 0, 0) == -1;
    passed += core_route_hold(&A, 0, 0) == 0 && core_route_holder() == &A;
    passed += core_route_release(&A) == 0;
    passed += core_route_holder() == 0 && core_route_release(&A) == -1;
}

int rh_key(void *brain, void *ev)
{
    (void)brain;
    if (KEY(ev) != K_PLAYMODE)
        return 0;
    if (FLAGS(ev) & DOWN) {
        mode = (mode + 1) % 5;
        core_route_bypass = mode == 4;
        if (mode == 0)
            core_route_release(&A);
        else
            core_route_hold(&A, mode != 2 ? CORE_ROUTE_TRACK(0) : 0, mode != 1 ? CORE_ROUTE_TRACK(0) : 0);
    }
    return 1;
}

static char *put(char *o, const char *s)
{
    while (*s)
        *o++ = *s++;
    return o;
}

static char *hex3(char *o, uint32_t u)
{
    int k;
    for (k = 8; k >= 0; k -= 4)
        *o++ = "0123456789ABCDEF"[(u >> k) & 15];
    return o;
}

static char *num(char *o, unsigned u)
{
    char b[12];
    int n = 0;
    do
        b[n++] = (char)('0' + u % 10);
    while ((u /= 10) && n < 11);
    while (n)
        *o++ = b[--n];
    return o;
}

void rh_draw(void *bmp, void *ctrl)
{
    char t[48], *o = t;
    uint32_t mm, mf;
    uint8_t *p = *(uint8_t **)((uint8_t *)bmp + 16);
    uint32_t last = core_usb_stream_block, ago = core_block - last;
    int x;
    (void)ctrl;
    if (core_stock_overlay())
        return;
    for (x = 0; x < 128; x++)
        p[8 * x] |= 0xff;   /* rows 56..63: byte 7 - 63 / 8 = 0 */
    o = put(o, "RT M");
    o = num(o, (unsigned)mode);
    o = put(o, " B");
    o = num(o, core_route_bypass != 0);
    o = put(o, " C");
    o = num(o, (unsigned)passed);
    o = put(o, " U");
    o = num(o, !last || ago > 999 ? 999 : ago);
    core_route_masks(&mm, &mf);
    *o++ = ' ';
    o = hex3(o, mm);
    *o++ = '/';
    o = hex3(o, mf);
    *o = 0;
    core_text_draw(bmp, CORE_FONT_MAIN, 1, 1, CORE_ALIGN_LEFT | CORE_TEXT_INVERT, t);
}
