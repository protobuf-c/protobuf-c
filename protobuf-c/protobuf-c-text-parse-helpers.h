/*
 * Copyright (c) 2026 the protobuf-c authors
 * SPDX-License-Identifier: BSD-2-Clause
 */

/* Fast parsing of numbers, for the parsers (not installed). */
#ifndef PROTOBUF_C_TEXT_PARSE_HELPERS_H
#define PROTOBUF_C_TEXT_PARSE_HELPERS_H

#include <stddef.h>
#include <stdint.h>

/*
 * The double of the decimal literal `[-]digits[.digits][(e|E)[+|-]digits]` of
 * `n` bytes at `s`, rounded to nearest as strtod() does, by the Eisel-Lemire
 * algorithm (or exactly, for a few digits). Returns 1 and sets `*out`; or 0
 * if it does not apply and the caller has to use strtod(): more than 19
 * significant digits, a literal that is not of that form, or a value that
 * is out of range (infinity). The point is always '.', whatever the locale.
 */
int protobuf_c_text_parse_double_fast(const char *s, size_t n, double *out);

/*
 * The same for the JSON number (`-?(0|[1-9][0-9]*)(.[0-9]+)?([eE][+-]?[0-9]+)?`)
 * that starts at `s`, in one pass: it ends where the number does (at or before
 * `end`). Returns the length of the number, or 0 if there is none or it does
 * not apply (as above): then the caller does it the long way.
 */
size_t protobuf_c_text_parse_double_prefix(const char *s, const char *end, double *out);

/*
 * w * 10^e10 (w < 10^19, so at most 19 digits), negative if `neg`, as a double,
 * rounded as above: for a caller that has found the digits itself. 1, or 0 if
 * strtod() has to be asked.
 */
int protobuf_c_text_decimal_to_double(uint64_t w, int e10, int neg, double *out);

#endif
