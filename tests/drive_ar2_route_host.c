/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader-ar2's /mods route (mods/drive-loader-ar2/route.c) over its store (store.c) on
 * the computer, with a card in RAM, driven in stock's order for an upload (README, "The /mods
 * route"): the entry resolved (dl_entry), copied as the router copies it (each std::function slot's
 * closure cloned by its manager, so every slot holds a closure of its own), then +0x1c, +0x3c, the
 * writer streaming the body to the bytes +0x0c points at, +0x6c and +0x4c. Also a read's +0x1c
 * followed by a Clear resolved on its own (no reservation), a replacing upload, files in use
 * (dl_payload_held, here a list the test sets) and the library (lib.c linked in). The A4 loader's
 * tests/drive_a4_route_host.c, on the Rytm's store (0.21, straight to sector).
 * tests/test_drive_ar2_route.py builds it with -no-pie, so the heap below (a static arena) and the
 * functions sit below 4 GB and route.c's 32-bit slots hold them, and runs it. Prints "ok" lines
 * and PASSED, or a FAIL line and exits 1. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static unsigned char heap[1u << 22] __attribute__((aligned(16)));
static unsigned heap_at;
static void *host_new(unsigned n)
{
    void *p = heap + heap_at;
    heap_at += (n + 15) & ~15u;
    if (heap_at > sizeof heap) {
        printf("FAIL heap\n");
        exit(1);
    }
    memset(p, 0, n);
    return p;
}
static void host_delete(void *p)
{
    (void)p;                              /* a freed closure keeps its bytes: route.c must not need them */
}
static const char *host_str;              /* the last std::string the route made */
static void host_str_new(void *slot, const char *s, void *a)
{
    (void)slot, (void)a;
    host_str = s;
}
#define NEW host_new
#define DELETE host_delete
#define STR_NEW host_str_new
#define STR_DEL(p) ((void)(p))
#include "route.c"

/* what lib.c (the library, lib.h) takes from the boot side */
typedef unsigned u32;
void *dl_alloc(u32 n) { return calloc(1, n ? n : 1); }
void dl_free(void *p) { free(p); }
void dl_memcpy(void *d, const void *s, u32 n) { memmove(d, s, n); }
void dl_memset(void *d, int c, u32 n) { memset(d, c, n); }
u32 dl_strlen(const char *s) { return (u32)strlen(s); }
int dl_strcmp(const char *a, const char *b) { return strcmp(a, b); }
int dl_read_active(char **text)
{
    char path[DL_PATH_MAX];
    dl_file f;
    int n, r = -1;
    *text = 0;
    path_of(path, "active", "");
    n = dl_fs_file_size(path);
    if (n <= 0)
        return 0;
    *text = calloc(1, (size_t)n + 1);
    if (dl_fs_open(&f, path, 0) == 0)
        r = dl_fs_read(&f, *text, (unsigned)n);
    dl_fs_close(&f);
    return r;
}
/* /mods/active's lines: "name crc", "#" comments (dlink.c's rule, short), into dl.h's struct dl_choice */
struct dl_choice { char name[128]; u32 crc; };
int dl_parse_active(const char *text, u32 len, struct dl_choice *out)
{
    int n = 0;
    unsigned i = 0;
    while (i < len) {
        unsigned e = i, sp;
        while (e < len && text[e] != '\n')
            e++;
        for (sp = e; sp > i && text[sp - 1] != ' '; sp--)
            ;
        if (text[i] != '#' && sp > i + 1) {
            if (out) {
                memset(&out[n], 0, sizeof out[n]);
                memcpy(out[n].name, text + i, sp - 1 - i);
                out[n].crc = (u32)strtoul(text + sp, 0, 16);
            }
            n++;
        }
        i = e + 1;
    }
    return n;
}

/* the Drive payload table's answers (payload.c): the paths in use, and its .status lines */
static const char *held_paths[4];
int dl_payload_held(const char *path, int dir)
{
    unsigned i, k = (unsigned)strlen(path);
    for (i = 0; i < 4 && held_paths[i]; i++)
        if (dir ? !strncmp(held_paths[i], path, k) && held_paths[i][k] == '/' : !strcmp(held_paths[i], path))
            return 1;
    return 0;
}
unsigned dl_payload_status_size(void) { return 32; }
char *dl_payload_status(char *at, char *end) { return cat(at, end, "payloads: 1 kept\n"); }

