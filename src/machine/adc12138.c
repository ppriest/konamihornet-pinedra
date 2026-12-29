// SPDX-License-Identifier: BSD-3-Clause
// After MAME's src/devices/machine/adc1213x.cpp.
#include "adc12138.h"

static void convert(adc12138 *a, const uint16_t inputs[4], int channel)
{
    int n = (channel & 4) >> 2 | (channel & 3) << 1, bits = a->plain ? 12 : 13;             // 8 to 15: channels 0, 2, 4, 6, 1, 3, 5, 7
    int v = channel < 8 || n > 3 ? 0 : (int)(inputs[n] / 2047.0 * 2047.0);
    if (!a->plain) v |= (v & 0x800) << 1;
    a->result = 0; for (int i = 0; i < bits; i++) if (v >> (bits - 1 - i) & 1) a->result |= 1u << i;
    a->out = a->result & 1; a->result >>= 1;
}
void adc_lines(adc12138 *a, const uint16_t inputs[4], bool cs, bool conv, bool di, bool sclk)
{
    (void)conv;
    if (cs) {                                   // the command that was clocked in takes effect
        if (a->bits >= 8) {
            uint32_t c = a->command >> (a->bits - 8);
            if (!(c & 15)) convert(a, inputs, c >> 4 & 15); else if (c == 0x8d) a->plain = false;
        }
        a->bits = 0; a->command = 0;
    }
    a->done = true; a->in = di;                 // a conversion takes no time here
    if (sclk) { a->command = a->command << 1 | a->in; a->out = a->result & 1; a->result >>= 1; a->bits++; }
}
