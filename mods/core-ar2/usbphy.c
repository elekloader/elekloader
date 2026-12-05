/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.25: the USB PHY at a restart, and its readout (README, "USB at a
 * restart"). OS 1.74, MCF5441x USB OTG controller at 0xFC0B0000 (the EHCI
 * layout with its capability registers at +0x100) and its external ULPI PHY,
 * which stock never addresses: no viewport access, no PHCD, no reset line.
 *
 *   core_usb_park     from core_restart (restart.s), interrupts masked, after
 *                     its run bit and interrupt enables are cleared: waits for
 *                     the controller to halt and flushes the endpoints, reads
 *                     the PHY (the "before" readout), wakes it if it is out of
 *                     sync, writes Function Control 0x49 (full speed,
 *                     non-driving, no termination, awake) and clears Interface
 *                     Control (0xff to its clear alias), and reads both back. Every wait has a time
 *                     limit; a step that runs out ends the PHY steps there,
 *                     and the restart goes on as before 0.25's park (100 ms,
 *                     the software reset). The result is kept in DDR the boot
 *                     and stock leave alone (KEEP below), its lines pushed
 *                     from the data cache.
 *   core_usb_boot     from ev_boot_done (ui.c): the same readout without a
 *                     wake or a write (the "boot" readout), and the kept record
 *                     taken and invalidated.
 *   core_usbphy_tick  ev_tick: 10 s after the boot, if the last OS was
 *                     restarted by core_restart with USB configured and USB
 *                     is not configured now, shows both readouts until a key.
 *   core_usbphy_draw, core_usbphy_key  ev_draw and ev_key for that.
 *
 * A ULPI access through the viewport needs the PHY's clock: with ULPISS 0
 * (the PHY out of its synchronous mode, as when suspended) the boot readout
 * reads only the viewport and the controller's registers. */

#include <stdint.h>
#include <std1.h>

/* ---- the controller (MCF5441x RM, USB OTG; offsets from 0xFC0B0000) ---- */
#define USB_REG(o) (*(volatile uint32_t *)(0xFC0B0000u + (o)))
#define USBCMD      USB_REG(0x140)
#define USBSTS      USB_REG(0x144)
#define ULPI_VP     USB_REG(0x170)
#define PORTSC      USB_REG(0x184)
#define OTGSC       USB_REG(0x1A4)
#define ENDPTFLUSH  USB_REG(0x1B4)
#define ENDPTSTAT   USB_REG(0x1B8)

#define STS_HCH     (1u << 12)          /* halted: set once the run bit is off and it stopped */

#define VP_WU       (1u << 31)          /* wake-up: set, the PHY wakes, it clears */
#define VP_RUN      (1u << 30)          /* a register access: set, it clears when done */
#define VP_RW       (1u << 29)          /* 1 write, 0 read */
#define VP_SS       (1u << 27)          /* the PHY in its synchronous (normal) mode */
#define VP_ADDR(a)  ((uint32_t)(a) << 16)
#define VP_RDATA(v) (((v) >> 8) & 0xffu)

/* ---- the PHY (ULPI 1.1 register map, immediate addresses) ---- */
#define ULPI_VID_LO 0x00
#define ULPI_FUNC   0x04
#define ULPI_IFC    0x07
#define ULPI_IFC_CLR 0x09               /* Interface Control's clear alias */
#define ULPI_OTG    0x0A
#define FUNC_PARK   0x49                /* XcvrSelect 01 FS, TermSelect 0, OpMode 01
                                         * non-driving, Reset 0, SuspendM 1 */

/* ---- time: DMA timer 0's counter, 132 per us (core.s starts it) ---- */
#define DTCN0 (*(volatile uint32_t *)0xFC07000Cu)
#define US(n) ((uint32_t)(n) * 132u)
#define LOOP_CAP 0x40000u               /* should the counter not run */

/* ---- USB configured, as stock keeps it (ui.c's USB_CONFIGURED) ---- */
#define USB_CONFIGURED (*(volatile int32_t *)0x413db2bcu)

/* One readout. ok: bit n set when the n-th ULPI register in read_regs below
 * read back in time. */
struct usb_read {
    uint8_t valid;                      /* this readout was taken */
    uint8_t ss;                         /* ULPISS at the start */
    uint8_t cfg;                        /* stock's USB configured level */
    uint8_t ok;
    uint8_t id[4];                      /* vendor lo, hi, product lo, hi */
    uint8_t func, ifc, otg, pad;
    uint32_t usbcmd, usbsts, portsc, otgsc;
};

