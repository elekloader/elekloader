/* SPDX-License-Identifier: GPL-2.0-or-later */
/* smpl-machines: SMPL machines on the Analog Rytm MKII (README.md;
 * analog-rytm-mk2/smpl.h for the mods that add them).
 *
 *   - which machine a sound runs: the field smpl_choice (0 DEFAULT, stock's
 *     sample layer; 1 + id a machine), the SRC machine's bind, the voice. The render reads
 *     it from the sound the audio side last put on each track (gate.s, at
 *     0x4011f60a: the kit's sound, or a sound lock's pool sound), and the UI
 *     from the current kit's sounds, cached each UI tick (smpl_tick);
 *   - the SMPL page: core_page_fns for stock's pages 4 and 5 (the title),
 *     core_knob_faces for records 39..46 (label, name, look, range), and
 *     core_params' text for them (the value);
 *   - the choice: a SMPL MACH row under MACHINE in the sound setup menu
 *     (core's core_sound_rows);
 *   - the render (core's ev_sample_intake, at the call of the sample layer's
 *     trig intake): the machine's engine gets the words, and a voice whose
 *     track runs a machine starts no sample and stops any it plays, unless
 *     the machine sets SMPL_STOCK_PLAY: then stock's sample layer plays as
 *     it would, unless the engine drops the block's trig (smpl_trig_drop) or
 *     joins it (smpl_trig_join: the sample plays on). */
#include <stdint.h>
#include "analog-rytm-mk2/pages.h"
#include "analog-rytm-mk2/store.h"
#include "analog-rytm-mk2/moments.h"
#include "analog-rytm-mk2/machines.h"
#include "analog-rytm-mk2/smpl.h"
#include "analog-rytm-mk2/lock.h"     /* core_param_value: knob C's own value */
#include "../core/pointers.h"

