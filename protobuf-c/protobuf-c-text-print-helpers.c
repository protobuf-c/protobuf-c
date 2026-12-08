/*
 * Copyright (c) 2026 the protobuf-c authors
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <float.h>
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "protobuf-c-text-print-helpers.h"

size_t
protobuf_c_text_print_uint64(char *out, uint64_t v)
{
	char r[20];
	size_t n = 0, i;

	do {
		r[n++] = (char) ('0' + v % 10);
		v /= 10;
	} while (v);
	for (i = 0; i < n; i++)
		out[i] = r[n - 1 - i];
	out[n] = 0;
	return n;
}

size_t
protobuf_c_text_print_int64(char *out, int64_t v)
{
	if (v < 0) {
		out[0] = '-';
		return 1 + protobuf_c_text_print_uint64(out + 1, 0 - (uint64_t) v);
	}
	return protobuf_c_text_print_uint64(out, (uint64_t) v);
}

static size_t
write_floating_simple(char *out, double d, int is_float)
{
	int p, max = is_float ? 9 : 17;
	const char *point;
	size_t plen, n;

	if (isnan(d)) {
		memcpy(out, "nan", 4);
		return 3;
	}
	if (isinf(d)) {
		if (d < 0) {
			memcpy(out, "-inf", 5);
			return 4;
		}
		memcpy(out, "inf", 4);
		return 3;
	}
	/* A number that reads back from at most 15 digits (6 for a float) has
	 * exactly those digits as its shortest text, and %g drops the trailing
	 * zeros, so start there instead of at 1. A subnormal number has fewer
	 * digits of precision, so its shortest text may be shorter still. */
	p = is_float ? 6 : 15;
	if (fabs(d) < (is_float ? (double) FLT_MIN : DBL_MIN))
		p = 1;
	for (; p <= max; p++) {
		snprintf(out, PROTOBUF_C_TEXT_FLOAT_SIZE, "%.*g", p, d);
		if (is_float ? strtof(out, NULL) == (float) d : strtod(out, NULL) == d)
			break;
	}
	n = strlen(out);
	point = localeconv()->decimal_point;
	plen = strlen(point);
	if (plen > 0 && !(plen == 1 && point[0] == '.')) {
		char *q = strstr(out, point);

		if (q != NULL) {	/* the locale's point: the text has '.' */
			*q = '.';
			memmove(q + 1, q + plen, n - (size_t) (q - out) - plen + 1);
			n = strlen(out);
		}
	}
	return n;
}

size_t
protobuf_c_text_print_double_simple(char *out, double v)
{
	return write_floating_simple(out, v, 0);
}

size_t
protobuf_c_text_print_float_simple(char *out, float v)
{
	return write_floating_simple(out, (double) v, 1);
}

#ifdef PROTOBUF_C_TEXT_OPTIMIZED_FLOAT_PRINTING

#include "protobuf-c-text-pow10-table.h"

/*
 * Shortest text that reads back as the same number, by Schubfach (Raffaello
 * Giulietti, "The Schubfach way to render doubles", 2020): about 100 times
 * fewer operations than trying 15, 16 and 17 digits with snprintf() and
 * strtod(). The table of powers of ten is made by tools/gen-pow10-table.py.
 */

#define MASK63 ((UINT64_C(1) << 63) - 1)

static uint64_t
mulhi(uint64_t a, uint64_t b)
{
#ifdef __SIZEOF_INT128__
	return (uint64_t) (((unsigned __int128) a * b) >> 64);
#else
	uint64_t a0 = a & 0xffffffffu, a1 = a >> 32;
	uint64_t b0 = b & 0xffffffffu, b1 = b >> 32;
	uint64_t t = a0 * b0, m1 = a1 * b0 + (t >> 32), m2 = a0 * b1 + (m1 & 0xffffffffu);

	return a1 * b1 + (m1 >> 32) + (m2 >> 32);
#endif
}

/* floor(log10(2^e)), floor(log10(3/4 * 2^e)) and floor(log2(10^e)), exact for
 * the range of exponents of doubles (checked by tools/gen-pow10-table.py). */
