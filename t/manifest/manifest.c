/* Manifest: protoc --c_out=manifest-tag=mft:... a.proto b.proto c.proto */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "t/manifest/a.pb-c.h"
#include "t/manifest/b.pb-c.h"
#include "t/manifest/c.pb-c.h"
#include "mft-manifest.pb-c.h"

static int has_message(const ProtobufCManifest *m, const char *name)
{
	for (size_t i = 0; i < m->n_messages; i++)
		if (strcmp(m->messages[i]->name, name) == 0)
			return 1;
	return 0;
}
static int has_enum(const ProtobufCManifest *m, const char *name)
{
	for (size_t i = 0; i < m->n_enums; i++)
		if (strcmp(m->enums[i]->name, name) == 0)
			return 1;
	return 0;
}

int main(void)
{
	const ProtobufCManifest *m = &mft__manifest;

	assert(m->struct_size == sizeof(ProtobufCManifest));

	/* a.proto: Outer, Outer.Inner, Outer.MEntry, Second (parents before
	 * children); b.proto and c.proto have no messages */
	assert(m->n_messages == 4);
	assert(m->messages[0] == &mf__outer__descriptor);
	assert(has_message(m, "mf.Outer.Inner"));
	assert(has_message(m, "mf.Outer.MEntry"));
	assert(m->messages[3] == &mf__second__descriptor || has_message(m, "mf.Second"));

	/* enums, by file: a's own, then those of a's messages; then b's */
	assert(m->n_enums == 3);
	assert(m->enums[0] == &mf__top__descriptor);
	assert(has_enum(m, "mf.Outer.Kind"));
	assert(m->enums[2] == &mf__only_enum__descriptor);

	assert(m->n_services == 1);
	assert(m->services[0] == &mf__svc__descriptor);

	puts("manifest: ok");
	return 0;
}
