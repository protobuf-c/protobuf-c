#include "config.h"

#include <assert.h>
#include <stdint.h>
#include <stdlib.h>

#include <stdio.h>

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

	{
		M *m = m__unpack(NULL, protobuf_100_bin_len, protobuf_100_bin);
		assert(m != NULL);
		assert(m->more != NULL);
		printf("unpacked 100\n");
		m__free_unpacked(m, NULL);
	}

	{
		M *m = m__unpack(NULL, protobuf_101_bin_len, protobuf_101_bin);
		assert(m != NULL);
		assert(m->more != NULL);
		printf("unpacked 101\n");
		m__free_unpacked(m, NULL);
	}

	{
		M *m = m__unpack(NULL, protobuf_1000_bin_len, protobuf_1000_bin);
		assert(m != NULL);
		assert(m->more != NULL);
		printf("unpacked 1000\n");
		m__free_unpacked(m, NULL);
	}

	return EXIT_SUCCESS;
}
