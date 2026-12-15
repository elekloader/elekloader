/* SPDX-License-Identifier: GPL-2.0-or-later */
/* usb-gain-check: core-a4mk2 0.16's held USB input gain on the Analog Four
 * MKII (OS 1.56), on screen.
 *
 *   - At the first tick, with nobody holding it, twelve checks of the hold's
 *     rules; each that passes adds 1 to C (C12 is all of them):
 *       1 a hold of CORE_USB_IN_NONE by A is taken     7 A's release is taken
 *       2 the holder is A                              8 nobody holds it
 *       3 the step in force is NONE                    9 the step in force is the setting's again
 *       4 a hold by B is refused, A still holds       10 a step of 4 is refused
 *       5 B's release is refused                      11 a fine of 0 or past x2 is refused
 *       6 a hold by 0 is refused                      12 a fine hold is taken, its factor in force
 *   - Then it keeps holding NONE times +1.73 dB (fine 79980): the A4's USB
 *     return at the level it was sent (core-a4mk2's README; AR1's measure).
 *   - A line at the top: "USB S<step> F<fine> H<held> C<checks> G<setting's
 *     step at boot>", only with nothing over the main screen.
 */
#include <stdint.h>
#include "analog-four-mk2/usbin.h"
#include "analog-four-mk2/screen.h"

#define FINE 79980u

static const char A = 'A', B = 'B';
static int checked, passed, boot_step = -1;

void ug_tick(void *ctrl)
{
    (void)ctrl;
    if (checked)
        return;
    checked = 1;
    boot_step = core_usb_in_step();
    passed += core_usb_in_gain(&A, CORE_USB_IN_NONE) == 0;
    passed += core_usb_in_holder() == &A;
    passed += core_usb_in_step() == CORE_USB_IN_NONE;
    passed += core_usb_in_gain(&B, CORE_USB_IN_CUT6) == -1 && core_usb_in_holder() == &A;
    passed += core_usb_in_gain(&B, CORE_USB_IN_RELEASE) == -1;
    passed += core_usb_in_gain(0, CORE_USB_IN_CUT6) == -1;
    passed += core_usb_in_gain(&A, CORE_USB_IN_RELEASE) == 0;
    passed += core_usb_in_holder() == 0;
    passed += core_usb_in_step() == boot_step && core_usb_in_fine_now() == CORE_USB_IN_UNITY;
    passed += core_usb_in_gain(&A, 4) == -1 && core_usb_in_holder() == 0;
    passed += core_usb_in_fine(&A, CORE_USB_IN_NONE, 0) == -1 &&
              core_usb_in_fine(&A, CORE_USB_IN_NONE, CORE_USB_IN_FINE_MAX + 1) == -1 && core_usb_in_holder() == 0;
    passed += core_usb_in_fine(&A, CORE_USB_IN_NONE, FINE) == 0 && core_usb_in_fine_now() == FINE &&
              core_usb_in_step() == CORE_USB_IN_NONE;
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

void ug_draw(void *bmp, void *ctrl)
{
    char t[48], *o = t;
    (void)ctrl;
    if (core_stock_overlay())
        return;
    o = put(o, "USB S");
    o = num(o, core_usb_in_step());
    o = put(o, " F");
    o = num(o, (int)core_usb_in_fine_now());
    o = put(o, " H");
    o = num(o, core_usb_in_holder() == &A);
    o = put(o, " C");
    o = num(o, passed);
    o = put(o, " G");
    o = num(o, boot_step);
    *o = 0;
    core_text_draw(bmp, CORE_FONT_MAIN, 1, 1, CORE_ALIGN_LEFT | CORE_TEXT_INVERT, t);
}
