/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-a4mk2's USB input gain calls (mods/core-a4mk2/usbin.c, 0.16) on a
 * computer, against a made-up coefficient table (not stock's: negative, 6 dB
 * apart, as the A4's are shaped). tests/test_core_a4mk2_usbin.py builds and
 * runs it: "ok NAME" or "FAIL NAME: why". */
#include <stdio.h>
#include <stdint.h>
#include <math.h>

static int32_t fake_table[4] = { -0x01000000, -0x02000000, -0x04000000, -0x08000000 };
static int32_t fake_setting = 1;
#define USB_IN_TABLE fake_table
#define USB_TO_MAIN fake_setting
#include "../mods/core-a4mk2/usbin.c"

static int fails;
#define CHECK(name, cond) do { if (cond) printf("ok %s\n", name); \
    else { printf("FAIL %s: %s\n", name, #cond); fails++; } } while (0)

static int tab_is(int32_t c)
{
    int i;
    for (i = 0; i < 4; i++)
        if (core_usb_in_tab[i] != c) return 0;
    return 1;
}

int main(void)
{
    static const char a, b;
    double want;
    int32_t c;

    CHECK("idle", !core_usb_in_on && !core_usb_in_holder() && core_usb_in_step() == 1 &&
          core_usb_in_fine_now() == CORE_USB_IN_UNITY);
    CHECK("who 0 refused", core_usb_in_gain(0, 3) == -1 && !core_usb_in_on);
    CHECK("bad step refused", core_usb_in_gain(&a, 4) == -1 && core_usb_in_gain(&a, -2) == -1 && !core_usb_in_on);
    CHECK("fine 0 refused", core_usb_in_fine(&a, 3, 0) == -1 && !core_usb_in_on);
    CHECK("fine past x2 refused", core_usb_in_fine(&a, 3, CORE_USB_IN_FINE_MAX + 1) == -1 && !core_usb_in_on);
    CHECK("step held", core_usb_in_gain(&a, 3) == 0 && core_usb_in_on && tab_is(fake_table[3]) &&
          core_usb_in_holder() == &a && core_usb_in_step() == 3);
    CHECK("other refused", core_usb_in_gain(&b, 0) == -1 && core_usb_in_fine(&b, 0, 0x10000) == -1 &&
          core_usb_in_gain(&b, CORE_USB_IN_RELEASE) == -1 && tab_is(fake_table[3]));
    /* +1.73 dB over the top step: 79980 */
    CHECK("fine held", core_usb_in_fine(&a, 3, 79980) == 0 && core_usb_in_on && core_usb_in_fine_now() == 79980);
    want = fake_table[3] * (79980.0 / 65536.0);
    c = core_usb_in_tab[0];
    CHECK("fine exact", tab_is(c) && fabs(c - want) <= 1.0 && c < 0);
    CHECK("fine x2", core_usb_in_fine(&a, 3, CORE_USB_IN_FINE_MAX) == 0 && tab_is(2 * fake_table[3]));
    CHECK("fine x2 of step 0", core_usb_in_fine(&a, 0, CORE_USB_IN_FINE_MAX) == 0 && tab_is(fake_table[1]));
    CHECK("fine small", core_usb_in_fine(&a, 3, 1) == 0 && tab_is(fake_table[3] / 65536));
    c = core_usb_in_tab[0];
    fake_table[3] = -0x7fffffff;     /* doubling would not fit a long */
    CHECK("overflow refused", core_usb_in_fine(&a, 3, CORE_USB_IN_FINE_MAX) == -1 && tab_is(c) &&
          core_usb_in_on);
    fake_table[3] = 0x40000000;      /* a positive table scales the same way */
    CHECK("positive", core_usb_in_fine(&a, 3, 0x18000) == 0 && tab_is(0x60000000));
    CHECK("release", core_usb_in_gain(&a, CORE_USB_IN_RELEASE) == 0 && !core_usb_in_on && !core_usb_in_holder() &&
          core_usb_in_step() == 1 && core_usb_in_fine_now() == CORE_USB_IN_UNITY);
    CHECK("other after release", core_usb_in_gain(&b, 2) == 0 && core_usb_in_holder() == &b &&
          tab_is(fake_table[2]));
    CHECK("release twice", core_usb_in_gain(&b, CORE_USB_IN_RELEASE) == 0 &&
          core_usb_in_gain(&b, CORE_USB_IN_RELEASE) == 0 && !core_usb_in_on);
    return fails != 0;
}
