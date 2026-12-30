/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.13: the screen calls (README, "Screen calls (0.13)";
 * elekloader/sdk/include/analog-rytm-mk2/screen.h). Every address is OS
 * 1.74's; nothing of stock's code or glyphs is copied, core calls it.
 *
 *   - text in stock's 17 fonts, drawn by stock's own text routine, and a
 *     bitmap record over a mod's own buffers to draw into;
 *   - a key event handed to stock alone (Brain::key), later or from inside
 *     ev_key;
 *   - keys held while one of stock's wait popups covers a background job
 *     (0.32, "wait popups" below);
 *   - whether a stock overlay or window is on the view stack;
 *   - the TRK LEVEL readout's window after a LEVEL turn reached stock, and
 *     a copy of the header field it shows in;
 *   - stock's progress box (the one COPYING SOUNDS opens): open, fill, close.
 *
 * All but core_progress_set are for the UI task (ev_tick, ev_draw, ev_key,
 * ev_enc and what they call).
 */

#include <stdint.h>
#include "../core/pointers.h"

/* ---- stock's routines ---- */
#define BITMAP_INIT ((void (*)(void *, int, int, void *, void *))0x4006fa2e) /* owned = 0 */
/* stock returns pointers in d0, where this compiler looks for an int: every
 * routine below that returns a pointer is declared to return uintptr_t */
#define FONT_DATA ((uintptr_t (*)(const void *))0x40071be8)                  /* font -> *(font + 4) */
#define TEXT_DRAW ((void (*)(void *, const void *, int, int, int, int, const char *, const char *, ...))0x4007154c)
#define TEXT_WIDTH ((int (*)(const void *, int, const void *))0x40071bf2)  /* (font, -1, std::string *) */
#define STRING_NEW ((void (*)(void *, const char *, void *))0x401bcff0)     /* std::string(cstr, alloc) */
#define STRING_DEL ((void (*)(void *))0x401bb540)
#define FONTS 0x417e381cu                                                    /* 17 x {vtable, data} */
#define NFONTS 17
#define FONT_LIST 0x4027aa28u      /* the menus' small font (SAMPLING, the +Drive browser): font 17 */
#define KEYDISP ((int (*)(void *, void *))0x400a0336)                         /* Brain::key */

/* the progress box: ProgressWindow (0x88 bytes), its shared_ptr's count
 * (std::_Sp_counted_ptr<ProgressWindow*>), and the view controller's push */
#define OP_NEW ((uintptr_t (*)(unsigned))0x40082a40)
#define PROGRESS_CTOR ((void (*)(void *, const char *))0x40076c4a)
#define PROGRESS_SET ((void (*)(void *, int, int))0x40076bb0)
#define COUNT_NEW ((void (*)(void **, void *))0x40185926)      /* *count = a new count of 1 for win */
#define COUNT_COPY ((void (*)(void **, void *const *))0x40172162)  /* *dst = *src, one more use */
#define COUNT_RELEASE ((void (*)(void **))0x40170bd8)          /* one use less; the last frees win */
#define VIEW_PUSH ((int (*)(void *, void *, int))0x40079462)  /* (controller, &shared_ptr, 0) */
#define WIN_CLOSE 0x2c                                         /* the window's vtable: close */

/* ---- the view controller (ev_tick's and ev_draw's ctrl) ----
 * +4 its mutex, +20 the list's end node, +28 the first node; a node's +0 is
 * the next node and +8 its view. Its push (0x40079462) is where stock's
 * popups and progress boxes go (COPYING SOUNDS' 0x40078684 reaches it as
 * *(host + 100)), so windows are views on the same list. */
#define CTRL_END 20
#define CTRL_FIRST 28
#define VT_SAMPLERLED 0x4023502cu   /* SamplerLedView: the main screen's last view */
#define VT_SCALEMENU 0x401d2124u    /* ScaleMenuView (FUNC + PAGE) */
#define CODE_LO 0x40000400u
#define CODE_HI 0x402dc000u

