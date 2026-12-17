/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2's USB return level calls (mods/core-ar2/usbmix.c, 0.35) on a
 * computer, against a made-up `move.l #imm,%d6` (not stock's coefficient:
 * negative, as stock's is used with msac.l). tests/test_core_ar2_usbmix.py
 * builds and runs it: "ok NAME" or "FAIL NAME: why". */
#include <stdio.h>
#include <stdint.h>

static uint16_t fake_insn[3] = { 0x2c3c, 0xe000, 0x1234 };   /* -0x1fffedcc */
#define USB_MIX_INSN fake_insn
volatile int32_t usb_mix_held;
#include "../mods/core-ar2/usbmix.c"

static int fails;
#define CHECK(name, cond) do { if (cond) printf("ok %s\n", name); \
    else { printf("FAIL %s: %s\n", name, #cond); fails++; } } while (0)

static int32_t want(int32_t c, int32_t f)     /* the same with 64 bits */
{
    int64_t p = (int64_t)(c < 0 ? -(int64_t)c : c) * f;
    int32_t r = (int32_t)((p + 0x8000) >> 16);
    return c < 0 ? -r : r;
}

int main(void)
{
    static const char a, b;
    const int32_t c = (int32_t)0xe0001234;
    int32_t f;
    int bad = 0;

    CHECK("idle", !usb_mix_held && !core_usb_mix_holder() && core_usb_mix_factor() == CORE_USB_MIX_UNITY);
    CHECK("who 0 refused", core_usb_mix_gain(0, CORE_USB_MIX_UNITY) == -1 && !usb_mix_held);
    CHECK("range refused", core_usb_mix_gain(&a, CORE_USB_MIX_MAX + 1) == -1 &&
          core_usb_mix_gain(&a, CORE_USB_MIX_MIN - 1) == -1 && core_usb_mix_gain(&a, 0) == -1 && !usb_mix_held);
    CHECK("unity is stock's", core_usb_mix_gain(&a, CORE_USB_MIX_UNITY) == 0 && usb_mix_held == c &&
          core_usb_mix_holder() == &a && core_usb_mix_factor() == CORE_USB_MIX_UNITY);
    CHECK("+4.28 dB held", core_usb_mix_gain(&a, 107270) == 0 && usb_mix_held == want(c, 107270) &&
          core_usb_mix_factor() == 107270);
    CHECK("other refused", core_usb_mix_gain(&b, CORE_USB_MIX_MAX) == -1 &&
          core_usb_mix_gain(&b, CORE_USB_MIX_RELEASE) == -1 && usb_mix_held == want(c, 107270));
    for (f = CORE_USB_MIX_MIN; f <= CORE_USB_MIX_MAX; f += 37)
        if (core_usb_mix_gain(&a, f) || usb_mix_held != want(c, f))
            bad++;
    CHECK("every factor as 64-bit", !bad);
    CHECK("x2", core_usb_mix_gain(&a, CORE_USB_MIX_MAX) == 0 && usb_mix_held == 2 * c);
    CHECK("release", core_usb_mix_gain(&a, CORE_USB_MIX_RELEASE) == 0 && !usb_mix_held && !core_usb_mix_holder() &&
          core_usb_mix_factor() == CORE_USB_MIX_UNITY);
    CHECK("release twice", core_usb_mix_gain(&a, CORE_USB_MIX_RELEASE) == 0 && !usb_mix_held);
    fake_insn[1] = 0x8000; fake_insn[2] = 0x0000;          /* -1.0: x2 does not fit */
    CHECK("overflow refused", core_usb_mix_gain(&b, CORE_USB_MIX_MAX) == -1 && !usb_mix_held && !core_usb_mix_holder());
    CHECK("-1.0 at unity", core_usb_mix_gain(&b, CORE_USB_MIX_UNITY) == -1 && !usb_mix_held);
    fake_insn[1] = 0x4000;                                  /* +0.5 x2 = 0x7fffffff + 1: refused */
    CHECK("positive overflow refused", core_usb_mix_gain(&b, CORE_USB_MIX_MAX) == -1 && !usb_mix_held);
    CHECK("positive held", core_usb_mix_gain(&b, 0x18000) == 0 && usb_mix_held == 0x60000000);
    core_usb_mix_gain(&b, CORE_USB_MIX_RELEASE);
    fake_insn[0] = 0x2a3c;                                  /* move.l #imm,%d5: not the mixer's */
    CHECK("other code refused", core_usb_mix_gain(&a, CORE_USB_MIX_UNITY) == -1 && !usb_mix_held && !core_usb_mix_holder());
    return fails != 0;
}
