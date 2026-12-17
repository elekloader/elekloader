/* SPDX-License-Identifier: GPL-2.0-or-later */
/* usb-mix-check: core-ar2's held USB return level on the Analog Rytm MKII
 * (OS 1.74), on screen.
 *
 *   - At the first tick, with nobody holding it, eleven checks of the hold's
 *     rules; each that passes adds 1 to C (C11 is all of them):
 *       1 a hold of x2 by A is taken                   6 a hold by 0 is refused
 *       2 the holder is A                              7 a factor over x2 is refused
 *       3 the factor in force is x2                    8 a factor under x1/16 is refused
 *       4 a hold by B is refused, A still holds        9 A's release is taken
 *       5 B's release is refused                      10 nobody holds it
 *      11 the factor in force is unity again
 *   - PLAYMODE (taken) steps the hold: none (stock's level), +4.28 dB
 *     (UM_FACTOR), x2, none again.
 *   - A bottom bar (rows 56..63, inverted): "MIX F<factor> H<held>
 *     C<checks>", core_usb_mix_factor (65536 is unity), 1 while this mod
 *     holds it, the checks passed. Only on the main screen with nothing over
 *     it (core_stock_overlay 0).
 */
#include <stdint.h>
#include "analog-rytm-mk2/usbmix.h"
#include "analog-rytm-mk2/screen.h"

#define K_PLAYMODE 0xb5
#define KEY(ev) (*(const int32_t *)((const uint8_t *)(ev) + 12))
#define FLAGS(ev) (*(const int32_t *)((const uint8_t *)(ev) + 16))
#define DOWN 1
#define UM_FACTOR 107270        /* 65536 x 10^(4.28/20) */

static const char A = 'A', B = 'B';
static int checked, passed, mode;

void um_tick(void *ctrl)
{
    (void)ctrl;
    if (checked)
        return;
    checked = 1;
    passed += core_usb_mix_gain(&A, CORE_USB_MIX_MAX) == 0;
    passed += core_usb_mix_holder() == &A;
    passed += core_usb_mix_factor() == CORE_USB_MIX_MAX;
    passed += core_usb_mix_gain(&B, UM_FACTOR) == -1 && core_usb_mix_holder() == &A;
    passed += core_usb_mix_gain(&B, CORE_USB_MIX_RELEASE) == -1;
    passed += core_usb_mix_gain(0, UM_FACTOR) == -1;
    passed += core_usb_mix_gain(&A, CORE_USB_MIX_MAX + 1) == -1 && core_usb_mix_factor() == CORE_USB_MIX_MAX;
    passed += core_usb_mix_gain(&A, CORE_USB_MIX_MIN - 1) == -1 && core_usb_mix_factor() == CORE_USB_MIX_MAX;
    passed += core_usb_mix_gain(&A, CORE_USB_MIX_RELEASE) == 0;
    passed += core_usb_mix_holder() == 0;
    passed += core_usb_mix_factor() == CORE_USB_MIX_UNITY;
}

int um_key(void *brain, void *ev)
{
    static const int32_t factors[3] = {CORE_USB_MIX_RELEASE, UM_FACTOR, CORE_USB_MIX_MAX};
    (void)brain;
    if (KEY(ev) != K_PLAYMODE)
        return 0;
    if (FLAGS(ev) & DOWN) {
        mode = (mode + 1) % 3;
        core_usb_mix_gain(&A, factors[mode]);
    }
    return 1;
}

static char *put(char *o, const char *s)
{
    while (*s)
        *o++ = *s++;
    return o;
}

static char *num(char *o, int v)
{
    char b[12];
    int n = 0;
    unsigned u = v < 0 ? (unsigned)-v : (unsigned)v;
    if (v < 0)
        *o++ = '-';
    do
        b[n++] = (char)('0' + u % 10);
    while ((u /= 10) && n < 11);
    while (n)
        *o++ = b[--n];
    return o;
}

void um_draw(void *bmp, void *ctrl)
{
    char t[48], *o = t;
    uint8_t *p = *(uint8_t **)((uint8_t *)bmp + 16);
    int x;
    (void)ctrl;
    if (core_stock_overlay())
        return;
    for (x = 0; x < 128; x++)
        p[8 * x] |= 0xff;   /* rows 56..63: byte 7 - 63 / 8 = 0 */
    o = put(o, "MIX F");
    o = num(o, core_usb_mix_factor());
    o = put(o, " H");
    o = num(o, core_usb_mix_holder() == &A);
    o = put(o, " C");
    o = num(o, passed);
    *o = 0;
    core_text_draw(bmp, CORE_FONT_MAIN, 1, 1, CORE_ALIGN_LEFT | CORE_TEXT_INVERT, t);
}
