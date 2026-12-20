/* The functions of the generator option `setters`, protobuf_c_message_copy() and _merge(). */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "t/setters/setters.pb-c.h"
#include "t/setters/setters3.pb-c.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

/* an allocator that fails after `left` allocations, and counts what is out */
static int left = 1 << 30, live;

static void *
test_alloc(void *data, size_t size)
{
  (void) data;
  if (left <= 0)
    return NULL;
  left--;
  live++;
  return malloc(size);
}

static void
test_free(void *data, void *p)
{
  (void) data;
  if (p != NULL)
    live--;
  free(p);
}

static ProtobufCAllocator counting = { test_alloc, test_free, NULL };

typedef Setters__All All;

/* Each step is one call that may fail; it is true if it succeeded. */
#define STEP(name, expr) static protobuf_c_boolean name(All *m, ProtobufCAllocator *a) { return expr; }
#define VOID_STEP(name, stmt) static protobuf_c_boolean name(All *m, ProtobufCAllocator *a) { stmt; return 1; }

static const int32_t three[] = { 1, 2, 3 };
static const char *const names[] = { "x", "yy", "" };

VOID_STEP(s_i, setters__all__i__set(m, 0, a))
VOID_STEP(s_color, setters__all__color__set(m, SETTERS__COLOR__BLUE, a))
STEP(s_str, setters__all__str__set(m, "hello", a))
STEP(s_str_self, setters__all__str__set(m, m->str, a))
STEP(s_dstr, setters__all__dstr__set(m, "other", a))
STEP(s_dstr_dflt_text, setters__all__dstr__set(m, "dflt", a))
VOID_STEP(u_dstr, setters__all__dstr__unset(m, a))
STEP(s_data, setters__all__data__set(m, 3, (const uint8_t *) "abc", a))
STEP(s_data_empty, setters__all__data__set(m, 0, NULL, a))
STEP(s_ddata, setters__all__ddata__set(m, 1, (const uint8_t *) "q", a))
VOID_STEP(u_ddata, setters__all__ddata__unset(m, a))
static protobuf_c_boolean s_sub(All *m, ProtobufCAllocator *a)
{
  Setters__Sub *sub = setters__all__sub__set_new(m, a);
  return sub != NULL;
}
STEP(s_sub_s, setters__sub__s__set(m->sub, "inner", a))
STEP(s_sub_r, setters__sub__r__append_n(m->sub, 3, three, a))
STEP(s_sub_copy, setters__all__sub__set_copy(m, m->sub, a))
STEP(ap_ri, setters__all__ri__append(m, 5, a))
STEP(apn_ri, setters__all__ri__append_n(m, 3, three, a))
STEP(ap_rs, setters__all__rs__append(m, "one", a))
STEP(ap_rs_self, setters__all__rs__append(m, m->rs[0], a))
STEP(apn_rs, setters__all__rs__append_n(m, 3, names, a))
STEP(ap_rb, setters__all__rb__append(m, 2, (const uint8_t *) "zz", a))
STEP(ap_rsub, setters__all__rsub__append_new(m, a) != NULL)
STEP(apc_rsub, setters__all__rsub__append_copy(m, m->sub, a))
STEP(apn_rsub, setters__all__rsub__append_new_n(m, 3, a) != NULL)
STEP(s_ps, setters__all__ps__set(m, "picked", a))
STEP(s_ps_self, setters__all__ps__set(m, m->ps, a))
STEP(s_pb, setters__all__pb__set(m, 2, (const uint8_t *) "pb", a))
STEP(s_pm, setters__all__pm__set_new(m, a) != NULL)
STEP(s_pm_s, setters__sub__s__set(m->pm, "in the oneof", a))
STEP(s_pm2, setters__all__pm2__set_copy(m, m->sub, a))
VOID_STEP(s_pi, setters__all__pi__set(m, 0, a))
VOID_STEP(u_pi_not_selected, setters__all__ps__unset(m, a))
STEP(s_req, setters__all__req__set(m, "needed", a))
STEP(s_home, setters__all__home__set_new(m, a) != NULL)
STEP(s_home_city, setters__all__home__city__set(m->home, "London", a))
STEP(ap_items, setters__all__items__append_new(m, a) != NULL)
VOID_STEP(s_d, setters__all__d__set(m, 2.5, a))
VOID_STEP(c_rs, setters__all__rs__clear_all(m, a))
STEP(s_psd, setters__all__psd__set(m, "in a oneof", a))	/* the default's text: its own copy all the same */
STEP(s_pbd, setters__all__pbd__set(m, 2, (const uint8_t *) "ob", a))
VOID_STEP(u_pbd, setters__all__pbd__unset(m, a))
/* a caller may hand over the default itself, which must then not be freed */
VOID_STEP(t_psd_dflt, setters__all__psd__set_take(m, (char *) protobuf_c_message_descriptor_get_field(&setters__all__descriptor, 21)->default_value, a))
VOID_STEP(t_dstr_dflt, setters__all__dstr__set_take(m, setters__all__dstr__default_value, a))

