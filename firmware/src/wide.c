/* SPDX-License-Identifier: GPL-3.0-only
 * The bare PI32v2 link has no compiler-rt. Keep the common case of small
 * Strudel fractions on the native 32-bit divide. No 64-bit / or % here. */
static uint64_t wide_divrem(uint64_t a, uint64_t b, uint64_t *rem)
{
    uint64_t q = 0, bit = 1;
    if (b && a >= b) {
        if (a <= UINT32_MAX) {
            q = (uint32_t)a / (uint32_t)b;
            a = (uint32_t)a % (uint32_t)b;
        } else {
            while (b <= (a >> 1)) { b <<= 1; bit <<= 1; }
            do {
                if (a >= b) { a -= b; q |= bit; }
                b >>= 1;
                bit >>= 1;
            } while (bit);
        }
    }
    if (rem) *rem = a;
    return q;
}
static uint64_t wide_mag(int64_t v) { return v < 0 ? 0u - (uint64_t)v : (uint64_t)v; }

uint64_t __udivdi3(uint64_t a, uint64_t b) { return wide_divrem(a, b, 0); }
uint64_t __umoddi3(uint64_t a, uint64_t b)
{
    uint64_t r;
    wide_divrem(a, b, &r);
    return r;
}
int64_t __divdi3(int64_t a, int64_t b)
{
    uint64_t q = wide_divrem(wide_mag(a), wide_mag(b), 0);
    return (int64_t)((a < 0) != (b < 0) ? 0u - q : q);
}
int64_t __moddi3(int64_t a, int64_t b)
{
    uint64_t r;
    wide_divrem(wide_mag(a), wide_mag(b), &r);
    return (int64_t)(a < 0 ? 0u - r : r);
}

/* JieLi clang 4 crashes lowering llvm.smul.with.overflow.i64. */
static int wide_mul_overflow(int64_t a, int64_t b, int64_t *out)
{
    uint64_t x = wide_mag(a), y = wide_mag(b);
    uint64_t limit = (uint64_t)INT64_MAX + ((a < 0) != (b < 0));
    *out = (int64_t)((uint64_t)a * (uint64_t)b);
    return (x > INT32_MAX || y > INT32_MAX) && y && x > wide_divrem(limit, y, 0);
}