#define FIRST_REC 39                    /* the SMPL page's records: sound indices 17..24 */
#define LAST_REC 46
#define MAX_MACHINES 30                 /* the pool's ids: 0..29 (choice 1..30) */
#define CHOICE_DEFAULT 0                /* stock's sample layer */
#define CHOICE_FIRST 1
#define SOUND_SIZE 152                  /* a live sound */
#define SOUND_MACHINE 104               /* its SRC machine, a byte */
#define KIT_SOUNDS 42                   /* a live kit's first sound */
#define OWNERS ((const volatile uint8_t *)0x40291138)   /* the track each voice plays, by voice */
#define PLAYING ((const volatile int8_t *)0x8000ea00)   /* the SRC machine the audio side plays, by track */
#define WORDS(t) ((const int16_t *)(0x8000f7a8 + 0x54 * (t)))   /* a track's engine words, by sound index */
#define STOCK_PAGE_SAMPLE 4             /* the SAMPLE view's pages: 4, and 5 (the same ids) */
#define STOCK_PAGE_SAMPLE2 5
#define PLAIN_DIAL 42                   /* BR's record: a plain 0..127 dial, the look of a knob
                                         * with its own range and no look (the record under it
                                         * may draw on another range: TUN's is +-24) */

STORE_FIELD(smpl_choice);
/* (0.8) the slots' tempos: sample scope, 16 bits, stock's 1/120 BPM, 0 none.
 * "on_request": placed only in a build with a Drive Loader, or in a build or
 * +Drive set where a mod's mod.json asks for it ("storage_requests": ["smpl-machines:smpl_tempo"]); otherwise
 * the symbol is 0 and nothing may read or write it. */
STORE_FIELD(smpl_tempo);
/* the field's descriptor, through an empty asm: the compiler takes an
 * object's address as never 0 and would fold the "not placed" test away
 * (core-ar2 copies core_lfo_dst's to a variable for the same reason) */
static unsigned tempo_field(void)
{
    unsigned f = STORE(smpl_tempo);
    __asm__("" : "+r"(f));
    return f;
}
#define TEMPO_PLACED (tempo_field() != 0)
#define TEMPO_MIN 3600                  /* 30.0 BPM */
#define TEMPO_MAX 36000                 /* 300.0 BPM */
#define SLOT_FIRST 1                    /* project sample slots 1..127; element slot - 1 */
#define SLOT_LAST 127

/* knob C: SMP's word (index 19), the sample stock plays, unless the machine
 * asks for a value of its own (SMPL_OWN_C) and the companion smpl-knob-c is
 * in the build: then its knob id and lockable sound field (smpl.h), so
 * p-locks, scenes, performances, the LFO, routes and MIDI come from core
 * and the sample stays put. Without the companion the record reads zeros. */
#define KNOB_C 2
extern const struct smpl_knob_c smpl_knob_c;   /* weak: smpl-knob-c's */
#define KNOB_C_ID (smpl_knob_c.id)

static int own_c(const struct smpl_machine *m)
{
    return m && (m->flags & SMPL_OWN_C) && smpl_knob_c.id && m->knobs[KNOB_C].label;
}

extern const struct smpl_machine *const smpl_machines[];   /* zero-terminated */
extern const struct smpl_group *const smpl_groups[];       /* zero-terminated, by (order, mod id) */
extern uint32_t (*const smpl_tempo_srcs[])(int32_t slot); /* zero-terminated: mods' slot tempo lookups */
extern void (*const smpl_tempo_watch[])(int32_t slot);    /* zero-terminated (0.8): told after each tempo set */

/* the voice each track plays on: BD SD RS CP BT LT MT HT CH OH CY CB */
static const uint8_t track_voice[12] = {0, 2, 7, 7, 1, 3, 5, 5, 4, 4, 6, 6};

static volatile uint8_t track_entry[12];         /* the table index + 1 each track runs; 0 stock */
static const unsigned char *volatile applied[12]; /* the sound the audio side last put on each track */
static int n_machines = -1;                       /* -1 until the first tick */
static void build_art(void);
static struct core_knob_face faces[MAX_MACHINES][8];
static struct core_page pages[MAX_MACHINES];
static uint8_t list_order[MAX_MACHINES];          /* table indices in the list's order */
static const struct smpl_group *group_of[MAX_MACHINES];  /* each machine's winning declaration, or 0 */

static int count_machines(void)
{
    int n = 0;
    while (n < MAX_MACHINES && smpl_machines[n])
        n++;
    return n;
}

static const struct smpl_machine *bound(int machine, int bind)
{
    int i;
    for (i = 0; i < n_machines; i++)
        if (smpl_machines[i]->bind == bind && smpl_machines[i]->src == machine)
            return smpl_machines[i];
    return 0;
}

static int index_of(const struct smpl_machine *m)
{
    int i;
    for (i = 0; i < n_machines; i++)
        if (smpl_machines[i] == m)
            return i;
    return -1;
}

static int fits(const struct smpl_machine *m, int track)
{
    return m && track >= 0 && track < 12 && (m->voices >> track_voice[track] & 1);
}

static const struct smpl_machine *by_id(int id)
{
    int i;
    for (i = 0; i < n_machines; i++)
        if (smpl_machines[i]->id == id)
            return smpl_machines[i];
    return 0;
}

/* a choice the menu row and the list offer: not a SMPL_REQUIRED machine,
 * which only its SRC machine runs */
static int offered(const struct smpl_machine *m, int track)
{
    return m && m->bind != SMPL_REQUIRED && fits(m, track);
}

/* the machine sound s (a live sound item of track t) runs, or 0 for stock */
static const struct smpl_machine *machine_of(const unsigned char *s, int track)
{
    const struct smpl_machine *m;
    unsigned c;
    int src;
    if (!s || n_machines <= 0)
        return 0;
    src = (signed char)s[SOUND_MACHINE];
    if ((m = bound(src, SMPL_REQUIRED)) != 0)
        return fits(m, track) ? m : 0;
    c = core_store_get(STORE(smpl_choice), (void *)s, 0);
    m = c == CHOICE_DEFAULT ? 0 : by_id((int)c - CHOICE_FIRST);
    return fits(m, track) ? m : 0;
}

/* the track a live sound item is in the current kit, or -1 */
static int track_of(const unsigned char *s)
{
    const unsigned char *kit = core_current_kit_item();
    unsigned o;
    if (!kit || !s || s < kit + KIT_SOUNDS)
        return -1;
    o = (unsigned)(s - kit - KIT_SOUNDS);
    return o % SOUND_SIZE || o / SOUND_SIZE >= 12 ? -1 : (int)(o / SOUND_SIZE);
}

static volatile uint32_t enow_gen;

/* the current sound's machine, kept while the sound, the track and the
 * entry generation are the same (a page redraw asks it for every knob:
 * comparison F5). The generation moves at every machine choice and when
 * smpl_tick sees a track's machine change, so a change made some other way
 * shows within a tick. UI side. */
static const struct smpl_machine *current_machine(void)
{
    static const void *ks;
    static int kt = -1;
    static uint32_t kg;
    static const struct smpl_machine *km;
    const void *s = core_current_sound_item();
    int t = core_current_track();
    if (s != ks || t != kt || kg != enow_gen || !kg) {
        km = machine_of(s, t);
        ks = s;
        kt = t;
        kg = enow_gen;
    }
    return km;
}

/* exported (smpl.h): the machine a sound item runs as the UI sees it (its
 * stored choice), whatever the audio side plays yet */
const struct smpl_machine *smpl_sound_machine(const void *sound) PTR_IN_BOTH(smpl_sound_machine);
const struct smpl_machine *smpl_sound_machine(const void *sound)
{
    return sound ? machine_of((const unsigned char *)sound, track_of((const unsigned char *)sound)) : 0;
}

/* a knob whose own range differs from the record's under it: the record's
 * look draws on the record's range (TUN's +-24 stops short at 127), so
 * it takes a plain dial; one with the record's range keeps the record's look
 * (LEV's bar) */
#define RECORD_RANGE(id) ((const int32_t *)(0x401bfbc8 + 0x34 * (id) + 8))
static int misdrawn(int32_t id, const struct smpl_knob *n)
{
    const int32_t *r = RECORD_RANGE(id);
    return n->min < n->max && (n->min != r[0] || n->max != r[1]);
}

static int same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

static const char *group_name(const struct smpl_machine *m)
{
    return m->group && m->group[0] ? m->group : 0;
}

/* the lowest machine id in m's group (m's own id with none): the groups'
 * order in the list */
static int group_key(const struct smpl_machine *m)
{
    const char *g = group_name(m);
    int i, k = m->id;
    if (!g)
        return 0x7fffffff;              /* no group: after every group */
    for (i = 0; i < n_machines; i++) {
        const char *h = group_name(smpl_machines[i]);
        if (h && same(g, h) && smpl_machines[i]->id < k)
            k = smpl_machines[i]->id;
    }
    return k;
}

/* the list's order: by group key, then machine id (an insertion sort, n <= 30);
 * each machine's group declaration: the first of its name in smpl_groups,
 * which the linker sorts by order, then mod id */
static void order_machines(void)
{
    int keys[MAX_MACHINES], i, j;
    for (i = 0; i < n_machines; i++) {
        const char *g = group_name(smpl_machines[i]);
        keys[i] = group_key(smpl_machines[i]);
        group_of[i] = 0;
        for (j = 0; g && smpl_groups[j]; j++)
            if (smpl_groups[j]->name && same(g, smpl_groups[j]->name)) {
                group_of[i] = smpl_groups[j];
                break;
            }
    }
    for (i = 0; i < n_machines; i++) {
        int x = i;
        for (j = i; j > 0; j--) {
            int y = list_order[j - 1];
            if (keys[y] < keys[x] || (keys[y] == keys[x] && smpl_machines[y]->id < smpl_machines[x]->id))
                break;
            list_order[j] = (uint8_t)y;
        }
        list_order[j] = (uint8_t)x;
    }
}

/* stock's UI records (core-ar2 looks.c): 84 bytes an id. A knob's turn
 * profile is its UI record's +4, +8 and +0x10 (the profile block's
 * pointer), read by stock's turn handler 0x40039f3c through uirec(id) */
#define UIREC(id) ((const uint8_t *)(0x419a4888 + 84 * (id)))
#define UIREC_SIZE 84
#define UI_POOL 32
static uint32_t ui_pool[UI_POOL][UIREC_SIZE / 4];
static int ui_used;

/* a UI record drawn as look's and turning as turn's */
static const void *ui_made(int32_t look, int32_t turn)
{
    uint8_t *u;
    const uint8_t *t = UIREC(turn);
    int b;
    if (ui_used >= UI_POOL)
        return 0;
    u = (uint8_t *)ui_pool[ui_used++];
    for (b = 0; b < UIREC_SIZE; b++)
        u[b] = UIREC(look)[b];
    for (b = 4; b < 12; b++)            /* +4, +8 */
        u[b] = t[b];
    for (b = 0x10; b < 0x14; b++)       /* +0x10: the profile block */
        u[b] = t[b];
    return u;
}

/* a knob as stock's under it: no text, look or range of its own */
static int inherited(const struct smpl_knob *n)
{
    return n->label && !n->text && !n->look && !(n->min < n->max);
}

static void build(void)
{
    int i, k;
    n_machines = count_machines();
    order_machines();
    build_art();
    for (i = 0; i < n_machines; i++) {
        const struct smpl_machine *m = smpl_machines[i];
        pages[i].page = STOCK_PAGE_SAMPLE;
        pages[i].name = m->name;
        for (k = 0; k < 8; k++) {
            const struct smpl_knob *n = &m->knobs[k];
            struct core_knob_face *f = &faces[i][k];
            /* SMPL_STOCK_ORDER: knob C shows BR's record and knob D SMP's, as stock's page */
            int at = (m->flags & SMPL_STOCK_ORDER) && (k == KNOB_C || k == KNOB_C + 1) ? (KNOB_C + KNOB_C + 1) - k : k;
            pages[i].ids[at] = !n->label ? 0 : k == KNOB_C && own_c(m) ? KNOB_C_ID : FIRST_REC + k;  /* 0: an empty cell */
            f->label = n->label ? n->label : "";
            f->name = n->name ? n->name : f->label;
            f->look = n->look || (k == KNOB_C && own_c(m)) || !misdrawn(FIRST_REC + k, n) ? n->look : PLAIN_DIAL;
            f->ui = 0;
            f->min = n->min;
            f->max = n->max;
            f->def = n->def;
            /* TUN with nothing of its own draws as stock's: the record's
             * own look on the stored 40..88, short of both ends with a
             * dotted needle at 0, as stock's SMPL TUN (GS31 emulator check) */
            if (k == KNOB_C && own_c(m))
                continue;
            {
                int32_t turn = m->turn && m->turn[k] ? m->turn[k] : FIRST_REC + k;
                int32_t look = f->look ? f->look : FIRST_REC + k;
                if (look != turn)       /* drawn as another id: turns as its own record (or turn's) */
                    f->ui = ui_made(look, turn);
            }
        }
    }
}

/* the tracks smpl_gate looks at (comparison G1): ui_tracks the tracks
 * whose kit sound is a SMPL machine's (smpl_tick, the UI side), gate_tracks
 * those the audio side hasn't yet found on a stock machine (set by
 * smpl_apply, all of them at a new generation; smpl_gate clears a track's
 * once its entry is 0). Each written by one side only. */
static volatile uint16_t ui_tracks;
static uint16_t gate_tracks = 0xfff;
static uint32_t gate_gen;
/* the voices smpl_gate found with nothing to do (a stock machine's, or a
 * stock-play voice gone idle), passed over with one test until their trig
 * arrives or what the gate looks at moves (comparison H1); audio side only */
static uint8_t parked;
static uint16_t parked_look;
static volatile uint32_t wake_n;        /* smpl_wake's count (UI side) */
static uint32_t wake_seen;

static uint8_t timed;                   /* quiet voices with a block to wake at */
static uint32_t wake_blk[8];
static uint32_t gate_blocks;            /* smpl_gate's calls: the audio blocks */

void smpl_quiet(int32_t voice, int32_t blocks)
{
    if ((uint32_t)voice < 8) {
        parked |= 1u << voice;
        if (blocks > 0) {
            timed |= 1u << voice;
            wake_blk[voice] = gate_blocks + (uint32_t)blocks + 1;
        } else {
            timed &= ~(1u << voice);
        }
    }
}

/* exported (smpl.h, 0.8): 1 when this build keeps slot tempos (smpl_tempo
 * placed: a mod asked for it), else 0 */
int smpl_tempo_kept(void)
{
    return TEMPO_PLACED;
}

static int slot_ok(int32_t slot)
{
    return slot >= SLOT_FIRST && slot <= SLOT_LAST;
}

/* exported (smpl.h): a project sample slot's tempo in stock's 1/120 BPM
 * (14400 is 120.0): the one kept in smpl_tempo (0.8) when it is placed and
 * the slot has one; else from the lookups mods add to smpl_tempo_srcs: the
 * first that knows one, in the table's order; 0 when none does.
 * smpl-machines works out nothing itself. */
uint32_t smpl_slot_tempo(int32_t slot)
{
    uint32_t (*const *f)(int32_t) = smpl_tempo_srcs;
    uint32_t t;
    if (TEMPO_PLACED && slot_ok(slot)
        && (t = core_store_get_at(tempo_field(), 0, 0, (unsigned)(slot - 1))) != 0)
        return t;
    for (; *f; f++)
        if ((t = (*f)(slot)) != 0)
            return t;
    return 0;
}

/* exported (smpl.h, 0.8): keep tempo (3600..36000, or 0 to clear) for
 * slot (1..127), then tell smpl_tempo_watch. 0 done; -1 not kept (field not
 * placed, the project's mod data guarded) or out of range. Writes only: the
 * caller marks the project edited (core_project_edited) if it wants to. UI
 * task only. */
int smpl_slot_tempo_set(int32_t slot, uint32_t tempo)
{
    void (*const *w)(int32_t) = smpl_tempo_watch;
    if (!TEMPO_PLACED || !slot_ok(slot) || core_store_guarded()
        || (tempo != 0 && (tempo < TEMPO_MIN || tempo > TEMPO_MAX)))
        return -1;
    core_store_set_at(tempo_field(), 0, 0, (unsigned)(slot - 1), tempo);
    for (; *w; w++)
        (*w)(slot);
    return 0;
}

uint32_t smpl_blocks(void)
{
    return gate_blocks;
}

static uint8_t gate_trigs;              /* the voices that trig in smpl_gate's block */

uint32_t smpl_block_trigs(void)
{
    return gate_trigs;
}

void smpl_wake(void)
{
    wake_n++;
}

/* ev_tick: the pages and faces once, and the
 * track cache the render reads */
static void enow_bump(void);
static const uint8_t *ui_ctrl;          /* the view controller, from ev_tick (smpl_key) */
#define LIST_AFTER_TICKS 15             /* about 0.5 s for stock's page change */
static int list_after;                  /* TRK + SMPL off the SMPL page: ticks left to open the list */
static int trk_down;
#define LIST_SETTLE_TICKS 4             /* ticks the page is shown before the list opens */
static int list_settle;
static int smpl_page_shown(void);
static void list_open(void);

void smpl_tick(void *ctrl)
{
    const unsigned char *kit;
    int t;
    ui_ctrl = (const uint8_t *)ctrl;
    if (list_after && n_machines > 0) {
        if (smpl_page_shown() && ++list_settle >= LIST_SETTLE_TICKS) {
            list_after = 0;             /* opened at once, stock's page change closes it again */
            list_open();
        } else if (!trk_down) {
            list_after--;               /* stock may change the page on TRK's release */
        }
    }
    if (n_machines < 0) {
        build();
    }
    kit = core_current_kit_item();
    {
        int moved = 0;
        unsigned ui = 0;
        for (t = 0; t < 12; t++) {
            const struct smpl_machine *m = kit ? machine_of(kit + KIT_SOUNDS + SOUND_SIZE * t, t) : 0;
            uint8_t e = (uint8_t)(index_of(m) + 1);
            moved |= e != track_entry[t];
            track_entry[t] = e;
            if (e)
                ui |= 1u << t;
        }
        ui_tracks = (uint16_t)ui;
        if (moved)
            enow_bump();                /* only a change: the audio side's entries stay kept */
    }
}

/* gate.s, at the entry of the audio side's routine that puts a sound on a
 * track (0x4011f60a: a kit's sound, or a sound lock's pool sound) */
static void enow_drop(int32_t track);

void smpl_apply(const unsigned char *sound, int32_t track)
{
    if ((uint32_t)track < 12) {
        applied[track] = sound;
        enow_drop(track);
        gate_tracks |= 1u << track;
        parked = 0;
    }
}

/* the machine track t plays now: the sound the audio side put on it, while
 * that sound's SRC machine is the one playing (stock refuses one that doesn't
 * fit the track), else the current kit's */
static int enow_kept(unsigned t, const unsigned char *s, int8_t src);

static int entry_now(unsigned t)
{
    const unsigned char *s = applied[t];
    int e;
    if (s && n_machines > 0 && (signed char)s[SOUND_MACHINE] == PLAYING[t]) {
        if ((e = enow_kept(t, s, (int8_t)PLAYING[t])) >= 0)
            return e;                   /* the audio side's kept entry, still current */
        return index_of(machine_of(s, (int)t)) + 1;
    }
    return track_entry[t];
}

/* entry_now for the audio side's every block (smpl_gate): kept per track
 * while the sound put on it, the SRC machine playing and the generation
 * are the same, so machine_of's store reads run once a UI tick at most, not
 * for every voice every block. The generation moves at every UI tick
 * (smpl_tick) and at every machine choice the UI makes; smpl_apply (the
 * audio side putting a sound on the track) drops the track's. Written by
 * the audio side only. */
static volatile uint32_t enow_gen = 1;     /* declared above, for current_machine */
static struct {
    const unsigned char *s;
    uint32_t gen;
    int8_t src;
    uint8_t entry;
    uint8_t sp;                         /* the entry's machine plays through stock (SMPL_STOCK_PLAY) */
} enow[12];

/* the kept entry for s and src, -1 none (read by the UI side too: a
 * stale read only means a lookup) */
static int enow_kept(unsigned t, const unsigned char *s, int8_t src)
{
    if (enow[t].gen == enow_gen && enow[t].s == s && enow[t].src == src)
        return enow[t].entry;
    return -1;
}

/* inlined: the trig path calls it once a voice (comparison, GS118 rerun) */
static inline __attribute__((always_inline)) int entry_now_block(unsigned t)
{
    const unsigned char *s = applied[t];
    int8_t src;
    int e;
    if (!s || n_machines <= 0 || (signed char)s[SOUND_MACHINE] != (src = PLAYING[t]))
        return track_entry[t];
    if (enow[t].gen == enow_gen && enow[t].s == s && enow[t].src == src)
        return enow[t].entry;
    e = index_of(machine_of(s, (int)t)) + 1;
    enow[t].gen = 0;                    /* the fields first, the generation last */
    enow[t].s = s;
    enow[t].src = src;
    enow[t].entry = (uint8_t)e;
    enow[t].sp = e > 0 && e <= n_machines && (smpl_machines[e - 1]->flags & SMPL_STOCK_PLAY) != 0;
    enow[t].gen = enow_gen;
    return e;
}

static void enow_drop(int32_t track)
{
    enow[track].gen = 0;                /* the audio side, as smpl_gate */
}

/* the UI side: every kept entry is worked out again at its next block */
static void enow_bump(void)
{
    uint32_t g = enow_gen + 1;
    enow_gen = g ? g : 1;
}

const struct smpl_machine *smpl_track_machine(int32_t track) PTR_IN_BOTH(smpl_track_machine);
const struct smpl_machine *smpl_track_machine(int32_t track)
{
    int e = (uint32_t)track < 12 ? entry_now((unsigned)track) : 0;
    return e > 0 && e <= n_machines ? smpl_machines[e - 1] : 0;
}

/* (0.5) the sound track t plays now, as smpl_track_machine sees it:
 * the one the audio side put on it while its SRC machine is the one
 * playing, else the current kit's; 0 none */
const unsigned char *smpl_track_sound(int32_t track) PTR_IN_BOTH(smpl_track_sound);
const unsigned char *smpl_track_sound(int32_t track)
{
    const unsigned char *s, *kit;
    if ((uint32_t)track >= 12)
        return 0;
    s = applied[track];
    if (s && n_machines > 0 && (signed char)s[SOUND_MACHINE] == PLAYING[track])
        return s;
    kit = core_current_kit_item();
    return kit ? kit + KIT_SOUNDS + SOUND_SIZE * track : 0;
}

/* the voices whose trig a stock-play machine's engine dropped this block
 * (smpl_trig_drop); only smpl_gate's loop reads and clears it */
static uint32_t trig_drop;

void smpl_trig_drop(int32_t voice)
{
    if ((uint32_t)voice < 8)
        trig_drop |= 1u << voice;
}

/* the voices whose sample a stock-play machine's engine starts again this
 * block (smpl_sample_restart) */
static uint32_t restart;

void smpl_sample_restart(int32_t voice)
{
    if ((uint32_t)voice < 8)
        restart |= 1u << voice;
}

/* the voices whose trig a stock-play machine's engine joins this block
 * (smpl_trig_join): the sample plays on, no restart */
static uint32_t join;

void smpl_trig_join(int32_t voice)
{
    if ((uint32_t)voice < 8)
        join |= 1u << voice;
}

/* a knob's word without stock's smoother's lag (smpl_machine.unsmoothed;
 * CC-stepping findings, decided 2026-12-06): stock moves each parameter
 * word 3% a block towards its target (0x40120d08), then adds slide, scene,
 * routes, performance and the LFO into the engine word in place. The
 * target plus what was added after the smoother: T + (E - s), s the
 * smoother's own rounded output. Under an active scene that holds the
 * parameter the engine word alone (stock ignores the CC there). */
#define P_TARGET(n) (*(const volatile int16_t *)(0x8000e57c + 2 * (n)))
#define P_STATE(n) (*(const volatile int32_t *)(0x8000ee84 + 4 * (n)))
#define SCENE_ON (*(const volatile uint32_t *)0x8000fce8)
#define SCENE_PARAMS ((const volatile int16_t *)0x8000ecac)   /* 48 parameter numbers */

/* inlined in the gate's trig words (trig path R5); pt and ps the track's
 * knob A target and state (R8c: the row worked out once a voice), n0 its
 * parameter number */
static inline __attribute__((always_inline)) int16_t unsmoothed_row(const volatile int16_t *sw,
        const volatile int16_t *pt, const volatile int32_t *ps, int n0, int k, uint32_t scene)
{
    int i;
    int32_t e = sw[k], v, s;
    if (scene)
        for (i = 0; i < 48; i++)
            if (SCENE_PARAMS[i] == n0 + k)
                return (int16_t)e;
    s = (int16_t)((ps[k] + 0x8000) >> 16);
    v = pt[k];
    if (v == s)                         /* settled: the word itself (R5) */
        return (int16_t)(e < 0 ? 0 : e);
    v += e - s;
    return (int16_t)(v < 0 ? 0 : v > 0x7fff ? 0x7fff : v);
}

#define ROW_N(t) (26 + 42 * (int)(t) + 17)  /* knob A's parameter number */

static inline __attribute__((always_inline)) int16_t unsmoothed_in(unsigned t, int k, uint32_t scene)
{
    int n0 = ROW_N(t);
    return unsmoothed_row(WORDS(t) + 17, &P_TARGET(n0), &P_STATE(n0), n0, k, scene);
}

static int16_t unsmoothed(unsigned t, int k)
{
    return unsmoothed_in(t, k, SCENE_ON);
}

/* knob k's word for the engine of machine m on track t, as a trig block
 * gives it */
static int16_t engine_word(const struct smpl_machine *m, unsigned t, int k)
{
    int c;
    if (k == KNOB_C && own_c(m) && (c = core_param_value((int)t, smpl_knob_c.field)) != CORE_PARAM_NONE)
        return (int16_t)c;
    return m->unsmoothed & (1u << k) ? unsmoothed(t, k) : WORDS(t)[17 + k];
}

/* exported (smpl.h): the same for track's machine now, mid-note */
int16_t smpl_engine_word(int32_t track, int32_t k)
{
    int e;
    if ((uint32_t)track >= 12 || (uint32_t)k >= 8)
        return 0;
    e = entry_now_block((unsigned)track);
    if (e <= 0 || e > n_machines)
        return WORDS(track)[17 + k];
    return engine_word(smpl_machines[e - 1], (unsigned)track, (int)k);
}

/* ev_sample_intake (core-ar2 0.23), at the render's call of the sample
 * layer's trig intake: masks[0] the voices that start a sample this block,
 * masks[1] those that stop */
/* blocks a stock-play voice's engine is still called after a trig whatever
 * the voice reads (a restart's ramp reads as not playing; an engine's late
 * work runs a few blocks on): ~21 ms */
#define IDLE_HOLD 32
static uint8_t idle_hold[8];

#define VPLAYING(v) (*(const volatile uint8_t *)(0x80005b30 + 0x5c * (v) + 0x28))   /* core's V_PLAYING */

void smpl_gate(uint32_t *masks)
{
    int v;
    unsigned look, work;
    trig_drop = 0;
    restart = 0;
    join = 0;
    gate_blocks++;
    gate_trigs = (uint8_t)masks[0];
    if (timed) {                        /* a timed quiet's block come: called again */
        for (v = 0; v < 8; v++)
            if ((timed & (1u << v)) && gate_blocks == wake_blk[v]) {
                timed &= ~(1u << v);
                parked &= ~(1u << v);
            }
    }
    if (gate_gen != enow_gen) {         /* a machine choice moved: every track again */
        gate_gen = enow_gen;
        gate_tracks = 0xfff;
        parked = 0;
    }
    if (wake_n != wake_seen) {          /* smpl_wake: quiet voices again */
        wake_seen = wake_n;
        parked = 0;
    }
    look = gate_tracks | ui_tracks;
    if (look != parked_look) {
        parked_look = (uint16_t)look;
        parked = 0;
    }
    parked &= (uint8_t)~masks[0];       /* a trig wakes its voice */
    timed &= parked;
    if (!look || parked == 0xff)
        return;                         /* nothing to do (comparison G1, H1) */
    work = ~parked & 0xffu;
    while (work) {                      /* only the voices not parked (trig path R6) */
        unsigned t;
        int trig, e, valid;
        uint32_t fl, rd, um;
        const struct smpl_machine *m;
        const unsigned char *s;
        int8_t src;
        v = 31 - __builtin_clz(work & -work);
        work &= work - 1;
        trig = (int)(masks[0] >> v & 1);
        t = OWNERS[v];
        if (t >= 12 || !(look & (1u << t))) {
            parked |= 1u << v;
            continue;
        }
        /* the kept entry, checked once for both the idle test and the
         * engine (trig path R6): the sound put on the track, its SRC
         * machine playing and the generation unchanged */
        s = applied[t];
        src = (int8_t)PLAYING[t];
        valid = s && enow[t].gen == enow_gen && enow[t].s == s && enow[t].src == src &&
                (signed char)s[SOUND_MACHINE] == src;
        /* a stock-play voice with no trig that has stopped (or never
         * played; a muted track's) costs nothing: no engine, no words
         * (batch 03 item 2, decided 2026-12-12); a stock machine's voice
         * the same way */
        if (trig) {
            idle_hold[v] = IDLE_HOLD;
        } else if (valid) {
            if (!enow[t].entry) {
                gate_tracks &= ~(1u << t);
                parked |= 1u << v;
                continue;               /* a stock machine: nothing to do */
            }
            if (enow[t].sp) {
                if (idle_hold[v]) {
                    idle_hold[v]--;
                } else if (!VPLAYING(v)) {
                    parked |= 1u << v;
                    continue;
                }
            }
        } else if (idle_hold[v]) {
            idle_hold[v]--;
        }
        e = valid && n_machines > 0 ? enow[t].entry : entry_now_block(t);
        m = e > 0 && e <= n_machines ? smpl_machines[e - 1] : 0;
        if (!m) {
            gate_tracks &= ~(1u << t);
            parked |= 1u << v;
            continue;
        }
        fl = m->flags;
        if (m->engine) {
            if ((fl & SMPL_TRIG_WORDS) && !trig) {
                m->engine(v, (int32_t)t, WORDS(t) + 17, 0);    /* stock's words as they stand */
            } else {
                int16_t w[8] = {0, 0, 0, 0, 0, 0, 0, 0};
                int c;
                const volatile int16_t *sw = WORDS(t) + 17;
                int n0 = ROW_N(t);
                const volatile int16_t *pt = &P_TARGET(n0);     /* the rows once (R8c) */
                const volatile int32_t *ps = &P_STATE(n0);
                uint32_t scene = SCENE_ON;
                rd = m->reads ? m->reads : 0xff;
                um = m->unsmoothed;
                /* only the words the engine reads (comparison H2), each
                 * knob's its own unrolled step: constant offsets, no loop
                 * (trig path R7) */
#define WORD_K(k) \
                if (rd & (1u << (k))) \
                    w[k] = um & (1u << (k)) ? unsmoothed_row(sw, pt, ps, n0, (k), scene) : sw[k];
                WORD_K(0) WORD_K(1) WORD_K(2) WORD_K(3) WORD_K(4) WORD_K(5) WORD_K(6) WORD_K(7)
#undef WORD_K
                if (own_c(m) && (c = core_param_value((int)t, smpl_knob_c.field)) != CORE_PARAM_NONE)
                    w[KNOB_C] = (int16_t)c;
                m->engine(v, (int32_t)t, w, (int32_t)trig);
            }
        }
        if ((fl & SMPL_STOCK_PLAY) && !(trig_drop & (1u << v))) {
            if (restart & (1u << v))
                masks[0] |= 1u << v;    /* the sample layer starts again from the span */
            else if (join & (1u << v))
                masks[0] &= ~(1u << v); /* the sample plays on: no fade, no restart */
            continue;                   /* stock's sample layer plays, steered by the engine */
        }
        masks[0] &= ~(1u << v);
        masks[1] |= 1u << v;
    }
}


/* ---- the SMPL page ------------------------------------------------------ */

static const struct core_page *smpl_info(int32_t page)
{
    const struct smpl_machine *m = current_machine();
    int i = index_of(m);
    (void)page;
    return i < 0 ? 0 : &pages[i];
}

const struct core_page_fn smpl_page_fn4 = {STOCK_PAGE_SAMPLE, smpl_info};
const struct core_page_fn smpl_page_fn5 = {STOCK_PAGE_SAMPLE2, smpl_info};

/* the SAMPLE view's page 2 (core_view_pages, a stock page's shown): stock's,
 * or a machine that keeps stock's waveform (SMPL_WAVEFORM) */
static int32_t smpl_page2_shown(void *view)
{
    const struct smpl_machine *m = current_machine();
    (void)view;
    return !m || (m->flags & SMPL_WAVEFORM);
}

const struct core_view_page smpl_view_page2 = {CORE_VIEW_SAMPLE, STOCK_PAGE_SAMPLE2, smpl_page2_shown};

/* the sound list_revert writes, while it does: core asks a face's range
 * with no sound, meaning the current track's, and that may be another by
 * then. 0 otherwise. UI side */
static void *face_sound;

/* also smpl-knob-c's, for its knob id: the face of the machine's knob C */
const struct core_knob_face *smpl_face(int32_t id, void *sound)
{
    const struct smpl_machine *m;
    int i, own = id && id == KNOB_C_ID;
    if (own)
        id = FIRST_REC + KNOB_C;
    else if (id < FIRST_REC || id > LAST_REC)
        return 0;
    if (!sound)
        sound = face_sound;
    m = sound ? machine_of(sound, track_of(sound)) : current_machine();
    if (own && !own_c(m))
        return 0;
    i = index_of(m);
    if (i < 0)
        return 0;
    if (m->range) {                     /* (0.5) the machine's range for this sound */
        static struct core_knob_face ranged;
        int32_t lo, hi;
        const void *s = sound ? sound : core_current_sound_item();
        if (s && m->range(id - FIRST_REC, s, &lo, &hi) && lo < hi) {
            ranged = faces[i][id - FIRST_REC];
            ranged.min = lo;
            ranged.max = hi;
            if (ranged.def < lo || ranged.def > hi)
                ranged.def = ranged.def < lo ? lo : hi;
            return &ranged;
        }
    }
    return &faces[i][id - FIRST_REC];
}

const struct core_knob_faces smpl_faces = {FIRST_REC, LAST_REC, smpl_face};

static int put_num(char *buf, int32_t v)
{
    char tmp[8];
    int n = 0, i = 0;
    if (v < 0) {
        buf[n++] = '-';
        v = -v;
    }
    do {
        tmp[i++] = '0' + v % 10;
        v /= 10;
    } while (v && i < 7);
    while (i)
        buf[n++] = tmp[--i];
    buf[n] = 0;
    return n;
}

/* also smpl-knob-c's, for its knob id */
int smpl_text(struct core_text *t)
{
    const struct smpl_machine *m;
    const struct smpl_knob *k;
    int n = t->id && t->id == KNOB_C_ID ? KNOB_C : t->id - FIRST_REC;
    if (n < 0 || n > 7 || !(m = current_machine()))
        return CORE_TEXT_PASS;
    k = &m->knobs[n];
    if (!k->label)
        t->buf[0] = 0;
    else if (inherited(k) && t->id != KNOB_C_ID)
        return CORE_TEXT_PASS;          /* stock's text (TUN +-24, FIN -64..+63) */
    else if (k->text)
        k->text(t->buf, t->value);
    else
        put_num(t->buf, t->value >> 8);
    return CORE_TEXT_DONE;
}

/* a turn of a knob whose stored value lies outside the machine's range for
 * the sound (smpl.h, range): the value snaps to the nearer end and the turn
 * stops there. Stock's turn clamps only a value turned past the end it moves
 * towards, so a stored +12 in -8..+8 turned down moved on from +12 (GS31
 * emulator check). In range, the turn is stock's. */
#define SOUND_WORD_AT(s, i) (*(const int16_t *)((const unsigned char *)(s) + 0x14 + 2 * (i)))
static int snap_delta(void *view, int32_t id, int32_t delta, int32_t func)
{
    const struct smpl_machine *m;
    unsigned char *s = core_current_sound_item();
    int t = core_current_track(), k = id - FIRST_REC;
    int32_t lo, hi, v;
    (void)view;
    (void)delta;
    (void)func;
    if (id < FIRST_REC || id > LAST_REC || !s || t < 0 || t >= 12)
        return 0;
    m = machine_of(s, t);
    if (!m || !m->range || !m->range(k, s, &lo, &hi) || lo >= hi)
        return 0;
    v = SOUND_WORD_AT(s, 17 + k);
    if (v >= lo && v <= hi)
        return 0;
    core_param_set(t, 17 + k, v < lo ? lo : hi, 0);
    return 1;
}

const struct core_param smpl_params = {FIRST_REC, LAST_REC, 0, snap_delta, smpl_text};

/* knob C's own value (smpl-knob-c's core_params entry): the current
 * sound's field, in the machine's range */
static int c_range(int32_t *lo, int32_t *hi)
{
    const struct smpl_machine *m = current_machine();
    const struct smpl_knob *n = m ? &m->knobs[KNOB_C] : 0;
    *lo = 0;
    *hi = 127;
    if (!own_c(m))
        return 0;
    if (n->min < n->max) {
        *lo = n->min >> 8 < 0 ? 0 : n->min >> 8;
        *hi = n->max >> 8 > 127 ? 127 : n->max >> 8;
    }
    return 1;
}

int smpl_c_get(int32_t id, int32_t *value)
{
    unsigned char *s = core_current_sound_item();
    int32_t lo, hi;
    if (!id || id != KNOB_C_ID || !s || !c_range(&lo, &hi))
        return 0;
    *value = (int32_t)core_store_get(smpl_knob_c.field, s, 0) << 8;
    return 1;
}

int smpl_c_delta(void *view, int32_t id, int32_t delta, int32_t func)
{
    unsigned char *s = core_current_sound_item();
    int32_t lo, hi, v;
    (void)view;
    (void)func;
    if (!id || id != KNOB_C_ID || !s || !c_range(&lo, &hi))
        return 0;
    v = (int32_t)core_store_get(smpl_knob_c.field, s, 0) +
        (delta > 0 ? (delta + 255) / 256 : -((255 - delta) / 256));
    core_store_set(smpl_knob_c.field, s, 0, (unsigned)(v < lo ? lo : v > hi ? hi : v));
    return 1;
}

/* ---- the choice: DEFAULT, then the machines the voice may run --------- */

/* the choice at place p of the list's order (0 DEFAULT, then list_order) */
static unsigned choice_at(int p)
{
    return p == 0 ? CHOICE_DEFAULT : CHOICE_FIRST + (unsigned)smpl_machines[list_order[p - 1]]->id;
}

static int offered_at(int p, int track)
{
    return p == 0 || offered(smpl_machines[list_order[p - 1]], track);
}

/* the next choice from c by dir (+1 / -1), in the list's order, the track
 * may take, or c; a choice not in the list steps from DEFAULT */
static unsigned step_choice(unsigned c, int dir, int track)
{
    int p, at = 0;
    for (p = 1; p <= n_machines; p++)
        if (choice_at(p) == c)
            at = p;
    for (p = at + dir; p >= 0 && p <= n_machines; p += dir)
        if (offered_at(p, track))
            return choice_at(p);
    return c;
}

/* what the sound setup menu shows for the current sound */
static const char *choice_name(void)
{
    unsigned char *s = core_current_sound_item();
    const struct smpl_machine *m;
    unsigned c;
    if (!s)
        return "";
    if ((m = bound((signed char)s[SOUND_MACHINE], SMPL_REQUIRED)) != 0)
        return m->name;
    c = core_store_get(STORE(smpl_choice), s, 0);
    if (c == CHOICE_DEFAULT)
        return "DEFAULT";
    m = by_id((int)c - CHOICE_FIRST);
    return m ? m->name : "----";
}

/* a live sound's stored word for sound index i (the parameter model's read,
 * 0x400a8e66) */
#define SOUND_WORD(s, i) (*(const int16_t *)((const unsigned char *)(s) + 0x14 + 2 * (i)))
#define FIRST_INDEX 17                  /* knob A's sound index */

/* sets the current sound's choice to c on track t; when that changes the
 * machine the sound runs to machine m, m's knob defaults are written as a
 * knob turn writes them (a knob with its own range: min < max) */
/* stock's SMPL page records, 39..46: +0x04 the sound index, +0x10 the
 * default (8.8; on 1.74 TUN 64, FIN 64, SMP 0, BR 0, STA 0, END 120, LOP 0,
 * LEV 100) */
#define STOCK_RECORD(k) ((const int32_t *)(0x401bfbc8 + 0x34 * (FIRST_REC + (k))))
#define SMP_INDEX 19                    /* the sample slot: a move keeps it */

/* the default a move to m writes into knob k, or 0 for none: a machine's
 * knob with its own range, or stock's record (m 0) */
static int knob_default(const struct smpl_machine *m, int k, int32_t *def)
{
    if (FIRST_INDEX + k == SMP_INDEX)
        return 0;
    if (m) {
        const struct smpl_knob *n = &m->knobs[k];
        if (!n->label || n->min >= n->max)
            return 0;
        *def = n->def;
        return 1;
    }
    if (STOCK_RECORD(k)[1] != FIRST_INDEX + k)
        return 0;
    *def = STOCK_RECORD(k)[4];
    return 1;
}

/* sound s of track t now runs after: its defaults into the knobs */
static void write_defaults(unsigned char *s, int t, const struct smpl_machine *after)
{
    int32_t def;
    int k;
    for (k = 0; k < 8; k++)
        if (knob_default(after, k, &def))
            core_param_set(t, FIRST_INDEX + k, def, 0);
    if (own_c(after) && after->knobs[KNOB_C].min < after->knobs[KNOB_C].max) {
        def = after->knobs[KNOB_C].def >> 8;
        core_store_set(smpl_knob_c.field, s, 0, (unsigned)(def < 0 ? 0 : def > 127 ? 127 : def));
    }
}

static void choice_set(unsigned char *s, int t, unsigned c)
{
    const struct smpl_machine *before = machine_of(s, t), *after;
    core_store_set(STORE(smpl_choice), s, 0, c);
    enow_bump();
    after = machine_of(s, t);
    if (after != before)
        write_defaults(s, t, after);
}

/* exported (smpl.h): the current sound (track t's) runs m from now, as a
 * pick in the SMPL MACH row does, m's knob defaults included when the
 * machine changes; 0, or -1 when t is not the current track or m is not
 * offered there */
int32_t smpl_choose(int32_t track, const struct smpl_machine *m)
{
    unsigned char *s = core_current_sound_item();
    int t = core_current_track();
    if (!s || track != t || t < 0 || t >= 12 || !offered(m, t))
        return -1;
    if (machine_of(s, t) != m)
        choice_set(s, t, CHOICE_FIRST + (unsigned)m->id);
    return 0;
}

/* Around stock's SRC machine setter 0x400bd1ba (sound, machine,
 * track, flag), whose callers are the SRC machine's stepper, its list, MIDI
 * CC 15 and NRPN, a page's paste and clear, and Overbridge. sound is an
 * object whose vtable +0x28 answers the live sound item (stock writes the
 * machine byte at its +0x68). Before: the SMPL machine the sound runs (its
 * index + 1, 0 stock; -1 none); after: if the SRC machine's change changed
 * it, the new one's defaults, as a choice in the row writes them. */
#define SOUND_ITEM(o) (((uint32_t (*)(void *))(*(void ***)(o))[0x28 / 4])(o))

int32_t smpl_src_before(void *sound, int32_t track)
{
    unsigned char *s;
    if (!sound || (uint32_t)track >= 12 || n_machines <= 0)
        return -1;
    s = (unsigned char *)SOUND_ITEM(sound);
    return s ? index_of(machine_of(s, (int)track)) + 1 : -1;
}

void smpl_src_after(void *sound, int32_t track, int32_t before)
{
    unsigned char *s;
    const struct smpl_machine *after;
    if (before < 0 || !sound || (uint32_t)track >= 12)
        return;
    s = (unsigned char *)SOUND_ITEM(sound);
    if (!s)
        return;
    enow_bump();
    after = machine_of(s, (int)track);
    if (index_of(after) + 1 != before)
        write_defaults(s, (int)track, after);
}

/* (0.7) core-ar2 0.37's ev_machine_set, around stock's SRC machine setter
 * (0x400bd1ba): the SMPL machine the sound ran before, then its defaults
 * written if the setter changed it. */
static int32_t src_before = -1;

void smpl_machine_set(uint32_t pre, void *sound, int32_t machine, int32_t track)
{
    (void)machine;
    if (pre)
        src_before = smpl_src_before(sound, track);
    else {
        smpl_src_after(sound, track, src_before);
        src_before = -1;
    }
}

static void choice_turn(int delta)
{
    unsigned char *s = core_current_sound_item();
    int t = core_current_track();
    unsigned c;
    if (!s || t < 0 || t >= 12 || !delta || n_machines <= 0)
        return;
    if (bound((signed char)s[SOUND_MACHINE], SMPL_REQUIRED))
        return;                                 /* the SRC machine holds it */
    c = core_store_get(STORE(smpl_choice), s, 0);
    choice_set(s, t, step_choice(c, delta > 0 ? 1 : -1, t));
}

/* ---- the sound setup menu's row (gate.s) -------------------------------- */

/* stock's menu row (0x54 bytes, built by 0x40072fbc) takes four functors,
 * each {storage[2], manager, invoker}: its label, a press, its value's
 * drawing and a turn. The managers are stock's own for the MACHINE row's
 * functors, which hold nothing. */
struct functor {
    void *data[2];
    void *manager;
    void *invoker;
};

/* operator new; stock returns its pointer in %d0, where our compiler reads a
 * pointer from %a0, so it is declared as returning an integer */
#define NEW ((uint32_t (*)(uint32_t))0x400827c4)
#define ROW_INIT ((void (*)(void *, struct functor *, struct functor *, struct functor *, \
                            struct functor *, int32_t, int32_t))0x40072fbc)
