/* smpl-machines 0.8's slot tempos, on the host (tests/test_smpl_machines.py):
 *   placed:      cc -w -DPLACED -Ielekloader/sdk/include tests/smpl_tempo_host.c \
 *                   -Wl,--unresolved-symbols=ignore-all -o /tmp/t && /tmp/t
 *   not placed:  cc -w -no-pie -Ielekloader/sdk/include tests/smpl_tempo_host.c \
 *                   -Wl,--defsym=smpl_tempo=0 -Wl,--unresolved-symbols=ignore-all -o /tmp/t && /tmp/t
 * (the mod's smpl.c included whole; the core's store calls are faked here,
 * the rest are never reached). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
char __pool_smpl_machines[1];
#include "../mods/smpl-machines/smpl.c"

const struct smpl_knob_c smpl_knob_c;
char smpl_row_label_s[1], smpl_list_label_s[1];
const struct smpl_machine *const smpl_machines[] = {0};
const struct smpl_group *const smpl_groups[] = {0};
#ifdef PLACED
char smpl_tempo[1];                     /* placed: any non-zero descriptor */
#endif

/* the core's sample-scope array: 127 elements of 16 bits */
static unsigned table[127], gets, sets, guarded;
unsigned core_store_get_at(unsigned field, void *item, int index, unsigned el)
{
    gets++;
    return field == STORE(smpl_tempo) && !item && !index && el < 127 ? table[el] : 0xdead;
}
void core_store_set_at(unsigned field, void *item, int index, unsigned el, unsigned v)
{
    sets++;
    if (field == STORE(smpl_tempo) && !item && !index && el < 127)
        table[el] = v & 0xffff;
}
int core_store_guarded(void) { return guarded; }

/* a lookup in smpl_tempo_srcs: knows slot 5 and slot 9 */
static uint32_t src(int32_t slot) { return slot == 5 ? 7200 : slot == 9 ? 9000 : 0; }
uint32_t (*const smpl_tempo_srcs[])(int32_t) = {src, 0};
/* two watchers: the slots they were told, in order */
static int told_a[8], told_b[8], na, nb;
static void wa(int32_t s) { if (na < 8) told_a[na++] = s; }
static void wb(int32_t s) { if (nb < 8) told_b[nb++] = s; }
void (*const smpl_tempo_watch[])(int32_t) = {wa, wb, 0};

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
#ifdef PLACED
    CHECK(smpl_tempo_kept() == 1);
    CHECK(smpl_slot_tempo(5) == 7200);          /* nothing kept: the lookups */
    CHECK(smpl_slot_tempo(3) == 0);
    CHECK(smpl_slot_tempo_set(5, 14400) == 0);  /* kept wins over the lookups */
    CHECK(table[4] == 14400 && smpl_slot_tempo(5) == 14400);
    CHECK(na == 1 && told_a[0] == 5 && nb == 1 && told_b[0] == 5);
    CHECK(smpl_slot_tempo_set(1, 3600) == 0 && table[0] == 3600);      /* the ends */
    CHECK(smpl_slot_tempo_set(127, 36000) == 0 && table[126] == 36000);
    CHECK(smpl_slot_tempo(127) == 36000);
    sets = 0;
    CHECK(smpl_slot_tempo_set(0, 14400) == -1);   /* slot outside 1..127 */
    CHECK(smpl_slot_tempo_set(128, 14400) == -1);
    CHECK(smpl_slot_tempo_set(-1, 14400) == -1);
    CHECK(smpl_slot_tempo_set(3, 3599) == -1);    /* tempo outside 3600..36000 */
    CHECK(smpl_slot_tempo_set(3, 36001) == -1);
    guarded = 1;
    CHECK(smpl_slot_tempo_set(3, 14400) == -1);   /* the project's mod data guarded */
    guarded = 0;
    CHECK(sets == 0 && na == 3 && nb == 3);       /* refused: nothing written, nobody told */
    CHECK(smpl_slot_tempo(0) == 0 && smpl_slot_tempo(128) == 0);
    CHECK(smpl_slot_tempo_set(5, 0) == 0 && table[4] == 0);   /* 0 clears ... */
    CHECK(na == 4 && told_a[3] == 5);                         /* ... and tells */
    CHECK(smpl_slot_tempo(5) == 7200);            /* back to the lookups */
    CHECK(smpl_slot_tempo_set(9, 12000) == 0 && smpl_slot_tempo(9) == 12000);
#else
    CHECK(smpl_tempo_kept() == 0);
    CHECK(smpl_slot_tempo_set(5, 14400) == -1);
    CHECK(smpl_slot_tempo_set(5, 0) == -1);
    CHECK(smpl_slot_tempo(5) == 7200 && smpl_slot_tempo(9) == 9000 && smpl_slot_tempo(3) == 0);
    CHECK(gets == 0 && sets == 0 && na == 0 && nb == 0);   /* the field never touched */
#endif
    if (!fails)
        printf("ok\n");
    return fails != 0;
}
