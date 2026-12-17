/* handlers for the harness: a adds to both buses and notes the buses it was
 * given, b notes what a left and adds more */
#include <stdint.h>
#include "analog-rytm-mk2/fx.h"

volatile int32_t *a_got[2];
volatile int32_t b_saw[2];

void a(int32_t *delay_bus, int32_t *reverb_bus)
{
    a_got[0] = delay_bus;
    a_got[1] = reverb_bus;
    delay_bus[0] += 0x100;
    delay_bus[2 * CORE_FX_BUS_FRAMES - 1] += 7;
    reverb_bus[0] -= 5;
}

void b(int32_t *delay_bus, int32_t *reverb_bus)
{
    b_saw[0] = delay_bus[0];
    b_saw[1] = reverb_bus[0];
    delay_bus[0] += 0x20;
    reverb_bus[1] += 9;
}

core_fx_sends_fn a, b;          /* the header's prototype is theirs */