/* park's steps, in park_flags */
#define PK_HALTED   0x01u               /* HCH came */
#define PK_FLUSHED  0x02u               /* ENDPTFLUSH cleared */
#define PK_WOKE     0x04u               /* a wake was needed and the PHY came back in sync */
#define PK_WAKE_TO  0x08u               /* a wake was needed and it ran out */
#define PK_FUNC     0x10u               /* Function Control written and read back 0x49 */
#define PK_IFC      0x20u               /* Interface Control written and read back 0 */
#define PK_TIMEOUT  0x40u               /* a viewport access ran out: PHY steps ended there */
#define PK_RAN      0x80u               /* core_usb_park ran */

/* Kept across the software reset in DDR stock never writes and core holds
 * as its own (mod.json's region 0x47938000..0x47b10000; the step tags end at
 * 0x47b00000, steps.c), checked by its magic and sum, since DDR holds noise
 * after a power cycle. */
struct usb_keep {
    uint32_t magic;
    uint32_t restarts;                  /* core_restart's count since the last power-on */
    struct usb_read pre;                /* before the reset */
    uint8_t park, func_after, ifc_after, pad;
    uint32_t halt_us, flush_us, endptstat;
    uint32_t sum;
};
/* the record as words, for the sum and the copies: GCC reads a union's other
 * member as the bytes stored through the first (no type-punned pointers,
 * whose byte stores -O2 may drop as dead) */
union usb_keep_words {
    struct usb_keep k;
    uint32_t w[sizeof(struct usb_keep) / 4];
};
typedef char keep_words_fit[sizeof(struct usb_keep) % 4 == 0 ? 1 : -1];
#define KEEP ((volatile union usb_keep_words *)0x47B0F000u)
#define KEEP_WORDS (sizeof(struct usb_keep) / 4)
#define KEEP_MAGIC 0x55534250u          /* "USBP" */

/* The record's lines pushed from the data cache to DDR (restart.s): the
 * software reset drops the cache's dirty lines, and with them a record not
 * pushed. */
void core_keep_push(const volatile void *p, uint32_t len);

static struct usb_keep last;            /* the kept record, as the boot found it */
static struct usb_read boot;            /* the boot readout */
static uint32_t restarts;
static unsigned ticks;
static volatile uint8_t shown;          /* 1 shown, 2 dismissed or not wanted */

static uint32_t keep_sum(const union usb_keep_words *u)
{
    uint32_t s = 0x5a5a5a5au;
    unsigned i;
    for (i = 0; i < KEEP_WORDS - 1; i++)      /* all but the sum, the last word */
        s = (s << 5 | s >> 27) ^ u->w[i];
    return s;
}

/* waits for (REG & mask) == want, up to us microseconds; -> the microseconds
 * taken, or -1 */
static int32_t wait_bits(volatile uint32_t *reg, uint32_t mask, uint32_t want, uint32_t us)
{
    uint32_t t0 = DTCN0, n = 0;
    for (;;) {
        uint32_t dt;
        if ((*reg & mask) == want)
            return (int32_t)((DTCN0 - t0) / 132u);
        dt = DTCN0 - t0;
        if (dt > US(us) || ++n > LOOP_CAP)
            return -1;
    }
}

/* one viewport access, up to 1 ms: -> the value read (or 0 for a write), -1 */
static int ulpi(unsigned addr, int write, unsigned data)
{
    uint32_t v;
    if (ULPI_VP & VP_RUN)
        return -1;                      /* one still running: leave it */
    ULPI_VP = VP_RUN | (write ? VP_RW : 0u) | VP_ADDR(addr) | (data & 0xffu);
    if (wait_bits(&ULPI_VP, VP_RUN, 0, 1000) < 0)
        return -1;
    v = ULPI_VP;
    return write ? 0 : (int)VP_RDATA(v);
}

static const uint8_t read_regs[7] = {0x00, 0x01, 0x02, 0x03, ULPI_FUNC, ULPI_IFC, ULPI_OTG};

/* the readout: the controller's registers always, the PHY's while in sync;
 * -> 0, or -1 when a viewport access ran out */