typedef protobuf_c_boolean (*Step)(All *, ProtobufCAllocator *);
static const Step steps[] = {
  s_i, s_color, s_str, s_str_self, s_dstr, s_dstr_dflt_text, u_dstr, s_data, s_data_empty, s_ddata, u_ddata,
  s_sub, s_sub_s, s_sub_r, s_sub_copy, ap_ri, apn_ri, ap_rs, ap_rs_self, apn_rs, ap_rb, ap_rsub, apc_rsub,
  apn_rsub, s_ps, s_ps_self, s_pb, s_pm, s_pm_s, s_pm2, s_pi, u_pi_not_selected, s_req, s_home, s_home_city,
  ap_items, s_d, c_rs, ap_rs, s_psd, s_pbd, s_psd, u_pbd, t_psd_dflt, s_pi, t_psd_dflt, t_dstr_dflt, s_psd, s_ps,
};
#define N_STEPS (sizeof steps / sizeof steps[0])

typedef struct { size_t len; uint8_t *data; } Packed;

static Packed
pack(const void *message)
{
  Packed p;
  p.len = protobuf_c_message_get_packed_size(message);
  p.data = malloc(p.len + 1);
  protobuf_c_message_pack(message, p.data);
  return p;
}

static int
same(Packed a, Packed b)
{
  return a.len == b.len && memcmp(a.data, b.data, a.len) == 0;
}

/* a message after the steps `from` <= step < `to` (those that need an earlier one come in order) */
static All *
build(size_t to, ProtobufCAllocator *a)
{
  All *m = setters__all__new(a);
  size_t i;
  CHECK(m != NULL);
  for (i = 0; i < to; i++)
    CHECK(steps[i](m, a));
  return m;
}

static void
release(All *m, ProtobufCAllocator *a)
{
  setters__all__free_unpacked(m, a);
}

/* each step, with each of its allocations failing in turn, leaves the message as it was */
static void
test_steps(void)
{
  size_t k;
  for (k = 0; k < N_STEPS; k++) {
    int n;
    for (n = 0;; n++) {
      All *m = build(k, &counting);
      Packed before = pack(m), after;
      protobuf_c_boolean ok;

      left = n;
      ok = steps[k](m, &counting);
      left = 1 << 30;
      after = pack(m);
      CHECK(ok || same(before, after));
      release(m, &counting);
      CHECK(live == 0);
      free(before.data);
      free(after.data);
      if (ok)
        break;
    }
  }
  printf("setters: %zu steps ok\n", N_STEPS);
}