#define DRAW_TEXT ((void (*)(void *, const void *, int32_t, int32_t, int32_t, int32_t, int32_t, \
                             const char *, ...))0x4007154c)
#define MENU_FONT ((const void *)0x4027aa28)
#define FMT_S ((const char *)0x402413d4)                             /* "%s" */

extern char smpl_row_label_s[];                                     /* gate.s */
const char smpl_row_text[] = "SMPL MACH";     /* the row's label: short, so a name up to about 10 letters fits beside it */

static void row_draw(void *f, void *row, void *ctx, int32_t x, int32_t y)
{
    (void)f;
    (void)row;
    DRAW_TEXT(ctx, MENU_FONT, x + 0x13, y + 2, 2, 0, 0, FMT_S, choice_name());
}

/* the menu redraws itself after a cursor move (0x40078580 on the view's
 * widget at +0x38) but not after a turn: stock's own rows are redrawn by the
 * sound's change notice. Ours is redrawn here, while the view that holds it
 * is the one it was added to. */
#define INVALIDATE ((void (*)(void *))0x40078580)
static void *menu_view, *menu_row;

static void row_turn(void *f, void *row, int32_t delta)
{
    (void)f;
    choice_turn(delta);
    if (row && row == menu_row && menu_view)
        INVALIDATE((char *)menu_view + 0x38);
}

