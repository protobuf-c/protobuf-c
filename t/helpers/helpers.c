/* Tests of protobuf-c-text-print-helpers. */
#include <float.h>
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "protobuf-c/protobuf-c-text-print-helpers.h"
#include "t/test-assert.h"

static void
check_double(double v, const char *want)
{
	char t[PROTOBUF_C_TEXT_FLOAT_SIZE];
	size_t n = protobuf_c_text_print_double(t, v);

	if (strcmp(t, want) != 0)
		fprintf(stderr, "double: got %s, want %s\n", t, want);
	test_assert(strcmp(t, want) == 0 && n == strlen(want));
}

static void
check_float(float v, const char *want)
{
	char t[PROTOBUF_C_TEXT_FLOAT_SIZE];
	size_t n = protobuf_c_text_print_float(t, v);

	if (strcmp(t, want) != 0)
		fprintf(stderr, "float: got %s, want %s\n", t, want);
	test_assert(strcmp(t, want) == 0 && n == strlen(want));
}

static void
check_int(int64_t v, const char *want)
{
	char t[PROTOBUF_C_TEXT_INT_SIZE];

	test_assert(protobuf_c_text_print_int64(t, v) == strlen(want));
	test_assert(strcmp(t, want) == 0);
}

static void
check_base64(const char *in, const char *want)
{
	char t[PROTOBUF_C_TEXT_BASE64_SIZE(16)];
	size_t n = protobuf_c_text_print_base64(t, (const uint8_t *) in, strlen(in));

	test_assert(n == strlen(want) && strcmp(t, want) == 0);
	test_assert(sizeof t > n);
}

/* The text of the fast and the plain methods: equal, or equally short and
 * both reading back the number; then not longer. */
static void
check_same_double(double v, long *n_diff)
{
	char a[PROTOBUF_C_TEXT_FLOAT_SIZE], b[PROTOBUF_C_TEXT_FLOAT_SIZE];

	if (!isfinite(v))
		return;
	protobuf_c_text_print_double(a, v);
	protobuf_c_text_print_double_simple(b, v);
	if (strcmp(a, b) == 0)
		return;
	(*n_diff)++;
	if (*n_diff < 10)
		fprintf(stderr, "double %.17g: fast %s, plain %s\n", v, a, b);
	test_assert(strtod(a, NULL) == v);
	test_assert(strlen(a) <= strlen(b));
}

static void
check_same_float(float v, long *n_diff)
{
	char a[PROTOBUF_C_TEXT_FLOAT_SIZE], b[PROTOBUF_C_TEXT_FLOAT_SIZE];

	if (!isfinite(v))
		return;
	protobuf_c_text_print_float(a, v);
	protobuf_c_text_print_float_simple(b, v);
	if (strcmp(a, b) == 0)
		return;
	(*n_diff)++;
	if (*n_diff < 10)
		fprintf(stderr, "float %.9g: fast %s, plain %s\n", (double) v, a, b);
	test_assert(strtof(a, NULL) == v);
	test_assert(strlen(a) <= strlen(b));
}

