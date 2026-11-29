/* Manifests: protoc --c_out=manifest-tag=mft:... a.proto b.proto c.proto */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "t/manifest/a.pb-c.h"
#include "t/manifest/b.pb-c.h"
#include "t/manifest/c.pb-c.h"
#include "mft-manifests.pb-c.h"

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
	const ProtobufCManifest *a = &mft__t_2fmanifest_2fa_2eproto__manifest;
	const ProtobufCManifest *b = &mft__t_2fmanifest_2fb_2eproto__manifest;
	const ProtobufCManifest *c = &mft__t_2fmanifest_2fc_2eproto__manifest;

	assert(a->struct_size == sizeof(ProtobufCManifest));

	/* a: Outer, Outer.Inner, Outer.MEntry, Second (parents before children) */
	assert(a->n_messages == 4);
	assert(a->messages[0] == &mf__outer__descriptor);
	assert(has_message(a, "mf.Outer.Inner"));
	assert(has_message(a, "mf.Outer.MEntry"));
	assert(a->messages[3] == &mf__second__descriptor || has_message(a, "mf.Second"));
	/* enums: the file's, then those of the messages */
	assert(a->n_enums == 2);
	assert(a->enums[0] == &mf__top__descriptor);
	assert(has_enum(a, "mf.Outer.Kind"));
	assert(a->n_services == 1);
	assert(a->services[0] == &mf__svc__descriptor);

	assert(b->n_messages == 0 && b->messages == NULL);
	assert(b->n_enums == 1 && b->enums[0] == &mf__only_enum__descriptor);
	assert(b->n_services == 0);

	assert(c->n_messages == 0 && c->n_enums == 0 && c->n_services == 0);

	assert(mft__n_manifests == 3);
	assert(mft__manifests[0] == a && mft__manifests[1] == b && mft__manifests[2] == c);

	puts("manifest: ok");
	return 0;
}
