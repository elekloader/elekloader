| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-ar2 0.35: the USB return's level in the main mix, held by a mod
| (docs/ADAPTING.md, "USB return level (core-ar2 0.35, Analog Rytm MKII)";
| elekloader/sdk/include/analog-rytm-mk2/usbmix.h; the calls in usbmix.c).
| Every address is OS 1.74's; nothing of stock's code or tables is copied.
|
| Once an audio block, on both of the interrupt's paths, 0x4010ee4e calls
| the return mixer 0x4010ec6a with the EMAC in fractional saturating mode.
| It takes the first two channels of each frame of the USB input block
| (0x42ac6f30, the host's MAIN L/R in Overbridge mode, after USB TO MAIN's
| shift in USB AUDIO/MIDI mode) and multiply-accumulates them into the
| digital main pair with one coefficient in %d6, loaded as an immediate at
| 0x4010edae and used only by the mixer's loop. The site is the next two
| instructions (0x4010edb4, 8 bytes: two stores of %a0 and %a1 into the
| routine's frame, no branch target); core makes both stores itself, 4
| bytes further up for its return address, and then, while a mod holds a
| factor, puts the held coefficient in %d6. The immediate stays in place,
| so usbmix.c reads stock's coefficient there. Nothing else changes: the
| flags are set again before they are read, and no EMAC register is used.
|
| With nobody holding it, the site is the two stores and one test a block.

        .section .text.core_hot, "ax", @progbits
        .globl  core_usb_mix_site
        .balign 16

| 0x4010edb4, jsr from the return mixer; its frame is 4 bytes up.
core_usb_mix_site:
        move.l  %a0, 0x54(%sp)          | stock's move.l %a0,0x50(%sp)
        move.l  %a1, 0x50(%sp)          | stock's move.l %a1,0x4c(%sp)
        tst.l   usb_mix_held
        beq.s   1f
        move.l  usb_mix_held, %d6
1:      rts
