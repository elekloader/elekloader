/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader-ar2 0.21: the +Drive's ekFS calls the move off ekFS still needs (ekfs.c,
 * migrate.c). Before 0.21 they were the loader's file calls (fs.c); every loader file now lives
 * in the store (store.c), and these only read and remove the ekFS DL_DIR a 0.20 or older left.
 * Every call takes stock's ekFS mutex (0x419f5320) itself. Paths are absolute. */
#ifndef DL_EKFS_H
#define DL_EKFS_H

#define EK_FILE_BYTES 0x2c               /* stock's ekFS file object (ctor 0x4007dcfa), opaque */
#define EK_HEADER 16                     /* the 16 zero bytes every file of the loader's starts with */
typedef struct ek_file {
    unsigned char raw[EK_FILE_BYTES];
} __attribute__((aligned(4))) ek_file;

/* opens to read, past the header: 0, or -1 (also a file without the header). Close after any open. */
int ek_open(ek_file *f, const char *path);
int ek_read(ek_file *f, void *buf, unsigned n); /* bytes read (0 at the end), or < 0 */
int ek_size(ek_file *f);                 /* the data's size, past the header */
void ek_close(ek_file *f);
int ek_delete(const char *path);         /* 0 when the file is gone afterwards, or -1 */
int ek_rmdir(const char *path);          /* 0, or -1: an empty folder only */
int ek_exists(const char *path);         /* a folder or a file of that name */

/* one entry of an ekFS folder */
struct ek_ent {
    char name[64];
    unsigned char dir;
};
/* path's entries without "." and "..", up to max (out == 0: the count, "." and ".." left out too).
 * -> how many, or -1 when path is no folder or a name is past 63 bytes */
int ek_list(const char *path, struct ek_ent *out, int max);

#endif
