/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader-a4mk2 (drive-loader-ar2's win.h): stock's confirm window and message box, shown on the
 * view controller (ev_tick's ctrl) from anywhere in the UI task, so the loader's questions
 * and messages are stock's own boxes (decided 2026-12-02: the project prompts look as stock's
 * project load prompt). In core's shape (ctrl in, the window out), so it can move into core's
 * screen calls. */
#ifndef DL_WIN_H
#define DL_WIN_H

/* the answer: inv(f, yes), yes & 0xff nonzero for YES, in the UI task */
typedef void (*dl_win_fn)(void **f, int yes);

/* line1 over line2 in a confirm window (stock's: "OVERWRITE <name>?" over "ARE YOU SURE? Y/N");
 * -> the window, 0 none */
void *dl_win_confirm(void *ctrl, const char *line1, const char *line2, dl_win_fn inv);
/* s in a message box (one line on the A4); -> the box, 0 none */
void *dl_win_box(void *ctrl, const char *s);
/* the window is still on ctrl's list (not answered, not closed) */
int dl_win_up(void *ctrl, const void *win);

#endif
