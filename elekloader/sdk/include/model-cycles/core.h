/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 drumkilla, durchgemacht and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-mc 0.2 for the Model:Cycles (OS 1.13), in C: the firmware locations core exports (mods/core-mc/fw.s;
 * docs/ADAPTING.md, "Firmware locations (core-mc 0.2, Model:Cycles)"). The SDK puts this folder on the include
 * path:
 *
 *     #include "model-cycles/core.h"
 *
 * Every name here is resolved by the linker against the core in the build, so a mod that uses only these names
 * no address of its own. model-cycles/core.inc has the same for assembly. Functions that return a pointer are
 * declared to return uint32_t: the firmware returns it in d0, where gcc for m68k looks in a0. */
#ifndef ELEKLOADER_MODEL_CYCLES_CORE_H
#define ELEKLOADER_MODEL_CYCLES_CORE_H

#include <stdint.h>

/* ---- the project and the UI: call from the UI task (ev_tick, ev_draw, ev_key, ev_enc) ------------- */
extern uint32_t fw_project(void);                       /* the Project singleton, or 0 */
extern uint32_t fw_project_tracks(uint32_t project);    /* its track selection (project + 48) */
extern int32_t fw_selection_active(uint32_t selection); /* the active track, 0-5 */
extern uint32_t fw_ui_states(void);                     /* the UIStates singleton */
extern int8_t fw_value_shown(uint32_t ui_states);       /* nonzero: a parameter's value is on screen */
extern int8_t fw_trig_held(uint32_t ui_states);         /* nonzero: a trig is held, knobs edit its locks */
extern int32_t fw_key_held(int32_t code);               /* nonzero while the key is held */
enum { FW_KEY_FUNC = 1, FW_KEY_TRACK = 2, FW_KEY_RETRIG = 4 };  /* logical codes fw_key_held takes */

/* The active track, or -1 without a project. */
static inline int32_t fw_active_track(void)
{
    uint32_t project = fw_project();
    return project ? fw_selection_active(fw_project_tracks(project)) : -1;
}

/* ---- sounds and kits --------------------------------------------------------------------------- */
extern uint8_t fw_kits[];                               /* the 96 patterns' kits */
#define FW_KIT(n)           (fw_kits + 7094 * (n))      /* pattern n's kit, 0-95 */
#define FW_KIT_SOUND(k, t)  ((k) + 28 + 100 * (t))      /* its track t's sound, 0-5 */
#define FW_KIT_POOL(k, i)   ((k) + 694 + 100 * (i))     /* its pool's sound i, 0-63 */
extern uint8_t *volatile fw_play_kit;                   /* the kit the audio side plays: the current
                                                           pattern's working copy */
#define FW_SOUND_MACHINE    38                          /* a sound's byte: its machine, 0-5 stock */

/* Track t's live sound (0-5), or 0: the project's track object at + 212 + 68 t, then the function at +40 of
 * its vtable. This is the firmware's own walk (0x40023f0a). */
static inline uint8_t *fw_track_sound(int32_t t)
{
    uint8_t *track;
    uint32_t *vt;
    uint32_t project = fw_project();

    if (!project || t < 0 || t > 5)
        return 0;
    track = (uint8_t *)project + 212 + 68 * t;
    vt = *(uint32_t **)track;
    return vt && vt[10] ? (uint8_t *)((uint32_t (*)(uint8_t *))vt[10])(track) : 0;
}

/* ---- the screen: 128 x 64, 1 bit, y = 0 is the bottom row ---------------------------------------- */
/* fill: every step-th row from y0 to y1, x0..x1 each, clipped to the bitmap; colour 0 clears, 1 sets,
 * negative inverts. text: flags 0 from x on, 2 centred on x. A font is an object of two longs that
 * fw_font_make fills from glyphs and fw_font_drop undoes. */
extern void fw_fill(void *bmp, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t colour, int32_t step);
extern void fw_text(void *bmp, const void *font, int32_t x, int32_t y, int32_t flags, const char *fmt, ...);
extern void fw_font_make(void *font, const void *glyphs);
extern void fw_font_drop(void *font);
extern const char fw_font_small[];                      /* glyphs, 5 x 9 pixels */
extern const char fw_font_medium[];                     /* glyphs, 7 x 9 pixels */
extern void fw_view_redraw(void *view);                 /* the screen draws the view again */

