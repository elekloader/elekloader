/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2 0.34: the text prompt (docs/ADAPTING.md, "Text prompt
 * (core-ar2 0.34, Analog Rytm MKII)"; mods/core-ar2/prompt.c). */
#ifndef ELEKLOADER_AR2_PROMPT_H
#define ELEKLOADER_AR2_PROMPT_H

#include <stdint.h>

/* Opens stock's name screen, the one SAMPLING's SAVE shows as FILE NAME
 * (and the kit, sound and project saves as their NAME), over whatever is on
 * the screen: title on top, initial in the edit field (padded with spaces
 * to max_len, or cut to it), stock's charset and keys (LEFT/RIGHT the
 * cursor, UP/DOWN the character, FUNC+YES insert, FUNC+NO delete). max_len
 * 1..128; SAMPLING's FILE NAME uses 60, the kit and sound names 16.
 *
 *   YES  done(ctx, text): the text without its trailing spaces, any '/'
 *        made '-' (an all-space text keeps the screen up, as stock). Called
 *        in the screen's key handler, before it closes; text is valid
 *        until done returns.
 *   NO   done(ctx, 0), at the next ev_tick after the screen closed.
 *
 * done comes exactly once, in the UI task. The screen is stock's view, on
 * the view list: it draws itself and takes the keys stock dispatches. A
 * mod that draws over the screen at ev_draw or takes keys at ev_key stops
 * doing so from the call until done, or the prompt is hidden under it.
 * Don't block in done: a file write goes in a job (core_sample_write_as).
 *
 * UI task. 0 shown; -1 not: another prompt is still open (until the tick
 * after its done), an argument is wrong, or the UI is not up yet. */
typedef void (*core_text_done_t)(void *ctx, const char *text);
int32_t core_text_prompt(const char *title, const char *initial, int32_t max_len,
                         core_text_done_t done, void *ctx);

#endif
