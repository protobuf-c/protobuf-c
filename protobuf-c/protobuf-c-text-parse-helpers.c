/*
 * Copyright (c) 2026 the protobuf-c authors
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stdint.h>
#include <string.h>

#include "protobuf-c-text-parse-helpers.h"
#include "protobuf-c-text-pow5-table.h"

#ifdef __SIZEOF_INT128__
typedef unsigned __int128 u128;
#endif

/* 64 x 64 -> 128 bits */
static void
mul64(uint64_t a, uint64_t b, uint64_t *hi, uint64_t *lo)
{
#ifdef __SIZEOF_INT128__
	u128 p = (u128) a * b;

	*hi = (uint64_t) (p >> 64);
	*lo = (uint64_t) p;
#else
	uint64_t a0 = a & 0xffffffffu, a1 = a >> 32;
	uint64_t b0 = b & 0xffffffffu, b1 = b >> 32;
	uint64_t t = a0 * b0, m1 = a1 * b0 + (t >> 32), m2 = a0 * b1 + (m1 & 0xffffffffu);

	*lo = (m2 << 32) | (t & 0xffffffffu);
	*hi = a1 * b1 + (m1 >> 32) + (m2 >> 32);
#endif
}

static int
leading_zeros(uint64_t x)	/* x != 0 */
{
#if defined(__GNUC__)
	return __builtin_clzll(x);
#else
	int n = 0;

	while (!(x & (UINT64_C(1) << 63))) {
		x <<= 1;
		n++;
	}
	return n;
#endif
}

static const double exact_powers_of_ten[] = {
	1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11,
	1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22
};

/*
 * w * 10^q as the bits of a double (not its sign), by Eisel-Lemire, w != 0.
 * Returns 0 if the answer is not certain (the caller uses strtod()).
 */
static int
eisel_lemire(uint64_t w, int q, uint64_t *bits)
{
	enum { MANTISSA_BITS = 52, MIN_EXP = -1023, INFINITE = 0x7ff };
	uint64_t hi, lo, hi2, lo2, mask, mantissa;
	int lz, upperbit, shift, power2;
	const uint64_t *t;

	if (q < POW5_Q_MIN) {		/* too small: zero (w < 2^64 < 10^20) */
		*bits = 0;
		return 1;
	}
	if (q > POW5_Q_MAX)
		return 0;
	lz = leading_zeros(w);
	w <<= lz;
	t = pow5_table[q - POW5_Q_MIN];
	mul64(w, t[0], &hi, &lo);
	mask = UINT64_MAX >> (MANTISSA_BITS + 3);
	if ((hi & mask) == mask) {	/* the low bits may carry into the high ones */
		mul64(w, t[1], &hi2, &lo2);
		lo += hi2;
		if (hi2 > lo)
			hi++;
	}
	upperbit = (int) (hi >> 63);
	shift = upperbit + 64 - MANTISSA_BITS - 3;
	mantissa = hi >> shift;
	power2 = (int) (((152170 + 65536) * (int64_t) q) >> 16) + 63 + upperbit - lz - MIN_EXP;
	if (power2 <= 0) {		/* subnormal */
		if (-power2 + 1 >= 64) {
			*bits = 0;
			return 1;
		}
		mantissa >>= -power2 + 1;
		mantissa += mantissa & 1;
		mantissa >>= 1;
		power2 = mantissa < (UINT64_C(1) << MANTISSA_BITS) ? 0 : 1;
		*bits = (mantissa & ((UINT64_C(1) << MANTISSA_BITS) - 1)) | ((uint64_t) power2 << MANTISSA_BITS);
		return 1;
	}
	/* in between two doubles, and the lower one is even: round down */
	if (lo <= 1 && q >= -4 && q <= 23 && (mantissa & 3) == 1 &&
	    (mantissa << shift) == hi)
		mantissa &= ~UINT64_C(1);
	mantissa += mantissa & 1;
	mantissa >>= 1;
	if (mantissa >= (UINT64_C(2) << MANTISSA_BITS)) {
		mantissa = UINT64_C(1) << MANTISSA_BITS;
		power2++;
	}
	mantissa &= ~(UINT64_C(1) << MANTISSA_BITS);
	if (power2 >= INFINITE)
		return 0;		/* out of range: the caller decides */
	*bits = mantissa | ((uint64_t) power2 << MANTISSA_BITS);
	/* the table is not exact for the powers where 5^q does not fit in 128 bits:
	 * when the product could be at a boundary, let strtod() decide */
	if (lo == UINT64_MAX && (q < -27 || q > 55))
		return 0;
	return 1;
}

