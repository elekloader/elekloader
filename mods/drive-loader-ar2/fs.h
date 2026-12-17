/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader (Analog Rytm MKII, OS 1.74): the loader's file store, its
 * mutex and its staging buffer, shared by the /mods route (route.c) and the
 * boot linker. Every address is OS 1.74's (README, "Firmware calls"). */
#ifndef DL_FS_H
#define DL_FS_H

/* the folder that holds the mods (in the store; before 0.21 on the +Drive's ekFS); a test build for a
 * unit run uses a `~T` name (the test rules allow only `~T` items) */
#ifdef DL_TEST_DIR
#define DL_DIR "/~T MODS"
#else
#define DL_DIR "/mods"
#endif

#define DL_NAME_MAX 127                /* a path below DL_DIR ("a/b/x.elemod"), without the NUL */
#define DL_SEG_MAX 63                  /* one folder or file name in it, without the NUL */
#define DL_DEPTH 3                     /* folders below DL_DIR, at most (decided 2026-11-08) */
#define DL_PATH_MAX 144                /* DL_DIR "/" path ".tmp", with the NUL */
#define DL_MKDIR ".dir"                /* an upload to FOLDER "/" DL_MKDIR makes FOLDER (names.inc) */
#define DL_MOVE ".mv"                  /* an upload of "FROM\nTO" to DL_DIR "/" DL_MOVE moves or renames (names.inc) */
#define DL_STORE ".store"              /* +Drive storage's places (docs/DRIVE.md): the route serves it read only */
#define DL_UNITS ".units"              /* the unit-wide CCs and knob runs (proj.h): read only too */

/* ---- the store (store.c; sectors of 512 bytes, from 0.21) ----------------------------------
 * The loader's files left the +Drive's ekFS for a store of their own in raw eMMC sectors stock's
 * code never addresses (STORE.md), the A4 loader's store (drive-loader-a4mk2 store.c)
 * on the Rytm's block driver: a directory in two copies, each file one contiguous run of sectors.
 * It isn't on the +Drive, so FORMAT +DRIVE and Transfer leave it alone and every sector of ekFS
 * stays the samples'. The calls below keep the ekFS calls' names and meaning, so the route's,
 * the linker's, the page's and TELOS's logic is unchanged. Paths are absolute ("/mods/a/x"). */
#define DS_FIRST 0x3040u               /* byte 00608000: past a refused sound upload's overrun of 00600000 */
#define DS_END 0x511f0u                /* byte 0a23e000: core-ar2's cold blob areas start here */
#define DS_DIR_SECTORS 320u            /* one directory copy: a header sector and the entries */
#define DS_COPY_A DS_FIRST
#define DS_COPY_B (DS_FIRST + DS_DIR_SECTORS)
#define DS_SCRATCH (DS_FIRST + 2 * DS_DIR_SECTORS)   /* one sector no file gets: a route entry with
                                                       * no file points here (route.c) */
#define DS_DATA (DS_SCRATCH + 8)       /* files from here, 4 KB aligned, to DS_END */
#define DS_PATH 128                    /* an entry's path below the store's root, NUL-padded */
#define DS_MAX 1024                    /* entries: files and folders */
#define DS_MAGIC 0x444c5232u           /* 'DLR2' */

/* one entry of the directory, as it is on the card (big-endian, the CPU's own order) */
struct ds_ent {
    char path[DS_PATH];                /* "mods/a/x.elemod", no leading "/" */
    unsigned sector;                   /* a file's first sector; 0 for a folder */
    unsigned size;                     /* a file's bytes */
    unsigned flags;                    /* DS_F_DIR */
    unsigned spare;
};
#define DS_F_DIR 1

/* the store's state: 0 not read yet, 1 read (empty when the card held no store) */
extern unsigned char ds_ready;
/* Read the directory (the newer valid copy). -> 0, or -1 when a read failed. Sectors holding no
 * valid copy read as an empty store, written fresh at the first change. */
int ds_mount(void);
/* the directory's generation, bumped by every change */
extern unsigned ds_gen;
/* the free room in bytes: the largest run of free sectors, and all of them */
void ds_room(unsigned *largest, unsigned *total);
/* Route uploads straight to sectors (route.c): ds_reserve takes a run for `size` bytes and gives
 * its first sector (0 when none is free); ds_commit makes path that run, replacing any file there,
 * when the reservation is still the live one (token) and size fits it. A newer ds_reserve drops an
 * older one; a reservation is never on the card, so a dropped one costs nothing. */
unsigned ds_reserve(unsigned size, unsigned *token);
int ds_commit(const char *path, unsigned token, unsigned size);
/* a file's first sector and size, -> 0, or -1 when there is no such file */
int ds_file(const char *path, unsigned *sector, unsigned *size);
/* The first boot's move off ekFS (migrate.c): between ds_batch_begin and ds_batch_end the changes
 * stay in memory (files are still written to their runs first, which no entry or earlier batch file
 * holds), and ds_batch_end(1) writes them in one directory write; ds_batch_end(0), or a failed write,
 * reads the directory back from the card, so the store is as it was before the batch. -> 0, or -1 */
void ds_batch_begin(void);
int ds_batch_end(int keep);

/* A file open for reading streams from its sectors; one open for writing takes the largest free
 * run, streams into it and becomes the file only at dl_fs_close (an old file of that name is
 * replaced then, so a failed write leaves it as it was). One writer at a time. No header on the
 * files: SAMPLES never sees the store (0.21 drops the 16 zero bytes ekFS needed). */
