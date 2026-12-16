/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2 0.34: sample services (docs/ADAPTING.md, "Sample services
 * (core-ar2 0.34, Analog Rytm MKII)"; elekloader/sdk/include/analog-rytm-mk2/samples.h). Every address
 * is OS 1.74's; nothing of stock's code or tables is copied, core calls it
 * and reads its RAM.
 *
 *   - the span: the sample layer works out a voice's start and end frame
 *     each block with 0x4011bf44(STA, END, frames), called for voice 0 at
 *     0x4011c2a4 and for the others at 0x4011c84c, %a2 the track's sound
 *     block at both. Core takes its entry (samples.s) and answers a span a
 *     mod set for the track instead.
 *   - ev_sample_slot: every change of a project slot's file goes through
 *     stock's assign 0x400b719a (proj, ref, slot or -1; drive.c's
 *     core_drive_load is its entry) or its clear 0x400b730c (proj, slot;
 *     samples.s). Core compares the pool table (the project's data +0x58,
 *     16 bytes a slot) around them and sends what changed at ev_tick.
 *   - core_sample_slot_audio: the sample layer's slot table (16 bytes a
 *     slot, indexed by the slot number: +0 the audio, +4 the rate as a
 *     u16, +8 the frames, +12 the step), as 0x4011bf8a fills it when
 *     0x4009df72 loads a project slot and 0x4011c072 points an empty one
 *     at the silent dummy.
 *   - core_sample_write: a job on stock's background worker (0x40184f16,
 *     queued by 0x40033224, as the recorder's "Save recording") that
 *     writes the file with stock's writer 0x4009cf06, finds it with
 *     0x4007fb64, checks the fit with 0x4009dc44 and assigns it through
 *     0x400b719a with slot -1, as the recorder's AssignPrompt does.
 *   - core_sample_write_as: the same job with the name given: like
 *     SAMPLING's save job 0x4009d1c2 it replaces a file of that name (that
 *     job deletes it, then writes), here only after the new audio,
 *     written to a temporary name, fits; then it is renamed (0x4007bcd2).
 *   - core_sample_slot_name: the slot's reference resolved to its node
 *     (0x40080060) and the node to its path (0x4007c640), as stock's
 *     0x400bcd6a names a slot in the sound setup menu; the RAM name the
 *     load kept (0x4009cfea, 16 bytes) when the reference is stale.
 *   - core_sound_rows: the sound setup menu's constructor (0x400eef2e)
 *     adds its row 1 at 0x400ef184 (samples.s); core adds the mods' rows
 *     after it, so mods that add rows share that site through core.
 *     smpl-machines' SMPL MACH row is such an entry.
 *
 * How:
 *   - The span is double-buffered: a set fills the buffer not in use and
 *     then flips one byte, so the interrupt never reads half a span. With
 *     a span set, stock's routine is skipped for that track only.
 *   - The slot that changed is found by comparing the pool table around
 *     stock's call: the one slot for a given slot or a clear; for slot -1,
 *     the slot that holds the reference after the call and did not before
 *     (stock writes it into the one free slot it picks). Changes are kept
 *     as one bit a slot and sent at the next tick, how read from the slot
 *     then. A project load reloads its slots without the assign, so it
 *     sends none.
 *   - The write checks for an empty slot before it writes anything, picks
 *     the first <prefix>NNNN that 0x4007fb64 can't find (it answers -1 for
 *     no such file), writes with the rate given (stock's recorder always
 *     passes 48000), and deletes the file again on any failure; a slot that
 *     took the file but failed to load it is cleared. It never compacts. It
 *     reads data while it writes, so a compaction must not move it
 *     meanwhile: stock's compaction runs as a job on the same worker
 *     [inferred: that the worker is one task is not traced]. The job's
 *     std::function (storage, manager, invoker) holds &job; core's manager
 *     answers libstdc++'s operations (0 type, 1 pointer, 2 clone, 3
 *     destroy) by copying that pointer and freeing nothing.
 */

#include <stdint.h>

/* ---- stock's ---- */
#define APP() (*(volatile uint32_t *)0x419f28a8)                  /* the app, 0 before it is made */
#define APP_PROJECT ((uint32_t (*)(uint32_t))0x400ae492)            /* app -> the project manager, in %d0 */
#define EMPTY_REF ((const uint8_t *)0x4027c548)                     /* the empty slot's reference */
#define FILE_REF ((int32_t (*)(const char *, uint8_t *))0x4007fb64) /* path -> reference; -1 none */
#define FILE_WRITE ((void (*)(const char *, const void *, uint32_t, uint32_t, \
                              uint32_t, uint32_t, uint32_t))0x4009cf06)