int
main(void)
{
	char t[PROTOBUF_C_TEXT_INT_SIZE];
	uint64_t r;
	int i;

	check_int(0, "0");
	check_int(-1, "-1");
	check_int(INT64_MAX, "9223372036854775807");
	check_int(INT64_MIN, "-9223372036854775808");
	test_assert(protobuf_c_text_print_uint64(t, UINT64_MAX) == 20);
	test_assert(strcmp(t, "18446744073709551615") == 0);
	test_assert(sizeof t >= 21 + 1);

	check_double(0, "0");
	check_double(0.1, "0.1");
	check_double(-2.5, "-2.5");
	check_double(100000, "100000");
	check_double(1e100, "1e+100");
	check_double(0.30000000000000004, "0.30000000000000004");
	check_double(5e-324, "5e-324");
	check_double(DBL_MAX, "1.7976931348623157e+308");
	check_double(NAN, "nan");
	check_double(-INFINITY, "-inf");
	check_double(INFINITY, "inf");
	check_float(0.1f, "0.1");
	check_float(16777216.0f, "16777216");
	check_float(FLT_MAX, "3.4028235e+38");
	check_float(1e-45f, "1e-45");

	/* round trip, and the text is as short as it can be */
	srand(1);
	for (i = 0; i < 200000; i++) {
		char b[PROTOBUF_C_TEXT_FLOAT_SIZE];
		double d;
		float f;

		r = ((uint64_t) rand() << 42) ^ ((uint64_t) rand() << 21) ^ (uint64_t) rand();
		memcpy(&d, &r, sizeof d);
		if (isfinite(d)) {
			protobuf_c_text_print_double(b, d);
			test_assert(strtod(b, NULL) == d);
		}
		r = (uint32_t) r;
		memcpy(&f, &r, sizeof f);
		if (isfinite(f)) {
			protobuf_c_text_print_float(b, f);
			test_assert(strtof(b, NULL) == f);
		}
	}

	/* the same text as the plain method, or at most a different one of the
	 * shortest, and never longer */
	{
		long n_diff = 0, n = 0;
		double nice[] = { 1, 10, 100, 1e15, 1e16, 1e17, 1e21, 1e22, 1e23,
				  123456789012345678.0, 9007199254740992.0,
				  9007199254740993.0, 0.0001, 0.00001, 123456.789,
				  2.2250738585072014e-308, 2.225073858507201e-308,
				  4.9406564584124654e-324, 1e-323, 1.5e-323, 0.3, 2.0 / 3 };

		for (i = 0; i < (int) (sizeof nice / sizeof nice[0]); i++) {
			check_same_double(nice[i], &n_diff);
			check_same_double(-nice[i], &n_diff);
			check_same_float((float) nice[i], &n_diff);
		}
		for (i = 1; i < 2000; i++) {	/* powers of two and ten, and their neighbours */
			double p2 = ldexp(1.0, i - 1074 > 1023 ? 1023 : i - 1074);
			double p10 = pow(10.0, i % 616 - 323);
			int j;

			for (j = -1; j <= 1; j++) {
				check_same_double(nextafter(p2, j * INFINITY), &n_diff);
				check_same_double(nextafter(p10, j * INFINITY), &n_diff);
				check_same_float((float) nextafter(p2, j * INFINITY), &n_diff);
			}
		}
		for (i = 0; i < 300000; i++) {
			double d;
			float f;
			uint64_t b = ((uint64_t) rand() << 42) ^ ((uint64_t) rand() << 21) ^ (uint64_t) rand();
			uint32_t b32 = (uint32_t) b;

			memcpy(&d, &b, sizeof d);
			memcpy(&f, &b32, sizeof f);
			check_same_double(d, &n_diff);
			check_same_float(f, &n_diff);
			check_same_double((double) (rand() % 1000000) / 1000, &n_diff);
			check_same_double((double) (rand() % 100000) / 100 * (rand() % 7), &n_diff);
			check_same_float((float) (rand() % 100000) / 100, &n_diff);
			n += 5;
		}
		fprintf(stderr, "%ld of %ld values read back with other digits than with the plain method\n",
			n_diff, n);
	}

	/* a locale with a decimal comma (when installed) does not show */
	if (setlocale(LC_NUMERIC, "de_DE.UTF-8") != NULL ||
	    setlocale(LC_NUMERIC, "de_DE") != NULL) {
		check_double(1.5, "1.5");
		check_float(0.25f, "0.25");
		setlocale(LC_NUMERIC, "C");
	}

	check_base64("", "");
	check_base64("f", "Zg==");
	check_base64("fo", "Zm8=");
	check_base64("foo", "Zm9v");
	check_base64("foob", "Zm9vYg==");
	check_base64("fooba", "Zm9vYmE=");
	check_base64("foobar", "Zm9vYmFy");
	{	/* the basic auth example of RFC 7617 */
		char b[PROTOBUF_C_TEXT_BASE64_SIZE(21)];

		protobuf_c_text_print_base64(b, (const uint8_t *) "Aladdin:open sesame", 19);
		test_assert(strcmp(b, "QWxhZGRpbjpvcGVuIHNlc2FtZQ==") == 0);
	}
	puts("ok");
	return 0;
}