typedef struct dl_file {
    unsigned sector;                   /* first sector */
    unsigned size;                     /* read: the file's size; write: bytes written */
    unsigned pos;                      /* read: the next byte (dl_fs_seek) */
    unsigned cap;                      /* write: the run's bytes */
    unsigned token;                    /* write: the reservation */
    unsigned char open;                /* 1 read, 2 write */
    unsigned char bad;                 /* write: an I/O error, so the close drops it */
    char path[DS_PATH];
} dl_file;

/* 0 or a negative error. Every opened file is closed with dl_fs_close, also after a failed open. */
int dl_fs_open(dl_file *f, const char *path, int write);
int dl_fs_read(dl_file *f, void *buf, unsigned n);        /* bytes read, or < 0 */
int dl_fs_write(dl_file *f, const void *buf, unsigned n); /* 0, or < 0 */
int dl_fs_size(dl_file *f);              /* the file's size; read mode */
void dl_fs_close(dl_file *f);
int dl_fs_delete(const char *path);      /* 0, or < 0 (also when the file isn't there) */
int dl_fs_rename(const char *from, const char *to);   /* 0, or < 0: `to` must not be there; a folder
                                                       * moves with everything below it */
int dl_fs_file_size(const char *path);   /* the data size of a file, or < 0 */
int dl_fs_rmdir(const char *path);       /* 0, or < 0: an empty folder only */
int dl_fs_mkdir(const char *path);       /* 0, or < 0: one folder, its parent there (DL_DIR is) */
/* the next read starts at byte `at` of the file (read mode; past the end the next read gives 0) */
void dl_fs_seek(dl_file *f, unsigned at);

/* The move off ekFS (migrate.c): the first boot of 0.21 copies every file of the +Drive's ekFS
 * DL_DIR into the store, checks each copy's CRC-32 against the ekFS file, and deletes ekFS DL_DIR
 * only once all of them check. ekfs.c keeps the ekFS calls it needs. -> DL_MIG_* */
#define DL_MIG_NONE 0                    /* no ekFS DL_DIR: nothing to move */
#define DL_MIG_DONE 1                    /* moved, and ekFS DL_DIR deleted */
#define DL_MIG_FAILED 2                  /* a copy or check failed: the store as it was, ekFS DL_DIR kept, tried again next boot */
#define DL_MIG_LEFT 3                    /* moved, but ekFS DL_DIR not wholly deleted: the rest goes next boot */
int dl_migrate(void);
extern unsigned char dl_mig_result;     /* the boot's DL_MIG_*, for .status */
extern unsigned dl_mig_files;           /* files it copied and checked */
extern unsigned dl_mig_skipped;         /* ekFS files that weren't the loader's (no 16 zero bytes), left there */
extern char dl_mig_fail[];              /* DL_MIG_FAILED: the file or folder it stopped at */

/* The MODS page's stepped read of a file below DL_DIR (struct dl_reader) is in skip.h: it stages
 * as the boot does (drive-loader 0.8). The page reads one stretch a tick so no tick blocks the UI
 * task in a whole file's read (page.c, read_step: the UI event queue it lets grow refuses keys). */

/* one entry of a folder below DL_DIR (store.c, dl_list_dir) */
struct dl_ent {
    char name[DL_SEG_MAX + 1];
    unsigned char dir;                   /* a folder */
    int size;                            /* a file's data size from its node (no open), or <= 0 unknown */
};
/* the entries of DL_DIR "/" rel (rel "" for DL_DIR itself), folders and files, without "." and
 * ".." and without a name past DL_SEG_MAX, up to max; out == 0 gives the folder's entry count (0.21:
 * without "." and "..", which ekFS counted). The caller holds dl_lock. -> how many */
int dl_list_dir(const char *rel, struct dl_ent *out, int max);

/* the loader's mutex: the staging buffer, the route's commits and the MODS
 * page's view of the files. Take it before store calls (which take their own),
 * never inside them. Not needed at boot (no other task yet). */
void dl_lock(void);
void dl_unlock(void);

/* the staging buffer's floor (64 KB, .bss). The boot links with the stage at the top of the
 * +Drive area (dl.h, dl_stage_top), and after it the route's transfers and the MODS page's
 * check use the live stage: the free tail of the area above the boot's layout when that is
 * larger than the floor, else this buffer (STAGE.md). */
extern unsigned char drive_staging[];
#define DL_STAGING_SIZE 0x10000

/* The live stage (route.c owns it): its start and size. Every read, upload and page check
 * goes through these two, never drive_staging directly. dl_stage_tail sets them once, at the
 * end of the boot, to the area's free tail [lo, hi) when it is larger than the floor (lo
 * rounded up to 16); otherwise they stay the floor. */
extern unsigned char *volatile dl_stage_at;
extern volatile unsigned dl_stage_len;
void dl_stage_tail(unsigned lo, unsigned hi);

/* who holds the staging buffer outside a transfer: a loader part (the MODS
 * page, a later linker run) takes it with dl_staging_take, and the route then
 * answers every /mods transfer "busy" until dl_staging_give. 1 taken, 0 not. */
int dl_staging_take(void);
void dl_staging_give(void);
/* bumped by each dl_staging_take: an upload whose header arrived under another epoch had
 * its staged bytes overwritten by a loader part, and is dropped at its commit */
extern volatile unsigned dl_staging_epoch;
/* live copies of open reads' fill closures: nonzero while a read of a file is open */
extern volatile int dl_reads;
/* dl_staging_take, also refused while a read is open, unless its reader hasn't moved for
 * `stall` ticks (the MODS page; `now` in its ticks) */
int dl_staging_take_idle(unsigned now, unsigned stall);
/* the open reads' readers (route.c, under dl_lock), and the page's poll of their progress */
void dl_reader_add(unsigned char *r, unsigned now);
void dl_reader_remove(unsigned char *r);
void dl_readers_poll(unsigned now);

#endif