static int
flog10pow2(int e)
{
	return (int) (((int64_t) e * 1262611) >> 22);
}

static int
flog10_three_quarters_pow2(int e)
{
	return (int) (((int64_t) e * 1262611 - 524031) >> 22);
}

static int
flog2pow10(int e)
{
	return (int) (((int64_t) e * 1741647) >> 19);
}

/* (g * cp) / 2^128 rounded to odd, g = { g1, g0 } */
static uint64_t
rounded_product(uint64_t g1, uint64_t g0, uint64_t cp)
{
	uint64_t x1 = mulhi(g0, cp);
	uint64_t y0 = g1 * cp;
	uint64_t y1 = mulhi(g1, cp);
	uint64_t z = (y0 >> 1) + x1;
	uint64_t vbp = y1 + (z >> 63);

	return vbp | (((z & MASK63) + MASK63) >> 63);
}

/* The decimal with the fewest digits in the rounding interval of c * 2^q (the
 * one nearest to it, if there are several): *dec * 10^*k. `c_min` is the
 * smallest significand of a normal number (2^52 for a double) and `q_min` the
 * exponent of the subnormals. */
static void
shortest_decimal(int q, uint64_t c, uint64_t c_min, int q_min,
		 uint64_t *dec, int *kk)
{
	unsigned out = (unsigned) (c & 1);
	uint64_t cb = c << 2, cbr = cb + 2, cbl;
	uint64_t g1, g0, vb, vbl, vbr, s, t;
	int k, h;

	if (c != c_min || q == q_min) {
		cbl = cb - 2;
		k = flog10pow2(q);
	} else {			/* the interval is not symmetric */
		cbl = cb - 1;
		k = flog10_three_quarters_pow2(q);
	}
	h = q + flog2pow10(-k) + 2;
	g1 = pow10_table[k - POW10_K_MIN][0];
	g0 = pow10_table[k - POW10_K_MIN][1];
	vb = rounded_product(g1, g0, cb << h);
	vbl = rounded_product(g1, g0, cbl << h);
	vbr = rounded_product(g1, g0, cbr << h);
	s = vb >> 2;
	*kk = k;
	if (s >= 100) {		/* a decimal with one digit less? */
		uint64_t sp10 = 10 * (s / 10), tp10 = sp10 + 10;
		int upin = vbl + out <= (sp10 << 2);
		int wpin = (tp10 << 2) + out <= vbr;

		if (upin != wpin) {
			*dec = upin ? sp10 : tp10;
			return;
		}
	}
	t = s + 1;
	{
		int uin = vbl + out <= (s << 2);
		int win = (t << 2) + out <= vbr;
		int64_t cmp;

		if (uin != win) {
			*dec = uin ? s : t;
			return;
		}
		cmp = (int64_t) (vb - ((s + t) << 1));
		*dec = (cmp < 0 || (cmp == 0 && (s & 1) == 0)) ? s : t;
	}
}

/* `dec * 10^k`, in the style of "%g" with the precision max(digits, min_p):
 * an exponent when it is below -4 or at least the precision. */
static size_t
format_decimal(char *out, int neg, uint64_t dec, int k, int min_p)
{
	char d[24];
	int n = 0, i, exp10, prec;
	char *o = out;

	while (dec % 10 == 0) {
		dec /= 10;
		k++;
	}
	while (dec > 0) {
		d[n++] = (char) ('0' + dec % 10);	/* reversed */
		dec /= 10;
	}
	exp10 = k + n - 1;
	prec = n > min_p ? n : min_p;
	if (neg)
		*o++ = '-';
	if (exp10 < -4 || exp10 >= prec) {
		int e = exp10 < 0 ? -exp10 : exp10;

		*o++ = d[n - 1];
		if (n > 1) {
			*o++ = '.';
			for (i = n - 2; i >= 0; i--)
				*o++ = d[i];
		}
		*o++ = 'e';
		*o++ = exp10 < 0 ? '-' : '+';
		if (e >= 100)
			*o++ = (char) ('0' + e / 100);
		*o++ = (char) ('0' + (e / 10) % 10);
		*o++ = (char) ('0' + e % 10);
	} else if (exp10 >= 0) {
		for (i = 0; i <= exp10; i++)
			*o++ = i < n ? d[n - 1 - i] : '0';
		if (n > exp10 + 1) {
			*o++ = '.';
			for (i = n - exp10 - 2; i >= 0; i--)
				*o++ = d[i];
		}
	} else {
		*o++ = '0';
		*o++ = '.';
		for (i = 0; i < -exp10 - 1; i++)
			*o++ = '0';
		for (i = n - 1; i >= 0; i--)
			*o++ = d[i];
	}
	*o = 0;
	return (size_t) (o - out);
}