#define FILE_DELETE ((int32_t (*)(const char *))0x4007bdde)
#define FILE_RENAME ((int32_t (*)(const char *, const char *))0x4007bcd2)   /* -1 failed */
#define REF_NODE ((int32_t (*)(const uint8_t *, uint32_t *))0x40080060)  /* <0 stale or no drive */
#define NODE_PATH ((uint32_t (*)(uint32_t, void *, char *))0x4007c640)   /* the path, inside buf; in %d0 */
#define SLOT_RAM_NAME ((uint32_t (*)(int32_t))0x4009cfea)                 /* 16 bytes, maybe no NUL; in %d0 */
#define MKDIR ((int32_t (*)(const char *))0x4007c1dc)               /* through core's guard (drive.c) */
#define FITS ((int32_t (*)(const uint8_t *))0x4009dc44)            /* 0 fits, 1 after compaction, 2 not */
/* stock's compaction, the body of the SAMPLES menu's "Defragment memory" job (0x400e4d7a)
 * and of Transfer's compaction: moves the blocks down with the audio paused and
 * re-registers the project's slots (not 0x82) */
#define COMPACT ((void (*)(void))0x4009d650)
#define WORKER ((uint32_t (*)(void))0x40184f16)                     /* the background worker, in %d0 */
#define QUEUE ((int32_t (*)(void *, const char *, void *, void *))0x40033224)
#define SLOT_CLEAR ((void (*)(void *, int32_t))0x400b730c)        /* through core's site */
#define SLOT_TABLE ((const volatile uint32_t *)0x41329e70)        /* 4 words a slot */
#define SLOT_DUMMY 0x4132a6a0                                       /* an empty slot's audio */
#define POOL 0x58                                                   /* the pool table in the project's data */
#define SLOTS 128
#define TRACKS 12

int32_t core_drive_load_stock(void *, uint32_t *, int32_t);        /* drive.s */
void core_sample_clear_stock(void *, int);                          /* slots.s */

static unsigned short irq_mask(void)
{
    unsigned short sr;
    __asm__ volatile("move.w %%sr,%0\n\tmove.w #0x2700,%%sr" : "=d"(sr) : : "memory");
    return sr;
}

static void irq_restore(unsigned short sr)
{
    __asm__ volatile("move.w %0,%%sr" : : "d"(sr) : "memory");
}

/* ================================ the span ================================ */

/* read by the site (samples.s) in the audio interrupt: sel 0 none, 1 or 2
 * the buffer that holds the span; a writer fills the other and then flips
 * sel, one byte, so the interrupt never sees half a span */
volatile uint8_t core_span_sel[TRACKS];
volatile int32_t core_span_v[TRACKS][2][2];

/* a span core_sample_span_next armed, for the track's next loop point */
volatile uint8_t core_span_pend_on[TRACKS];     /* samples.s reads it (R2) */
static volatile int32_t span_pend[TRACKS][2];

static void span_put(int32_t track, int32_t start, int32_t end)
{
    int b = core_span_sel[track] == 1;          /* the buffer not in use */
    core_span_v[track][b][0] = start;
    core_span_v[track][b][1] = end;
    core_span_sel[track] = (uint8_t)(b + 1);
}

int32_t core_sample_span_set(int32_t track, int32_t start, int32_t end)
{
    if ((uint32_t)track >= TRACKS || start < 0 || end < 0)
        return -1;
    core_span_pend_on[track] = 0;
    span_put(track, start, end);
    return 0;
}

int32_t core_sample_span_next(int32_t track, int32_t start, int32_t end)
{
    if ((uint32_t)track >= TRACKS || start < 0 || end < 0)
        return -1;
    if (!core_span_sel[track]) {                /* no span yet: there is no loop to wait for */
        span_put(track, start, end);
        return 0;
    }
    core_span_pend_on[track] = 0;
    span_pend[track][0] = start;
    span_pend[track][1] = end;
    core_span_pend_on[track] = 1;
    return 0;
}

int32_t core_sample_span_pending(int32_t track)
{
    return (uint32_t)track < TRACKS && core_span_pend_on[track];
}

void core_sample_span_clear(int32_t track)
{
    if ((uint32_t)track < TRACKS) {
        core_span_pend_on[track] = 0;
        core_span_sel[track] = 0;
    }
}

/* the voice records of the sample layer (page2-playhead trace, 2.2) */
#define VOICE_OF ((const volatile uint8_t *)0x4025a3a0)   /* track -> voice */
#define VOICE_OWNER ((const volatile uint8_t *)0x40291138) /* voice -> track (stock's test) */
#define VREC(v) ((volatile uint8_t *)(0x80005b30 + 0x5c * (v)))
#define V_POS 4                         /* long: the position, an absolute frame of the slot */
#define V_FRAMES 0x14                   /* long: the slot's frames */
#define V_PLAYING 0x28
#define V_CROSSING 0x29                 /* the last block split at the loop end */
#define MIN_SPAN 0x8d                   /* stock keeps end at least this far past start */