/* ---- events ---- */
#define KEY_EVENT_SIZE 24           /* KeyEvent: vtable, +4 taken, +8 time, +12 code, +16 flags, +20 */
#define ENC_INDEX 12                /* EncoderEvent +12: the encoder, 0..7 A..H, 8 LEVEL / DATA */
#define ENC_LEVEL 8
#define LEVEL_TICKS 47              /* 2.35 s at 20 ticks a second, inside stock's ~2.4 s */

/* ---- the LEVEL readout's field: rows 0..8 (from the top), columns 0..69,
 * in a 128 x 64 bitmap: pixels at +16, 8 bytes a column, byte 7 - (row / 8)
 * holding row & 7's bit (rows count from the bottom, so the top row is byte
 * 7's bit 7 ... ) ---- */
#define FIELD_COLS 70

static void *brain;
static void *ctrl_seen;
static volatile int level_left;

/* ================================ text ==================================== */

void core_bitmap_init(void *bmp, int w, int h, void *bits, void *mask)
{
    BITMAP_INIT(bmp, w, h, bits, mask);
}

static const void *font_data(int font)
{
    if (font == NFONTS)
        return (const void *)FONT_LIST;
    if ((unsigned)font >= NFONTS)
        return 0;
    return (const void *)FONT_DATA((const void *)(FONTS + 8u * (unsigned)font));
}

void core_text_draw(void *bmp, int font, int x, int y, int align, const char *str)
{
    const void *f = font_data(font);
    if (!f || !bmp || !str)
        return;
    TEXT_DRAW(bmp, f, x, y, align & 3, (align >> 4) & 1, str, "%s", str);
}

int core_text_width(int font, const char *str)
{
    const void *f = font_data(font);
    uintptr_t s;
    char alloc;
    int w;
    if (!f || !str)
        return 0;
    STRING_NEW(&s, str, &alloc);
    w = TEXT_WIDTH(f, -1, &s);
    STRING_DEL(&s);
    return w;
}

/* the font's height and descent in pixels (its data's +6 and +4) */
int core_font_height(int font)
{
    const unsigned char *f = font_data(font);
    return f ? *(const uint16_t *)(f + 6) : 0;
}

int core_font_descent(int font)
{
    const unsigned char *f = font_data(font);
    return f ? *(const uint16_t *)(f + 4) : 0;
}

/* ================================ keys ==================================== */

/* ---- wait popups (0.32) ----
 * Stock covers some background jobs with a popup that never closes by itself
 * (DELETING... and CLEARING... in MANAGE PROJECTS, WAIT in the sound manager)
 * and closes it in the job's done step. The popup's own key handler closes it
 * when NO is let go, whatever the job is doing, and gives every other key
 * event to the view below; the done step of DELETING... and CLEARING... then
 * calls MANAGE PROJECTS through a plain pointer, closed or not. So core takes
 * every key press while such a popup is on the view list and a job is
 * pending, with every later event of that key up to its release (which may
 * come after the popup has gone), and the popup stays until the done step
 * closes it. A release whose press stock had before the popup came passes,
 * but not NO's.
 *
 *   the view list   brain +0x20 the manager; its list's end node at +0x14
 *                   (+0 the first node, +4 the last); a node's +0 the next
 *                   node, +8 its view. Windows a view opens go on the same
 *                   list.
 *   a wait popup    class PopupWindow itself (vtable 0x401d70c8, not a
 *                   subclass) whose +0x6c, the time it shows for, is 0: its
 *                   tick only counts a time above 0 down.
 *   a job pending   the worker (pointer at 0x419f2898, 0 until first used)
 *                   has a job queued or running while its queue's read
 *                   position +0x2c differs from the write position +0x3c;
 *                   the read position moves on after the done step was
 *                   posted to the UI task, in one of 256 records of 0x1c
 *                   bytes at 0x413de018 whose +0x18 is 1 from the post until
 *                   the UI task has run the step.
 */
