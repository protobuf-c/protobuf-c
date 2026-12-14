#include "config.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#if defined(HAVE_SYS_RESOURCE_H)
# include <sys/resource.h>
#endif

#include "t/issue837/issue837.pb-c.h"

#include "t/issue837/nested-100.c"
#include "t/issue837/nested-101.c"
#include "t/issue837/nested-1000.c"

int main(void)
{
#if defined(HAVE_SYS_RESOURCE_H)
	struct rlimit rl = {0};

	if (getrlimit(RLIMIT_STACK, &rl) != 0) {
		perror("getrlimit");
		return EXIT_FAILURE;
	}

	rl.rlim_cur = 524288;
	if (setrlimit(RLIMIT_STACK, &rl) != 0) {
		perror("setrlimit");
		return EXIT_FAILURE;
	}
#endif

	// This will succeed, since it's right at the 100 depth recursion limit.
	{
		M *m = m__unpack(NULL, protobuf_100_bin_len, protobuf_100_bin);
		assert(m != NULL);
		assert(m->more != NULL);
		m__free_unpacked(m, NULL);
	}

	// This should fail, since it's just beyond the 101 depth recursion limit.
	{
		M *m = m__unpack(NULL, protobuf_101_bin_len, protobuf_101_bin);
		assert(m == NULL);
	}

	// And this should also fail for the same reason, and not overflow the stack.
	{
		M *m = m__unpack(NULL, protobuf_1000_bin_len, protobuf_1000_bin);
		assert(m == NULL);
	}

	return EXIT_SUCCESS;
}