/* w * 10^e10 (w < 10^19), negative if `neg`, as a double: 1, or 0 if
 * strtod() has to be asked. */
static int
decimal_to_double(uint64_t w, int e10, int neg, double *out)
{
	if (w == 0) {
		*out = neg ? -0.0 : 0.0;
		return 1;
	}
	if (w <= (UINT64_C(1) << 53) && e10 >= -22 && e10 <= 22) {	/* exact */
		double d = (double) w;

		d = e10 < 0 ? d / exact_powers_of_ten[-e10] : d * exact_powers_of_ten[e10];
		*out = neg ? -d : d;
		return 1;
	}
	{
		uint64_t bits;
		double d;

		if (e10 < -400 || e10 > 400 || !eisel_lemire(w, e10, &bits))
			return 0;
		bits |= (uint64_t) neg << 63;
		memcpy(&d, &bits, sizeof d);
		*out = d;
		return 1;
	}
}

int
protobuf_c_text_decimal_to_double(uint64_t w, int e10, int neg, double *out)
{
	return decimal_to_double(w, e10, neg, out);
}

int
protobuf_c_text_parse_double_fast(const char *s, size_t n, double *out)
{
	const char *p = s, *end = s + n;
	uint64_t w = 0;
	int neg = 0, digits = 0, e10 = 0, any = 0;
	long ex = 0;

	if (p < end && *p == '-') {
		neg = 1;
		p++;
	}
	for (; p < end && *p >= '0' && *p <= '9'; p++) {
		any = 1;
		if (digits > 0 || *p != '0') {
			if (++digits > 19)
				return 0;
			w = w * 10 + (uint64_t) (*p - '0');
		}
	}
	if (p < end && *p == '.') {
		for (p++; p < end && *p >= '0' && *p <= '9'; p++) {
			any = 1;
			if (digits > 0 || *p != '0') {
				if (++digits > 19)
					return 0;
				w = w * 10 + (uint64_t) (*p - '0');
			}
			e10--;
		}
	}
	if (!any)
		return 0;
	if (p < end && (*p == 'e' || *p == 'E')) {
		int eneg = 0, edigits = 0;

		p++;
		if (p < end && (*p == '+' || *p == '-'))
			eneg = *p++ == '-';
		for (; p < end && *p >= '0' && *p <= '9'; p++, edigits++)
			if (ex < 100000)
				ex = ex * 10 + (*p - '0');
		if (edigits == 0)
			return 0;
		e10 += (int) (eneg ? -ex : ex);
	}
	if (p != end)
		return 0;
	return decimal_to_double(w, e10, neg, out);
}

size_t
protobuf_c_text_parse_double_prefix(const char *s, const char *end, double *out)
{
	const char *p = s;
	uint64_t w = 0;
	int neg = 0, digits = 0, e10 = 0;
	long ex = 0;

	if (p < end && *p == '-') {
		neg = 1;
		p++;
	}
	if (p >= end)
		return 0;
	if (*p == '0') {
		p++;
	} else if (*p >= '1' && *p <= '9') {
		for (; p < end && *p >= '0' && *p <= '9'; p++) {
			if (++digits > 19)
				return 0;
			w = w * 10 + (uint64_t) (*p - '0');
		}
	} else {
		return 0;
	}
	if (p < end && *p == '.') {
		const char *q = ++p;

		for (; p < end && *p >= '0' && *p <= '9'; p++) {
			if (digits > 0 || *p != '0') {
				if (++digits > 19)
					return 0;
				w = w * 10 + (uint64_t) (*p - '0');
			}
			e10--;
		}
		if (p == q)
			return 0;
	}
	if (p < end && (*p == 'e' || *p == 'E')) {
		int eneg = 0;
		const char *q;

		p++;
		if (p < end && (*p == '+' || *p == '-'))
			eneg = *p++ == '-';
		q = p;
		for (; p < end && *p >= '0' && *p <= '9'; p++)
			if (ex < 100000)
				ex = ex * 10 + (*p - '0');
		if (p == q)
			return 0;
		e10 += (int) (eneg ? -ex : ex);
	}
	if (!decimal_to_double(w, e10, neg, out))
		return 0;
	return (size_t) (p - s);
}