#define BRAIN_MGR 0x20
#define MGR_END 0x14
#define VT_POPUP 0x401d70c8u
#define POPUP_TIME 0x6c
#define BGWORKER 0x419f2898u
#define BG_READ 0x2c
#define BG_WRITE 0x3c
#define DONE_RECS 0x413de018u
#define DONE_SIZE 0x1cu
#define DONE_COUNT 256u
#define DONE_PENDING 0x18u
#define KEY_CODE 12                 /* KeyEvent +12: the key */
#define KEY_FLAGS 16                /* +16: bit 0 down, 0x10 a release, bit 3 a repeat */
#define KEY_NO 0x45

static uint8_t wait_took[32];       /* a bit a key whose press core took */

static int wait_popup_up(const uint8_t *b)
{
    const uint8_t *mgr = *(const uint8_t *const *)(b + BRAIN_MGR);
    const uint32_t *n;
    int k;
    if (!mgr)
        return 0;
    n = *(const uint32_t *const *)(mgr + MGR_END);
    for (k = 0; k < 32 && n && (const uint8_t *)n != mgr + MGR_END; k++) {
        const uint32_t *v = (const uint32_t *)n[2];
        if (v && v[0] == VT_POPUP && v[POPUP_TIME / 4] == 0)
            return 1;
        n = (const uint32_t *)n[0];
    }
    return 0;
}

static int job_pending(void)
{
    const uint8_t *w = *(const uint8_t *const *)BGWORKER;
    unsigned i;
    if (w && *(const uint32_t *)(w + BG_READ) != *(const uint32_t *)(w + BG_WRITE))
        return 1;
    for (i = 0; i < DONE_COUNT; i++)
        if (*(const uint32_t *)(DONE_RECS + DONE_SIZE * i + DONE_PENDING))
            return 1;
    return 0;
}

/* nonzero when this key event is one to hold */
static int wait_hold(const void *b, const void *ev)
{
    uint32_t key, flags;
    uint8_t *m, bit;
    int down, repeat, active;
    if (!b || !ev)
        return 0;
    key = *(const uint32_t *)((const uint8_t *)ev + KEY_CODE);
    flags = *(const uint32_t *)((const uint8_t *)ev + KEY_FLAGS);
    m = &wait_took[(key >> 3) & 31];
    bit = (uint8_t)(1u << (key & 7));
    down = (flags & 1) && !(flags & 0x10);
    repeat = down && (flags & 8);
    if (*m & bit) {                 /* its press was taken: so is the rest of it */
        if (!down) {
            *m &= (uint8_t)~bit;
            return 1;
        }
        if (repeat)
            return 1;
        *m &= (uint8_t)~bit;        /* a new press: the release never came */
    }
    if (!down && key != KEY_NO)
        return 0;
    active = wait_popup_up(b) && job_pending();
    if (active && down)
        *m |= bit;
    return active;
}

/* ev_key, before every other handler: keeps the brain for core_stock_key */
int core_screen_key(void *b, void *ev)
{
    (void)ev;
    brain = b;
    return 0;
}

/* ev_key, right after core_screen_key and before every mod: a key held
 * while a wait popup covers a pending job is taken, from mods and stock */
int core_wait_key(void *b, void *ev)
{
    return wait_hold(b, ev);
}

/* the event to stock alone, as if no mod had taken it; -1 before the first
 * key event of the boot (no brain yet), else stock's answer. An event
 * core_wait_key would take is not handed on: the answer is 1, taken. */
int core_stock_key(void *ev)
{
    if (!brain || !ev)
        return -1;
    if (wait_hold(brain, ev))
        return 1;
    return KEYDISP(brain, ev);
}

/* ============================== overlays ================================== */