/* ---- the +Drive's file system ----------------------------------------------------------------- */
/* Call under its lock. The lock lets its holder in again but does not count, so an inner unlock frees it
 * while the outer work goes on. */
extern volatile uint32_t fw_fs_mounted;                 /* nonzero once the file system is mounted */
extern uint32_t fw_fs_lock_word[];                      /* the lock; [0] is the task that holds it */
extern void *volatile fw_running_task;                  /* the running task */
extern void fw_fs_lock(uint32_t *lock);                 /* fw_fs_lock(fw_fs_lock_word) */
extern void fw_fs_unlock(uint32_t *lock);
extern int32_t fw_fs_entry(uint32_t inode, uint32_t *h);    /* h = {inode, id, size, inode word 16};
                                                               0 for a file, -1 otherwise */
extern int32_t fw_fs_read(void *buf, uint32_t len, uint32_t *fh);  /* fh = {inode, position, -, open};
                                                                       the bytes read, or -1 */
extern int32_t fw_fs_find_id(uint32_t id);              /* the index of id's pair in fw_fs_ids, or -1 */
extern const volatile uint32_t fw_fs_ids[];             /* the files by id: {id, inode} pairs, by id */

/* ---- 0.4: for a mod that links more mods on the unit (TELOS); core-ms 0.4 has these too --------- */
/* core-ms 0.4 also exports fw_project, fw_key_held, fw_fill, fw_text, fw_font_make, fw_font_drop, the two
 * fonts, fw_view_redraw, fw_fs_mounted, fw_fs_lock, fw_fs_unlock and fw_fs_read (the Samples' addresses);
 * the rest above is the Model:Cycles' only. */
/* ev_fs_ready: the init task, the +Drive's file system mounted (nonzero) or not; before the boot's project,
 * the UI task and the views. The file system routines work from here on, from a task, never an interrupt. */
typedef void (*ev_fs_ready_fn)(int32_t mounted);
/* A handle: {node, position (set it to seek), writing, open}. mode "r", or "w" (made if missing, never
 * truncated). read/write -> bytes, or -1; the rest 0 or -1. Writes go through to the card. Each routine
 * takes the file system's lock itself. */
struct fw_fs_file { uint32_t node, pos, writing, open; };
extern int32_t fw_fs_open(const char *path, const char *mode, struct fw_fs_file *f);
extern int32_t fw_fs_write(const void *buf, uint32_t len, struct fw_fs_file *f);
extern int32_t fw_fs_close(struct fw_fs_file *f);
extern int32_t fw_fs_unlink(const char *path);
extern int32_t fw_fs_mkdir(const char *path);
extern int32_t fw_fs_rename(const char *from, const char *to);
extern int32_t fw_fs_stat(const char *path, uint32_t out[4]);
/* Projects, in the job task. ev_project_saved: a SAVE (or a new project made in an empty slot) wrote slot
 * (0-95; ok nonzero: written). ev_project_loaded: a LOAD PROJECT finished (err 0: Load OK), slot the
 * project's; the boot's own project (from MRAM) does not call it. */
typedef void (*ev_project_saved_fn)(void *project, int32_t slot, int32_t ok);
typedef void (*ev_project_loaded_fn)(int32_t slot, int32_t err);
extern int32_t fw_project_slot(void);                   /* the project's slot, -1: unsaved */
/* ev_crash: an exception the firmware does not handle, interrupts masked; the stock printer runs after the
 * handlers. A handler that wants the unit back calls core_restart_now. */
typedef void (*ev_crash_fn)(void *frame);
/* ev_sysex: each whole SysEx message, F0 to F7, before the stock; a handler returning nonzero takes it.
 * source 2/4 USB, 8/16 DIN. The MIDI task: a handler that blocks holds every MIDI input. */
