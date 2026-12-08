/*
 * Benchmark of the JSON parser and printer of protobuf-c-text-formats.
 *
 *   bench-c [-n ITERATIONS] FILE.jsonl
 *
 * FILE holds one bench.Record per line (see gen-data.py). Prints one line per
 * measurement, tab separated:
 *
 *   IMPLEMENTATION  TEST  BYTES  MESSAGES  SECONDS  MB/S  MSGS/S
 *
 * SECONDS is the best of ITERATIONS runs. Tests:
 *
 *   read-whole   one feed() with the whole file
 *   read-64k     feed() in pieces of 64 KiB
 *   read-4k      feed() in pieces of 4 KiB
 *   read-line    one feed() per line (what a string-at-a-time parser sees)
 *   read-secure  like read-whole, but with PROTOBUF_C_JSON_PARSER_SECURE
 *   write        protobuf_c_json_print() of every message into one buffer (compact)
 *   write-pretty, write-fractured   the same in those formats
 *   text-write   protobuf_c_text_print() of every message (compact, one line each)
 *   text-read    protobuf_c_text_parser of each of those texts (one parser per message)
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <protobuf-c/protobuf-c.h>
#include <protobuf-c/protobuf-c-json.h>
#include <protobuf-c/protobuf-c-text.h>
#include "bench/bench.pb-c.h"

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
	fprintf(stderr, "bench-c: %s\n", what);
	exit(1);
}

static char *
read_file(const char *path, size_t *len_out)
{
	FILE *f = fopen(path, "rb");
	if (!f) { perror(path); exit(1); }
	size_t cap = 1 << 20, len = 0;
	char *buf = malloc(cap);
	size_t n;
	while ((n = fread(buf + len, 1, cap - len, f)) > 0) {
		len += n;
		if (len == cap) buf = realloc(buf, cap *= 2);
	}
	fclose(f);
	*len_out = len;
	return buf;
}

typedef struct {
	size_t count;
	/* if set, the messages are packed into this for the write test */
	ProtobufCBufferSimple *packed;
	size_t *pack_lens;
	size_t pack_cap;
} Sink;

static protobuf_c_boolean
on_message(const ProtobufCMessage *m, void *user_data)
{
	Sink *s = user_data;
	if (s->packed) {
		size_t before = s->packed->len;
		protobuf_c_message_pack_to_buffer(m, (ProtobufCBuffer *) s->packed);
		if (s->count == s->pack_cap)
			s->pack_lens = realloc(s->pack_lens, (s->pack_cap = s->pack_cap * 2 + 1024) * sizeof(size_t));
		s->pack_lens[s->count] = s->packed->len - before;
	}
	s->count++;
	return 1;
}

static protobuf_c_boolean
text_on_message(const ProtobufCMessage *m, void *user_data)
{
	(void) m;
	((Sink *) user_data)->count++;
	return 1;
}

/* Read the file with feed() pieces of `piece` bytes (0: whole; -1: lines).
 * Returns the number of messages. */
static size_t
read_all(const char *data, size_t len, long piece, unsigned flags, Sink *sink)
{
	ProtobufCJsonParserOptions o = PROTOBUF_C_JSON_PARSER_OPTIONS_INIT;
	o.descriptor = &bench__record__descriptor;
	o.on_message = on_message;
	o.user_data = sink;
	o.flags = flags;
	ProtobufCJsonParser *r = protobuf_c_json_parser_new(&o);
	if (!r) die("cannot make a parser");
	sink->count = 0;
	size_t pos = 0;
	while (pos < len) {
		size_t n;
		if (piece == 0) {
			n = len - pos;
		} else if (piece < 0) {
			const char *nl = memchr(data + pos, '\n', len - pos);
			n = nl ? (size_t) (nl - (data + pos)) + 1 : len - pos;
		} else {
			n = len - pos < (size_t) piece ? len - pos : (size_t) piece;
		}
		if (!protobuf_c_json_parser_feed(r, data + pos, n)) {
			const ProtobufCJsonError *e = protobuf_c_json_parser_error(r);
			fprintf(stderr, "bench-c: line %llu: %s\n",
				(unsigned long long) e->line, e->message);
			exit(1);
		}
		pos += n;
	}
	if (!protobuf_c_json_parser_finish(r)) die("input ends in the middle of a value");
	protobuf_c_json_parser_free(r);
	return sink->count;
}