/* core's core_sound_rows entry, as the sound setup menu (view) is built,
 * after its MACHINE row: the row to add, or 0 */
void *smpl_menu_row(void *view)
{
    struct functor label = {{0, 0}, (void *)0x400ee470, smpl_row_label_s};
    struct functor press = {{0, 0}, 0, 0};
    struct functor draw = {{0, 0}, (void *)0x400ee4c2, (void *)row_draw};
    struct functor turn = {{0, 0}, (void *)0x400ee514, (void *)row_turn};
    uint32_t row;
    if (count_machines() <= 0 || !(row = NEW(0x54)))      /* the menu is built at boot, before a tick */
        return 0;
    ROW_INIT((void *)row, &label, &press, &draw, &turn, -1, 8);
    menu_view = view;
    menu_row = (void *)row;
    return (void *)row;
}

/* ---- the machine list: TRK + SMPL ---------------------------------------
 * Stock's MachineListView (the SRC page's list), built as the SRC page
 * builds it (0x400d3f1c), with its rows replaced by the choices this track
 * offers: DEFAULT, then the machines that fit it in the list's order (by
 * group, then id; order_machines), with a divider row (id -1, as stock's)
 * at each change of run; each row's id maps to its choice (row_ids). UP/DOWN step the choice (the view's step callback, as stock's
 * steps the SRC machine), YES keeps it, NO puts the first one back (the
 * view's revert callback), and stock's own listeners close it when the
 * track changes. */
