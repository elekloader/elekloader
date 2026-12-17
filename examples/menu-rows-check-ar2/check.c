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
 * machine last asked for, R ev_live_rec's calls, S the last one's step.
 * K3, after the KIT menu's row 3, shows std_clip's (ev_clip's) posts: C
 * their count, L the last as kind * 10 + op (ui.h: 0 pattern, 1 track,
 * 3 page, 4 trigs; 3 undo, 4 reload, 5 save), then ev_project_slot's
 * events (S) and the last one's kind (K). P2, after the PATTERN menu's row
 * 2, shows ev_trig_vel's calls with a velocity above 0 (V) and the largest
 * velocity (X), all left as they were, ev_analog_frame's calls (F, 1024s)
 * and ev_param_block's blocks (B, 1024s, both calls counted).
 *
 * ev_ext needs the extension in the build: this mod keeps one 8-bit sound
 * field there (mr_x, never read).
 */
#include <stdint.h>

extern void core_additem(void *menu, const void *row);
extern void mr_label_k0(void), mr_label_k2(void), mr_label_t1(void), mr_label_k3(void), mr_label_p2(void);

static volatile unsigned mr_n[6], mr_why, mr_made[5], mr_kit[5], mr_mset[2], mr_mlast, mr_recs, mr_rec_step;
char mr_buf[32];

static void mr_select(void) {}
static int mr_nothing(void) { return 0; }

static const void *const mr_rows[5][4] = {
    {(const void *)mr_label_k0, (const void *)mr_select, (const void *)mr_nothing, (const void *)mr_nothing},
    {(const void *)mr_label_k2, (const void *)mr_select, (const void *)mr_nothing, (const void *)mr_nothing},
    {(const void *)mr_label_t1, (const void *)mr_select, (const void *)mr_nothing, (const void *)mr_nothing},
    {(const void *)mr_label_k3, (const void *)mr_select, (const void *)mr_nothing, (const void *)mr_nothing},
    {(const void *)mr_label_p2, (const void *)mr_select, (const void *)mr_nothing, (const void *)mr_nothing},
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
void *mr_k3(void *menu) { return make(menu, 3); }
void *mr_p2(void *menu) { return make(menu, 4); }

/* (0.36) ev_trig_vel (velocity unchanged), ev_param_block and
 * ev_analog_frame, counted */
static volatile unsigned mr_vels, mr_vel_on, mr_vel_max, mr_blocks[2], mr_frames;

int32_t mr_trig_vel(int32_t track, int32_t vel)
{
    (void)track;
    mr_vels++;
    if (vel > 0) {
        mr_vel_on++;
        if ((unsigned)vel > mr_vel_max)
            mr_vel_max = (unsigned)vel;
    }
    return vel;
}

void mr_analog_frame(uint32_t *frame)
{
    (void)frame;
    mr_frames++;
}

void mr_param_block(uint32_t pre)
{
    mr_blocks[pre != 0]++;
}

/* (0.36) std_clip, ev_clip without std1: the posts, the last two (kind, op) */
/* (0.36) ev_project_slot: the events, the last one's how */
static volatile unsigned mr_slots, mr_slot_how;

void mr_project_slot(int32_t slot, uint32_t how)
{
    (void)slot;
    mr_slots++;
    mr_slot_how = how;
}

struct mr_clip { uint8_t kind, op, track, slot, undo, spare; };
static volatile unsigned mr_clips, mr_clip_last[2];

int mr_clip(unsigned pre, const struct mr_clip *c)
{
    if (!pre) {
        mr_clips++;
        mr_clip_last[1] = mr_clip_last[0];
        mr_clip_last[0] = (unsigned)c->kind * 10 + c->op;
    }
    return 0;
}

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

int32_t mr_live_rec(int32_t track, int32_t note, int32_t vel, int32_t step)
{
    (void)track; (void)note; (void)vel;
    mr_recs++;
    mr_rec_step = (unsigned)step;
    return 0;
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
    static const char names[5][2] = {{'K', '0'}, {'K', '2'}, {'T', '1'}, {'K', '3'}, {'P', '2'}};
    char *p = mr_buf;
    if (which > 4)
        which = 4;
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
    if (which == 4) {                   /* P2: ev_trig_vel, ev_param_block, ev_analog_frame */
        p = put(p, 'V', mr_vel_on);
        p = put(p, 'X', mr_vel_max);
        p = put(p, 'F', mr_frames >> 10);
        p = put(p, 'B', (mr_blocks[0] + mr_blocks[1]) >> 11);
        *p = 0;
        return;
    }
    if (which == 3) {                   /* K3: std_clip's posts, the last two kind*10+op */
        p = put(p, 'C', mr_clips);
        p = put(p, 'L', mr_clip_last[0]);
        p = put(p, 'S', mr_slots);
        p = put(p, 'K', mr_slot_how & 255);
        *p = 0;
        return;
    }
    if (which == 2) {                   /* T1: ev_machine_set's befores, afters, last machine */
        p = put(p, 'B', mr_mset[1]);
        p = put(p, 'A', mr_mset[0]);
        p = put(p, 'N', mr_mlast);
        p = put(p, 'R', mr_recs);
        p = put(p, 'S', mr_rec_step);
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
