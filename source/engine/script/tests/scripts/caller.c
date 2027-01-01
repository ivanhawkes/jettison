/* The script suite's mod that calls on its library (library.c), and offers it something in turn. */
#include "tally.h"

static Screen_Argument s_one;
static Script_Values s_values = {{&s_one, 1}};

static const Script_Values *number(double value)
{
	s_one.number = value;
	return &s_values;
}

/* What is offered to the library. */
JETTISON_EXPORT("back") const Script_Values *back(const void *none, const jettison_string *caller)
{
	(void)none;
	return number(caller->size);
}

JETTISON_EXPORT("add") int32_t add(int32_t amount) { return jettison_call_tally_add(number(amount)); }

/* How many entries there are, their sum, and the length of the name the last was added by: -1 for no answer. */
JETTISON_EXPORT("count") int32_t count(void)
{
	const Script_Values *all = jettison_call_tally_all(0);
	return all ? (int32_t)all->values.size : -1;
}

JETTISON_EXPORT("sum") int32_t sum(void)
{
	const Script_Values *all = jettison_call_tally_all(0);
	double whole = 0;
	for (uint32_t index = 0; all && index < all->values.size; ++index)
		whole += all->values.data[index].number;
	return (int32_t)whole;
}

JETTISON_EXPORT("last") int32_t last(void)
{
	const Script_Values *all = jettison_call_tally_all(0);
	return all && all->values.size > 0 ? (int32_t)all->values.data[all->values.size - 1].text.size : -1;
}

JETTISON_EXPORT("bid") int32_t bid(int32_t ship, int32_t amount)
{
	const Test_Ping ping = {.ship = (jettison_entity)ship, .count = amount};
	return jettison_call_tally_bid(&ping);
}

JETTISON_EXPORT("hold") int32_t hold(int32_t ship)
{
	const Test_Ping ping = {.ship = (jettison_entity)ship};
	const Test_Hold *held = jettison_call_tally_hold(&ping);
	return held ? (int32_t)held->cargo + (int32_t)held->owner.size : -1;
}

JETTISON_EXPORT("odd") int32_t odd(int32_t which)
{
	const Script_Values *answer = jettison_call_tally_odd(number(which));
	return answer ? (int32_t)answer->values.data[0].number : -1;
}

/* So many calls that each take the library a while. */
JETTISON_EXPORT("many") int32_t many(int32_t times)
{
	for (int32_t time = 0; time < times; ++time)
		jettison_call_tally_odd(number(5));
	return times;
}

JETTISON_EXPORT("around") int32_t around(void)
{
	const Script_Values *answer = jettison_call_tally_round(0);
	return answer ? (int32_t)answer->values.data[0].number : -1;
}

JETTISON_EXPORT("asks") double asks(void) { return count(); }

JETTISON_EXPORT("nothing") int32_t nothing(void) { return jettison_call_tally_add(0); }

static int32_t s_heard;
static int32_t s_last;
static int32_t s_echo;

/* What the library tells, each answered by adding as many times as it was told to. */
JETTISON_EXPORT("on_changed") void on_changed(const Script_Values *event)
{
	++s_heard;
	s_last = (int32_t)event->values.data[0].number;
	if (s_echo > 0)
	{
		--s_echo;
		add(s_last + 1);
	}
}

JETTISON_EXPORT("echo") int32_t echo(int32_t times) { return s_echo = times; }

/* How many it heard, in hundreds, and the last's number. */
JETTISON_EXPORT("heard") int32_t heard(void) { return s_heard * 100 + s_last; }

/* The same by the library's second version, of so many at the most. */
JETTISON_EXPORT("some") int32_t some(int32_t most)
{
	const Script_Values *all = jettison_call_tally_all_2(number(most));
	return all ? (int32_t)all->values.size : -1;
}

/* How often it was told that the library is there, in hundreds, and how many entries it then had. */
static int32_t s_ready;
JETTISON_EXPORT("on_ready") void on_ready(const Mod_Ready *event)
{
	s_ready += event->mod.size == 5 ? 100 : 10000;
	s_ready = s_ready / 100 * 100 + count();
}

JETTISON_EXPORT("ready") int32_t ready(void) { return s_ready; }

/* More than a mod may hand another. */
JETTISON_EXPORT("much") int32_t much(void)
{
	static char text[40000];
	Screen_Argument one = {.text = {text, sizeof(text)}};
	const Script_Values values = {{&one, 1}};
	return jettison_call_tally_add(&values);
}