#define LIST_CTOR ((void (*)(void *, int32_t, int32_t, uint32_t, uint32_t, uint32_t, uint32_t, \
                             int32_t, int32_t, int32_t))0x400def76)
#define LIST_SIZE 0x1e8
#define LIST_CTRL_VT 0x401e38d8         /* its shared_ptr's control block */
#define LIST_SELECT ((void (*)(void *, int32_t))0x400dea5e)
#define LIST_ON_STEP ((void (*)(void *, struct functor *))0x400df428)
#define LIST_ON_REVERT ((void (*)(void *, struct functor *))0x400df3b2)
#define MODEL_CLEAR ((void (*)(void *))0x40072914)
#define MODEL_ADD ((void (*)(void *, uint32_t))0x400727f2)
#define ROW_ID(row) (((const int32_t *)(row))[1])
#define UI_ROOT ((uint32_t (*)(void))0x401822f6)
#define UI_PUSH ((uint32_t (*)(uint32_t, uint32_t *, int32_t))0x400a1ef8)
#define CTRL_PUSH ((uint32_t (*)(uint32_t, uint32_t *, int32_t))0x40079462)
#define VIEW_CTRL 0x2c                  /* a view's controller, set as it is pushed */
#define LIST_CLOSE ((void (*)(void *, int32_t))0x400deaee)  /* 0: as NO, 1: as YES */
#define SP_RELEASE ((void (*)(uint32_t *))0x40170bd8)
#define WP_ALIVE ((uint32_t (*)(uint32_t *))0x40181af4)
#define WP_RELEASE ((void (*)(uint32_t))0x401819cc)
#define EMPTY_FN_MANAGER ((void *)0x400ee514)  /* stock's, for a functor that holds nothing */
#define VT_SAMPLE_VIEW 0x401e3420u        /* the SMPL page (pages 1 and 2) */
/* the view controller's list (from ev_tick's argument): nodes from +28 up
 * to +20, each {next, -, view}; it holds the one parameter page shown,
 * with stock's other views and windows (TRK held adds one on top) */