typedef int32_t (*ev_sysex_fn)(const uint8_t *msg, int32_t len, int32_t source);
extern void core_restart(void) __attribute__((noreturn));       /* the firmware's soft reset */
extern void core_restart_now(void) __attribute__((noreturn));   /* the same: from ev_crash too */
/* port 1 the settings' output, 2 USB, 3 DIN, 4 both; nonzero: sent */
extern int32_t fw_sysex_send(const uint8_t *buf, int32_t len, volatile uint8_t *abort, int32_t port);
/* The OS's static tasks (Model:Cycles 12, Model:Samples 13): {count, the init task's row, the TCB's
 * saved-SP offset}, then {TCB, stack's low end, stack size} each. */
struct core_task { unsigned long tcb, stack, size; };
struct core_tasks { unsigned long n, init, sp_at; struct core_task t[16]; };
extern const struct core_tasks core_tasks;

/* ---- 0.5: the firmware's moments as events (core-mc and core-ms; mods/core-mc/events.s; docs/ADAPTING.md,
 * "Events and std1 (core-mc and core-ms 0.5, Models)"). Each handler gets the routine's own arguments; one that
 * "may take" returns nonzero to stop the stock. Tracks are 0-5. */
typedef void (*ev_boot_ui_fn)(void);                    /* init task: the end of the boot, before the UI task */
typedef void (*ev_idle_fn)(void);                       /* init task, over and over: never block */
typedef void (*ev_usb_fn)(int32_t configured);          /* the USB stack's callbacks (maybe an interrupt) */
typedef void (*ev_seq_tick_fn)(void);                   /* the sequencer's tick: interrupt */
typedef void (*ev_pattern_switch_fn)(void *seq);        /* the pattern: *(uint32_t *)(seq + 0x77f2) & 0x7f */
typedef int32_t (*ev_midi_in_fn)(const uint8_t *msg, int32_t len, int32_t source);   /* MIDI task, may take */
typedef int32_t (*ev_midi_cc_fn)(int32_t track, int32_t cc, int32_t value, int32_t flags); /* MIDI, may take */
typedef int32_t (*ev_midi_pc_fn)(int32_t channel, int32_t program, int32_t flags);  /* MIDI task, may take */
/* each send: (len, buf, port) as the sender takes them (port 1 the settings' output, 2 USB, 3 DIN, 4 both), or
 * a real-time byte as (buf, 1, -1); may take: not sent */
typedef int32_t (*ev_midi_out_fn)(int32_t a, int32_t b, int32_t port);
typedef void (*ev_view_fn)(int32_t op, void *container, void *a, void *b);  /* UI: 0 push, 1 replace, 2 pop */
typedef void (*ev_mute_fn)(void *self, int32_t track, int32_t muted);  /* before; muted: the low byte */
/* UI: each LED frame, before the views'; mgr is the LED manager (fw_leds()), container the views' */
typedef void (*ev_key_leds_fn)(void *mgr, void *container);
typedef void (*ev_voice_on_fn)(int32_t voice, int32_t track, void *event);  /* the render: interrupt */
typedef void (*ev_render_in_fn)(void);                  /* the audio render's entry: interrupt */
typedef void (*ev_render_out_fn)(void);                 /* its exit */
/* a parameter page's knob, before the edit: id the parameter table's index, delta the stock's step (8.8), knob
 * the knob's control code less 1 (keys.h's encoder numbers: PITCH 1 .. DELAY TIME 14); may take */
typedef int32_t (*ev_param_turn_fn)(void *view, int32_t id, int32_t delta, int32_t knob);
/* a sound parameter set (knobs, CCs): value 8.8; send nonzero (its low byte) when the stock sends it as MIDI */
typedef void (*ev_param_set_fn)(void *self, int32_t id, int32_t value, int32_t track, int32_t send);
typedef void (*ev_project_new_fn)(void *project);       /* the working project made a new one */
extern uint32_t fw_leds(void);                          /* the LED object the frame clears and applies */
/* led 1..53 (model-cycles/leds.h), state 1 dark (claimed) or 2 lit; colour is not read */
extern void fw_led_set(uint32_t leds, int32_t led, int32_t state, int32_t colour);

#endif
