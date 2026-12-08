/* ProtobufCSecureBuffer: it grows like a buffer, and what it gives up is zeroed. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <protobuf-c/protobuf-c-secure-buffer.h>

/* An allocator that looks at what is given back: it has to be all zeros. */
typedef struct {
	size_t size[64];
	void *block[64];
	int n, live, fail;
} Watch;

static void *
watch_alloc(void *data, size_t size)
{
	Watch *w = data;
	void *p;

	if (w->fail)
		return NULL;
	p = malloc(size);
	assert(p != NULL && w->n < 64);
	w->block[w->n] = p;
	w->size[w->n++] = size;
	w->live++;
	return p;
}

static void
watch_free(void *data, void *p)
{
	Watch *w = data;
	int i;

	for (i = 0; i < w->n && w->block[i] != p; i++)
		;
	assert(i < w->n);
	while (w->size[i] > 0)
		assert(((const unsigned char *) p)[--w->size[i]] == 0);
	w->block[i] = NULL;
	w->live--;
	free(p);
}

int
main(void)
{
	Watch w = { { 0 }, { NULL }, 0, 0, 0 };
	ProtobufCAllocator a = { watch_alloc, watch_free, &w };
	ProtobufCSecureBuffer b;
	uint8_t secret[1000];
	size_t i;

	memset(secret, 's', sizeof secret);
	protobuf_c_secure_buffer_init(&b, &a);
	assert(b.len == 0 && b.data == NULL && !b.failed);
	b.base.append(&b.base, 0, secret);		/* nothing */
	assert(b.data == NULL);
	/* grows several times: each old block is zeroed before it is freed */
	for (i = 0; i < 20; i++)
		b.base.append(&b.base, 100, secret);
	assert(!b.failed && b.len == 2000 && b.alloced >= 2000);
	for (i = 0; i < b.len; i++)
		assert(b.data[i] == 's');
	assert(w.live == 1 && w.n > 2);
	protobuf_c_secure_buffer_clear(&b);
	assert(w.live == 0 && b.len == 0 && b.data == NULL);

	/* no memory: what was there stays, and `failed` says so */
	b.base.append(&b.base, 10, secret);
	w.fail = 1;
	b.base.append(&b.base, sizeof secret, secret);
	assert(b.failed && b.len == 10);
	b.base.append(&b.base, 1, secret);		/* ignored from then on */
	assert(b.len == 10);
	w.fail = 0;
	protobuf_c_secure_buffer_clear(&b);
	assert(!b.failed && w.live == 0);

	/* the default allocator */
	protobuf_c_secure_buffer_init(&b, NULL);
	b.base.append(&b.base, sizeof secret, secret);
	assert(b.len == sizeof secret);
	protobuf_c_secure_buffer_clear(&b);
	protobuf_c_secure_buffer_clear(&b);		/* again, empty */

	puts("secure-buffer: ok");
	return 0;
}
