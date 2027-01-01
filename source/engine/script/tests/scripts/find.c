/* The script suite's module for finding things: every entity with a component walked an array at a time,
 * a find the host refuses, and an input that may not. */
#include "jettison_script.h"

static jettison_entity s_found[300];

/* How many there are, by arrays of so many, or -1 for two out of order. */
JETTISON_EXPORT("count") int32_t count(int32_t capacity)
{
	int32_t total = 0;
	jettison_entity last = JETTISON_NO_ENTITY;
	for (;;)
	{
		const uint32_t found = jettison_find_Test_Hold(last, s_found, (uint32_t)capacity);
		if (found == 0)
			return total;
		for (uint32_t index = 0; index < found; ++index)
		{
			if (last != JETTISON_NO_ENTITY && s_found[index] <= last)
				return -1;
			last = s_found[index];
		}
		total += (int32_t)found;
	}
}

/* How many one answer holds, asked for 300. */
JETTISON_EXPORT("most") int32_t most(void)
{
	return (int32_t)jettison_find_Test_Hold(JETTISON_NO_ENTITY, s_found, 300);
}

/* The first after the entity given, or -1. */
JETTISON_EXPORT("after") int32_t after(int32_t entity)
{
	return jettison_find_Test_Hold((jettison_entity)entity, s_found, 1) == 1 ? (int32_t)s_found[0] : -1;
}

JETTISON_EXPORT("wild") void wild(void)
{
	jettison_find_Test_Hold(JETTISON_NO_ENTITY, (jettison_entity *)0x7ffffff0, 1);
}

JETTISON_EXPORT("too_many") void too_many(void)
{
	jettison_find_Test_Hold(JETTISON_NO_ENTITY, s_found, 0x40000001u);
}

JETTISON_EXPORT("finds") double finds(void) { return most(); }
