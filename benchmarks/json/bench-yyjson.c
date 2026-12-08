/*
 * Benchmark of a protobuf-c <-> yyjson converter (protobuf-c-yyjson.c), in the
 * output format of bench-c.
 *
 *   bench-yyjson [-n ITERATIONS] FILE.jsonl
 *
 * Tests (a yyjson document is parsed from one line at a time, as the other
 * line-at-a-time programs do):
 *
 *   read-parse-only  yyjson_read() of every line, the document freed: no message
 *   read-line        yyjson_read() + protobuf_c_from_yyjson() + free of the message
 *   write            protobuf_c_to_yyjson_mut() + yyjson_mut_write() of every message
 *   write-imut       protobuf_c_to_yyjson() (an immutable document) + yyjson_val_write()
 *
 * Before the timing, the first lines are read with the parser of
 * protobuf-c-text-formats too: the messages must be equal, and what the printer
 * gives must read back as the same message.
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <protobuf-c/protobuf-c.h>
#include <protobuf-c/protobuf-c-json.h>
#include "bench/bench.pb-c.h"
#include "protobuf-c-yyjson.h"

static double
now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static void
die(const char *what)
{
	fprintf(stderr, "bench-yyjson: %s\n", what);
	exit(1);
}

static char *
read_file(const char *path, size_t *len_out)
{
	FILE *f = fopen(path, "rb");
	size_t cap = 1 << 20, len = 0, n;
	char *buf = malloc(cap);

	if (!f) { perror(path); exit(1); }
	while ((n = fread(buf + len, 1, cap - len, f)) > 0) {
		len += n;
		if (len == cap)
			buf = realloc(buf, cap *= 2);
	}
	fclose(f);
	*len_out = len;
	return buf;
}

typedef struct { const char *p; size_t n; } Line;

static void
report(const char *test, size_t bytes, size_t msgs, double secs)
{
	printf("yyjson+protobuf-c\t%s\t%zu\t%zu\t%.6f\t%.1f\t%.0f\n", test, bytes, msgs,
	       secs, bytes / secs / 1e6, msgs / secs);
	fflush(stdout);
}

static int
same_message(const ProtobufCMessage *a, const ProtobufCMessage *b)
{
	size_t na = protobuf_c_message_get_packed_size(a), nb = protobuf_c_message_get_packed_size(b);
	uint8_t *pa = malloc(na + 1), *pb = malloc(nb + 1);
	int same;

	protobuf_c_message_pack(a, pa);
	protobuf_c_message_pack(b, pb);
	same = na == nb && memcmp(pa, pb, na) == 0;
	free(pa);
	free(pb);
	return same;
}

/* The message that the parser of the library makes of one JSON text (a copy:
 * the parser owns its message). */
static protobuf_c_boolean
keep_message(const ProtobufCMessage *m, void *user_data)
{
	size_t n = protobuf_c_message_get_packed_size(m);
	uint8_t *buf = malloc(n + 1);

	protobuf_c_message_pack(m, buf);
	*(ProtobufCMessage **) user_data = protobuf_c_message_unpack(m->descriptor, NULL, n, buf);
	free(buf);
	return 1;
}

static ProtobufCMessage *
read_with_library(const char *p, size_t n)
{
	ProtobufCJsonParserOptions o = PROTOBUF_C_JSON_PARSER_OPTIONS_INIT;
	ProtobufCMessage *result = NULL;
	ProtobufCJsonParser *r;

	o.descriptor = &bench__record__descriptor;
	o.on_message = keep_message;
	o.user_data = &result;
	r = protobuf_c_json_parser_new(&o);
	if (!r || !protobuf_c_json_parser_feed(r, p, n) || !protobuf_c_json_parser_finish(r)) {
		if (r)
			protobuf_c_json_parser_free(r);
		return NULL;
	}
	protobuf_c_json_parser_free(r);
	return result;
}

