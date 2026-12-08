/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fatbin_reader_test_cases.c - the crafted containers of every case
 */
/*
 * Add one container to the list of cases.  The list is what the unit
 * checks read and what the shell test drives the tools over, so there is
 * one place that builds a broken container.
 */
static void
add_case(const char *name, uint8_t *data, size_t size)
{
	if (data == NULL || case_count >= MAX_CASES) {
		bad("the crafted cases are built");
		free(data);
		return;
	}
	cases[case_count].name = name;
	cases[case_count].data = data;
	cases[case_count].size = size;
	case_count++;
}

static const struct test_case *
find_case(const char *name)
{
	size_t i;

	for (i = 0; i < case_count; i++) {
		if (strcmp(cases[i].name, name) == 0)
			return &cases[i];
	}
	return NULL;
}

/* The image every case carries, and the values the cases need. */
static const char case_ptx[] =
    ".target sm_120\n.visible .entry k() { ret; }\n";
static const uint8_t arch_invalid[] = { 's', 'm', '_', 0xff, 0xfe };
static const uint8_t arch_control[] = {
	'a', '\n', 'b', 0x1b, ']', '0', ';', 'x', 0x07
};
static uint8_t arch_long[200];
static uint8_t unknown_long[300];
static uint8_t digest_long[65];
static uint8_t big_image[1024 * 1024];

/* A member with the two keys every case starts from. */
static void
plain_member(struct raw_member *member)
{
	memset(member, 0, sizeof(*member));
	member->string_count = 2;
	member->strings[0].key = CNFATBIN_KEY_TRIPLE;
	member->strings[0].value = (const uint8_t *)CNFATBIN_TRIPLE;
	member->strings[0].value_size = strlen(CNFATBIN_TRIPLE);
	member->strings[1].key = CNFATBIN_KEY_ARCH;
	member->strings[1].value = (const uint8_t *)"sm_120";
	member->strings[1].value_size = 6;
	member->image = (const uint8_t *)case_ptx;
	member->image_size = sizeof(case_ptx) - 1;
}

/* The three cases whose only difference is the arch value. */
static void
build_arch_cases(void)
{
	struct raw_member member;
	uint8_t *container;
	size_t size = 0;

	plain_member(&member);
	member.strings[1].value = arch_invalid;
	member.strings[1].value_size = sizeof(arch_invalid);
	container = build_raw(&member, 1, &size);
	add_case("arch-invalid-utf8", container, size);

	member.strings[1].value = arch_control;
	member.strings[1].value_size = sizeof(arch_control);
	container = build_raw(&member, 1, &size);
	add_case("arch-control-bytes", container, size);

	member.strings[1].value = arch_long;
	member.strings[1].value_size = sizeof(arch_long);
	container = build_raw(&member, 1, &size);
	add_case("value-too-long", container, size);
}

/* The two cases whose third key is one the reader does not know. */
static void
build_key_cases(void)
{
	struct raw_member member;
	uint8_t *container;
	size_t size = 0;

	plain_member(&member);
	member.string_count = 3;
	member.strings[2].key = "some.unknown.key";
	member.strings[2].value = unknown_long;
	member.strings[2].value_size = sizeof(unknown_long);
	container = build_raw(&member, 1, &size);
	add_case("unknown-long-key", container, size);

	member.strings[2].key = CNFATBIN_KEY_SHA256;
	member.strings[2].value = digest_long;
	member.strings[2].value_size = sizeof(digest_long);
	container = build_raw(&member, 1, &size);
	add_case("digest-too-long", container, size);
}

/* An entry with more strings than the four the reader knows. */
static void
build_many_strings_case(void)
{
	struct raw_member member;
	uint8_t *container;
	size_t size = 0;
	size_t i;

	plain_member(&member);
	member.string_count = 17;
	for (i = 2; i < 17; i++) {
		member.strings[i].key = "unknown.key";
		member.strings[i].value = unknown_long;
		member.strings[i].value_size = 8;
	}
	container = build_raw(&member, 1, &size);
	add_case("many-strings", container, size);
}

/* Two members that name the same image range. */
static void
build_overlap_case(void)
{
	struct raw_member members[2];
	uint8_t *container;
	size_t size = 0;
	size_t i;

	for (i = 0; i < 2; i++) {
		plain_member(&members[i]);
		members[i].image = big_image;
		members[i].image_size = sizeof(big_image);
	}
	/* The second member holds no image of its own: it names the image
	 * of the first, so the container asks for twice the hashing work. */
	members[1].image_size = 0;
	container = build_raw(members, 2, &size);
	if (container != NULL) {
		uint64_t first_image =
		    get_le64(container + CNFATBIN_HEADER_SIZE + 24);

		put_le64(container + CNFATBIN_HEADER_SIZE + CNFATBIN_ENTRY_SIZE +
		    24, first_image);
		put_le64(container + CNFATBIN_HEADER_SIZE + CNFATBIN_ENTRY_SIZE +
		    32, sizeof(big_image));
	}
	add_case("overlapping-images", container, size);
}

/*
 * Build the containers the cases need: the values that do not fit, the key
 * we do not know, the digest that is not a digest and the two members that
 * name the same image.
 */
static void
build_cases(void)
{
	size_t i;

	memset(arch_long, 'a', sizeof(arch_long));
	memset(unknown_long, 'x', sizeof(unknown_long));
	for (i = 0; i < sizeof(digest_long); i++)
		digest_long[i] = (uint8_t)('0' + (i % 10));
	memset(big_image, 'y', sizeof(big_image));
	build_arch_cases();
	build_key_cases();
	build_many_strings_case();
	build_overlap_case();
}
