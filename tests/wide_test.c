/* SPDX-License-Identifier: GPL-3.0-only */
#include <stdint.h>
#include <stdio.h>
#include <assert.h>
#include "../firmware/src/wide.c"

static void check(uint64_t a, uint64_t b)
{
    int64_t x = (int64_t)a, y = (int64_t)b, expect, got;
    if (b) {
        assert(__udivdi3(a, b) == a / b && __umoddi3(a, b) == a % b);
        if (x != INT64_MIN || y != -1) {
            assert(__divdi3(x, y) == x / y);
            assert(__moddi3(x, y) == x % y);
        }
    }
    int overflow = __builtin_mul_overflow(x, y, &expect);
    assert(wide_mul_overflow(x, y, &got) == overflow && got == expect);
}

int main(void)
{
    const uint64_t edge[] = {0, 1, 2, INT32_MAX, UINT32_MAX, 1ull << 32, INT64_MAX, 1ull << 63, UINT64_MAX};
    for (unsigned i = 0; i < sizeof edge / sizeof *edge; i++)
        for (unsigned j = 0; j < sizeof edge / sizeof *edge; j++)
            check(edge[i], edge[j]);
    uint64_t r = 1;
    for (unsigned i = 0; i < 100000; ++i) {
        uint64_t a = r;
        r = r * 6364136223846793005ull + 1;
        check(a, r);
        check(a >> (i % 64), r >> ((i / 64) % 64));
        check(a, (uint32_t)r);
    }
    puts("wide: 300081 input pairs passed");
}
