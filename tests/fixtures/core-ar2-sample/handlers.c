/* handlers for the harness: a takes voice 4 (no start, stock's stop), b notes
 * what a left and starts voice 2 */
#include <stdint.h>
#include "analog-rytm-mk2/voice.h"

volatile uint32_t b_saw[2];

void a(uint32_t *masks)
{
    masks[CORE_INTAKE_START] &= ~(1u << 4);
    masks[CORE_INTAKE_STOP] |= 1u << 4;
}

void b(uint32_t *masks)
{
    b_saw[0] = masks[CORE_INTAKE_START];
    b_saw[1] = masks[CORE_INTAKE_STOP];
    masks[CORE_INTAKE_START] |= 1u << 2;
}
