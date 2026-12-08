/* protobuf_c_text_parse_double_fast() against strtod(): the same bits. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "protobuf-c/protobuf-c-text-parse-helpers.h"
#include "t/test-assert.h"

static long n_fast, n_total;

static void
check(const char *s)
{
	double want = strtod(s, NULL), got, want_prefix;
	uint64_t a, b;

	double got2;
	size_t used = protobuf_c_text_parse_double_prefix(s, s + strlen(s), &got2);

	n_total++;
	if (used > 0) {		/* the one pass: the same, and only for valid JSON numbers */
		uint64_t c, d2;
		char head[80];

		/* a prefix is a number of its own: "0123" ends after the 0 */
		memcpy(head, s, used);
		head[used] = 0;
		want_prefix = strtod(head, NULL);
		memcpy(&c, &want_prefix, 8);
		memcpy(&d2, &got2, 8);
		test_assert(c == d2);
	}
	if (!protobuf_c_text_parse_double_fast(s, strlen(s), &got))
		return;
	n_fast++;
	memcpy(&a, &want, 8);
	memcpy(&b, &got, 8);
	if (a != b)
		fprintf(stderr, "%s: strtod %.17g, fast %.17g\n", s, want, got);
	test_assert(a == b);
}

static uint64_t
rnd(void)
{
	return ((uint64_t) rand() << 42) ^ ((uint64_t) rand() << 21) ^ (uint64_t) rand();
}

int
main(void)
{
	static const char *const fixed[] = {
		"0", "-0", "0.0", "1", "-1", "0.1", "123456789", "9007199254740993",
		"9007199254740992.5", "1e22", "1e23", "1e-22", "1e-23", "4.9e-324",
		"2.4703282292062327e-324", "2.4703282292062328e-324", "5e-324", "1e-323",
		"2.2250738585072011e-308", "2.2250738585072012e-308", "2.2250738585072014e-308",
		"1.7976931348623157e308", "1.7976931348623158e308", "1.7976931348623159e308",
		"1e308", "1e309", "1e-400", "0.000001", "100000000000000000000",
		"1.00000000000000011102230246251565404236316680908203125", "123456789012345678",
		"8.5e-5", "5.9604644775390625E-8", "1E5", "7.0e+3", "12345678901234567890",
	};
	char s[64];
	size_t i;
	int k;

	for (i = 0; i < sizeof fixed / sizeof fixed[0]; i++)
		check(fixed[i]);
	srand(7);
	for (k = 0; k < 3000000; k++) {
		uint64_t m = rnd();
		int digits = 1 + rand() % 19, e = rand() % 700 - 350, pt = rand() % (digits + 1);
		char d[24];

		snprintf(d, sizeof d, "%019llu", (unsigned long long) (m % 10000000000000000000ULL));
		memmove(d, d + 19 - digits, (size_t) digits + 1);
		if (rand() % 3 == 0)	/* the form of most data: a few digits, a point */
			snprintf(s, sizeof s, "%s%.*s.%s", rand() % 2 ? "-" : "", pt, d, d + pt);
		else
			snprintf(s, sizeof s, "%s%.*s.%se%d", rand() % 2 ? "-" : "", pt, d, d + pt, e);
		if (s[0] == '.' || (s[0] == '-' && s[1] == '.') || strstr(s, ".e") || s[strlen(s) - 1] == '.')
			continue;
		check(s);
	}
	for (k = 0; k < 1000000; k++) {	/* the text of random doubles: shortest round trip */
		double v;
		uint64_t b = rnd();

		memcpy(&v, &b, 8);
		if (!isfinite(v))
			continue;
		snprintf(s, sizeof s, "%.17g", v);
		check(s);
		snprintf(s, sizeof s, "%.15g", v);
		check(s);
	}
	fprintf(stderr, "%ld of %ld taken by the fast path, all equal to strtod\n", n_fast, n_total);
	test_assert(n_fast > n_total / 2);
	puts("ok");
	return 0;
}
