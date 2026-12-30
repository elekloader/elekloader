/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
 * Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
 * core-ar2 0.41, core-a4mk2 0.18, smpl-machines 0.9: a function mods call that returns a pointer.
 * m68k-linux-gnu gcc returns one in %d0 and %a0 and reads %a0; m68k-elf gcc returns it in %d0 alone
 * and reads %d0. A mod may be built with either, so the compiled function is NAME_in_d0, and
 * pointers.s has NAME, which returns it in both. PTR_IN_BOTH(NAME) goes on a declaration ahead of
 * the definition. */
#ifndef CORE_POINTERS_H
#define CORE_POINTERS_H
#ifdef __m68k__
#define PTR_IN_BOTH(name) __asm__(#name "_in_d0")
#else
#define PTR_IN_BOTH(name)
#endif
#endif
