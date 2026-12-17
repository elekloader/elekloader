| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-a4mk2 0.16: the USB input's gain, held by a mod (README, "USB input
| gain (0.16)"; elekloader/sdk/include/analog-four-mk2/usbin.h; the calls
| in usbin.c). Every address is OS 1.56's; nothing of stock's code or
| tables is copied.
|
| Once an audio block the interrupt (0x401013be, through 0x400fedc4) runs
| 0x400fed12, which mixes the USB input block into the converters' frame
| with the EMAC (fractional, signed, MACSR 0x20), one coefficient for both
| channels, and clamps the sum to 24 bits in software. The coefficient is
| an entry of a four-long table, indexed by AUDIO ROUTING's USB TO MAIN
| [dB] (0, +6, +12, +18, a long at 0x800051b4), loaded once with stock's
| own `move.l (0,%a0,%a1.l*4),%d4`. The site is the table's `lea` just
| before it, at 0x400fed40: core gives the load %a0 = core_usb_in_tab, four
| longs that all hold the held coefficient, while a mod holds one, and
| stock's table otherwise. Stock's indexed load stays; the setting is never
| written.
|
| The accumulators are live here, so the site uses no EMAC and keeps
| MACSR and MASK; only %a0 and the flags change (stock's `lea` leaves the
| flags as they were, and nothing reads them before the next compare).
| usbin.c fills the table before it sets core_usb_in_on, and the load reads
| one long of it, so the interrupt reads stock's coefficient or a whole
| held one; a held value that changes goes from the old to the new.

        .equ    USB_IN_TABLE, 0x401b3f28

        .section .run, "ax"
        .globl  core_usb_in_site
        .align  2

| 0x400fed40, 6 bytes, in the USB mix: stock's `lea USB_IN_TABLE,%a0`.
core_usb_in_site:
        tst.l   core_usb_in_on
        beq.s   1f
        lea     core_usb_in_tab, %a0
        rts
1:      lea     USB_IN_TABLE, %a0
        rts
