/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader-a4mk2: stock's confirm window and message box (win.h), as the Rytm loader's win.c
 * makes them, with OS 1.56's addresses: the PROJECT list's paste asks with its ConfirmWindow
 * (0x4003fda6) and SAVE PROJECT's WRITE PROTECTED is its message box (0x4003ecbe), each made, put
 * in a shared_ptr and pushed on the view controller as below. */
#include "win.h"

#define NEW ((void *(*)(unsigned))0x400653b8)             /* operator new (core-a4mk2 screen.c's OP_NEW) */
#define STR_NEW ((void (*)(void *, const char *, void *))0x4018471e)   /* std::string(cstr, alloc) */
#define STR_DEL ((void (*)(void *))0x40182c6e)
#define CONFIRM_NEW ((void (*)(void *, void *, void *, void *, int))0x4005805e)   /* (win, &line1, &line2, &fn, 0) */
#define CONFIRM_SIZE 0x7c
#define CONFIRM_SP ((void (*)(void *, void *))0x4014f1a6)  /* (&shared_ptr, window) */
#define BOX_NEW ((void (*)(void *, void *))0x4005ff6c)     /* (box, &string) */
#define BOX_SIZE 0xa0
#define BOX_SP ((void (*)(void *, void *))0x4014cc46)      /* (&shared_ptr, box) */
#define SP_RELEASE ((void (*)(void *))0x40144764)          /* (&count): one use less */
#define SHOW ((int (*)(void *, void *, int))0x4006293a)    /* (ctrl, &shared_ptr, 0): the push */
/* the controller's list (core-a4mk2 screen.c): +20 the end node, +28 the first; a node's +0 the
 * next, +8 its view */
#define CTRL_END 20
#define CTRL_FIRST 28

struct fn {                              /* std::function: functor[2], manager, invoker */
    void *functor[2];
    void *mgr;
    void *inv;
};

/* the window keeps a copy of the callback (its constructor copies the std::function through the
 * manager), so the manager is the loader's own, for a functor kept in place: 0 type info, 1 the
 * functor's address, 2 a copy, 3 nothing to free */
static int fn_mgr(void **dst, void *const *src, int op)
{
    if (op == 0)
        dst[0] = 0;
    else if (op == 1)
        dst[0] = (void *)src;
    else if (op == 2) {
        dst[0] = src[0];
        dst[1] = src[1];
    }
    return 0;
}

void *dl_win_confirm(void *ctrl, const char *line1, const char *line2, dl_win_fn inv)
{
    void *a, *b, *win;
    unsigned sp[2] = {0, 0};
    struct fn cb;
    char al;                             /* the strings' allocator (empty) */
    if (!ctrl)
        return 0;
    win = NEW(CONFIRM_SIZE);
    if (!win)
        return 0;
    cb.functor[0] = cb.functor[1] = 0;
    cb.mgr = (void *)fn_mgr;
    cb.inv = (void *)inv;
    STR_NEW(&a, line1, &al);
    STR_NEW(&b, line2, &al);
    CONFIRM_NEW(win, &a, &b, &cb, 0);
    CONFIRM_SP(sp, win);
    SHOW(ctrl, sp, 0);
    if (sp[1])
        SP_RELEASE(&sp[1]);
    STR_DEL(&b);
    STR_DEL(&a);
    return win;
}

void *dl_win_box(void *ctrl, const char *s)
{
    void *str, *box;
    unsigned sp[2] = {0, 0};
    char al;
    if (!ctrl)
        return 0;
    box = NEW(BOX_SIZE);
    if (!box)
        return 0;
    STR_NEW(&str, s, &al);
    BOX_NEW(box, &str);
    BOX_SP(sp, box);
    SHOW(ctrl, sp, 0);
    if (sp[1])
        SP_RELEASE(&sp[1]);
    STR_DEL(&str);
    return box;
}

int dl_win_up(void *ctrl, const void *win)
{
    const unsigned char *c = ctrl;
    const unsigned *n;
    int k;
    if (!c || !win)
        return 0;
    n = *(const unsigned *const *)(c + CTRL_FIRST);
    for (k = 0; k < 32 && n && (const unsigned char *)n != c + CTRL_END; k++) {
        if ((const void *)n[2] == win)
            return 1;
        n = (const unsigned *)n[0];
    }
    return 0;
}