static int read_all(struct usb_read *r)
{
    unsigned i;
    r->valid = 1;
    r->cfg = USB_CONFIGURED ? 1u : 0u;
    r->usbcmd = USBCMD;
    r->usbsts = USBSTS;
    r->portsc = PORTSC;
    r->otgsc = OTGSC;
    r->ss = (ULPI_VP & VP_SS) ? 1u : 0u;
    r->ok = 0;
    if (!r->ss)
        return 0;
    for (i = 0; i < sizeof read_regs; i++) {
        int v = ulpi(read_regs[i], 0, 0);
        if (v < 0)
            return -1;
        r->ok |= (uint8_t)(1u << i);
        if (i < 4)
            r->id[i] = (uint8_t)v;
        else if (i == 4)
            r->func = (uint8_t)v;
        else if (i == 5)
            r->ifc = (uint8_t)v;
        else
            r->otg = (uint8_t)v;
    }
    return 0;
}

/* From core_restart, interrupts masked, the run bit and USBINTR already 0. */
void core_usb_park(void)
{
    union usb_keep_words u;
    int32_t t;
    int v;
    unsigned i;
    for (i = 0; i < KEEP_WORDS; i++)
        u.w[i] = 0;
    u.k.magic = KEEP_MAGIC;
    u.k.restarts = restarts + 1;
    u.k.park = PK_RAN;

    t = wait_bits(&USBSTS, STS_HCH, STS_HCH, 5000);
    if (t >= 0)
        u.k.park |= PK_HALTED;
    u.k.halt_us = (uint32_t)t;
    ENDPTFLUSH = 0xffffffffu;
    t = wait_bits(&ENDPTFLUSH, 0xffffffffu, 0, 5000);
    if (t >= 0)
        u.k.park |= PK_FLUSHED;
    u.k.flush_us = (uint32_t)t;
    u.k.endptstat = ENDPTSTAT;

    if (read_all(&u.k.pre) < 0) {
        u.k.park |= PK_TIMEOUT;
        goto keep;
    }
    if (!u.k.pre.ss) {
        ULPI_VP = VP_WU;
        if (wait_bits(&ULPI_VP, VP_WU, 0, 5000) < 0
            || wait_bits(&ULPI_VP, VP_SS, VP_SS, 5000) < 0) {
            u.k.park |= PK_WAKE_TO;
            goto keep;
        }
        u.k.park |= PK_WOKE;
    }
    if (ulpi(ULPI_FUNC, 1, FUNC_PARK) < 0 || ulpi(ULPI_IFC_CLR, 1, 0xff) < 0) {
        u.k.park |= PK_TIMEOUT;
        goto keep;
    }
    v = ulpi(ULPI_FUNC, 0, 0);
    if (v < 0) {
        u.k.park |= PK_TIMEOUT;
        goto keep;
    }
    u.k.func_after = (uint8_t)v;
    if (v == FUNC_PARK)
        u.k.park |= PK_FUNC;
    v = ulpi(ULPI_IFC, 0, 0);
    if (v < 0) {
        u.k.park |= PK_TIMEOUT;
        goto keep;
    }
    u.k.ifc_after = (uint8_t)v;
    if (v == 0)
        u.k.park |= PK_IFC;
keep:
    u.k.sum = keep_sum(&u);
    for (i = 0; i < KEEP_WORDS; i++)
        KEEP->w[i] = u.w[i];
    core_keep_push(KEEP, sizeof(struct usb_keep));
}

/* ev_boot_done (ui.c), the init task: the kept record taken, the boot readout */
void core_usb_boot(void)
{
    union usb_keep_words u;
    unsigned i;
    for (i = 0; i < KEEP_WORDS; i++)
        u.w[i] = KEEP->w[i];
    if (u.k.magic == KEEP_MAGIC && u.k.sum == keep_sum(&u)) {
        last = u.k;
        restarts = last.restarts;
    }
    KEEP->w[0] = 0;                     /* a power cycle or a stock restart shows nothing */
    core_keep_push(KEEP, 4);
    read_all(&boot);
}

/* ---- shown 10 s after the boot when the last restart left USB unstarted ---- */
#define SHOW_TICKS 200                  /* ev_tick runs at about 20 Hz */

void core_usbphy_tick(void *ctrl)
{
    (void)ctrl;
    if (shown || ++ticks < SHOW_TICKS)
        return;
    if (last.magic == KEEP_MAGIC && last.pre.cfg && !USB_CONFIGURED) {
        shown = 1;
        core_redraw();
    } else {
        shown = 2;
    }
}