/* a view's class name from its RTTI (vtable - 4 -> typeinfo, +4 -> name),
 * without the length prefix; 0 when it doesn't look like one */
static const char *class_name(uint32_t vt)
{
    uint32_t ti, nm;
    const char *s;
    if (vt < CODE_LO + 4 || vt >= CODE_HI || (vt & 1))
        return 0;
    ti = *(const uint32_t *)(vt - 4);
    if (ti < CODE_LO || ti >= CODE_HI || (ti & 1))
        return 0;
    nm = *(const uint32_t *)(ti + 4);
    if (nm < CODE_LO || nm >= CODE_HI)
        return 0;
    s = (const char *)nm;
    while (*s >= '0' && *s <= '9')
        s++;
    return s;
}

static int ends(const char *s, int n, const char *x)
{
    int m = 0, i;
    while (x[m])
        m++;
    if (m > n)
        return 0;
    for (i = 0; i < m; i++)
        if (s[n - m + i] != x[i])
            return 0;
    return 1;
}

static int same(const char *s, int n, const char *x)
{
    int i;
    for (i = 0; i < n; i++)
        if (s[i] != x[i])
            return 0;
    return x[n] == 0;
}

#define K_NONE 0     /* a view that covers nothing: a pad mode's, an unknown */
#define K_VIEW 1     /* CORE_OVERLAY_VIEW */
#define K_WINDOW 2   /* CORE_OVERLAY_WINDOW */

/* the views stacked over the main screen that are not overlays: the pad
 * modes' (MUTE, CHRO, SCNE, PERF), which draw nothing over the page */
static const char *const pad_views[] = {
    "QuickMuteMenuView", "ChromPadsView", "SceneSelectView", "PerformanceView",
};
/* overlays whose names don't end in MenuView or Window */
static const char *const overlays[] = {
    "SoundBrowser", "KitBrowserView", "SongBrowserView", "NameView", "TapTempoView",
    "ProjectManager", "SoundManager", "SampleManager", "SongEditView", "SoundSlotListView",
    "SampleListView", "TwoColumnMenu", "SceneEditView", "PerformanceEditView",
    "MachineListView", "TrackSelectionView", "QuickPerformanceSelectionView",
};

static int kind_of(uint32_t vt)
{
    const char *s = class_name(vt);
    int n = 0, j;
    if (vt == VT_SCALEMENU)
        return K_VIEW;
    if (!s)
        return K_NONE;
    while (n < 48 && s[n])
        n++;
    if (n >= 48)
        return K_NONE;
    if (ends(s, n, "Window"))
        return K_WINDOW;
    for (j = 0; j < (int)(sizeof pad_views / sizeof pad_views[0]); j++)
        if (same(s, n, pad_views[j]))
            return K_NONE;
    if (ends(s, n, "MenuView"))
        return K_VIEW;
    for (j = 0; j < (int)(sizeof overlays / sizeof overlays[0]); j++)
        if (same(s, n, overlays[j]))
            return K_VIEW;
    return K_NONE;
}

/* a few classes' answers, so a tick costs a walk of the list and no names */
#define NCACHE 8
static uint32_t cache_vt[NCACHE];
static uint8_t cache_kind[NCACHE];
static unsigned cache_next;

static int kind_cached(uint32_t vt)
{
    unsigned i;
    for (i = 0; i < NCACHE; i++)
        if (cache_vt[i] == vt)
            return cache_kind[i];
    i = cache_next++ % NCACHE;
    cache_kind[i] = (uint8_t)kind_of(vt);
    cache_vt[i] = vt;
    return cache_kind[i];
}