/* Read the file as documents: feed_document() from each one to the next. */
static size_t
read_docs(const char *data, size_t len, unsigned flags)
{
	ProtobufCJsonParserOptions o = PROTOBUF_C_JSON_PARSER_OPTIONS_INIT;
	o.descriptor = &bench__record__descriptor;
	o.flags = flags;
	ProtobufCJsonParser *r = protobuf_c_json_parser_new(&o);
	if (!r) die("cannot make a parser");
	size_t count = 0;
	const char *p = data;
	for (;;) {
		const char *end;
		if (!protobuf_c_json_parser_feed_document(r, p, len - (size_t) (p - data), &end)) {
			const ProtobufCJsonError *e = protobuf_c_json_parser_error(r);
			if (e->code == PROTOBUF_C_JSON_ERROR_NONE) break;
			fprintf(stderr, "bench-c: %s\n", e->message);
			exit(1);
		}
		count++;
		p = end;
	}
	protobuf_c_json_parser_free(r);
	return count;
}

static void
report(const char *test, size_t bytes, size_t msgs, double secs)
{
	printf("protobuf-c-text-formats\t%s\t%zu\t%zu\t%.6f\t%.1f\t%.0f\n", test, bytes, msgs,
	       secs, bytes / secs / 1e6, msgs / secs);
	fflush(stdout);
}

