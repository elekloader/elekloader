/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2 0.34: the
 * text prompt, stock's name screen for a mod (docs/ADAPTING.md, "Text
 * prompt (core-ar2 0.34, Analog Rytm MKII)"; elekloader/sdk/include/
 * analog-rytm-mk2/prompt.h). Every address is OS 1.74's; nothing of
 * stock's code or tables is copied, core calls it.
 *
 * Stock's NameView (FILE NAME under SAMPLING's SAVE, the kit, sound and
 * project names) is made the way SAMPLING's save job 0x4013448c makes it:
 * a make_shared block (0xb0 bytes, its vtable 0x401d1ca0, use and weak
 * counts 1, the object at +0x10 and a pointer to it at +0xc), the
 * constructor 0x400751d6(this, &title, &initial, index, max_len,
 * show_index, &done) with every by-value argument a temporary the caller
 * destroys, and the push 0x400a1ef8(0x401822f6(), &shared_ptr, 0) onto the
 * UI root's view controller.
 *
 * The view calls its std::function<void(std::string, int)> on YES with the
 * text, its trailing spaces cut (an empty text keeps the screen up), and
 * then closes; NO closes it and calls nothing. So:
 *   - YES: core's invoker gets (&functor, std::string &&, ...); it copies
 *     the text ('/' made '-') and calls the mod's done(ctx, text) there, in
 *     the view's key handler, UI task.
 *   - NO: core keeps a use of the view's shared_ptr of its own. Once the
 *     controller has let the closed view go, that use is the last one; the
 *     next ev_tick sees it, calls done(ctx, 0) if YES never came, and
 *     lets the view go. This does not depend on how often stock copies
 *     and destroys the std::function.
 * One prompt at a time: a second is refused until the first's view is let
 * go (one tick after YES or NO).
 */

#include <stdint.h>

/* ---- stock's ---- */
#define OP_NEW ((uintptr_t (*)(unsigned))0x40082a40)
#define STRING_NEW ((void (*)(void *, const char *, void *))0x401bcff0)   /* std::string(cstr, alloc) */
#define STRING_DEL ((void (*)(void *))0x401bb540)
#define FN_DEL ((void (*)(void *))0x40170b92)                             /* ~std::function */
#define FN_MGR 0x4019411au          /* std::function's manager for a plain pointer */
#define NAMEVIEW_NEW ((void (*)(void *, void *, void *, int32_t, int32_t, int32_t, void *))0x400751d6)
#define NAMEVIEW_BLOCK_VT 0x401d1ca0u                                     /* its make_shared block */
#define NAMEVIEW_BLOCK 0xb0
#define NAMEVIEW_AT 0x10
#define UI_ROOT ((uint32_t (*)(void))0x401822f6)                          /* in %d0 */
#define UI_PUSH ((uint32_t (*)(uint32_t, void *, int32_t))0x400a1ef8)     /* 0: no controller */
#define COUNT_RELEASE ((void (*)(void **))0x40170bd8)                     /* one use less; the last frees */
#define BLOCK_USE 4                 /* the block's use count */
#define MAX_TEXT 0x80               /* stock's longest: the SAMPLES +Drive rename */

typedef void (*core_text_done_t)(void *ctx, const char *text);

struct fn { const void *payload[2]; uint32_t mgr; const void *invoke; };

static struct {
    core_text_done_t done;
    void *ctx;
    int invoked;
    void *view;                     /* our shared_ptr<NameView>: the view, its block */
    void *block;                    /* 0: no prompt */
} pr;

static char text[MAX_TEXT + 1];

/* the view's std::function: (&functor, std::string &&name, int &&index);
 * the string is one pointer, to its characters */
static void prompt_yes(void *functor, const char *const *name)
{
    const char *s = name ? *name : 0;
    int n = 0;
    (void)functor;
    if (!pr.block || pr.invoked)
        return;
    pr.invoked = 1;
    if (s)
        for (; s[n] && n < MAX_TEXT; n++)
            text[n] = s[n] == '/' ? '-' : s[n];
    text[n] = 0;
    pr.done(pr.ctx, text);
}

int32_t core_text_prompt(const char *title, const char *initial, int32_t max_len,
                         core_text_done_t done, void *ctx)
{
    struct fn f = {{0, 0}, FN_MGR, (const void *)prompt_yes};
    uintptr_t t, i;
    uint32_t *b, root;
    char alloc;
    if (pr.block || !title || !done || max_len < 1 || max_len > MAX_TEXT)
        return -1;
    if (!(root = UI_ROOT()))
        return -1;
    b = (uint32_t *)OP_NEW(NAMEVIEW_BLOCK);
    if (!b)
        return -1;
    b[0] = NAMEVIEW_BLOCK_VT;
    b[1] = 1;                       /* use: ours */
    b[2] = 1;                       /* weak */
    b[3] = (uint32_t)((uint8_t *)b + NAMEVIEW_AT);
    STRING_NEW(&t, title, &alloc);
    STRING_NEW(&i, initial ? initial : "", &alloc);
    NAMEVIEW_NEW((uint8_t *)b + NAMEVIEW_AT, &t, &i, 0, max_len, 0, &f);
    FN_DEL(&f);
    STRING_DEL(&i);
    STRING_DEL(&t);
    pr.done = done;
    pr.ctx = ctx;
    pr.invoked = 0;
    pr.view = (uint8_t *)b + NAMEVIEW_AT;
    pr.block = b;
    if (!(UI_PUSH(root, &pr.view, 0) & 0xff)) {
        pr.done = 0;
        COUNT_RELEASE(&pr.block);   /* the last use: frees the view */
        pr.block = 0;
        return -1;
    }
    return 0;
}

/* ev_tick (UI task): a closed prompt's view is ours alone; NO if YES never came */
void core_prompt_tick(void *ctrl)
{
    core_text_done_t d;
    (void)ctrl;
    if (!pr.block || ((volatile uint32_t *)pr.block)[BLOCK_USE / 4] != 1)
        return;
    d = pr.invoked ? 0 : pr.done;
    pr.done = 0;
    COUNT_RELEASE(&pr.block);
    pr.block = 0;                   /* the next prompt may open from done */
    if (d)
        d(pr.ctx, 0);
}