/* the stage and the move off ekFS, as .move and .status read them (store.c, migrate.c) */
unsigned char drive_staging[DL_STAGING_SIZE];
unsigned char dl_mig_result;
unsigned dl_mig_files, dl_mig_skipped;
char dl_mig_fail[DL_PATH_MAX];

const unsigned char core_desc[16];
int dl_list_inv(void) { return 0; }
int dl_entry_inv(void) { return 0; }
int dl_pre_inv(void) { return 0; }
int dl_hdr_inv(void) { return 0; }

/* ---- the card ---- */
#define SECTORS 0x52000u
static unsigned char *card;
int ds_host_read(unsigned sector, unsigned bytes, void *dest)
{
    if (sector + (bytes + 511) / 512 > SECTORS)
        return -1;
    memcpy(dest, card + (size_t)sector * 512, bytes);
    return 0;
}
int ds_host_write(unsigned sector, unsigned bytes, const void *src)
{
    unsigned n = (bytes + 511) / 512;
    if (sector + n > SECTORS)
        return -10;
    memset(card + (size_t)sector * 512, 0xA5, (size_t)n * 512);
    memcpy(card + (size_t)sector * 512, src, bytes);
    return 0;
}
unsigned ds_host_sectors(void) { return SECTORS; }

static int fails;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s (line %d)\n", what, __LINE__); fails++; } else printf("ok %s\n", what); } while (0)

static unsigned get32(const unsigned char *p) { return *(const unsigned *)p; }

/* the router's copy of an entry: the bytes, then each std::function slot's closure cloned */
static const int slots[] = {E_PRE, E_FILL, E_RESERVE, E_CHANGE, E_HEADER};
static unsigned char *copy_entry(const unsigned char *e)
{
    unsigned char *c = host_new(ENTRY_SIZE);
    unsigned i;
    memcpy(c, e, ENTRY_SIZE);
    for (i = 0; i < sizeof slots / sizeof slots[0]; i++) {
        unsigned char *s = c + slots[i];
        void *src = (void *)(uintptr_t)get32(s), *dst = 0;
        if (!get32(s + 8))
            continue;
        ((int (*)(void **, void *const *, int))(uintptr_t)get32(s + 8))(&dst, &src, 2);
        put32(s, (unsigned)(uintptr_t)dst);
        put32(s + 4, 0);
    }
    return c;
}
/* the slot as the invoker's functor argument (its closure pointer, the next word 0) */
static void **fn(unsigned char *e, int slot)
{
    return (void **)(e + slot);
}

/* /mods/<name> resolved: the entry (the resolver's own, which the router copies), or 0 */
static unsigned char *resolve(const char *name)
{
    static unsigned char res[8 + ENTRY_SIZE];
    static char parts[DL_NAME_MAX + 1];
    const char *v[8];
    void *caps[2];
    int n = 0;
    char *p = parts;
    strcpy(parts, name);                  /* one capture a path part, as the router's patterns give them */
    v[n++] = p;
    for (; *p; p++)
        if (*p == '/') {
            *p = 0;
            v[n++] = p + 1;
        }
    caps[0] = (void *)v;
    caps[1] = (void *)(v + n);
    dl_entry(res, 0, caps);
    if (!res[0]) {
        printf("  (refused: %s)\n", host_str);
        return 0;
    }
    return copy_entry(res + 8);
}

static void header(unsigned char *h, unsigned size)
{
    memset(h, 0, 31);
    h[H_TYPE] = 'E', h[H_TYPE + 1] = 'M', h[H_TYPE + 2] = 'O', h[H_TYPE + 3] = 'D';
    h[H_PAYLOAD] = size >> 24, h[H_PAYLOAD + 1] = size >> 16, h[H_PAYLOAD + 2] = size >> 8;
    h[H_PAYLOAD + 3] = size;
}

