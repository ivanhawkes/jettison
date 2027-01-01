/* The script suite's module for what a mod keeps for the player: a value kept, read and taken away,
 * values past what it may keep, and inputs that may do neither. */
#include "jettison_script.h"

#define TEXT(literal) (literal), sizeof(literal) - 1

static uint8_t s_bytes[4096];

JETTISON_EXPORT("keep") void keep(int32_t value)
{
	jettison_setting_store(TEXT("colour"), &value, sizeof(value));
}

/* The value kept, or -1 for none. */
JETTISON_EXPORT("kept") int32_t kept(void)
{
	int32_t value = 0;
	return jettison_setting_load(TEXT("colour"), &value, sizeof(value)) == sizeof(value) ? value : -1;
}

JETTISON_EXPORT("drop") void drop(void) { jettison_setting_store(TEXT("colour"), s_bytes, 0); }

/* So many keys, each of size bytes. */
JETTISON_EXPORT("hoard") void hoard(int32_t keys, int32_t size)
{
	for (int32_t index = 0; index < keys; ++index)
	{
		const char key[2] = {'k', (char)('0' + index)};
		jettison_setting_store(key, sizeof(key), s_bytes, (uint32_t)size);
	}
}

JETTISON_EXPORT("unnamed") void unnamed(void) { jettison_setting_store(TEXT(""), s_bytes, 1); }

JETTISON_EXPORT("keeps") double keeps(void)
{
	keep(1);
	return 1.0;
}

JETTISON_EXPORT("reads") double reads(void) { return kept(); }
