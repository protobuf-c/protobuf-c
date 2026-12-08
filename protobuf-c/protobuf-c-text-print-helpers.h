/*
 * Copyright (c) 2026 the protobuf-c authors
 * SPDX-License-Identifier: BSD-2-Clause
 */

/**
 * \file protobuf-c-text-print-helpers.h
 * \brief Numbers and base64 as text, for the printers and for anyone else.
 *
 * Each function writes into a buffer of the caller, ends the text with a NUL
 * byte (which is not counted) and returns the length of the text. The buffer
 * must hold at least the size given by the macro of the function. The text
 * never depends on the locale (the decimal point is `.`), and nothing is left
 * behind in other memory, so the caller can wipe the buffer when the text is
 * a secret.
 */

#ifndef PROTOBUF_C_TEXT_PRINT_HELPERS_H
#define PROTOBUF_C_TEXT_PRINT_HELPERS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Buffer size for protobuf_c_text_print_int64() and _uint64(). */
#define PROTOBUF_C_TEXT_INT_SIZE 24
/** Buffer size for protobuf_c_text_print_double() and _float(). */
#define PROTOBUF_C_TEXT_FLOAT_SIZE 32
/** Buffer size for protobuf_c_text_print_base64() of `n` bytes. */
#define PROTOBUF_C_TEXT_BASE64_SIZE(n) ((((n) + 2) / 3) * 4 + 1)

/** Decimal digits of `v`, with a leading `-` if it is negative. */
size_t protobuf_c_text_print_int64(char *out, int64_t v);

/** Decimal digits of `v`. */
size_t protobuf_c_text_print_uint64(char *out, uint64_t v);

/**
 * The shortest text that reads back (strtod) as the same double: `0.1`,
 * `100000`, `1e+100`. (Schubfach, unless the library is built without the
 * option OPTIMIZED_FLOAT_PRINTING.) NaN is `nan`, infinities are `inf` and `-inf`; printers
 * of formats that spell those differently (JSON) check isfinite() first.
 */
size_t protobuf_c_text_print_double(char *out, double v);

/** As protobuf_c_text_print_double(), for a float (`0.1`, not `0.10000000149011612`). */
size_t protobuf_c_text_print_float(char *out, float v);

/**
 * The same, by the plain method: try 15 (6 for a float), 16, 17 digits with
 * snprintf() until strtod() reads the number back. This is what
 * protobuf_c_text_print_double() and _float() are when the library is
 * built without OPTIMIZED_FLOAT_PRINTING (CMake option, on by default), and the
 * reference that the tests compare them with. The digits are the same except
 * in the rare cases where the correctly rounded text is not the nearest of the
 * shortest ones that read back.
 */
size_t protobuf_c_text_print_double_simple(char *out, double v);
size_t protobuf_c_text_print_float_simple(char *out, float v);

/** Standard base64 of `n` bytes at `data`, with `=` padding. */
size_t protobuf_c_text_print_base64(char *out, const uint8_t *data, size_t n);

#ifdef __cplusplus
}
#endif

#endif
