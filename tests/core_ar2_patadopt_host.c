/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2 0.38's pattern calls (mods/core-ar2/patadopt.c), run on the
 * computer: tests/test_core_ar2_patadopt.py builds this with patadopt.c
 * (-DCORE_HOST) and checks that it prints "ok". Patterns and kits are
 * buffers laid out as the live project holds them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PATTERN_SIZE 85760
#define KIT_SIZE 2531
#define LOCKS 0x2e91
#define TRACK 0x162a
#define STEP 0x58
#define FINE 0x1600
#define SETTINGS 85683

unsigned char *core_host_patterns, *core_host_kits;

unsigned char *core_patadopt_live(int n);
void core_patadopt_begin(unsigned char *live);
int core_patadopt_end(void);
void *core_pattern_sound(void *pattern, int track);
int core_pattern_locks_map(void *pattern, int track, const unsigned char *map);
void core_patadopt_kit_loaded(const unsigned char *live, unsigned id);
unsigned core_patadopt_id(const unsigned char *pattern, unsigned dflt);

static int fails;
#define CHECK(c, why) do { if (!(c)) { fails++; printf("FAIL %s (line %d)\n", why, __LINE__); } } while (0)

static unsigned char *word(unsigned char *p, int t, int s, int code)
{
    return p + LOCKS + TRACK * t + STEP * s + 2 * code;
}

static void empty(unsigned char *p)
{
    int t, s, c;
    for (t = 0; t < 13; t++)
        for (s = 0; s < 64; s++)
            for (c = 0; c < 42; c++)
                word(p, t, s, c)[0] = 0x80, word(p, t, s, c)[1] = 0;
}

int main(void)
{
    unsigned char map[42], bad[42], *p, *q;
    int c, r;
    core_host_patterns = calloc(129, PATTERN_SIZE);
    core_host_kits = calloc(256, KIT_SIZE);    /* as edited, then as saved */
    if (!core_host_patterns || !core_host_kits)
        return 2;

    /* the 0.5.3 rotation: P8 (16) to 9, P1..P7 (9..15) to 10..16 */
    for (c = 0; c < 42; c++)
        map[c] = c;
    map[16] = 9;
    for (c = 9; c < 16; c++)
        map[c] = c + 1;

    CHECK(core_patadopt_live(0) == core_host_patterns, "live 0 is the working pattern");
    CHECK(core_patadopt_live(1) == core_host_patterns + PATTERN_SIZE, "live 1 follows");
    CHECK(core_patadopt_live(129) == 0, "live 129 is none");

    p = core_patadopt_live(5);
    q = core_patadopt_live(6);
    empty(p);
    empty(q);
    word(p, 2, 0, 9)[0] = 0x12, word(p, 2, 0, 9)[1] = 0x34;     /* P1 on step 1 */
    word(p, 2, 7, 16)[0] = 0x05, word(p, 2, 7, 16)[1] = 0x00;   /* P8 on step 8 */
    word(p, 2, 7, 20)[0] = 0x40, word(p, 2, 7, 20)[1] = 0x00;   /* a non-SYN lock stays */
    word(p, 3, 0, 9)[0] = 0x22, word(p, 3, 0, 9)[1] = 0x00;     /* another track */
    p[LOCKS + TRACK * 2 + FINE + 9] = 1;                       /* P1's fine part */
    p[LOCKS + TRACK * 2 + STEP * 7 + 0x54] = 2;                 /* step 8's count */

    CHECK(core_pattern_locks_map(p, 2, map) == -1, "outside a handler's call");
    core_patadopt_begin(p);
    CHECK(core_pattern_locks_map(q, 2, map) == -1, "not the pattern handed over");
    CHECK(core_pattern_locks_map(p, 13, map) == -1, "track past 12");
    memcpy(bad, map, 42);
    bad[0] = 9;
    CHECK(core_pattern_locks_map(p, 2, bad) == -1, "not a permutation");
    bad[0] = 42;
    CHECK(core_pattern_locks_map(p, 2, bad) == -1, "a code past 41");
    CHECK(word(p, 2, 0, 9)[0] == 0x12, "a refused call moves nothing");
    r = core_pattern_locks_map(p, 2, map);
    CHECK(r == 1, "the rotation moves P1 and P8");
    CHECK(core_patadopt_end() == 1, "and says so at the end");

    CHECK(word(p, 2, 0, 10)[0] == 0x12 && word(p, 2, 0, 10)[1] == 0x34, "P1's lock now at index 10");
    CHECK(word(p, 2, 0, 9)[0] & 0x80, "index 9 on step 1 empty");
    CHECK(word(p, 2, 7, 9)[0] == 0x05, "P8's lock now at index 9");
    CHECK(word(p, 2, 7, 16)[0] & 0x80, "index 16 on step 8 empty");
    CHECK(word(p, 2, 7, 20)[0] == 0x40, "code 20 left where it was");
    CHECK(p[LOCKS + TRACK * 2 + STEP * 7 + 0x54] == 2, "the step's count left alone");
    CHECK(p[LOCKS + TRACK * 2 + FINE + 10] == 1 && p[LOCKS + TRACK * 2 + FINE + 9] == 0, "the fine part moves too");
    CHECK(word(p, 3, 0, 9)[0] == 0x22, "another track left alone");

    core_patadopt_begin(q);
    CHECK(core_pattern_locks_map(q, 2, map) == 0, "nothing to move: 0");
    CHECK(core_patadopt_end() == 0, "and nothing moved at the end");

    /* the pattern's kit, at the settings +4 */
    p[SETTINGS + 4] = 0xff;
    CHECK(core_pattern_sound(p, 0) == 0, "no kit");
    p[SETTINGS + 4] = 3;
    CHECK(core_pattern_sound(p, 4) == core_host_kits + KIT_SIZE * 3 + 42 + 152 * 4, "kit 3's track 5 sound");
    CHECK(core_pattern_sound(p, 12) == 0, "the FX track has no sound");
    p[SETTINGS + 4] = 0x80;
    CHECK(core_pattern_sound(p, 0) == 0, "a kit past 127");

    /* the ID a pattern is handed over with: its kit's at its last load */
    p[SETTINGS + 4] = 3;
    CHECK(core_patadopt_id(p, 0xa72c2d8a) == 0xa72c2d8a, "a kit not loaded since the boot: the image's");
    core_patadopt_kit_loaded(core_host_kits + KIT_SIZE * 3, 0);
    CHECK(core_patadopt_id(p, 0xa72c2d8a) == 0, "kit 3 loaded untagged: 0, whatever the image's");
    core_patadopt_kit_loaded(core_host_kits + KIT_SIZE * 128 + KIT_SIZE * 5, 0x1234);
    p[SETTINGS + 4] = 5;
    CHECK(core_patadopt_id(p, 0) == 0x1234, "kit 5 through its saved copy");
    core_patadopt_kit_loaded(core_host_kits + KIT_SIZE * 5 + 1, 0);
    core_patadopt_kit_loaded(core_host_kits + KIT_SIZE * 256, 0);
    core_patadopt_kit_loaded(core_host_kits - KIT_SIZE, 0);
    CHECK(core_patadopt_id(p, 0) == 0x1234, "no kit's address is left alone");
    p[SETTINGS + 4] = 0xff;
    CHECK(core_patadopt_id(p, 77) == 77, "no kit: the image's");

    if (!fails)
        printf("ok\n");
    return fails ? 1 : 0;
}
