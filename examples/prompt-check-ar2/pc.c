/* SPDX-License-Identifier: GPL-2.0-or-later */
/* prompt-check: core-ar2's core_text_prompt from a mod that draws over the
 * screen and takes the keys itself, as TempoSlice's editor does (README).
 *
 * pc_check, for an emulator's or a unit's memory read:
 *   magic       0x50524d31 ("PRM1") from the first tick
 *   opens       core_text_prompt calls that answered 0; refused those -1
 *   yes, no     done calls with a text, and with 0
 *   open        1 from a shown prompt to its done
 *   keys_open   keys seen while open (all passed on to stock)
 *   draws_open  frames while open (none drawn over)
 *   slot1       core_sample_slot_name(1, ...)'s answer; name its text
 *   text        the last YES's text
 */
#include <stdint.h>
#include <std1.h>
#include "analog-rytm-mk2/prompt.h"
#include "analog-rytm-mk2/samples.h"

#define KEY_YES 0x44
#define KEY_NO 0x45

struct pc_check {
    uint32_t magic;
    uint32_t opens, refused, yes, no, open, keys_open, draws_open;
    int32_t slot1;
    char name[64];
    char text[64];
};
volatile struct pc_check pc_check;

static void cp(volatile char *to, const char *from, int max)
{
    int n = 0;
    for (; from && from[n] && n < max - 1; n++)
        to[n] = from[n];
    to[n] = 0;
}

static void pc_done(void *ctx, const char *text)
{
    (void)ctx;
    pc_check.open = 0;
    if (text) {
        pc_check.yes++;
        cp(pc_check.text, text, sizeof pc_check.text);
    } else
        pc_check.no++;
    core_redraw();
}

void pc_tick(void)
{
    if (!pc_check.magic) {
        pc_check.magic = 0x50524d31u;
        pc_check.slot1 = -9;
    }
}

int pc_key(unsigned key, unsigned flags)
{
    char n[64];
    if (pc_check.open) {
        pc_check.keys_open++;
        return 0;
    }
    if (key == KEY_NO)
        return 0;
    if (key == KEY_YES && (flags & KEY_RELEASE)) {
        pc_check.slot1 = core_sample_slot_name(1, n, sizeof n);
        cp(pc_check.name, pc_check.slot1 > 0 ? n : "", sizeof pc_check.name);
        if (core_text_prompt("FILE NAME", "SOURCE NAME", 60, pc_done, 0) == 0) {
            pc_check.opens++;
            pc_check.open = 1;
        } else
            pc_check.refused++;
    }
    return 1;
}

static void num(char *s, const char *label, uint32_t v)
{
    int i = 0, d;
    char t[12];
    while (*label)
        s[i++] = *label++;
    d = 0;
    do
        t[d++] = (char)('0' + v % 10);
    while ((v /= 10) && d < 11);
    while (d)
        s[i++] = t[--d];
    s[i] = 0;
}

void pc_draw(void *fb)
{
    char s[24];
    if (pc_check.open) {
        pc_check.draws_open++;
        return;
    }
    core_fill(fb, 0, 0, 128, 64, 0);
    core_text(fb, 0, 0, TEXT_SMALL, "PROMPT CHECK");
    num(s, "OPENS ", pc_check.opens);
    core_text(fb, 0, 10, TEXT_SMALL, s);
    num(s, "YES ", pc_check.yes);
    core_text(fb, 0, 18, TEXT_SMALL, s);
    num(s, "NO ", pc_check.no);
    core_text(fb, 64, 18, TEXT_SMALL, s);
    core_text(fb, 0, 28, TEXT_SMALL, (const char *)pc_check.text);
    num(s, "KEYS ", pc_check.keys_open);
    core_text(fb, 0, 38, TEXT_SMALL, s);
    num(s, "SLOT1 ", (uint32_t)(pc_check.slot1 + 9));
    core_text(fb, 0, 46, TEXT_SMALL, s);
    core_text(fb, 0, 54, TEXT_SMALL, (const char *)pc_check.name);
}