size_t
protobuf_c_text_print_double(char *out, double v)
{
	uint64_t bits, c, dec;
	int e, q, k, neg;

	if (!isfinite(v))
		return write_floating_simple(out, v, 0);
	memcpy(&bits, &v, sizeof bits);
	neg = (int) (bits >> 63);
	e = (int) ((bits >> 52) & 0x7ff);
	c = bits & ((UINT64_C(1) << 52) - 1);
	if (e == 0 && c == 0) {
		memcpy(out, neg ? "-0" : "0", neg ? 3 : 2);
		return neg ? 2 : 1;
	}
	if (e == 0) {			/* subnormal */
		q = -1074;
	} else {
		c |= UINT64_C(1) << 52;
		q = e - 1075;
	}
	shortest_decimal(q, c, UINT64_C(1) << 52, -1074, &dec, &k);
	return format_decimal(out, neg, dec, k, e == 0 ? 1 : 15);
}

size_t
protobuf_c_text_print_float(char *out, float v)
{
	uint32_t bits, c;
	uint64_t dec;
	int e, q, k, neg;

	if (!isfinite(v))
		return write_floating_simple(out, (double) v, 1);
	memcpy(&bits, &v, sizeof bits);
	neg = (int) (bits >> 31);
	e = (int) ((bits >> 23) & 0xff);
	c = bits & ((UINT32_C(1) << 23) - 1);
	if (e == 0 && c == 0) {
		memcpy(out, neg ? "-0" : "0", neg ? 3 : 2);
		return neg ? 2 : 1;
	}
	if (e == 0) {
		q = -149;
	} else {
		c |= UINT32_C(1) << 23;
		q = e - 150;
	}
	shortest_decimal(q, c, UINT32_C(1) << 23, -149, &dec, &k);
	return format_decimal(out, neg, dec, k, e == 0 ? 1 : 6);
}

#else

size_t
protobuf_c_text_print_double(char *out, double v)
{
	return write_floating_simple(out, v, 0);
}

size_t
protobuf_c_text_print_float(char *out, float v)
{
	return write_floating_simple(out, (double) v, 1);
}

#endif

size_t
protobuf_c_text_print_base64(char *out, const uint8_t *p, size_t n)
{
	static const char a[] =
		"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	char *start = out;

	while (n >= 3) {
		unsigned v = (unsigned) p[0] << 16 | (unsigned) p[1] << 8 | p[2];

		*out++ = a[v >> 18];
		*out++ = a[(v >> 12) & 63];
		*out++ = a[(v >> 6) & 63];
		*out++ = a[v & 63];
		p += 3;
		n -= 3;
	}
	switch (n) {
	case 2: {
		unsigned v = (unsigned) p[0] << 16 | (unsigned) p[1] << 8;

		*out++ = a[v >> 18];
		*out++ = a[(v >> 12) & 63];
		*out++ = a[(v >> 6) & 63];
		*out++ = '=';
		break;
	}
	case 1: {
		unsigned v = (unsigned) p[0] << 16;

		*out++ = a[v >> 18];
		*out++ = a[(v >> 12) & 63];
		*out++ = '=';
		*out++ = '=';
		break;
	}
	}
	*out = 0;
	return (size_t) (out - start);
}