int
main(int argc, char **argv)
{
	int iters = 5, ai = 1;
	if (argc > 2 && !strcmp(argv[1], "-n")) { iters = atoi(argv[2]); ai = 3; }
	if (argc != ai + 1 || iters < 1) {
		fprintf(stderr, "usage: bench-c [-n ITERATIONS] FILE.jsonl\n");
		return 2;
	}
	size_t len;
	char *data = read_file(argv[ai], &len);

	static const struct { const char *name; long piece; unsigned flags; } reads[] = {
		{ "read-whole", 0, 0 }, { "read-64k", 65536, 0 }, { "read-4k", 4096, 0 },
		{ "read-line", -1, 0 }, { "read-secure", 0, PROTOBUF_C_JSON_PARSER_SECURE },
	};
	size_t msgs = 0;
	/* BENCH_ONLY=read-whole runs just that read test (to profile it) */
	const char *only = getenv("BENCH_ONLY");
	for (size_t t = 0; t < sizeof reads / sizeof reads[0]; t++) {
		double best = 1e30;
		if (only != NULL && strcmp(only, reads[t].name) != 0)
			continue;
		for (int i = 0; i < iters; i++) {
			Sink s = { 0 };
			double t0 = now();
			msgs = read_all(data, len, reads[t].piece, reads[t].flags, &s);
			double dt = now() - t0;
			if (dt < best) best = dt;
		}
		report(reads[t].name, len, msgs, best);
	}

	if (only != NULL)
		return 0;
	for (int secure = 0; secure < 2; secure++) {
		double best = 1e30;
		for (int i = 0; i < iters; i++) {
			double t0 = now();
			msgs = read_docs(data, len, secure ? PROTOBUF_C_JSON_PARSER_SECURE : 0);
			double dt = now() - t0;
			if (dt < best) best = dt;
		}
		report(secure ? "read-doc-secure" : "read-doc", len, msgs, best);
	}

	/* The write test: read everything once, packed, then unpack outside of
	 * the timing, and write the messages. */
	uint8_t pad[1];
	ProtobufCBufferSimple packed = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);
	Sink s = { 0 };
	s.packed = &packed;
	msgs = read_all(data, len, 0, 0, &s);
	Bench__Record **recs = malloc(msgs * sizeof *recs);
	size_t off = 0;
	for (size_t i = 0; i < msgs; i++) {
		recs[i] = bench__record__unpack(NULL, s.pack_lens[i], packed.data + off);
		if (!recs[i]) die("cannot unpack");
		off += s.pack_lens[i];
	}
	double best = 1e30;
	size_t outbytes = 0;
	static const struct { const char *name; ProtobufCJsonPrintFormat format; } formats[] = {
		{ "write", PROTOBUF_C_JSON_PRINT_FORMAT_COMPACT },
		{ "write-pretty", PROTOBUF_C_JSON_PRINT_FORMAT_PRETTY },
		{ "write-fractured", PROTOBUF_C_JSON_PRINT_FORMAT_FRACTURED }
	};
	for (size_t f = 0; f < sizeof formats / sizeof formats[0]; f++) {
		ProtobufCJsonPrintOptions wopt = PROTOBUF_C_JSON_PRINT_OPTIONS_INIT;

		wopt.format = formats[f].format;
		best = 1e30;
		for (int it = 0; it < iters; it++) {
			uint8_t pad2[1];
			ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad2);
			double t0 = now();
			for (size_t i = 0; i < msgs; i++) {
				if (!protobuf_c_json_print(&recs[i]->base, (ProtobufCBuffer *) &out, &wopt))
					die("write failed");
				protobuf_c_buffer_simple_append(&out.base, 1, (const uint8_t *) "\n");
			}
			double dt = now() - t0;
			if (dt < best) best = dt;
			outbytes = out.len;
			PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
		}
		report(formats[f].name, outbytes, msgs, best);
	}

	/* The text format: write every message, then read the texts back. */
	{
		ProtobufCTextPrintOptions wo = PROTOBUF_C_TEXT_PRINT_OPTIONS_INIT;
		uint8_t pad3[1];
		ProtobufCBufferSimple tb = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad3);
		size_t *offs = malloc((msgs + 1) * sizeof *offs);

		wo.flags = PROTOBUF_C_TEXT_PRINT_SINGLE_LINE;
		best = 1e30;
		for (int it = 0; it < iters; it++) {
			uint8_t pad4[1];
			ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad4);
			double t0 = now();

			for (size_t i = 0; i < msgs; i++) {
				offs[i] = out.len;
				if (!protobuf_c_text_print(&recs[i]->base, (ProtobufCBuffer *) &out, &wo))
					die("text write failed");
			}
			offs[msgs] = out.len;
			double dt = now() - t0;
			if (dt < best) best = dt;
			outbytes = out.len;
			if (it == iters - 1) {	/* keep the last one for reading */
				PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&tb);
				tb = out;
				tb.data = out.data;
			} else {
				PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
			}
		}
		report("text-write", outbytes, msgs, best);
		best = 1e30;
		for (int it = 0; it < iters; it++) {
			size_t n = 0;
			double t0 = now();

			for (size_t i = 0; i < msgs; i++) {
				ProtobufCTextParserOptions ro = PROTOBUF_C_TEXT_PARSER_OPTIONS_INIT;
				Sink sk = { 0 };

				ro.descriptor = &bench__record__descriptor;
				ro.on_message = text_on_message;
				ro.user_data = &sk;
				ProtobufCTextParser *tr = protobuf_c_text_parser_new(&ro);
				if (!tr || !protobuf_c_text_parser_feed(tr, tb.data + offs[i], offs[i + 1] - offs[i]) ||
				    !protobuf_c_text_parser_finish(tr)) {
					if (tr) fprintf(stderr, "bench-c: text: %s\n", protobuf_c_text_parser_error(tr)->message);
					die("text read failed");
				}
				protobuf_c_text_parser_free(tr);
				n += sk.count;
			}
			double dt = now() - t0;
			if (dt < best) best = dt;
			if (n != msgs) die("text read: wrong count");
		}
		report("text-read", outbytes, msgs, best);
	}
	return 0;
}