#define CTRL_FIRST 28
#define CTRL_END 20

/* the SMPL page's view, while it is the parameter page shown; else 0 */
static const uint8_t *smpl_page_view(void)
{
    const uint32_t *n;
    int k;
    if (!ui_ctrl)
        return 0;
    n = *(const uint32_t *const *)(ui_ctrl + CTRL_FIRST);
    for (k = 0; k < 32 && n && (const uint8_t *)n != ui_ctrl + CTRL_END; k++) {
        if (n[2] && *(const uint32_t *)n[2] == VT_SAMPLE_VIEW)
            return (const uint8_t *)n[2];
        n = (const uint32_t *)n[0];
    }
    return 0;
}

static int smpl_page_shown(void)
{
    return smpl_page_view() != 0;
}
#define KEY_TRK 0x86
#define KEY_SRC 0x31
#define KEY_SMPL 0x32
#define KEY_PRESS 0x01
#define KEY_REPEAT 0x08
#define KEY_RELEASE 0x10

extern char smpl_list_label_s[];                                    /* gate.s */
static void *list_view;
static int16_t list_words[8];           /* knobs A..H as the list opened */
static unsigned char *list_sound;       /* the sound, track and kit it opened on */
static int list_track, list_kit;
static unsigned list_c;                  /* knob C's own value as the list opened */
static uint32_t list_ctrl;              /* a weak hold on the open list */
static int smpl_taken, src_taken;
static char list_text[16];