/* samples.s, the span site, in the audio interrupt with the track's span
 * set: the span to answer (start in the high word, end in the low), after
 * the moves a live change needs on the track's own voice, whose position
 * and crossing flag still hold the end of its previous block:
 *   - a span armed by core_sample_span_next takes over at the loop point:
 *     on the block where stock wraps, the position is moved so that the
 *     wrap lands on the new span's start plus the overshoot (forward), or
 *     its end less it (backwards). Forward, while armed, the old span's
 *     start is answered as the new one's when it lies 141 frames or more
 *     before the old end, so the split block's second part already comes
 *     from the new start, exact to the frame; else that part (at most one
 *     block) is the old start's audio;
 *   - an end moved below the position (forward), or the top moved below it
 *     (backwards, which stock does not catch), puts the position on the
 *     loop point, so stock's wrap loops at once.
 * Static reading of the trace (page2-playhead trace, 3), not yet proven. */
uint64_t core_span_answer(int32_t t)
{
    int s = core_span_sel[t];
    int32_t start = core_span_v[t][s - 1][0], end = core_span_v[t][s - 1][1];
    unsigned v = VOICE_OF[t];
    volatile uint8_t *r;
    int32_t pos, frames, top;
    int cross;
    if (v >= 8 || VOICE_OWNER[v] != (unsigned)t)
        goto out;
    r = VREC(v);
    if (!r[V_PLAYING])
        goto out;
    pos = *(volatile int32_t *)(r + V_POS);
    frames = *(volatile int32_t *)(r + V_FRAMES);
    cross = r[V_CROSSING];
    if (end >= start) {                         /* forward: [start, end) */
        top = end < start + MIN_SPAN ? start + MIN_SPAN : end;
        if (top > frames)
            top = frames;
        if (core_span_pend_on[t]) {
            int32_t ns = span_pend[t][0], ne = span_pend[t][1];
            if (cross && pos >= top) {          /* stock wraps in this block */
                core_span_pend_on[t] = 0;
                span_put(t, ns, ne);
                if (ne >= ns)
                    *(volatile int32_t *)(r + V_POS) = pos - top + ne;
                start = ns;
                end = ne;
                goto out;
            }
            if (ne >= ns && ns <= top - MIN_SPAN)
                start = ns;                     /* the split's second part from the new start */
            goto out;
        }
        if (!cross && pos >= top)
            *(volatile int32_t *)(r + V_POS) = top;     /* wraps to start at once */
    } else {                                    /* backwards: [end, start], downwards */
        if (core_span_pend_on[t]) {
            int32_t ns = span_pend[t][0], ne = span_pend[t][1];
            if (cross && pos < end) {
                core_span_pend_on[t] = 0;
                span_put(t, ns, ne);
                if (ne < ns)
                    *(volatile int32_t *)(r + V_POS) = pos - end + ne;
                start = ns;
                end = ne;
            }
            goto out;
        }
        if (pos > start || (!cross && pos < end))
            *(volatile int32_t *)(r + V_POS) = end - 1;  /* wraps to the top at once */
    }
out:
    return (uint64_t)(uint32_t)start << 32 | (uint32_t)end;
}

int32_t core_sample_span_get(int32_t track, int32_t *start, int32_t *end)
{
    int s;
    if ((uint32_t)track >= TRACKS || !(s = core_span_sel[track]))
        return 0;
    if (start)
        *start = core_span_v[track][s - 1][0];
    if (end)
        *end = core_span_v[track][s - 1][1];
    return 1;
}

/* ============================== ev_sample_slot ============================= */

#define CORE_SAMPLE_ASSIGNED 1
#define CORE_SAMPLE_CLEARED 2
typedef void (*ev_sample_slot_t)(int32_t slot, int32_t how);
extern const ev_sample_slot_t ev_sample_slot[];

static volatile uint32_t changed[SLOTS / 32];   /* slots to tell at the next tick */

/* the project manager's pool table (16 bytes a slot), 0 for none */
static uint8_t *pool(void *proj)
{
    uint32_t (*data)(void *);
    uint8_t *d;
    if (!proj)
        return 0;
    data = (uint32_t (*)(void *))(*(void ***)proj)[0x28 / 4];
    d = (uint8_t *)data(proj);         /* stock answers in %d0 only */
    return d ? d + POOL : 0;
}

static void *project(void)
{
    uint32_t app = APP();
    return app ? (void *)APP_PROJECT(app) : 0;
}