static void
test_values(ProtobufCAllocator *a)
{
  All *m = build(N_STEPS, a);

  CHECK(m->has_i && m->i == 0 && m->has_color && m->color == SETTERS__COLOR__BLUE);
  CHECK(strcmp(m->str, "hello") == 0 && strcmp(m->dstr, "dflt") == 0 && m->dstr == setters__all__dstr__default_value);
  CHECK(m->has_data && m->data.len == 0);
  CHECK(!m->has_ddata && m->ddata.len == 2 && memcmp(m->ddata.data, "xy", 2) == 0);
  CHECK(m->sub != NULL && strcmp(m->sub->s, "inner") == 0 && m->sub->n_r == 3);
  CHECK(m->n_ri == 4 && m->ri[0] == 5 && m->ri[3] == 3);
  CHECK(m->n_rs == 1 && strcmp(m->rs[0], "one") == 0);
  CHECK(m->n_rsub == 5 && strcmp(m->rsub[1]->s, "inner") == 0);
  CHECK(m->pick_case == SETTERS__ALL__PICK_PS && strcmp(m->ps, "picked") == 0);
  CHECK(strcmp(m->home->city, "London") == 0 && m->n_items == 1);

  /* taking ownership, and giving the same thing twice */
  {
    Setters__Sub *sub = setters__sub__new(a);
    setters__all__pm__set_take(m, sub, a);
    setters__all__pm__set_take(m, sub, a);
    CHECK(m->pm == sub);
    setters__all__pm__unset(m, a);
    CHECK(m->pick_case == SETTERS__ALL__PICK__NOT_SET);
    sub = setters__sub__new(a);
    setters__all__sub__set_take(m, sub, a);
    setters__all__sub__set_take(m, sub, a);
    CHECK(m->sub == sub);
    setters__all__sub__unset(m, a);
    CHECK(m->sub == NULL);
    setters__all__str__set_take(m, m->str, a);
    CHECK(strcmp(m->str, "hello") == 0);
    setters__all__str__unset(m, a);
    CHECK(m->str == NULL);
    setters__all__i__unset(m, a);
    CHECK(!m->has_i && m->i == 7);
    CHECK(setters__all__items__append_new_n(m, 0, a) == m->items + 1);
    /* the oneof as a whole: whatever is selected is freed, and then nothing is */
    CHECK(setters__all__ps__set(m, "selected", a));
    setters__all__pick__oneof_reset(m, a);
    CHECK(m->pick_case == SETTERS__ALL__PICK__NOT_SET);
    setters__all__pick__oneof_reset(m, a);
  }
  setters__all__clear(m, a);
  CHECK(protobuf_c_message_get_packed_size(&m->base) == 2 /* req = "" */ || m->req == NULL);
  CHECK(m->n_rs == 0 && m->rs == NULL && m->sub == NULL && m->pick_case == SETTERS__ALL__PICK__NOT_SET);
  CHECK(m->dstr == setters__all__dstr__default_value && m->i == 7);
  release(m, a);

  /* clear_unpacked() of a message of a file without __init(): the defaults come from the descriptor */
  {
    ProtobufCMessageDescriptor no_init = setters__all__descriptor;
    Packed cleared, fresh;
    All init;
    setters__all__init(&init);
    m = build(N_STEPS, a);
    no_init.message_init = NULL;
    m->base.descriptor = &no_init;
    protobuf_c_message_clear_unpacked(&m->base, a);
    CHECK(m->i == init.i && m->dstr == init.dstr && m->ddata.data == init.ddata.data && m->n_rs == 0);
    m->base.descriptor = &setters__all__descriptor;
    cleared = pack(m);
    fresh = pack(&init);
    CHECK(same(cleared, fresh));
    free(cleared.data);
    free(fresh.data);
    release(m, a);
  }
}

/* a message with an unknown field */
static All *
with_unknown(size_t steps_done, ProtobufCAllocator *a)
{
  static const uint8_t unknown[] = { 0xa2, 0x06, 0x02, 'h', 'i' };  /* field 100 */
  All *m = build(steps_done, a), *rv;
  Packed p = pack(m);
  uint8_t *bytes = malloc(p.len + sizeof unknown);

  memcpy(bytes, p.data, p.len);
  memcpy(bytes + p.len, unknown, sizeof unknown);
  rv = setters__all__unpack(a, p.len + sizeof unknown, bytes);
  CHECK(rv != NULL && rv->base.n_unknown_fields == 1);
  free(bytes);
  free(p.data);
  release(m, a);
  return rv;
}

