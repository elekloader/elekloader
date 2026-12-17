/* smpl-machines' list order and group resolution, on the host:
 *   cc -w -Ielekloader/sdk/include tests/smpl_groups_host.c \
 *      -Wl,--unresolved-symbols=ignore-all -o /tmp/t && /tmp/t
 * (the mod's smpl.c included whole; its firmware calls are never reached). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
char __pool_smpl_machines[1];
/* stock's machine groups, made up: ids 0..9 group 1, 10..13 group 2,
 * 14..15 group 3, 16..0x21 group 0 */
static uint32_t fake_group(int32_t id) { return id < 10 ? 1 : id < 14 ? 2 : id < 16 ? 3 : 0; }
#define GROUP fake_group
#include "../mods/smpl-machines/smpl.c"

/* the core's calls smpl.c links to are never reached: link with
 * -Wl,--unresolved-symbols=ignore-all */
const struct smpl_knob_c smpl_knob_c;
char smpl_row_label_s[1], smpl_list_label_s[1];

#define M(id, g, v, b) {(id), "M", "M", v, b, 0, 0, 0, {{0}}, g}
static const struct smpl_machine
    m0 = M(0, 0, 0xff, SMPL_FREE),          /* ungrouped, lowest id */
    m1 = M(1, "SLICE", 0xff, SMPL_FREE),
    m2 = M(2, "SYNTH", 0xff, SMPL_FREE),
    m3 = M(3, "SLICE", 0xff, SMPL_FREE),
    m4 = M(4, "", 0xff, SMPL_FREE),          /* empty name: no group */
    m5 = M(5, "SYNTH", 0x01, SMPL_FREE),     /* BD voice only */
    m6 = M(6, "LOOSE", 0xff, SMPL_REQUIRED); /* never offered */
/* the table as the linker sorts it: the order, then the mod id */
static const uint8_t art_a[1], art_b[1], art_c[1];
static const struct smpl_group
    g_slice_lo = {"SLICE", art_a},          /* order 40 */
    g_synth = {"SYNTH", art_c},             /* order 50, mod a */
    g_slice_hi = {"SLICE", art_b};          /* order 50, mod b: loses */
/* list in table order (not id order) to test the sort */
const struct smpl_machine *const smpl_machines[] = {&m5, &m3, &m0, &m6, &m2, &m4, &m1, 0};
const struct smpl_group *const smpl_groups[] = {&g_slice_lo, &g_synth, &g_slice_hi, 0};

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static int idx(int id) { return index_of(by_id(id)); }

int main(void)
{
    int want[] = {1, 3, 2, 5, 6, 0, 4}, i;   /* SLICE (1, 3), SYNTH (2, 5), LOOSE (6), then 0, 4 */
    int base = 0;                            /* the pool's first id, as a build gives it */
    n_machines = count_machines();
    order_machines();
    for (i = 0; i < 7; i++)
        CHECK(smpl_machines[list_order[i]]->id - base == want[i]);
    CHECK(group_of[idx(base + 1)] == &g_slice_lo);       /* lower order wins */
    CHECK(group_of[idx(base + 3)] == &g_slice_lo);
    CHECK(group_of[idx(base + 2)] == &g_synth);
    CHECK(group_of[idx(base + 6)] == 0);                 /* undeclared: no art */
    CHECK(group_of[idx(base + 0)] == 0 && group_of[idx(base + 4)] == 0);
#define C(id) (CHOICE_FIRST + (unsigned)(base + (id)))
    /* track 1 (SD, voice 2): 5 is BD-only, 6 required: DEFAULT, 1, 3, 2, 0, 4 */
    CHECK(step_choice(CHOICE_DEFAULT, 1, 1) == C(1));
    CHECK(step_choice(C(3), 1, 1) == C(2));
    CHECK(step_choice(C(2), 1, 1) == C(0));               /* skips 5 and 6 */
    CHECK(step_choice(C(4), 1, 1) == C(4));               /* end stays */
    CHECK(step_choice(C(1), -1, 1) == CHOICE_DEFAULT);
    CHECK(step_choice(CHOICE_DEFAULT, -1, 1) == CHOICE_DEFAULT);
    /* track 0 (BD, voice 0): 5 offered */
    CHECK(step_choice(C(2), 1, 0) == C(5));
    CHECK(step_choice(C(0), -1, 0) == C(5));
    /* row ids: every row's group differs from the row before's while stock
     * ids last, the first nonzero; ids unique and mapped both ways */
    {
        unsigned ch[MAX_ROWS];
        int n = 31, r, seen[MAX_IDS] = {0}, prev = -1, alternating = 0;
        for (r = 0; r < n; r++)
            ch[r] = (unsigned)r;
        row_ids(ch, n);
        for (r = 0; r < n; r++) {
            int id = choice_id[ch[r]], g = id <= LAST_STOCK_ID ? (int)fake_group(id) : 0;
            CHECK(id >= 0 && id < MAX_IDS && !seen[id] && id_choice[id] == (int)ch[r]);
            seen[id] = 1;
            if (r == 0)
                CHECK(g != 0);
            alternating += g != prev;
            prev = g;
        }
        CHECK(alternating >= 16 + 1);   /* 16 nonzero-group ids: at least 16 changes and the first */
    }
    printf(fails ? "%d failed\n" : "ok\n", fails);
    return fails != 0;
}
