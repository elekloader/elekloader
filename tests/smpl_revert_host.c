/* smpl-machines 0.10's NO in the machine list, on the host (tests/test_smpl_machines.py):
 *   cc -w -Ielekloader/sdk/include tests/smpl_revert_host.c \
 *      -Wl,--unresolved-symbols=ignore-all -o /tmp/t && /tmp/t
 * (the mod's smpl.c included whole; the core's calls and stock's pending
 * edit store are faked here, the rest are never reached). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
char __pool_smpl_machines[1];
static uint32_t pending_get(void *store, int32_t t, int32_t id, uint16_t *v);
static int waits[64], waiting[64];      /* track 0's */
static int others;                      /* values set on another track */
#define PENDING_STORE ((void *)waits)
#define PENDING_GET pending_get
#include "../mods/smpl-machines/smpl.c"

const struct smpl_knob_c smpl_knob_c;
char smpl_row_label_s[1], smpl_list_label_s[1];

/* a machine whose knobs E and F hold 1..n and 64 - n..64 + n, n = 1 */
static int range(int32_t k, const void *s, int32_t *lo, int32_t *hi)
{
    if (k != 4 && k != 5)
        return 0;
    *lo = k == 4 ? 1 << 8 : 63 << 8;
    *hi = k == 4 ? 1 << 8 : 65 << 8;
    return 1;
}
static const struct smpl_machine chop = {
    .id = 0, .name = "M", .label = "M", .voices = 0xff, .bind = SMPL_FREE,
    .knobs = {[4] = {"E", 0, 0, 1 << 8, 127 << 8, 1 << 8}, [5] = {"F", 0, 0, 1 << 8, 127 << 8, 65 << 8}},
    .range = range};
const struct smpl_machine *const smpl_machines[] = {&chop, 0};
const struct smpl_group *const smpl_groups[] = {0};

static _Alignas(4) unsigned char kit[KIT_SOUNDS + 12 * SOUND_SIZE];
static unsigned choices[12];
#define choice choices[0]
static int cur;                         /* the current track */
void *core_current_kit_item(void) { return kit; }
void *core_current_sound_item(void) { return kit + KIT_SOUNDS + SOUND_SIZE * cur; }
int core_current_kit(void) { return 0; }
int core_current_track(void) { return cur; }
unsigned core_store_get(unsigned f, void *item, int i) { return choices[track_of(item)]; }
void core_store_set(unsigned f, void *item, int i, unsigned v) { choices[track_of(item)] = v; }

/* stock's setter: clamps to the range of the face shown, and the value waits */
int core_param_set(int32_t t, int32_t index, int32_t v, int32_t out)
{
    int id = FIRST_REC + index - FIRST_INDEX;
    if (t) {
        others++;
        return 1;
    }
    const struct core_knob_face *f = smpl_face(id, 0);
    if (f && f->min < f->max)
        v = v < f->min ? f->min : v > f->max ? f->max : v;
    waits[id] = v;
    waiting[id] = 1;
    return 1;
}
static uint32_t pending_get(void *store, int32_t t, int32_t id, uint16_t *v)
{
    if (waiting[id])
        *v = (uint16_t)waits[id];
    return waiting[id];
}
static void land(void)
{
    int k;
    for (k = 0; k < 8; k++)
        if (waiting[FIRST_REC + k]) {
            ((int16_t *)(kit + KIT_SOUNDS + 0x14))[FIRST_INDEX + k] = (int16_t)waits[FIRST_REC + k];
            waiting[FIRST_REC + k] = 0;
        }
}

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
#define WORD(k) SOUND_WORD(s, FIRST_INDEX + (k))

/* DEFAULT with STA 0 and END end: to the machine, then NO; landed: the
 * machine's defaults reached the sound before NO; leave_to: the track
 * chosen to leave the list, which runs the machine itself, 0 for NO */
static void no(int end, int landed, int end_waits, int leave_to)
{
    unsigned char *s;
    int k;
    cur = 0;
    s = core_current_sound_item();
    choice = CHOICE_DEFAULT;
    enow_bump();
    for (k = 0; k < 8; k++)
        core_param_set(0, FIRST_INDEX + k, k == 5 ? 120 << 8 : k == 4 ? 0 : (10 + k) << 8, 0);
    land();
    core_param_set(0, FIRST_INDEX + 5, end << 8, 0);
    if (!end_waits)
        land();
    list_sound = s;                     /* as list_open keeps them */
    list_track = 0;
    list_kit = core_current_kit();
    for (k = 0; k < 8; k++)
        list_words[k] = edited_word(s, 0, k);
    choice_set(s, 0, CHOICE_FIRST);
    smpl_face(FIRST_REC + 5, 0);        /* the page drawn: the machine kept for it */
    if (landed)
        land();
    CHECK((edited_word(s, 0, 4) >> 8) == 1 && (edited_word(s, 0, 5) >> 8) == 65);
    cur = leave_to;
    choices[1] = CHOICE_FIRST;
    others = 0;
    list_revert(0, 0);
    land();
    CHECK(others == 0 && choices[1] == CHOICE_FIRST);
    CHECK(choice == CHOICE_DEFAULT && current_machine() == (leave_to ? &chop : 0));
    CHECK(WORD(4) == 0 && WORD(5) == end << 8);
    for (k = 0; k < 8; k++)
        if (k != 4 && k != 5)
            CHECK(WORD(k) == (10 + k) << 8);
}

int main(void)
{
    n_machines = count_machines();
    order_machines();
    memset(id_choice, -1, sizeof id_choice);
    id_choice[0] = CHOICE_DEFAULT;
    no(120, 1, 0, 0);
    no(120, 0, 0, 0);                      /* NO before the defaults land */
    no(90, 1, 1, 0);                       /* END turned just before the list opened */
    no(90, 0, 1, 0);
    no(120, 1, 0, 1);                   /* left by choosing another track */
    no(90, 0, 1, 1);
    printf(fails ? "%d failed\n" : "ok\n", fails);
    return fails != 0;
}