static unsigned char pat(unsigned i, unsigned seed) { return (unsigned char)(i * 13 + seed * 7 + (i >> 9)); }

/* one upload in stock's order (body: its bytes, or 0 for a pattern from seed): -> 0 when every step
 * passed and the file reads back as `as` */
static int upload_as(const char *name, const char *as, unsigned size, unsigned seed, const char *text,
                     const char **why)
{
    unsigned char r[16], h[31], *e, *copy;
    unsigned at, n, i;
    char path[DL_PATH_MAX];
    unsigned char *body = malloc(size + 1), *back = malloc(size + 1);
    int ok = -1;
    dl_file f;
    *why = "";
    for (i = 0; i < size; i++)
        body[i] = text ? (unsigned char)text[i] : pat(i, seed);
    e = resolve(name);
    if (!e) {
        *why = "resolve";
        goto out;
    }
    copy = copy_entry(e);                 /* the upload's copy, its size the header's */
    put32(copy + E_SIZE, size);
    dl_pre(r, fn(copy, E_PRE), copy);
    if (!r[0]) {
        *why = host_str;
        goto out;
    }
    dl_reserve(fn(copy, E_RESERVE));
    at = get32(copy + E_ADDR);
    n = get32(copy + E_SIZE);
    if (at == SCRATCH_AT || n != size) {
        *why = "no run reserved";
        goto out;
    }
    ds_host_write(at / 512, size, body);  /* the +Drive writer */
    header(h, size);
    dl_hdr(r, fn(copy, E_HEADER), h);
    if (!r[0]) {
        *why = host_str;
        goto out;
    }
    dl_change(fn(copy, E_CHANGE), h);
    path_of(path, as, "");
    if (dl_fs_file_size(path) != (int)size) {
        *why = dl_note;
        goto out;
    }
    if (dl_fs_open(&f, path, 0) == 0 && dl_fs_read(&f, back, size) == (int)size && !memcmp(back, body, size))
        ok = 0;
    else
        *why = "read back differs";
    dl_fs_close(&f);
out:
    free(body);
    free(back);
    return ok;
}

/* where a name's upload lands (route.c target_of): a mod's library entry, else the name */
static const char *lib_of(const char *name)
{
    static char out[DL_NAME_MAX + 1];
    char ent[DL_NAME_MAX + 1];
    const char *b = strrchr(name, '/');
    if (dl_lib_entry(name, -1, ent))
        strcpy(out, ent);
    else if (strlen(name) > 7 && !strcmp(name + strlen(name) - 7, ".elemod") && strncmp(name, ".lib/", 5))
        snprintf(out, sizeof out, ".lib/%s", b ? b + 1 : name);
    else
        strcpy(out, name);
    return out;
}

static int upload(const char *name, unsigned size, unsigned seed, const char **why)
{
    char as[DL_NAME_MAX + 1];
    strcpy(as, lib_of(name));
    return upload_as(name, as, size, seed, 0, why);
}

/* the bytes of DL_DIR "/" rel (n of them at most) into out, NUL-ended: -> its size, or -1 */
static int file_text(const char *rel, char *out, unsigned n)
{
    char path[DL_PATH_MAX];
    dl_file f;
    int size, r = -1;
    path_of(path, rel, "");
    size = dl_fs_file_size(path);
    out[0] = 0;
    if (size < 0 || (unsigned)size >= n)
        return size;
    if (dl_fs_open(&f, path, 0) == 0)
        r = dl_fs_read(&f, out, (unsigned)size);
    dl_fs_close(&f);
    out[r > 0 ? r : 0] = 0;
    return r;
}

/* /mods/name's entry's permissions, or -1 refused */
static int perm_of(const char *name)
{
    unsigned char *e = resolve(name);
    return e ? *(unsigned short *)(e + E_PERM) : -1;
}