int
main(int argc, char **argv)
{
	int iters = 5, ai = 1;
	size_t len, nlines = 0, cap = 1024, i;
	char *data;
	Line *lines = malloc(cap * sizeof *lines);
	const char *p, *end;

	if (argc > 2 && !strcmp(argv[1], "-n")) { iters = atoi(argv[2]); ai = 3; }
	if (argc != ai + 1 || iters < 1) {
		fprintf(stderr, "usage: bench-yyjson [-n ITERATIONS] FILE.jsonl\n");
		return 2;
	}
	data = read_file(argv[ai], &len);
	for (p = data, end = data + len; p < end;) {
		const char *nl = memchr(p, '\n', (size_t) (end - p));
		size_t n = nl ? (size_t) (nl - p) : (size_t) (end - p);

		if (n > 0) {
			if (nlines == cap)
				lines = realloc(lines, (cap *= 2) * sizeof *lines);
			lines[nlines].p = p;
			lines[nlines].n = n;
			nlines++;
		}
		p += n + 1;
	}

	/* the messages, for the write tests (and the check) */
	Bench__Record **recs = malloc(nlines * sizeof *recs);
	for (i = 0; i < nlines; i++) {
		yyjson_doc *doc = yyjson_read(lines[i].p, lines[i].n, 0);
		ProtobufCMessage *m;

		if (!doc) die("yyjson cannot parse a line");
		m = protobuf_c_from_yyjson(&bench__record__descriptor, yyjson_doc_get_root(doc));
		if (!m) die("protobuf_c_from_yyjson failed");
		recs[i] = (Bench__Record *) m;
		if (i < 2000) {	/* equal to what the parser of the library makes? */
			ProtobufCMessage *ref = read_with_library(lines[i].p, lines[i].n);
			yyjson_doc *back;
			yyjson_val *root;
			char *text;
			ProtobufCMessage *again;

			if (!ref || !same_message(ref, m)) {
				fprintf(stderr, "bench-yyjson: line %zu differs from the library's parser\n", i + 1);
				for (int w = 0; w < 2; w++) {
					uint8_t pad[1];
					ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);

					if (w ? m != NULL : ref != NULL) {
						protobuf_c_json_print(w ? m : ref, (ProtobufCBuffer *) &out, NULL);
						fprintf(stderr, "%s: %.*s\n", w ? "yyjson" : "library", (int) out.len, out.data);
					}
					PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
				}
				return 1;
			}
			protobuf_c_message_free_unpacked(ref, NULL);
			root = protobuf_c_to_yyjson(m, &back);
			if (!root) die("protobuf_c_to_yyjson failed");
			text = yyjson_val_write(root, 0, NULL);
			again = read_with_library(text, strlen(text));
			if (!again || !same_message(again, m)) {
				fprintf(stderr, "bench-yyjson: line %zu: the written JSON reads back differently:\n%s\n", i + 1, text);
				return 1;
			}
			protobuf_c_message_free_unpacked(again, NULL);
			free(text);
			yyjson_doc_free(back);
		}
		yyjson_doc_free(doc);
	}

	double best;
	size_t t;

	/* read-parse-only */
	best = 1e30;
	for (t = 0; t < (size_t) iters; t++) {
		double t0 = now(), dt;

		for (i = 0; i < nlines; i++) {
			yyjson_doc *doc = yyjson_read(lines[i].p, lines[i].n, 0);

			if (!doc) die("parse failed");
			yyjson_doc_free(doc);
		}
		dt = now() - t0;
		if (dt < best) best = dt;
	}
	report("read-parse-only", len, nlines, best);

	/* read-line */
	best = 1e30;
	for (t = 0; t < (size_t) iters; t++) {
		double t0 = now(), dt;

		for (i = 0; i < nlines; i++) {
			yyjson_doc *doc = yyjson_read(lines[i].p, lines[i].n, 0);
			ProtobufCMessage *m;

			if (!doc) die("parse failed");
			m = protobuf_c_from_yyjson(&bench__record__descriptor, yyjson_doc_get_root(doc));
			if (!m) die("conversion failed");
			protobuf_c_message_free_yyjson(m);
			yyjson_doc_free(doc);
		}
		dt = now() - t0;
		if (dt < best) best = dt;
	}
	report("read-line", len, nlines, best);

	/* write */
	for (int imut = 0; imut < 2; imut++) {
		size_t outbytes = 0;

		best = 1e30;
		for (t = 0; t < (size_t) iters; t++) {
			double t0 = now(), dt;

			outbytes = 0;
			for (i = 0; i < nlines; i++) {
				size_t n;
				char *text;

				if (imut) {
					yyjson_doc *doc;
					yyjson_val *root = protobuf_c_to_yyjson(&recs[i]->base, &doc);

					if (!root) die("to_yyjson failed");
					text = yyjson_val_write(root, 0, &n);
					yyjson_doc_free(doc);
				} else {
					yyjson_mut_doc *doc = yyjson_mut_doc_new(NULL);
					yyjson_mut_val *root = protobuf_c_to_yyjson_mut(doc, &recs[i]->base);

					if (!root) die("to_yyjson_mut failed");
					yyjson_mut_doc_set_root(doc, root);
					text = yyjson_mut_write(doc, 0, &n);
					yyjson_mut_doc_free(doc);
				}
				if (!text) die("write failed");
				outbytes += n + 1;
				free(text);
			}
			dt = now() - t0;
			if (dt < best) best = dt;
		}
		report(imut ? "write-imut" : "write", outbytes, nlines, best);
	}
	return 0;
}