int core_stock_overlay(void)
{
    const uint8_t *c = ctrl_seen;
    const uint32_t *n;
    int k, after = 0, bits = 0;
    if (!c)
        return 0;
    n = *(const uint32_t *const *)(c + CTRL_FIRST);
    for (k = 0; k < 32 && n && (const uint8_t *)n != c + CTRL_END; k++) {
        const uint32_t *v = (const uint32_t *)n[2];
        if (v) {
            uint32_t vt = v[0];
            int kind = vt == VT_SAMPLERLED ? K_NONE : kind_cached(vt);
            if (kind == K_WINDOW)
                bits |= 2;
            else if (kind == K_VIEW && after)
                bits |= 1;
            if (vt == VT_SAMPLERLED)
                after = 1;
        }
        n = (const uint32_t *)n[0];
    }
    if (!after)
        bits |= 4;                 /* the main screen isn't up: a whole-screen menu, or boot */
    return bits;
}

/* the topmost view on the controller's list (the list runs bottom to top),
 * a window included; 0 before the first ev_tick */
void *core_top_view(void) PTR_IN_BOTH(core_top_view);
void *core_top_view(void)
{
    const uint8_t *c = ctrl_seen;
    const uint32_t *n;
    void *top = 0;
    int k;
    if (!c)
        return 0;
    n = *(const uint32_t *const *)(c + CTRL_FIRST);
    for (k = 0; k < 32 && n && (const uint8_t *)n != c + CTRL_END; k++) {
        if (n[2])
            top = (void *)n[2];
        n = (const uint32_t *)n[0];
    }
    return top;
}

/* ============================ LEVEL readout =============================== */

/* ev_enc, after every other handler: only a turn no mod took reaches here,
 * and it goes on to stock */
int core_screen_enc(void *b, void *ev)
{
    (void)b;
    if (ev && *(const int32_t *)((const uint8_t *)ev + ENC_INDEX) == ENC_LEVEL)
        level_left = LEVEL_TICKS;
    return 0;
}

int core_level_readout(void)
{
    return level_left;
}

/* the field in a 128 x 64 bitmap: 2 bytes a column, 140 in all */
static uint8_t *pixels(void *bmp)
{
    const uint8_t *b = bmp;
    if (!b || *(const int32_t *)(b + 4) != 128 || *(const int32_t *)(b + 8) != 64)
        return 0;
    return *(uint8_t *const *)(b + 16);
}

void core_level_field_save(void *bmp, void *keep)
{
    const uint8_t *px = pixels(bmp);
    uint8_t *k = keep;
    int x;
    if (!px || !k)
        return;
    for (x = 0; x < FIELD_COLS; x++) {
        k[2 * x] = px[8 * x + 7];          /* rows 0..7 */
        k[2 * x + 1] = px[8 * x + 6] & 1;  /* row 8 */
    }
}

void core_level_field_put(void *bmp, const void *keep)
{
    uint8_t *px = pixels(bmp);
    const uint8_t *k = keep;
    int x;
    if (!px || !k)
        return;
    for (x = 0; x < FIELD_COLS; x++) {
        px[8 * x + 7] = k[2 * x];
        px[8 * x + 6] = (uint8_t)((px[8 * x + 6] & 0xfe) | (k[2 * x + 1] & 1));
    }
}

/* ============================= progress box =============================== */

#define NBOX 4
static struct {
    void *win;      /* the ProgressWindow */
    void *count;    /* core's own use of it (its shared_ptr's count) */
} box[NBOX];

int core_progress_open(const char *title)
{
    struct { void *win, *count; } sp;
    void *win, *count = 0;
    int h;
    if (!ctrl_seen)
        return -1;
    for (h = 0; h < NBOX && box[h].win; h++)
        ;
    if (h == NBOX)
        return -1;
    win = (void *)OP_NEW(0x88);
    if (!win)
        return -1;
    PROGRESS_CTOR(win, title ? title : "");
    COUNT_NEW(&count, win);
    box[h].win = win;
    box[h].count = count;
    sp.win = win;
    COUNT_COPY(&sp.count, &box[h].count);   /* the controller's own use */
    VIEW_PUSH(ctrl_seen, &sp, 0);
    COUNT_RELEASE(&sp.count);
    return h;
}