/* the open folder rel's listing: name's item's permissions, or -1 not listed */
static int listed_perm(const char *rel, const char *name)
{
    struct dl_ent ents[64];
    unsigned char items[64 * 0x14];
    int n = dl_list_dir(rel, ents, 64), k, i, j = 0;
    k = walk(items, rel, rel[0] != 0, ents, n);
    for (i = 0; i < n; i++) {             /* walk's items follow the entries it keeps */
        if (ents[i].name[0] == '.')
            continue;
        if (!strcmp(ents[i].name, name))
            return j < k ? *(unsigned short *)(items + 0x14 * j + 0xc) : -1;
        j++;
    }
    return -1;
}

/* the open folder rel's listing: name's item's size, or -1 not listed */
static int listed_size(const char *rel, const char *name)
{
    struct dl_ent ents[64];
    unsigned char items[64 * 0x14];
    int n = dl_list_dir(rel, ents, 64), k, i, j = 0;
    k = walk(items, rel, rel[0] != 0, ents, n);
    for (i = 0; i < n; i++) {
        if (ents[i].name[0] == '.')
            continue;
        if (!strcmp(ents[i].name, name))
            return j < k ? (int)get32(items + 0x14 * j + 8) : -1;
        j++;
    }
    return -1;
}

/* a .mv of FROM to TO through the route's move: -> 0 or its refusal */
static const char *mv(const char *from, const char *to)
{
    unsigned n = (unsigned)sprintf((char *)drive_staging, "%s\n%s", from, to);
    const char *why = move(n);
    dl_move_seen = 1;                     /* the MODS page took it */
    if (why)
        printf("  (mv: %s)\n", why);
    return why;
}

