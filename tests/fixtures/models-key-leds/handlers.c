/* handlers for the harness: both(mgr, container) is core's prototype (model-cycles/core.h); one(mgr) is std1's,
 * core-dt2 1.1's and Modwerk's Model:Cycles base's. Each notes what it was given and when, and leaves the
 * registers a C routine may use as it likes. */
#include <stdint.h>
#include "model-cycles/core.h"

volatile uint32_t calls;
volatile uint32_t both_got[3];          /* mgr, container, its place in the calls (from 1) */
volatile uint32_t one_got[2];           /* mgr, its place */

void both(void *mgr, void *container)
{
    both_got[0] = (uint32_t)(uintptr_t)mgr;
    both_got[1] = (uint32_t)(uintptr_t)container;
    both_got[2] = ++calls;
}

void one(void *mgr)
{
    one_got[0] = (uint32_t)(uintptr_t)mgr;
    one_got[1] = ++calls;
}

static const ev_key_leds_fn check = both;       /* the header's prototype is both's */
const void *const keep = &check;