static int same(const uint8_t *a, const uint8_t *b)
{
    int i;
    for (i = 0; i < 16; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

static void copy16(uint8_t *to, const uint8_t *from)
{
    int i;
    for (i = 0; i < 16; i++)
        to[i] = from[i];
}

static void mark(int32_t slot)
{
    unsigned short sr = irq_mask();
    changed[slot / 32] |= 1u << (slot % 32);
    irq_restore(sr);
}

/* ---- the play position of a track's sample voice (page2-playhead-trace.md
 * section 2): the voice 0x4025a3a0[track], the track's own only while
 * 0x40291138[voice] == track (stock's SMPL page test); its position, an
 * absolute frame index into the slot it plays, and playing, read as stock's
 * page reads them */
#define VOICE_OF ((const volatile uint8_t *)0x4025a3a0)
#define VOICE_TRACK ((const volatile uint8_t *)0x40291138)
#define VOICE_PLAYING ((int32_t (*)(uint32_t))0x4011cfa2)
#define VOICE_POS ((uint32_t (*)(uint32_t))0x4011cf8c)

int32_t core_sample_voice_pos(int32_t track, uint32_t *frame)
{
    uint32_t v;
    if (track < 0 || track >= 12)
        return -1;
    v = VOICE_OF[track];
    if (VOICE_TRACK[v] != (uint8_t)track || !VOICE_PLAYING(v))
        return 0;
    if (frame)
        *frame = VOICE_POS(v);
    return 1;
}

int32_t core_sample_slot_ref(int32_t slot, uint8_t out[16])
{
    uint8_t *t;
    if ((uint32_t)slot >= SLOTS || !(t = pool(project())))
        return -1;
    copy16(out, t + 16 * slot);
    return !same(out, EMPTY_REF);
}

struct core_sample_audio {
    const int16_t *data;
    uint32_t frames;
    uint32_t rate;
};

int32_t core_sample_slot_audio(int32_t slot, struct core_sample_audio *out)
{
    const volatile uint32_t *e;
    uint32_t data, rate, frames;
    unsigned short sr;
    if (slot < 1 || slot >= SLOTS || !out)
        return -1;
    e = SLOT_TABLE + 4 * slot;
    sr = irq_mask();
    data = e[0];
    rate = e[1] >> 16;
    frames = e[2];
    irq_restore(sr);
    if (data == SLOT_DUMMY || !frames)
        return 0;
    out->data = (const int16_t *)data;
    out->frames = frames;
    out->rate = rate ? rate : 48000;
    return 1;
}

/* the file name of a slot's file: the last part of the path its reference
 * resolves to (0x40080060, then 0x4007c640, which copies a 0x114-byte
 * entry record into its first buffer and the path into its 0x100-byte
 * second, as stock's 0x400bcd6a gives them); a reference that no longer resolves gives the name
 * the slot was loaded with (0x4009cfea, 16 bytes, no NUL at 16) */
static uint32_t node_entry[0x114 / 4];   /* stock's record is 0x114 bytes, not 0x100 */
static char node_path[0x100];

int32_t core_sample_slot_name(int32_t slot, char *out, int32_t max)
{
    uint8_t ref[16];
    uint32_t node;
    const char *p = 0, *q;
    int32_t n, lim = 0x100;
    if (slot < 1 || !out || max < 1 || core_sample_slot_ref(slot, ref) != 1)
        return -1;
    if (REF_NODE(ref, &node) >= 0 && (p = (const char *)NODE_PATH(node, node_entry, node_path))) {
        for (q = p; *q; q++)
            if (*q == '/')
                p = q + 1;
    } else {
        p = (const char *)SLOT_RAM_NAME(slot);
        lim = 16;
    }
    if (!p || !*p)
        return -1;
    for (n = 0; n < lim && p[n] && n < max - 1; n++)
        out[n] = p[n];
    out[n] = 0;
    return n;
}

/* stock's assign with the slot it changed in *got (-1 none) */
static int32_t load(void *proj, uint32_t *ref, int32_t slot, int32_t *got)
{
    uint8_t *t = pool(proj), before[16];
    uint32_t was[SLOTS / 32];           /* -1: the slots that didn't hold ref */
    int32_t r, s;
    *got = -1;
    if (!t || !ref)
        return core_drive_load_stock(proj, ref, slot);
    if (slot >= 0) {
        if (slot >= SLOTS)
            return core_drive_load_stock(proj, ref, slot);
        copy16(before, t + 16 * slot);
        r = core_drive_load_stock(proj, ref, slot);
        if (!same(before, t + 16 * slot))
            *got = slot;
        return r;
    }
    /* -1: stock writes ref into the free slot it picks, so that slot is
     * the one that holds ref now and didn't before */
    for (s = 0; s < SLOTS / 32; s++)
        was[s] = 0;
    for (s = 0; s < SLOTS; s++)
        if (!same(t + 16 * s, (const uint8_t *)ref))
            was[s / 32] |= 1u << (s % 32);
    r = core_drive_load_stock(proj, ref, slot);
    for (s = 0; s < SLOTS; s++)
        if ((was[s / 32] >> (s % 32) & 1) && same(t + 16 * s, (const uint8_t *)ref)) {
            *got = s;
            break;
        }
    return r;
}

/* drive.c's core_drive_load, for a stock file reference */
int32_t core_sample_load(void *proj, uint32_t *ref, int32_t slot)
{
    int32_t got, r = load(proj, ref, slot, &got);
    if (got >= 0)
        mark(got);
    return r;
}

/* 0x400b730c(proj, slot): slots.c's core_sample_clear calls this in place
 * of stock's clear, so the slot it empties gets its ev_sample_slot */
void core_sample_clear_seen(void *proj, int slot)
{
    uint8_t *t = pool(proj), before[16];
    if (!t || (uint32_t)slot >= SLOTS) {
        core_sample_clear_stock(proj, slot);
        return;
    }
    copy16(before, t + 16 * slot);
    core_sample_clear_stock(proj, slot);
    if (!same(before, t + 16 * slot))
        mark(slot);
}

/* ============================ core_sample_write ============================ */

#define CORE_SAMPLE_NO_NAME (-2)
#define CORE_SAMPLE_NO_FILE (-3)
#define CORE_SAMPLE_COMPACT (-4)
#define CORE_SAMPLE_FULL (-5)
#define CORE_SAMPLE_NO_SLOT (-6)
#define CORE_SAMPLE_LOAD (-7)
typedef void (*core_sample_done_t)(void *ctx, int32_t result);

#define CORE_SAMPLE_NAME_MAX 60         /* SAMPLING's FILE NAME's longest */

static const char dir[] = "/recorded";
static const char tmp[] = "/recorded/~core-write.tmp";

static struct {
    volatile int32_t state;             /* 0 idle, 1 queued or running, 2 done */
    int32_t result;
    const int16_t *data;
    uint32_t frames, rate;
    core_sample_done_t done;
    void *ctx;
    int exact;                          /* core_sample_write_as: path is the name */
    char path[sizeof dir + 1 + CORE_SAMPLE_NAME_MAX];
    uint32_t ref[4];
} job;

/* stock's functor: 8 bytes of storage, its manager and its invoker (the
 * job's: (&storage) -> 0). The storage holds &job, which is static, so
 * copies are copies of the pointer and nothing is freed. */
struct functor {
    void *st[2];
    void *mgr;
    void *inv;
};

static const uint32_t job_type[2];      /* the type a manager reports, ours */

static uint32_t job_mgr(void **out, void *const *in, uint32_t op)
{
    if (op == 0)
        *out = (void *)job_type;
    else if (op == 1 || op == 2)
        *out = *in;                     /* move, clone */
    return 0;                           /* 3, destroy: nothing */
}

static int free_slot(const uint8_t *t)
{
    int s;
    for (s = 1; s < SLOTS; s++)
        if (same(t + 16 * s, EMPTY_REF))
            return 1;
    return 0;
}

/* the name, the next free /recorded/<prefix>NNNN */
static int name(void)
{
    char *p = job.path;
    uint8_t ref[16];
    int i, n, at;
    while (*p && *p != 0x7f)
        p++;                            /* past the prefix (0x7f marks its end) */
    at = (int)(p - job.path);
    for (n = 0; n < 10000; n++) {
        job.path[at] = (char)('0' + n / 1000);
        job.path[at + 1] = (char)('0' + n / 100 % 10);
        job.path[at + 2] = (char)('0' + n / 10 % 10);
        job.path[at + 3] = (char)('0' + n % 10);
        job.path[at + 4] = 0;
        if (FILE_REF(job.path, ref) == -1)
            return 1;
    }
    for (i = at; i < at + 5; i++)
        job.path[i] = 0;
    return 0;
}

/* the fit check for job.ref; when it fits only after a compaction, the
 * compaction runs here, in the job, as the SAMPLES menu's load runs its
 * "Defragment memory" job before it loads (0x400eaec8, fit 1), and the
 * check is made again: 0 fits, 1 still needs one, 2 full */
static int32_t fits_after_compact(void)
{
    int32_t fit = FITS((const uint8_t *)job.ref);
    if (fit == 1) {
        COMPACT();
        fit = FITS((const uint8_t *)job.ref);
    }
    return fit;
}

/* core_sample_write_as's file: a name not taken is written as it is; a
 * taken one is replaced, as SAMPLING's SAVE replaces it (0x4009d1c2:
 * delete, then write), but only once the new audio is known to fit: it is
 * written to tmp first, checked, and then put in the old file's place, so
 * a refusal leaves the old file as it was. 0, or a result; job.ref is the
 * file's reference. */
static int32_t replace(void)
{
    const char *at = job.path;
    int32_t fit, taken = FILE_REF(job.path, (uint8_t *)job.ref) != -1;
    if (taken) {
        FILE_DELETE(tmp);
        at = tmp;
    }
    FILE_WRITE(at, job.data, job.frames * 2, job.rate, 0, 0, 0x7f);
    if (FILE_REF(at, (uint8_t *)job.ref) == -1)
        return CORE_SAMPLE_NO_FILE;
    fit = fits_after_compact();
    if (fit) {
        FILE_DELETE(at);
        return fit == 1 ? CORE_SAMPLE_COMPACT : CORE_SAMPLE_FULL;
    }
    if (taken) {
        FILE_DELETE(job.path);
        if (FILE_RENAME(tmp, job.path) == -1) {
            FILE_DELETE(tmp);
            return CORE_SAMPLE_NO_FILE;
        }
        if (FILE_REF(job.path, (uint8_t *)job.ref) == -1)
            return CORE_SAMPLE_NO_FILE;
    }
    return 0;
}

static int32_t write_file(void)
{
    void *proj = project();
    uint8_t *t = pool(proj);
    int32_t got, ok, fit;
    if (!t || !free_slot(t))
        return CORE_SAMPLE_NO_SLOT;
    MKDIR(dir);
    if (job.exact) {
        int32_t r = replace();
        if (r)
            return r;
    } else {
        if (!name())
            return CORE_SAMPLE_NO_NAME;
        FILE_WRITE(job.path, job.data, job.frames * 2, job.rate, 0, 0, 0x7f);
        if (FILE_REF(job.path, (uint8_t *)job.ref) == -1)
            return CORE_SAMPLE_NO_FILE;
        fit = fits_after_compact();
        if (fit) {
            FILE_DELETE(job.path);
            return fit == 1 ? CORE_SAMPLE_COMPACT : CORE_SAMPLE_FULL;
        }
    }
    ok = load(proj, job.ref, -1, &got) & 0xff;
    if (got >= 0)
        mark(got);
    if (got < 0) {
        FILE_DELETE(job.path);
        return CORE_SAMPLE_NO_SLOT;
    }
    if (!ok) {
        SLOT_CLEAR(proj, got);
        FILE_DELETE(job.path);
        return CORE_SAMPLE_LOAD;
    }
    return got;
}

/* the job, in the worker's task */
static int32_t job_run(void **st)
{
    (void)st;
    job.result = write_file();
    job.state = 2;
    return 0;
}

int32_t core_sample_write(const char *prefix, const int16_t *data, uint32_t frames,
                          uint32_t rate, core_sample_done_t done, void *ctx)
{
    struct functor f = {{(void *)&job, 0}, (void *)job_mgr, (void *)job_run};
    struct functor none = {{0, 0}, 0, 0};
    void *w;
    int i, n;
    if (job.state || !prefix || !data || !frames || frames > 0x2000000 || !done)
        return -1;
    for (n = 0; prefix[n]; n++) {
        char c = prefix[n];
        if (n >= 6 || !((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_'))
            return -1;
    }
    if (!n || !(w = (void *)WORKER()))
        return -1;
    for (i = 0; dir[i]; i++)
        job.path[i] = dir[i];
    job.path[i++] = '/';
    for (n = 0; prefix[n]; n++)
        job.path[i++] = prefix[n];
    job.path[i] = 0x7f;
    job.exact = 0;
    job.data = data;
    job.frames = frames;
    job.rate = rate ? rate : 48000;
    job.done = done;
    job.ctx = ctx;
    job.state = 1;
    QUEUE(w, "Mod sample write", &f, &none);
    return 0;
}

int32_t core_sample_write_as(const char *name, const int16_t *data, uint32_t frames,
                             uint32_t rate, core_sample_done_t done, void *ctx)
{
    struct functor f = {{(void *)&job, 0}, (void *)job_mgr, (void *)job_run};
    struct functor none = {{0, 0}, 0, 0};
    void *w;
    int i, n;
    if (job.state || !name || !data || !frames || frames > 0x2000000 || !done)
        return -1;
    for (n = 0; name[n]; n++)
        if (n >= CORE_SAMPLE_NAME_MAX || name[n] == '/' || (unsigned char)name[n] < 0x20
            || (unsigned char)name[n] > 0x7e)
            return -1;
    if (!n || (name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2]))))
        return -1;
    if (!(w = (void *)WORKER()))
        return -1;
    for (i = 0; dir[i]; i++)
        job.path[i] = dir[i];
    job.path[i++] = '/';
    for (n = 0; name[n]; n++)
        job.path[i++] = name[n];
    job.path[i] = 0;
    job.exact = 1;
    job.data = data;
    job.frames = frames;
    job.rate = rate ? rate : 48000;
    job.done = done;
    job.ctx = ctx;
    job.state = 1;
    QUEUE(w, "Mod sample write", &f, &none);
    return 0;
}

/* ================================ the tick ================================ */

/* ev_tick (UI task): the slots that changed, then a write that finished */
void core_samples_tick(void *ctrl)
{
    const ev_sample_slot_t *f;
    uint32_t c[SLOTS / 32];
    uint8_t ref[16];
    unsigned short sr;
    int32_t s, how;
    (void)ctrl;
    sr = irq_mask();
    for (s = 0; s < SLOTS / 32; s++) {
        c[s] = changed[s];
        changed[s] = 0;
    }
    irq_restore(sr);
    for (s = 0; s < SLOTS; s++)
        if (c[s / 32] >> (s % 32) & 1) {
            how = core_sample_slot_ref(s, ref) > 0 ? CORE_SAMPLE_ASSIGNED : CORE_SAMPLE_CLEARED;
            for (f = ev_sample_slot; *f; f++)
                (*f)(s, how);
        }
    if (job.state == 2) {
        core_sample_done_t d = job.done;
        job.state = 0;                  /* done may start the next write */
        d(job.ctx, job.result);
    }
}

/* ============================= core_sound_rows ============================ */

typedef void *(*core_sound_row_t)(void *view);
extern const core_sound_row_t core_sound_rows[];

/* samples.s, as the sound setup menu is built, after its row 1: add
 * (stock's 0x400727f2, the constructor's %a5) each mod's row */
void core_sound_rows_add(void (*add)(void *, void *), void *view)
{
    const core_sound_row_t *f;
    void *row;
    for (f = core_sound_rows; *f; f++)
        if ((row = (*f)(view)))
            add(view, row);
}

/* ============================ core_sample_marks =========================== */

typedef int32_t (*core_sample_marks_t)(void *view, int32_t *start, int32_t *end, int32_t *frames);
extern const core_sample_marks_t core_sample_marks[];

#define SAMPLE_DRAW ((void (*)(void *, void *))0x400d2004)
#define VIEW_WAVE 0x8c                  /* non-0: the waveform page (page 2) */
#define WIDGET 0x190                    /* the waveform widget (0x4006cb16 draws it) */
#define W_SLOT 0                        /* its words: the slot */
#define W_STA 1                         /* STA's column */
#define W_END 2                         /* END's; no END line when it equals STA's */
#define W_SCALE 9                       /* +0x24: columns across (0x7b) */
#define OFF (-0x1000)                   /* off the screen: the line routines clip it */

static int32_t marks_col(int32_t frame, int32_t frames, int32_t scale)
{
    if (frame < 0 || frames <= 0)
        return OFF;
    if (frame > frames)
        frame = frames;
    /* frame * scale / frames, kept in 32 bits for 64 MB of audio */
    return (int32_t)((uint32_t)(frame >> 4) * (uint32_t)scale / (uint32_t)((frames >> 4) + 1));
}

/* pages.s, core_sample_draw: on the SAMPLE view's page 2, the first mod
 * that answers 1 puts its own frames where stock's STA and END lines go,
 * for this draw only; stock's playhead is left as it is */
typedef void (*core_sample_overdraw_t)(void *view, void *gfx);
extern const core_sample_overdraw_t core_sample_overdraw[];
int core_wave_begin(void *view, int32_t *w);    /* wave.c */
int32_t core_sample_wave_range(void *view, uint32_t *start, uint32_t *end);   /* wave.c */

void core_sample_marks_draw(void *view, void *gfx)
{
    const core_sample_marks_t *f;
    const core_sample_overdraw_t *o;
    int32_t *w = (int32_t *)((char *)view + WIDGET), sta, end, start, stop, frames, slot;
    uint32_t rs = 0, re = 0;
    int ranged;
    if (!*(int32_t *)((char *)view + VIEW_WAVE)) {
        SAMPLE_DRAW(view, gfx);
        return;
    }
    slot = w[W_SLOT];
    ranged = core_wave_begin(view, w);  /* wave.c: a mod's range of the slot, widget +0 swapped */
    if (ranged)
        core_sample_wave_range(view, &rs, &re);
    for (f = core_sample_marks; *f; f++)
        if ((*f)(view, &start, &stop, &frames) == 1)
            break;
    if (*f) {
        sta = w[W_STA];
        end = w[W_END];
        if (ranged) {                   /* the marks' frames as a part of the range: one
                                         * off (< 0) or before it stays off, and an END
                                         * equal to STA stays equal (no END line). GS104's
                                         * emulator check: an off END became frame 0 and
                                         * drew a line at column 0 */
            int same = stop == start;
            start = start < (int32_t)rs ? -1 : start - (int32_t)rs;
            stop = same ? start : stop < (int32_t)rs ? -1 : stop - (int32_t)rs;
            frames = (int32_t)(re - rs);
        }
        w[W_STA] = marks_col(start, frames, w[W_SCALE]);
        w[W_END] = stop == start ? w[W_STA] : marks_col(stop, frames, w[W_SCALE]);
        SAMPLE_DRAW(view, gfx);
        w[W_STA] = sta;                 /* stock's again: its setters compare against them */
        w[W_END] = end;
    } else
        SAMPLE_DRAW(view, gfx);
    if (ranged)
        w[W_SLOT] = slot;               /* stock's slot again, next to STA and END */
    /* the mods' own drawing over page 2, inside the view's draw: under any
     * popup or overlay drawn after it, as stock's page content is */
    for (o = core_sample_overdraw; *o; o++)
        (*o)(view, gfx);
}

/* ============================== the rate ================================ */

/* (0.34) core_sample_rate_set (samples.h). The sample layer works
 * out every voice's step each block in 0x4011c1e0 (0x4011c5f4..0x4011c696,
 * the loop over the voices 0x40291138 lists): from the track's note, TUN and
 * FIN (its block's words, modulated), clamped to 0..48 semitones, through
 * the table at 0x40228f14 (index 0..8192, 4096 unity) times the slot's rate
 * factor (R + 0x18, R = 0x80005b30 + 0x5c v), and stores it at R + 0x0c
 * (0x4011c68c). The resampler (0x4011c6b8) runs 64 sub-steps a block, so a
 * step of 0.5 (4.28: 0x08000000) at a 48 kHz slot plays at unity. samples.s
 * takes the two instructions before the store (0x4011c686) and asks
 * core_rate_step for a track with a rate set; the step it answers is
 * stored instead, this block only, so the rate must stay set.
 *
 * One word a track holds the mode (bits 31..30: 1 a ratio of the slot's
 * base rate, 2 a ratio of stock's own step) and the ratio (Q16), so the
 * interrupt never reads half a setting. A PITCH
 * setting is turned into its ratio when it is set, through stock's table.
 * The step is capped at 0x20000000 (4x at 48 kHz): stock's own top, and
 * what the block's fetch (two 72-frame segments from pos & ~7, so at least
 * 137 frames) holds with 64 sub-steps and the 4-tap interpolation's 3. */
#define RATE_MODE_SHIFT 30
#define RATE_RATIO_MAX 0x3fffffffu
#define STEP_MAX 0x20000000u
#define PITCH_TABLE ((const volatile uint32_t *)0x40228f14)   /* 8193 longs, [I] */
#define PITCH_UNITY 4096
#define PITCH_MAX 0x300000                                     /* 48 semitones, 16.16 */

volatile uint32_t core_rate_w[TRACKS];      /* 0: stock's step */
/* 0xffffffff / ratio - 1 for the ratio core_rate_step uses, worked out at
 * the set, not every block (comparison F2) */
static volatile uint32_t rate_lim[TRACKS];

static void rate_put(int32_t track, uint32_t w)
{
    uint32_t r = w & RATE_RATIO_MAX;
    if (r > 0x7ffff)
        r = 0x7ffff;
    core_rate_w[track] = 0;             /* stock's step while the pair changes */
    rate_lim[track] = 0xffffffffu / (r ? r : 1) - 1;
    core_rate_w[track] = w;
}

int32_t core_sample_rate_set(int32_t track, int32_t mode, int32_t value)
{
    uint32_t ratio, e;
    if ((uint32_t)track >= TRACKS)
        return -1;
    switch (mode) {
    case 0:                                 /* CORE_RATE_STOCK */
        core_rate_w[track] = 0;
        return 0;
    case 1:                                 /* CORE_RATE_RATIO */
        if (value <= 0)
            return -1;
        ratio = (uint32_t)value;
        break;
    case 2:                                 /* CORE_RATE_PITCH: stock's clamp and table */
        if (value < 0)
            value = 0;
        if (value > PITCH_MAX)
            value = PITCH_MAX;
        e = PITCH_TABLE[PITCH_UNITY];       /* unity's entry: 0x20000000 [I, read checks it] */
        if (e < 0x1f000000u || e > 0x21000000u)
            ratio = 0x10000;                /* not the table expected: unity */
        else
            ratio = PITCH_TABLE[(uint32_t)value / 384] / (e >> 16);   /* Q16 of unity's */
        break;
    case 3:                                 /* CORE_RATE_SCALE: times stock's step */
        if (value <= 0)
            return -1;
        ratio = (uint32_t)value;
        break;
    default:
        return -1;
    }
    if (ratio > RATE_RATIO_MAX)
        ratio = RATE_RATIO_MAX;
    if (!ratio)
        ratio = 1;
    rate_put(track, ((mode == 3 ? 2u : 1u) << RATE_MODE_SHIFT) | ratio);
    return 0;
}

/* samples.s, in the audio interrupt: the step for a track with a rate set.
 * base is the voice's R + 0x18 (the slot's rate factor; 0x40000000 at 48
 * kHz, so base / 8 is a step of 0.5, unity). No MAC: the loop's next
 * mac.l counts on ACC0 = 0 and MACSR as stock left them. */
/* the last step each track answered, for the rate word and stock's step it
 * came from: a voice whose step hasn't moved gets it back without the
 * multiply (comparison, GS118 rerun). Audio side only. */
volatile uint32_t core_rate_memo[TRACKS][4];  /* {w, b, s, -}: samples.s checks it first (R3) */

uint32_t core_rate_step(uint32_t step, uint32_t track, uint32_t base)
{
    uint32_t w = core_rate_w[track], ratio, b, hi, lo, s;
    if (!w)
        return step;
    b = w >> RATE_MODE_SHIFT == 2 ? step : base >> 3;  /* stock's step (SCALE), or unity's */
    if (w == core_rate_memo[track][0] && b == core_rate_memo[track][1])
        return core_rate_memo[track][2];
    ratio = w & RATE_RATIO_MAX;
    if (ratio > 0x7ffff)                    /* past 8x: the cap below holds anyway */
        ratio = 0x7ffff;
    hi = b >> 16;
    lo = b & 0xffff;
    if (hi >= rate_lim[track])         /* 0xffffffff / ratio - 1 */
        s = STEP_MAX;                       /* past the cap anyway (a fast step, SCALE) */
    else
        s = hi * ratio + ((lo * (ratio >> 3)) >> 13);   /* b * ratio >> 16, in 32 bits */
    if (s > STEP_MAX)
        s = STEP_MAX;
    core_rate_memo[track][0] = 0;           /* the word last: a half-written memo never matches */
    core_rate_memo[track][1] = b;
    core_rate_memo[track][2] = s;
    core_rate_memo[track][0] = w;
    return s;
}
