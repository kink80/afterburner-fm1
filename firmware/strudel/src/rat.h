#ifndef SP_RAT_H
#define SP_RAT_H
#include "../include/sp.h"

/* Every function sets *err = 1 on overflow or zero denominator and leaves it alone otherwise. */
sp_time rat(int64_t n, int64_t d, int *err);
sp_time rat_add(sp_time a, sp_time b, int *err);
sp_time rat_sub(sp_time a, sp_time b, int *err);
sp_time rat_mul(sp_time a, sp_time b, int *err);
sp_time rat_div(sp_time a, sp_time b, int *err);
int     rat_cmp(sp_time a, sp_time b);
sp_time rat_floor(sp_time a);               /* the "sam" */
sp_time rat_min(sp_time a, sp_time b);
sp_time rat_max(sp_time a, sp_time b);
int     rat_parse_decimal(const char *s, uint32_t len, sp_time *out);   /* 0 ok */
int64_t rat_mul_floor(sp_time a, int64_t k, int *err);                  /* floor(a * k) */
int     rat_q16(sp_time a, int32_t *out);   /* a * 65536 truncated toward zero; -1 unless -32768 <= a <= 32767 */
#endif