int core_usbphy_key(void *brain, void *ev)
{
    (void)brain;
    (void)ev;
    if (shown != 1)
        return 0;
    shown = 2;
    core_redraw();
    return 1;
}

static char *hex(char *p, uint32_t v, int digits)
{
    while (digits--)
        *p++ = "0123456789ABCDEF"[(v >> (digits * 4)) & 15u];
    return p;
}

static char *str(char *p, const char *s)
{
    while (*s)
        *p++ = *s++;
    return p;
}

/* "P ID 0424 0009 F49 I00 O06": the PHY's ids and registers, or "P OUT OF SYNC" */
static void read_line(char *p, char tag, const struct usb_read *r)
{
    *p++ = tag;
    *p++ = ' ';
    if (!r->valid) {
        p = str(p, "NOT READ");
    } else if (!r->ss) {
        p = str(p, "NO SYNC");
    } else if (r->ok != 0x7f) {
        p = str(p, "TIMEOUT ");
        p = hex(p, r->ok, 2);
    } else {
        p = str(p, "ID ");
        p = hex(p, (uint32_t)r->id[1] << 8 | r->id[0], 4);
        *p++ = ' ';
        p = hex(p, (uint32_t)r->id[3] << 8 | r->id[2], 4);
        p = str(p, " F");
        p = hex(p, r->func, 2);
        p = str(p, " I");
        p = hex(p, r->ifc, 2);
        p = str(p, " O");
        p = hex(p, r->otg, 2);
    }
    *p = 0;
}

/* "  C 00080000 S 00001080": USBCMD, USBSTS; then PORTSC, OTGSC */
static void regs_line(char *p, char a, uint32_t va, char b, uint32_t vb)
{
    *p++ = ' ';
    *p++ = a;
    *p++ = ' ';
    p = hex(p, va, 8);
    *p++ = ' ';
    *p++ = b;
    *p++ = ' ';
    p = hex(p, vb, 8);
    *p = 0;
}

/* The screen: RESTART the count, PARK the park's flags (PK_ above), F and I
 * read back after the park; B before the reset, A after the boot, each the
 * PHY's vendor and product IDs and Function (F), Interface (I) and OTG
 * Control (O), or NO SYNC, with the controller's USBCMD (C), USBSTS (S),
 * PORTSC (P) and OTGSC (O). */
void core_usbphy_draw(void *bmp, void *ctrl)
{
    char line[40], *p;
    (void)ctrl;
    if (shown != 1)
        return;
    core_fill(bmp, 0, 0, 128, 64, 0);
    core_text(bmp, 0, 0, TEXT_SMALL | TEXT_LEFT, "USB DID NOT START");
    p = str(line, "RESTART ");
    p = hex(p, last.restarts, 2);
    p = str(p, " PARK ");
    p = hex(p, last.park, 2);
    p = str(p, " F");
    p = hex(p, last.func_after, 2);
    p = str(p, " I");
    p = hex(p, last.ifc_after, 2);
    *p = 0;
    core_text(bmp, 0, 7, TEXT_SMALL | TEXT_LEFT, line);
    read_line(line, 'B', &last.pre);
    core_text(bmp, 0, 14, TEXT_SMALL | TEXT_LEFT, line);
    regs_line(line, 'C', last.pre.usbcmd, 'S', last.pre.usbsts);
    core_text(bmp, 0, 21, TEXT_SMALL | TEXT_LEFT, line);
    regs_line(line, 'P', last.pre.portsc, 'O', last.pre.otgsc);
    core_text(bmp, 0, 28, TEXT_SMALL | TEXT_LEFT, line);
    read_line(line, 'A', &boot);
    core_text(bmp, 0, 36, TEXT_SMALL | TEXT_LEFT, line);
    regs_line(line, 'C', boot.usbcmd, 'S', boot.usbsts);
    core_text(bmp, 0, 43, TEXT_SMALL | TEXT_LEFT, line);
    regs_line(line, 'P', boot.portsc, 'O', boot.otgsc);
    core_text(bmp, 0, 50, TEXT_SMALL | TEXT_LEFT, line);
    core_text(bmp, 0, 58, TEXT_SMALL | TEXT_LEFT, "ANY KEY: CLOSE");
}