/* ---- the list's rows: ids, art -----------------------------------------
 * Stock's paint (0x400dec98) calls a row's draw functor only when the
 * group of its id (GROUP, stock's machine groups) differs from the row
 * before's, as it draws a group's icon once, on its first row. So the rows
 * take ids whose groups differ row to row (row_ids), and the draw functor
 * (art_draw) decides itself which row gets its group's icon: the first row
 * of a group, and the top row (as stock's, when the list is scrolled). An
 * id maps back to its choice (id_choice). The icons are stock's kind of
 * bitmap (BITMAP_INIT), built once (build_art). */
#ifndef GROUP                           /* (a host test gives its own) */
#define GROUP ((uint32_t (*)(int32_t))0x400df664)    /* stock's group of a machine id, a byte; 0 past 0x21 */
#endif
#define LAST_STOCK_ID 0x21
#define SPARE_ID 0x40                   /* ids past every stock group: group 0 */
#define MAX_ROWS (1 + MAX_MACHINES)
#define MAX_IDS (SPARE_ID + MAX_ROWS)
#define BITMAP_INIT ((void (*)(void *, int32_t, int32_t, const uint32_t *, const uint32_t *))0x4006fa2e)
#define BLIT ((void (*)(void *, void *, int32_t, int32_t, int32_t))0x400716e0)
#define BITMAP_SIZE 0x40                /* stock's object: +4 w, +8 h, +0xc stride, +0x10 data, +0x14 mask */
#define ART_W 13
#define ART_H 12
#define DIVIDER_ID (-1)                 /* stock's divider row: an empty label; the paint draws the line */
#define TOP_ROW_Y 43                    /* the y the paint gives the top row's draw (B 48, less 5) */

static uint32_t bitmaps[MAX_MACHINES][BITMAP_SIZE / 4];
static uint32_t art_masks[MAX_MACHINES][ART_W];
static int8_t art_k[MAX_MACHINES];        /* each icon's drop: centred on the row as stock's, ceil((h - 5) / 2) */
static int8_t art_of[MAX_MACHINES];      /* each machine's group icon (bitmaps), or -1 */
static int8_t id_choice[MAX_IDS];        /* a row id's choice, or -1 */
static int8_t choice_id[CHOICE_FIRST + MAX_MACHINES];  /* a choice's row id, or -1 */
static int8_t id_art[MAX_IDS];           /* the icon a row id draws (its group's), or -1 */
static uint8_t id_first[MAX_IDS];        /* 1: the row starts its group's run */

/* each declared group's icon as a stock bitmap, once (build) */
static void build_art(void)
{
    int i, j, n = 0;
    for (i = 0; i < n_machines; i++) {
        const struct smpl_art *a = group_of[i] ? group_of[i]->art : 0;
        art_of[i] = -1;
        if (!a || !a->cols || !a->width || !a->height || a->width > ART_W || a->height > ART_H)
            continue;
        for (j = 0; j < i; j++)         /* a group's machines share it */
            if (art_of[j] >= 0 && group_of[j] == group_of[i]) {
                art_of[i] = art_of[j];
                break;
            }
        if (art_of[i] >= 0)
            continue;
        for (j = 0; j < a->width; j++)
            art_masks[n][j] = 0xffffffffu << (32 - a->height);
        BITMAP_INIT(bitmaps[n], a->width, a->height, a->cols, art_masks[n]);
        art_k[n] = (int8_t)(a->height >= 5 ? (a->height - 4) / 2 : -((5 - a->height) / 2));
        art_of[i] = (int8_t)n++;
    }
}

/* the ids for the list's choices, in order: each row's id's group differs
 * from the row before's, so the paint calls every row's draw; stock ids
 * (their groups nonzero) first, the group with the most ids left first,
 * then spare ids (group 0) where none fits */
static void row_ids(const unsigned *choices, int n)
{
    uint8_t group[LAST_STOCK_ID + 1];   /* each stock id's group; 0 once taken */
    int r, i, prev = 0, spare = SPARE_ID;
    for (i = 0; i < MAX_IDS; i++)
        id_choice[i] = -1, id_art[i] = -1, id_first[i] = 0;
    for (i = 0; i < CHOICE_FIRST + MAX_MACHINES; i++)
        choice_id[i] = -1;
    for (i = 0; i <= LAST_STOCK_ID; i++)
        group[i] = (uint8_t)GROUP(i);
    for (r = 0; r < n; r++) {
        int best = -1, best_left = 0, id, j;
        for (i = 0; i <= LAST_STOCK_ID; i++) {
            int left = 0;
            if (!group[i] || group[i] == prev)
                continue;
            for (j = 0; j <= LAST_STOCK_ID; j++)
                left += group[j] == group[i];
            if (left > best_left)
                best = i, best_left = left;
        }
        if (best >= 0) {
            id = best;
            prev = group[best];
            group[best] = 0;
        } else {
            id = spare++;               /* group 0: drawn only after a nonzero one */
            prev = 0;
        }
        id_choice[id] = (int8_t)choices[r];
        choice_id[choices[r]] = (int8_t)id;
    }
}

/* the row's draw functor: its group's icon on the group's first row and on
 * the top row, where stock draws its groups' (x 59, centred on the row) */
static void art_draw(void *f, void *row, void *surface, int32_t x, int32_t y)
{
    int id = ROW_ID(row), b;
    (void)f;
    if (id < 0 || id >= MAX_IDS || (b = id_art[id]) < 0 || (!id_first[id] && y != TOP_ROW_Y))
        return;
    BLIT(surface, bitmaps[b], x, y - art_k[b], 0);
}

/* the row's label: its choice, padded as stock pads machine names */
uint32_t smpl_list_label(const void *row)
{
    int id = ROW_ID(row), c = id >= 0 && id < MAX_IDS ? id_choice[id] : -1, i = 0;
    const struct smpl_machine *m;
    const char *s = c < 0 ? "" : c == CHOICE_DEFAULT ? "DEFAULT"
                  : (m = by_id(c - CHOICE_FIRST)) != 0 ? m->name : "----";
    while (i < 15 && s[i]) {
        list_text[i] = s[i];
        i++;
    }
    while (i < 15)
        list_text[i++] = ' ';
    list_text[15] = 0;
    return (uint32_t)list_text;
}

static void list_step(void *f, int32_t dir)
{
    unsigned char *s = core_current_sound_item();
    int t = core_current_track();
    unsigned c;
    (void)f;
    if (!s || t < 0 || t >= 12 || !dir || !list_view || s != list_sound)
        return;
    c = core_store_get(STORE(smpl_choice), s, 0);
    c = step_choice(c, dir > 0 ? 1 : -1, t);
    choice_set(s, t, c);
    LIST_SELECT(list_view, choice_id[c]);
}

/* the sound's word for knob k as its last edit left it: an edit waits in
 * stock's pending store (stock's own knob getter reads it first) for up to
 * about 450 ms before it reaches the sound item. PENDING_GET writes *v only
 * when a value waits. UI task */
