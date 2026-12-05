#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "t/defaults/nonfinite.pb-c.h"
#include "t/defaults/optional3.pb-c.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", \
	__FILE__, __LINE__, #x); exit(1); } } while (0)

static void
check_nonfinite(const Nonfinite__M *m)
{
	CHECK(isinf(m->f_inf) && m->f_inf > 0);
	CHECK(isinf(m->f_neg) && m->f_neg < 0);
	CHECK(isnan(m->f_nan));
	CHECK(isinf(m->d_inf) && m->d_inf > 0);
	CHECK(isinf(m->d_neg) && m->d_neg < 0);
	CHECK(isnan(m->d_nan));
}

static void
test_nonfinite(void)
{
	Nonfinite__M m = NONFINITE__M__INIT, m2;
	Nonfinite__M__Nested n = NONFINITE__M__NESTED__INIT;
	Nonfinite__M *u;
	uint8_t none = 0;

	check_nonfinite(&m);			/* the INIT macro */
	nonfinite__m__init(&m2);
	check_nonfinite(&m2);
	u = nonfinite__m__unpack(NULL, 0, &none);
	CHECK(u != NULL);
	check_nonfinite(u);
	nonfinite__m__free_unpacked(u, NULL);
	CHECK(isinf(n.d) && n.d < 0);
}

static void
test_optional(void)
{
	Optional3__M m = OPTIONAL3__M__INIT, *u;
	uint8_t buf[64];
	size_t len;

	/* absent: nothing is written, optional or not */
	CHECK(optional3__m__get_packed_size(&m) == 0);
	CHECK(!m.has_i && !m.has_b && !m.has_color && !m.has_d);
	CHECK(m.s == NULL && m.sub == NULL);

	/* present with the zero value: the optional ones are written */
	m.has_i = 1;
	m.s = "";
	m.has_b = 1;
	m.has_color = 1;
	m.has_d = 1;
	m.plain = 0;
	len = optional3__m__pack(&m, buf);
	CHECK(len == 2 + 2 + 2 + 2 + 9);
	u = optional3__m__unpack(NULL, len, buf);
	CHECK(u != NULL);
	CHECK(u->has_i && u->i == 0);
	CHECK(u->s != NULL && u->s[0] == 0);
	CHECK(u->has_b && u->b.len == 0);
	CHECK(u->has_color && u->color == OPTIONAL3__COLOR__NONE);
	CHECK(u->has_d && u->d == 0);
	CHECK(u->choice_case == OPTIONAL3__M__CHOICE__NOT_SET);
	optional3__m__free_unpacked(u, NULL);

	/* the real oneof still is one */
	m = (Optional3__M) OPTIONAL3__M__INIT;
	m.choice_case = OPTIONAL3__M__CHOICE_X;
	m.x = 0;
	CHECK(optional3__m__get_packed_size(&m) == 2);
	/* and the synthetic ones are not: no case, no flag */
	CHECK((optional3__m__descriptor.fields[0].flags &
	       PROTOBUF_C_FIELD_FLAG_ONEOF) == 0);
	CHECK(optional3__m__descriptor.fields[0].label ==
	      PROTOBUF_C_LABEL_OPTIONAL);
	CHECK(optional3__m__descriptor.fields[1].label ==
	      PROTOBUF_C_LABEL_NONE);
}

int
main(void)
{
	test_nonfinite();
	test_optional();
	puts("defaults and proto3 optional ok");
	return 0;
}
