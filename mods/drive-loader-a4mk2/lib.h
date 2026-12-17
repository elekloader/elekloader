/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader-a4mk2 0.3: the hidden mod library (LIBRARY.md), drive-loader-ar2 0.14's on the loader's
 * own store (store.c).
 *
 * Every mod is stored once, in the hidden flat folder DL_DIR "/" DL_LIB; the folders below DL_DIR
 * hold pointers, small files of the mod's file name that name a library entry. /mods/active names
 * library entries (".lib/<name>"), so the boot, the payload table, the .new swap and the MODS
 * page's checks read the entries as they read any file below DL_DIR.
 *
 * A pointer's data (the whole file: the store keeps no header) is DL_LIB_TAG, then the entry's file
 * name, or nothing when the entry has the pointer's own file name (4 bytes: the usual case, so a
 * listing's sizes alone tell it, without opening the file). An .elemod file below DL_DIR that is
 * not a pointer (one from before the library, or one SAMPLES copied there) is its own entry until
 * the next boot moves it into the library.
 *
 * Every call here is made under dl_lock (the boot holds none: no other task yet). */
#ifndef DL_LIB_H
#define DL_LIB_H

#define DL_LIB ".lib"                    /* the library, below DL_DIR */
#define DL_LIB_TAG "LIB:"                /* a pointer's data starts with it */
#define DL_LIB_TAG_LEN 4
#define DL_PTR_MAX (DL_LIB_TAG_LEN + DL_SEG_MAX)   /* a pointer's data at most */
#define DL_LIB_DUPS 99                   /* the migration's <name>-2 .. <name>-99 */

/* rel (a path below DL_DIR) lies in the library: ".lib/<name>" */
int dl_lib_in(const char *rel);

/* The library entry rel names. `size` is rel's data size when the caller knows it (a listing's,
 * struct dl_ent), or -1. -> 1: rel is a pointer and `out` (DL_NAME_MAX + 1 bytes) its entry,
 * ".lib/<name>"; 0: rel is no pointer (a mod file itself, or not there) and `out` is rel. */
int dl_lib_entry(const char *rel, int size, char *out);

/* write the pointer rel to `entry` (".lib/<name>"): its tag alone when the names match. -> 0, -1 */
int dl_lib_put(const char *rel, const char *entry);

/* The pointers below DL_DIR naming `entry`, not counting `skip` (a path, or 0); with `remove`
 * each is deleted. -> how many (deleted), or -1 for no memory */
int dl_lib_links(const char *entry, const char *skip, int remove);

/* `entry` is named by a line of /mods/active */
int dl_lib_chosen(const char *entry);

/* After the pointer rel to `entry` was deleted: the entry and its pending update go too when no
 * other pointer names it, no /mods/active line does, and it is not in use (skip.h
 * dl_payload_held). -> 1 gone, 0 kept */
int dl_lib_release(const char *entry);

/* delete `entry` and its <name>.new. -> 0, or -1 when the entry stayed */
int dl_lib_drop(const char *entry);

/* /mods/active's lines that name a pointer name its entry instead (an active uploaded over the
 * route by a client that names folder paths); a second line of one entry goes. -> 0 (also when
 * nothing changed), or -1 when active couldn't be written */
int dl_lib_fix_active(void);

/* /mods/active, read whole into the heap (boot.c; the caller frees it). -> its length, <= 0 none */
int dl_read_active(char **text);

/* The boot's housekeeping, before /mods/active is read (boot.c): each .elemod below DL_DIR that is
 * no pointer moves into the library (a same-name entry with the same bytes takes it; one with
 * other bytes leaves it <name>-2, -3, ..., its pointer keeping the original name), active is fixed
 * (dl_lib_fix_active), and an entry no pointer and no line of active names goes. dl_lib_stats:
 * moved, merged, renamed, dropped, failed. */
extern unsigned dl_lib_stats[5];
void dl_lib_boot(void);

#endif
