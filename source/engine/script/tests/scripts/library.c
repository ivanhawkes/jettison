/* The script suite's library, loaded as the mod "tally": a list it keeps for the mods that call it, what it
 * does by its own grants, and every way for it to go wrong. */
#include "user.h"

enum { kEntries = 64, kName = 16, kHuge = 40000 };

static Screen_Argument s_entries[kEntries];
static char s_names[kEntries][kName];
static uint32_t s_count;
static int32_t s_begun;
static char s_huge[kHuge];
static Script_Values s_answer;
static double s_sum;

JETTISON_EXPORT("on_begun") void on_begun(const Script_Ready *event)
{
	(void)event;
	++s_begun;
}

JETTISON_EXPORT("add") void add(const Script_Values *value, const jettison_string *caller)
{
	for (uint32_t index = 0; index < value->values.size && s_count < kEntries; ++index)
	{
		const uint32_t size = caller->size < kName ? caller->size : kName;
		for (uint32_t at = 0; at < size; ++at)
			s_names[s_count][at] = caller->data[at];
		s_entries[s_count].text = (jettison_string){s_names[s_count], size};
		s_entries[s_count].number = value->values.data[index].number;
		s_sum += s_entries[s_count].number;
		++s_count;
	}
	if (s_count == 0)
		return;
	const Script_Values changed = {{&s_entries[s_count - 1], 1}};
	jettison_tell("changed", 7, &changed);
	Screen_Argument total = {.number = s_sum};
	const Script_Values values = {{&total, 1}};
	jettison_publish("total", 5, &values);
}

JETTISON_EXPORT("all") const Script_Values *all(const void *none, const jettison_string *caller)
{
	(void)none;
	(void)caller;
	s_answer.values.data = s_entries;
	s_answer.values.size = s_count;
	return &s_answer;
}

/* A later version of it, offered beside the first: no more of them than it is given the number of. */
JETTISON_EXPORT("some") const Script_Values *some(const Script_Values *value, const jettison_string *caller)
{
	all(0, caller);
	if (value->values.data[0].number < s_count)
		s_answer.values.size = (uint32_t)value->values.data[0].number;
	return &s_answer;
}

/* By the library's own grant, whoever calls. */
JETTISON_EXPORT("bid") void bid(const Test_Ping *value, const jettison_string *caller)
{
	Test_Pong pong = {.ship = value->ship, .total = value->count, .text = *caller};
	jettison_send_Test_Pong(&pong);
}

/* What it read itself, handed on as it is. */
JETTISON_EXPORT("hold") const Test_Hold *hold(const Test_Ping *value, const jettison_string *caller)
{
	(void)caller;
	return jettison_read_Test_Hold(value->ship);
}

JETTISON_EXPORT("odd") const Script_Values *odd(const Script_Values *value, const jettison_string *caller)
{
	(void)caller;
	static Screen_Argument one;
	s_answer.values.data = &one;
	s_answer.values.size = 1;
	switch ((int32_t)value->values.data[0].number)
	{
		case 0: return 0;
		case 1: __builtin_trap();
		case 2: return (const Script_Values *)0x7ffffff0;
		case 3: one.text = (jettison_string){s_huge, kHuge}; return &s_answer;
		case 4:
			for (volatile int32_t turn = 0;; ++turn)
				;
		case 6:
			for (int32_t time = 0; time < 1000; ++time)
				jettison_tell("changed", 7, value);
			return value;
		case 7: jettison_tell("gone", 4, value); return value;
		case 8: jettison_publish("gone", 4, value); return value;
		default:
			for (volatile int32_t turn = 0; turn < 1000; ++turn)
				;
			one.text = (jettison_string){0, 0};
			one.number = s_begun;
			return &s_answer;
	}
}

/* Another mod's answer, handed on: none where that one is at work. */
JETTISON_EXPORT("come_round") const Script_Values *come_round(const void *none, const jettison_string *caller)
{
	(void)caller;
	return jettison_call_user_back(none);
}