static void
test_copy_and_merge(void)
{
  /* numbers of steps done to make each message */
  static const size_t made[] = { 33, 12, 24, 27, 29, 30, 31, 41, 42, 45, N_STEPS };
  size_t x, y;
  ProtobufCAllocator *a = &counting;

  for (x = 0; x < sizeof made / sizeof made[0]; x++) {
    All *dst = with_unknown(made[x] < 33 ? 33 : made[x], a);
    All *copy = setters__all__copy(dst, a);
    Packed p = pack(dst), q = pack(copy);
    CHECK(same(p, q));

    for (y = 0; y < sizeof made / sizeof made[0]; y++) {
      All *src = with_unknown(made[y] < 33 ? 33 : made[y], a);
      All *merged = setters__all__copy(dst, a), *expected;
      Packed s = pack(src), m, e;
      uint8_t *both = malloc(p.len + s.len);
      int n;

      memcpy(both, p.data, p.len);
      memcpy(both + p.len, s.data, s.len);
      expected = setters__all__unpack(a, p.len + s.len, both);
      CHECK(expected != NULL);
      CHECK(setters__all__merge(merged, src, a));
      m = pack(merged);
      e = pack(expected);
      CHECK(same(m, e));

      /* out of memory: dst stays whole (ASan and the count will say) */
      for (n = 0;; n++) {
        All *t = setters__all__copy(dst, a);
        protobuf_c_boolean ok;
        left = n;
        ok = setters__all__merge(t, src, a);
        left = 1 << 30;
        free(pack(t).data);
        release(t, a);
        if (ok)
          break;
      }
      free(both);
      free(m.data);
      free(e.data);
      free(s.data);
      release(merged, a);
      release(expected, a);
      release(src, a);
    }
    for (y = 0;; y++) {
      All *t;
      left = (int) y;
      t = setters__all__copy(dst, a);
      left = 1 << 30;
      if (t != NULL) {
        release(t, a);
        break;
      }
    }

    /* assign over something else, and copy_onto memory that holds nothing */
    {
      All *other = build(N_STEPS, a), onto;
      Packed r;
      /* out of memory leaves the destination as it was */
      for (y = 0;; y++) {
        Packed was = pack(other);
        protobuf_c_boolean ok;
        left = (int) y;
        ok = setters__all__assign(other, dst, a);
        left = 1 << 30;
        r = pack(other);
        CHECK(same(ok ? p : was, r));
        free(was.data);
        free(r.data);
        if (ok)
          break;
      }
      CHECK(setters__all__assign(other, other, a));
      r = pack(other);
      CHECK(same(p, r));
      free(r.data);
      /* out of memory leaves an empty message, and nothing to free */
      for (y = 0;; y++) {
        protobuf_c_boolean ok;
        memset(&onto, 0xab, sizeof onto);
        left = (int) y;
        ok = setters__all__copy_onto(&onto, dst, a);
        left = 1 << 30;
        if (ok)
          break;
        CHECK(onto.base.descriptor == &setters__all__descriptor && onto.n_rs == 0 && onto.str == NULL);
      }
      setters__all__clear(&onto, a);
      memset(&onto, 0xab, sizeof onto);
      CHECK(setters__all__copy_onto(&onto, dst, a));
      r = pack(&onto);
      CHECK(same(p, r));
      free(r.data);
      setters__all__clear(&onto, a);
      release(other, a);
    }
    free(p.data);
    free(q.data);
    release(copy, a);
    release(dst, a);
    CHECK(live == 0);
  }
  printf("setters: copy, merge, assign, copy_onto ok\n");
}

static void
test_proto3(ProtobufCAllocator *a)
{
  Setters3__All *m = setters3__all__new(a), *n = setters3__all__new(a);

  CHECK(setters3__all__str__set(m, "s", a) && setters3__all__data__set(m, 1, (const uint8_t *) "d", a));
  CHECK(setters3__all__sub__set_new(m, a) != NULL && setters3__sub__s__set(m->sub, "sub", a));
  CHECK(setters3__all__rs__append(m, "r", a) && setters3__all__ps__set(m, "p", a));
  /* what is at its default in the source leaves the destination alone */
  CHECK(setters3__all__merge(m, n, a) && strcmp(m->str, "s") == 0 && m->data.len == 1);
  CHECK(setters3__all__merge(n, m, a) && strcmp(n->str, "s") == 0 && n->n_rs == 1);
  CHECK(strcmp(n->sub->s, "sub") == 0 && n->pick_case == SETTERS3__ALL__PICK_PS);
  setters3__all__pi__set(n, 4, a);
  setters3__all__clear(n, a);
  CHECK(n->str == protobuf_c_empty_string && n->data.len == 0 && n->pick_case == SETTERS3__ALL__PICK__NOT_SET);
  setters3__all__free_unpacked(m, a);
  setters3__all__free_unpacked(n, a);
  printf("setters: proto3 ok\n");
}

int
main(void)
{
  test_steps();
  test_values(&counting);
  CHECK(live == 0);
  test_values(NULL);		/* malloc and realloc */
  test_copy_and_merge();
  test_proto3(&counting);
  CHECK(live == 0);
  test_proto3(NULL);
  return 0;
}