#ifndef PENDING_STORE                   /* (a host test gives its own) */
#define PENDING_STORE (*(void **)0x419f29d8)
#define PENDING_GET ((uint32_t (*)(void *, int32_t, int32_t, uint16_t *))0x4003349c)
#endif
static int16_t edited_word(const unsigned char *s, int t, int k)
{
    uint16_t v = (uint16_t)SOUND_WORD(s, FIRST_INDEX + k);
    void *store = PENDING_STORE;
    if (store)
        PENDING_GET(store, t, FIRST_REC + k, &v);
    return (int16_t)v;
}

/* NO, a page key or another track: the first choice back, and the knobs'
 * words as they were, in the sound the list opened on (choosing a track
 * closes the list once that track is the current one). The bump
 * comes before the words: core_param_set clamps to the range of the machine
 * the UI sees, which must be the first one's again */
static void list_revert(void *f, int32_t first)
{
    unsigned char *s = list_sound;
    int t = list_track, k;
    (void)f;
    if (!s || first < 0 || first >= MAX_IDS || id_choice[first] < 0 ||
        core_current_kit() != list_kit || track_of(s) != t)
        return;
    core_store_set(STORE(smpl_choice), s, 0, (unsigned)id_choice[first]);
    enow_bump();
    if (smpl_knob_c.id)
        core_store_set(smpl_knob_c.field, s, 0, list_c);
    face_sound = s;
    for (k = 0; k < 8; k++)
        if (edited_word(s, t, k) != list_words[k])
            core_param_set(t, FIRST_INDEX + k, (uint16_t)list_words[k], 0);
    face_sound = 0;
}

/* two rows (table indices; -1 DEFAULT) are in one run: DEFAULT's own, a
 * group's, or the machines in none */
static int same_run(int i, int j)
{
    const char *a = i < 0 ? 0 : group_name(smpl_machines[i]), *b = j < 0 ? 0 : group_name(smpl_machines[j]);
    if (i < 0 || j < 0)
        return i < 0 && j < 0;
    return a && b ? same(a, b) : !a && !b;
}

static void list_add(void *model, int32_t id)
{
    struct functor label = {{0, 0}, (void *)0x400ee470, smpl_list_label_s};
    struct functor draw = {{0, 0}, (void *)0x400ee4c2, (void *)art_draw};
    struct functor none = {{0, 0}, 0, 0};
    uint32_t row = NEW(0x54);
    if (!row)
        return;
    ROW_INIT((void *)row, &label, &none, id == DIVIDER_ID ? &none : &draw, &none, id, 8);
    MODEL_ADD(model, row);
}

static void list_open(void)
{
    unsigned char *s = core_current_sound_item();
    int t = core_current_track(), k;
    unsigned c;
    uint32_t view, ctrl, sp[2];
    struct functor step = {{0, 0}, EMPTY_FN_MANAGER, (void *)list_step};
    struct functor revert = {{0, 0}, EMPTY_FN_MANAGER, (void *)list_revert};
    unsigned choices[MAX_ROWS];
    int n = 0, sel;
    if (!s || t < 0 || t >= 12 || n_machines <= 0)
        return;
    if (list_ctrl && WP_ALIVE(&list_ctrl))
        return;                                     /* open already */
    c = core_store_get(STORE(smpl_choice), s, 0);
    for (k = 0; k <= n_machines; k++)
        if (offered_at(k, t))
            choices[n++] = choice_at(k);
    row_ids(choices, n);
    for (k = 0; k < n; k++) {                       /* the icon, and which row starts its run */
        int id = choice_id[choices[k]], i = choices[k] == CHOICE_DEFAULT ? -1
                 : index_of(by_id((int)choices[k] - CHOICE_FIRST));
        int pi = k ? (choices[k - 1] == CHOICE_DEFAULT ? -1 : index_of(by_id((int)choices[k - 1] - CHOICE_FIRST))) : -2;
        id_art[id] = i >= 0 ? art_of[i] : -1;
        id_first[id] = pi == -2 || !same_run(i, pi);
    }
    sel = c < CHOICE_FIRST + MAX_MACHINES && choice_id[c] >= 0 ? choice_id[c] : choice_id[CHOICE_DEFAULT];
    list_sound = s;
    list_track = t;
    list_kit = core_current_kit();
    for (k = 0; k < 8; k++)
        list_words[k] = edited_word(s, t, k);
    list_c = smpl_knob_c.id ? core_store_get(smpl_knob_c.field, s, 0) : 0;
    if (!(view = NEW(LIST_SIZE)))
        return;
    LIST_CTOR((void *)view, t, sel, 0, 0, 0, 0, 0x46, 0x3a, 1);
    if (!(ctrl = NEW(16))) {
        /* the view stays: freeing it needs its own destructor; it is not
         * pushed, so nothing draws it */
        return;
    }
    ((uint32_t *)ctrl)[0] = LIST_CTRL_VT;
    ((uint32_t *)ctrl)[1] = 1;
    ((uint32_t *)ctrl)[2] = 2;                      /* ours: a weak hold */
    ((uint32_t *)ctrl)[3] = view;
    if (list_ctrl)
        WP_RELEASE(list_ctrl);
    list_ctrl = ctrl;
    list_view = (void *)view;
    MODEL_CLEAR((char *)view + 0x4c);
    for (k = 0; k < n; k++) {
        int id = choice_id[choices[k]];
        if (k && id_first[id])
            list_add((char *)view + 0x4c, DIVIDER_ID);  /* stock's dotted line, at each group change */
        list_add((char *)view + 0x4c, id);
    }
    LIST_SELECT((void *)view, sel);
    LIST_ON_STEP((void *)view, &step);
    LIST_ON_REVERT((void *)view, &revert);
    sp[0] = view;
    sp[1] = ctrl;
    /* into the SMPL page's own controller, as the SRC page pushes its list
     * (0x400d3f1c), so page keys reach the list as they reach stock's */
    {
        const uint8_t *page = smpl_page_view();
        uint32_t pc = page ? *(const uint32_t *)(page + VIEW_CTRL) : 0;
        if (pc)
            CTRL_PUSH(pc, sp, 0);
        else
            UI_PUSH(UI_ROOT(), sp, 0);
    }
    SP_RELEASE(&sp[1]);
}

/* ev_key: SMPL while TRK is held opens the list (0.6). On the SMPL page it
 * opens at once; on any other page the press is stock's, which shows the
 * SMPL page, and the list opens over it once a few UI ticks have found the
 * page shown (as FUNC + SRC shows the SRC page and then its machine list).
 * On the SMPL page the SMPL key's events are taken until it is let go, so
 * stock's SMPL page doesn't open under it */
int smpl_key(void *brain, void *ev)
{
    const uint8_t *e = (const uint8_t *)ev;
    uint32_t code = *(const uint32_t *)(e + 12), flags = *(const uint32_t *)(e + 16);
    (void)brain;
    /* a key's release comes as 0x10, or as 0 when it was used with another
     * key (TRK + a pad): anything without the press bit lets go */
    if (code == KEY_TRK) {
        trk_down = (flags & KEY_PRESS) && !(flags & KEY_RELEASE);
        return 0;
    }
    if (code == KEY_SRC) {
        /* the list's own key handler closes it on TRIG, SMPL, FLTR, AMP
         * and LFO and keeps the page (0x400df49e); SRC is the one page
         * key it passes on, because the SRC page closes its own list on
         * it (0x400d4158). Over the SMPL page, SRC closes the list as NO
         * does and keeps the page, the same way */
        if (src_taken) {
            if (!(flags & KEY_PRESS) || (flags & KEY_RELEASE))
                src_taken = 0;
            return 1;
        }
        if ((flags & KEY_PRESS) && !(flags & (KEY_REPEAT | KEY_RELEASE | 0x06))
            && list_view && list_ctrl && WP_ALIVE(&list_ctrl)) {
            src_taken = 1;
            LIST_CLOSE(list_view, 0);
            return 1;
        }
        return 0;
    }
    if (code != KEY_SMPL)
        return 0;
    if (smpl_taken) {
        if (!(flags & KEY_PRESS) || (flags & KEY_RELEASE))
            smpl_taken = 0;
        return 1;
    }
    if (trk_down && (flags & KEY_PRESS) && !(flags & (KEY_REPEAT | KEY_RELEASE))) {
        unsigned char *s = core_current_sound_item();
        if (n_machines <= 0 || !s || bound((signed char)s[SOUND_MACHINE], SMPL_REQUIRED))
            return 0;                               /* nothing to choose: stock's SMPL */
        if (!smpl_page_shown()) {
            list_after = LIST_AFTER_TICKS;          /* stock's TRK + SMPL opens the page first */
            list_settle = 0;
            return 0;
        }
        smpl_taken = 1;
        list_open();
        return 1;
    }
    return 0;
}
