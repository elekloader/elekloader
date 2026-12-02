/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader-ar2: stock's confirm window and message box (win.h). OS 1.74's addresses, as SAMPLES'
 * LOAD TO PROJ and DELETE make them (0x400ea096, 0x400e9d04); the MODS page's boxes used them first. */
#include "win.h"

#define NEW ((void *(*)(unsigned))0x40082a40)
#define FN_MGR 0x4019411au               /* std::function's manager for a plain pointer */
#define SP_RELEASE ((void (*)(void *))0x40170bd8)     /* (&count) */
#define STR_NEW ((void (*)(void *, const char *, void *))0x401bcff0)
#define STR_DEL ((void (*)(void *))0x401bb540)
#define CONFIRM_NEW ((void (*)(void *, unsigned, void *, void *, void *))0x4006e478)
#define CONFIRM_SIZE 0x7c
#define CONFIRM_SP ((void (*)(void *, void *))0x401a650c)   /* (&count, window) */
#define BOX_NEW ((void (*)(void *, void *))0x40076754)      /* (box, &string) */
#define BOX_SIZE 0xa0
#define BOX_SP ((void (*)(void *, void *))0x401832ec)       /* (&shared_ptr, box) */
#define SHOW ((void (*)(void *, void *, int))0x40079462)    /* (ctrl, &shared_ptr, 0): the push */
#define FONT_LIST 0x4027aa28u            /* the browser's font, the boxes' */
/* the controller's list (core-ar2 screen.c): +20 the end node, +28 the first; a node's +0 the next,
 * +8 its view */
#define CTRL_END 20
#define CTRL_FIRST 28

struct fn {                              /* std::function: functor[2], manager, invoker */
    void *functor[2];
    unsigned mgr;
    void *inv;
};

void *dl_win_confirm(void *ctrl, const char *line1, const char *line2, dl_win_fn inv)
{
    void *a, *b, *win;
    unsigned sp[2] = {0, 0};
    struct fn cb = {{0, 0}, FN_MGR, (void *)inv};
    if (!ctrl)
        return 0;
    win = NEW(CONFIRM_SIZE);
    if (!win)
        return 0;
    STR_NEW(&a, line1, 0);
    STR_NEW(&b, line2, 0);
    CONFIRM_NEW(win, FONT_LIST, &a, &b, &cb);
    sp[0] = (unsigned)win;
    CONFIRM_SP(&sp[1], win);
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
    if (!ctrl)
        return 0;
    box = NEW(BOX_SIZE);
    if (!box)
        return 0;
    STR_NEW(&str, s, 0);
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
