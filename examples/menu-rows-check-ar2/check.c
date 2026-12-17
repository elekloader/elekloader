/* SPDX-License-Identifier: GPL-2.0-or-later */
/* menu-rows-check: a test for core-ar2 0.36 on the Analog Rytm MKII.
 *
 * core_menu_rows: rows before the KIT menu's first row (after 0), after its
 * row 2, and after the TRACK menu's row 1. Each maker adds its row itself
 * with core_additem and returns 0. A row's label shows what it checks:
 *
 *     K0 M1 I2 S0 G3 F0
 *
 * the row (K0, K2, T1), M its maker's calls so far, and what ev_ext told
 * so far: I stamp changes (then the last one's reason, 1..4, after a dot),
 * S splits, G records given, F records freed, and an L when events were
 * lost. Counts wrap at 100. Selecting a row (YES) does nothing but
 * redraw. K2 shows ev_kit's counts instead (core-ar2 0.36): V kits
 * saved, R reloaded, P pushed: K2 M1 V0 R0 P1. T1 shows
 * ev_machine_set's (0.36): B calls before the setter, A after, N the
 * machine last asked for.
 *
 * ev_ext needs the extension in the build: this mod keeps one 8-bit sound
 * field there (mr_x, never read).
 */
#include <stdint.h>

extern void core_additem(void *menu, const void *row);
extern void mr_label_k0(void), mr_label_k2(void), mr_label_t1(void);

static volatile unsigned mr_n[6], mr_why, mr_made[3], mr_kit[5], mr_mset[2], mr_mlast;
char mr_buf[32];

static void mr_select(void) {}
static int mr_nothing(void) { return 0; }

static const void *const mr_rows[3][4] = {
    {(const void *)mr_label_k0, (const void *)mr_select, (const void *)mr_nothing, (const void *)mr_nothing},
    {(const void *)mr_label_k2, (const void *)mr_select, (const void *)mr_nothing, (const void *)mr_nothing},
    {(const void *)mr_label_t1, (const void *)mr_select, (const void *)mr_nothing, (const void *)mr_nothing},
};

static void *make(void *menu, unsigned which)
{
    mr_made[which]++;
    core_additem(menu, mr_rows[which]);
    return 0;
}

void *mr_k0(void *menu) { return make(menu, 0); }
void *mr_k2(void *menu) { return make(menu, 1); }
void *mr_t1(void *menu) { return make(menu, 2); }

void mr_ext(uint32_t what, uint32_t a, uint32_t b, uint32_t c)
{
    (void)a; (void)b; (void)c;
    if ((what & 255) < 6)
        mr_n[what & 255]++;
    if ((what & 255) == 1)
        mr_why = what >> 8 & 255;
}

void mr_kit_ev(int32_t kit, int32_t how)
{
    (void)kit;
    if (how > 0 && how < 5)
        mr_kit[how]++;
}

void mr_machine_set(uint32_t pre, void *sound, int32_t machine, int32_t track)
{
    (void)sound; (void)track;
    mr_mset[pre != 0]++;
    mr_mlast = (unsigned)machine;
}

static char *put(char *p, char tag, unsigned n)
{
    n %= 100;
    *p++ = ' ';
    *p++ = tag;
    if (n >= 10)
        *p++ = (char)('0' + n / 10);
    *p++ = (char)('0' + n % 10);
    return p;
}

void mr_fill(unsigned which)
{
    static const char names[3][2] = {{'K', '0'}, {'K', '2'}, {'T', '1'}};
    char *p = mr_buf;
    if (which > 2)
        which = 2;
    *p++ = names[which][0];
    *p++ = names[which][1];
    p = put(p, 'M', mr_made[which]);
    if (which == 1) {                   /* K2: ev_kit's saves, reloads, pushes */
        p = put(p, 'V', mr_kit[3]);
        p = put(p, 'R', mr_kit[4]);
        p = put(p, 'P', mr_kit[2]);
        *p = 0;
        return;
    }
    if (which == 2) {                   /* T1: ev_machine_set's befores, afters, last machine */
        p = put(p, 'B', mr_mset[1]);
        p = put(p, 'A', mr_mset[0]);
        p = put(p, 'N', mr_mlast);
        *p = 0;
        return;
    }
    p = put(p, 'I', mr_n[1]);
    *p++ = '.';
    *p++ = (char)('0' + (mr_why % 10));
    p = put(p, 'S', mr_n[2]);
    p = put(p, 'G', mr_n[3]);
    p = put(p, 'F', mr_n[4]);
    if (mr_n[5]) {
        *p++ = ' ';
        *p++ = 'L';
    }
    *p = 0;
}