int main(void)
{
    const char *why;
    unsigned char r[16], *e, *copy;
    unsigned largest, total, largest2, total2, sector = 0, bytes = 0, ps = 0, pb = 0;
    char path[DL_PATH_MAX], text[256];
    card = calloc(SECTORS, 512);
    CHECK(ds_mount() == 0, "an empty card mounts");

    /* 0.4, the library (lib.h): a mod's upload lands in its entry, the name a pointer to it */
    CHECK(upload("hello.elemod", 1749, 1, &why) == 0, "an upload in stock's order, each slot its own closure, is saved in the library");
    if (*why)
        printf("  (%s)\n", why);
    CHECK(file_text("hello.elemod", text, sizeof text) == 4 && !strcmp(text, "LIB:") && !strcmp(dl_note, "saved hello.elemod"),
          "... its name a pointer, the tag alone, noted saved under the name sent");
    CHECK(upload("hello.elemod", 9000, 2, &why) == 0, "a second upload of the name replaces the entry");
    if (*why)
        printf("  (%s)\n", why);
    CHECK(upload("pay.elemod", 70000, 3, &why) == 0, "a larger one beside it");
    if (*why)
        printf("  (%s)\n", why);
    CHECK(listed_size("", "hello.elemod") == 9000 && perm_of("hello.elemod") >= 0, "a pointer lists its entry's size");
    CHECK(listed_size("", ".lib") < 0, "... and the library is not listed");

    /* a read's +0x1c points the copy at the entry's run; a Clear resolved on its own (+0x3c only)
     * stays on the pointer's own run, so its writer never reaches the entry */
    path_of(path, ".lib/hello.elemod", "");
    ds_file(path, &sector, &bytes);
    path_of(path, "hello.elemod", "");
    ds_file(path, &ps, &pb);
    e = resolve("hello.elemod");
    copy = copy_entry(e);
    CHECK(get32(copy + E_ADDR) == ps * 512u && get32(copy + E_SIZE) == bytes,
          "a pointer's entry: its own run, its entry's size");
    dl_pre(r, fn(copy, E_PRE), copy);
    CHECK(r[0] && get32(copy + E_ADDR) == sector * 512u, "a read's +0x1c points it at the entry's run");
    ds_room(&largest, &total);
    e = resolve("hello.elemod");
    copy = copy_entry(e);
    dl_reserve(fn(copy, E_RESERVE));
    ds_room(&largest2, &total2);
    CHECK(get32(copy + E_ADDR) == ps * 512u, "a Clear's +0x3c leaves it on the pointer's own run");
    CHECK(largest == largest2 && total == total2, "... and reserves no room");
    dl_change(fn(copy, E_CHANGE), 0);
    CHECK(dl_fs_file_size(path) < 0 && !strcmp(dl_note, "deleted with its entry hello.elemod"),
          "the Clear deletes the pointer, and the entry with its last one");
    path_of(path, ".lib/hello.elemod", "");
    CHECK(dl_fs_file_size(path) < 0, "... the entry is gone");

    /* one mod in two folders: one entry; a Clear takes a link, the last takes the entry */
    CHECK(upload("a/k.elemod", 800, 20, &why) == 0 && upload("b/k.elemod", 900, 21, &why) == 0,
          "the same name uploaded into two folders");
    path_of(path, ".lib/k.elemod", "");
    CHECK(dl_fs_file_size(path) == 900 && file_text("a/k.elemod", text, sizeof text) == 4,
          "... is one entry, the later bytes, both names pointers to it");
    e = resolve("a/k.elemod");
    dl_change(fn(copy_entry(e), E_CHANGE), 0);
    CHECK(!strcmp(dl_note, "deleted a/k.elemod") && dl_fs_file_size(path) == 900, "a Clear of one link keeps the entry");
    e = resolve("b/k.elemod");
    dl_change(fn(copy_entry(e), E_CHANGE), 0);
    CHECK(dl_fs_file_size(path) < 0, "... the last link's takes it");

    /* +0x3c on a copy whose +0x1c never ran reserves nothing, though another resolution's did */
    e = resolve("other.elemod");
    copy = copy_entry(e);
    put32(copy + E_SIZE, 500);
    dl_pre(r, fn(copy, E_PRE), copy);
    e = resolve("other.elemod");
    copy = copy_entry(e);
    dl_reserve(fn(copy, E_RESERVE));
    CHECK(get32(copy + E_ADDR) == SCRATCH_AT, "+0x3c of a later resolution doesn't take an earlier one's +0x1c");

    CHECK(upload("pay.elemod", 3000, 4, &why) == 0, "an upload after all that still saves");
    if (*why)
        printf("  (%s)\n", why);

    /* an upload into folders not there yet makes them, as the Rytm's file system does */
    CHECK(upload("fx/delays/tape.elemod", 2500, 5, &why) == 0, "an upload into missing folders makes them and saves");
    if (*why)
        printf("  (%s)\n", why);
    path_of(path, "fx", "");
    CHECK(dl_fs_file_size(path) < 0 && upload("fx/plate.elemod", 600, 6, &why) == 0
          && file_text("fx/delays/tape.elemod", text, sizeof text) == 4,
          "... fx is a folder, takes another file, and the pointers are there");
    if (*why)
        printf("  (%s)\n", why);

    /* a file where the folder would go: nothing is saved, and .status says why */
    {
        unsigned token, at2;
        path_of(path, "blk", "");
        at2 = ds_reserve(512, &token);
        CHECK(at2 && ds_commit(path, token, 512) == 0, "a file named blk");
    }
    CHECK(upload("blk/a.elemod", 700, 7, &why) != 0 && strstr(why, "no folder") != 0,
          "an upload into a folder a file's name blocks is not saved, noted as no folder");
    if (*why)
        printf("  (%s)\n", why);
    path_of(path, ".lib/a.elemod", "");
    CHECK(dl_fs_file_size(path) < 0, "... and no entry is there");
    CHECK(upload("pay.elemod", 3000, 8, &why) == 0, "the next upload still saves");

    /* a rename over .mv: a pointer keeps its entry, its tag now naming it */
    CHECK(!mv("pay.elemod", "fx/pay2.elemod") && file_text("fx/pay2.elemod", text, sizeof text) == 14
          && !strcmp(text, "LIB:pay.elemod") && listed_size("fx", "pay2.elemod") == 3000,
          "a .mv renames a pointer, which names its entry now");
    CHECK(!mv("fx/pay2.elemod", "pay.elemod") && file_text("pay.elemod", text, sizeof text) == 4,
          "... and back, the tag alone again");

    /* /mods/active uploaded naming a folder path: the route names the entry */
    {
        static const char act[] = "fx/delays/tape.elemod 1234abcd\nfx/plate.elemod 0badf00d\n";
        CHECK(upload_as("active", "active", sizeof act - 1, 0, act, &why) != 0, "an active naming folder paths");
        CHECK(file_text("active", text, sizeof text) > 0
              && !strcmp(text, "# names the library's entries\n.lib/tape.elemod 1234abcd\n.lib/plate.elemod 0badf00d\n"),
              "... is rewritten to name their entries");
    }

    /* files in use (0.2): a loaded mod's entry whose payload the table keeps */
    {
        static char held1[DL_PATH_MAX], longname[DL_NAME_MAX + 1];
        char nw[DL_PATH_MAX], name[DL_NAME_MAX + 1];
        unsigned s0, b0, s1, b1;
        int k;
        CHECK(upload("use/p.elemod", 4000, 9, &why) == 0, "a payload mod's file");
        CHECK(upload("old/p.elemod", 4000, 9, &why) == 0, "... in a second folder too");
        path_of(held1, ".lib/p.elemod", "");
        held_paths[0] = held1;
        CHECK((perm_of("use/p.elemod") & P_CLEAR) && (perm_of("use/p.elemod") & P_WRITE)
              && (listed_perm("use", "p.elemod") & P_CLEAR), "its entry in use: a pointer keeps its Clear");
        e = resolve("old/p.elemod");
        dl_change(fn(copy_entry(e), E_CHANGE), 0);
        CHECK(dl_fs_file_size(held1) == 4000 && !strcmp(dl_note, "deleted old/p.elemod"),
              "... which takes the link, never the entry in use");
        ds_file(held1, &s0, &b0);
        path_of(nw, ".lib/p.elemod", ".new");
        CHECK(upload_as("use/p.elemod", ".lib/p.elemod.new", 5000, 10, 0, &why) == 0
              && !strcmp(dl_note, "pending restart: use/p.elemod"),
              "an upload over it is kept as <entry>.new, noted pending restart");
        if (*why)
            printf("  (%s)\n", why);
        ds_file(held1, &s1, &b1);
        CHECK(s1 == s0 && b1 == b0 && b1 == 4000, "... and the entry in use is where it was");
        CHECK(upload_as("use/p.elemod", ".lib/p.elemod.new", 6000, 11, 0, &why) == 0 && dl_fs_file_size(nw) == 6000,
              "a second upload replaces the waiting .new");
        CHECK(!mv("use/p.elemod", "use/q.elemod") && dl_fs_file_size(held1) == 4000,
              "a .mv of its pointer moves the link alone");
        CHECK(!mv("use/q.elemod", "use/p.elemod"), "... and back");
        status_text();
        CHECK(strstr(dl_status_text, "payloads: 1 kept\n") != 0, ".status carries the table's lines");
        CHECK(strstr(dl_status_text, "library: moved 0, merged 0, renamed 0, dropped 0, failed 0\n") != 0,
              "... and the boot's library line");
        held_paths[0] = 0;                /* the next boot swapped it in: an upload saves over it */
        CHECK(upload("use/p.elemod", 7000, 12, &why) == 0 && dl_fs_file_size(nw) < 0,
              "not in use, an upload saves over the entry and drops a stale .new");

        /* the longest name the store takes for a pointer: its entry (".lib/" and a file name)
         * is always shorter, with room for ".new" */
        k = DS_PATH - 1 - (int)(sizeof DL_DIR - 1);
        memset(longname, 'n', sizeof longname);
        longname[50] = longname[101] = '/';
        memcpy(longname + k - 7, ".elemod", 8);
        CHECK(upload(longname, 300, 13, &why) == 0, "a pointer with the longest name the store takes");
        if (*why)
            printf("  (%s)\n", why);
        strcpy(name, lib_of(longname));
        path_of(held1, name, "");
        held_paths[0] = held1;
        CHECK(upload_as(longname, strcat(strcpy(nw, name), ".new"), 300, 15, 0, &why) == 0,
              "... in use, its entry takes its .new");
        if (*why)
            printf("  (%s)\n", why);
        held_paths[0] = 0;
    }

    if (fails) {
        printf("FAILED %d\n", fails);
        return 1;
    }
    printf("PASSED\n");
    return 0;
}