void core_progress_set(int h, int done, int total)
{
    void *win;
    if ((unsigned)h >= NBOX || !(win = box[h].win))
        return;
    PROGRESS_SET(win, done, total);
}

/* the box drawn again into bmp (ev_draw's): a mod that draws a full
 * screen in ev_draw covers the box stock drew before it, and puts it back
 * on top with this. The window's draw is its vtable's +0x10, as every
 * view's (drawAll's call). */
#define WIN_DRAW 0x10
void core_progress_draw(int h, void *bmp)
{
    void *win;
    if ((unsigned)h >= NBOX || !(win = box[h].win) || !bmp)
        return;
    (*(void (**)(void *, void *))(*(uint8_t *const *)win + WIN_DRAW))(win, bmp);
}

void core_progress_close(int h)
{
    void *win;
    if ((unsigned)h >= NBOX || !(win = box[h].win))
        return;
    (*(void (**)(void *))(*(uint8_t *const *)win + WIN_CLOSE))(win);
    box[h].win = 0;
    COUNT_RELEASE(&box[h].count);
    box[h].count = 0;
}

/* ================================= tick =================================== */

void core_screen_tick(void *ctrl)
{
    ctrl_seen = ctrl;
    if (level_left > 0)
        level_left--;
}

/* ======================= the name popup (0.34) ====================== */

/* 0x40037300(w, gfx) draws the popup at the bottom left that names a knob as
 * it turns (pages.h, core_name_popups): while the header object *(w + 0x8c)
 * is not showing UNDO POSSIBLE (0x40036512) and its timer runs
 * (0x40036122), it clears (0, 0x37)..(0x43, 0x3f) (0x40070726 mode 0),
 * draws the name, the std::string at w + 0xa0, from x 2, y 0x39 in the
 * font at w + 0x9c, as many characters as fit in 0x42 pixels (0x40071cf4
 * counts them), and XORs the box (mode -1). looks.s takes its entry; core
 * calls stock's, then the entries with the name and the pixel width of the
 * characters drawn (0x40071bf2 on a copy cut to that count), while the name
 * is showing. */
#define POPUP_UNDO ((int (*)(uint32_t))0x40036512)        /* a byte in %d0 */
#define POPUP_TIMER ((int (*)(uint32_t))0x40036122)
#define TEXT_FIT ((int (*)(const void *, int, const void *))0x40071cf4)    /* characters that fit */
#define POPUP_NAME_MAX 0x42

typedef void (*core_name_popup_t)(void *gfx, const char *name, int32_t width);

extern const core_name_popup_t core_name_popups[];      /* zero-terminated */
extern void core_name_popup_stock(void *w, void *gfx);   /* looks.s */

void core_name_popup(void *w, void *gfx)
{
    const core_name_popup_t *p;
    uint32_t hdr;
    const char *name;
    int width;
    core_name_popup_stock(w, gfx);
    if (!core_name_popups[0] || !w)
        return;
    hdr = *(const uint32_t *)((const uint8_t *)w + 0x8c);
    name = *(const char *const *)((const uint8_t *)w + 0xa0);
    if (!hdr || !name || (POPUP_UNDO(hdr) & 0xff) || !(POPUP_TIMER(hdr) & 0xff) ||
        !*(const int32_t *)(name - 0xc))
        return;
    {
        const void *font = *(const void *const *)((const uint8_t *)w + 0x9c);
        int count = TEXT_FIT(font, POPUP_NAME_MAX, (const uint8_t *)w + 0xa0);
        uintptr_t str;
        char alloc;
        STRING_NEW(&str, name, &alloc);
        width = TEXT_WIDTH(font, count, &str);      /* cuts the copy to count */
        STRING_DEL(&str);
    }
    for (p = core_name_popups; *p; p++)
        (*p)(gfx, name, width);
}
