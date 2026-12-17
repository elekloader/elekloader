/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-a4mk2's USB input gain calls (mods/core-a4mk2/usbin.c, 0.16) on a
 * computer, against a made-up coefficient table (not stock's: negative, 6 dB
 * apart, as the A4's are shaped). tests/test_core_a4mk2_usbin.py builds and
 * runs it: "ok NAME" or "FAIL NAME: why". */
#include <stdio.h>
#include <stdint.h>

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

    CHECK("idle", !core_usb_in_on && !core_usb_in_holder() && core_usb_in_step() == 1);
    CHECK("who 0 refused", core_usb_in_gain(0, 3) == -1 && !core_usb_in_on);
    CHECK("bad step refused", core_usb_in_gain(&a, 4) == -1 && core_usb_in_gain(&a, -2) == -1 && !core_usb_in_on);
    CHECK("step held", core_usb_in_gain(&a, 3) == 0 && core_usb_in_on && tab_is(fake_table[3]) &&
          core_usb_in_holder() == &a && core_usb_in_step() == 3);
    CHECK("other refused", core_usb_in_gain(&b, 0) == -1 && core_usb_in_gain(&b, CORE_USB_IN_RELEASE) == -1 &&
          tab_is(fake_table[3]));
    CHECK("step changed while held", core_usb_in_gain(&a, 0) == 0 && core_usb_in_on && tab_is(fake_table[0]) &&
          core_usb_in_step() == 0);
    CHECK("release", core_usb_in_gain(&a, CORE_USB_IN_RELEASE) == 0 && !core_usb_in_on && !core_usb_in_holder() &&
          core_usb_in_step() == 1);
    CHECK("other after release", core_usb_in_gain(&b, 2) == 0 && core_usb_in_holder() == &b &&
          tab_is(fake_table[2]));
    CHECK("release twice", core_usb_in_gain(&b, CORE_USB_IN_RELEASE) == 0 &&
          core_usb_in_gain(&b, CORE_USB_IN_RELEASE) == 0 && !core_usb_in_on);
    return fails != 0;
}
