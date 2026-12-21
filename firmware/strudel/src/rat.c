#include "rat.h"
#ifndef SP_MUL_OVERFLOW
#define SP_MUL_OVERFLOW __builtin_mul_overflow
#endif

static int64_t gcd(int64_t a, int64_t b)   /* a, b >= 0 */
{
    while (b) { int64_t t = a % b; a = b; b = t; }
    return a;
}

sp_time rat(int64_t n, int64_t d, int *err)
{
    sp_time r = {0, 1};
    if (d == 0 || n == INT64_MIN || d == INT64_MIN) { *err = 1; return r; }
    if (d < 0) { n = -n; d = -d; }
    int64_t g = gcd(n < 0 ? -n : n, d);
    if (g > 1) { n /= g; d /= g; }
    r.num = n; r.den = d;
    return r;
}

sp_time rat_add(sp_time a, sp_time b, int *err)
{
    int64_t g = gcd(a.den, b.den), ad = a.den / g, bd = b.den / g;
    int64_t x, y, n, d;
    if (SP_MUL_OVERFLOW(a.num, bd, &x) || SP_MUL_OVERFLOW(b.num, ad, &y) ||
        __builtin_add_overflow(x, y, &n) || SP_MUL_OVERFLOW(ad, b.den, &d)) {
        *err = 1; return (sp_time){0, 1};
    }
    return rat(n, d, err);
}

sp_time rat_sub(sp_time a, sp_time b, int *err)
{
    if (b.num == INT64_MIN) { *err = 1; return (sp_time){0, 1}; }
    b.num = -b.num;
    return rat_add(a, b, err);
}

sp_time rat_mul(sp_time a, sp_time b, int *err)
{
    int64_t g1 = gcd(a.num < 0 ? -a.num : a.num, b.den);
    int64_t g2 = gcd(b.num < 0 ? -b.num : b.num, a.den);
    if (g1 == 0) g1 = 1;   /* a.num == 0 */
    if (g2 == 0) g2 = 1;
    int64_t n, d;
    if (SP_MUL_OVERFLOW(a.num / g1, b.num / g2, &n) ||
        SP_MUL_OVERFLOW(a.den / g2, b.den / g1, &d)) {
        *err = 1; return (sp_time){0, 1};
    }
    return rat(n, d, err);
}

sp_time rat_div(sp_time a, sp_time b, int *err)
{
    if (b.num == 0) { *err = 1; return (sp_time){0, 1}; }
    sp_time inv = { b.den, b.num };
    if (b.num < 0) {
        if (b.num == INT64_MIN) { *err = 1; return (sp_time){0, 1}; }
        inv.num = -b.den; inv.den = -b.num;
    }
    return rat_mul(a, inv, err);
}

int rat_cmp(sp_time a, sp_time b)
{
    /* compare a.num/a.den with b.num/b.den without overflow: continued-fraction style */
    for (;;) {
        int64_t qa = a.num / a.den, qb = b.num / b.den;
        int64_t ra = a.num % a.den, rb = b.num % b.den;   /* floor quotient, 0 <= r < den */
        if (ra < 0) { qa--; ra += a.den; }
        if (rb < 0) { qb--; rb += b.den; }
        if (qa != qb) return qa < qb ? -1 : 1;
        if (ra == 0 || rb == 0) return ra == rb ? 0 : (ra == 0 ? -1 : 1);
        /* ra/a.den vs rb/b.den  <=>  b.den/rb vs a.den/ra */
        sp_time na = { b.den, rb }, nb = { a.den, ra };
        a = na; b = nb;
    }
}

sp_time rat_floor(sp_time a)
{
    int64_t q = a.num / a.den;
    if (a.num % a.den < 0) q--;
    return (sp_time){q, 1};
}

sp_time rat_min(sp_time a, sp_time b) { return rat_cmp(a, b) <= 0 ? a : b; }
sp_time rat_max(sp_time a, sp_time b) { return rat_cmp(a, b) >= 0 ? a : b; }

int rat_parse_decimal(const char *s, uint32_t len, sp_time *out)
{
    uint32_t i = 0;
    int neg = 0, digits = 0, err = 0;
    int64_t n = 0, d = 1;
    if (i < len && s[i] == '-') { neg = 1; i++; }
    for (; i < len && s[i] >= '0' && s[i] <= '9'; i++, digits++)
        if (SP_MUL_OVERFLOW(n, 10, &n) || __builtin_add_overflow(n, s[i] - '0', &n)) return 1;
    if (i < len && s[i] == '.') {
        int frac = 0;
        for (i++; i < len && s[i] >= '0' && s[i] <= '9'; i++, digits++, frac++)
            if (SP_MUL_OVERFLOW(n, 10, &n) || __builtin_add_overflow(n, s[i] - '0', &n) ||
                SP_MUL_OVERFLOW(d, 10, &d)) return 1;
        if (!frac) return 1;
    }
    if (i != len || !digits) return 1;
    *out = rat(neg ? -n : n, d, &err);
    return err;
}

int64_t rat_mul_floor(sp_time a, int64_t k, int *err)
{
    int64_t m;
    if (SP_MUL_OVERFLOW(a.num, k, &m)) { *err = 1; return 0; }
    int64_t q = m / a.den;
    if (m % a.den < 0) q--;
    return q;
}

/* Long division, so that no a.num * 65536 can overflow however many decimals a has. */
int rat_q16(sp_time a, int32_t *out)
{
    int64_t q = a.num / a.den, r = a.num % a.den;   /* truncated: r has a.num's sign, |r| < den */
    if (q > 32767 || (q == 32767 && r > 0) || q < -32768 || (q == -32768 && r < 0)) return -1;
    uint64_t m = r < 0 ? 0 - (uint64_t)r : (uint64_t)r, d = (uint64_t)a.den, f = 0;
    for (int i = 0; i < 16; i++) {   /* f = floor(|r| * 65536 / den); m < den < 2^63, so 2m fits */
        m <<= 1;
        f <<= 1;
        if (m >= d) { m -= d; f |= 1; }
    }
    *out = (int32_t)(q * 65536 + (r < 0 ? -(int64_t)f : (int64_t)f));
    return 0;
}
