/*
 * test_assert(): like assert(), but it always evaluates its argument, even
 * with -DNDEBUG (the tests put real work, like reading and writing, inside it).
 */
#ifndef TEST_ASSERT_H
#define TEST_ASSERT_H

#include <stdio.h>
#include <stdlib.h>

#define test_assert(cond)                                                      \
	do {                                                                   \
		if (!(cond)) {                                                 \
			fprintf(stderr, "%s:%d: test_assert failed: %s\n",     \
				__FILE__, __LINE__, #cond);                    \
			abort();                                               \
		}                                                              \
	} while (0)

#endif
