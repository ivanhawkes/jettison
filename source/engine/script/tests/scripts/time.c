/* The script suite's module for time: timers that repeat and that do not, the seconds and the step a
 * handler reads, timers the host refuses, and inputs that may ask for none of it. */
#include "jettison_script.h"

#define TEXT(literal) (literal), sizeof(literal) - 1

static int32_t s_begun;
static int32_t s_ticks;
static int32_t s_once;
static int32_t s_asked;

JETTISON_EXPORT("on_begun") void on_begun(const Script_Ready *event)
{
	(void)event;
	++s_begun;
	jettison_timer_start(TEXT("tick"), 0.5, 1);
	jettison_timer_start(TEXT("once"), 0.25, 0);
}

JETTISON_EXPORT("on_due") void on_due(const Time_Due *event)
{
	switch (event->name.data[0])
	{
		case 't': ++s_ticks; break;
		case 'o': ++s_once; break;
		case 'x': __builtin_trap();
		default: ++s_asked; break;
	}
}

JETTISON_EXPORT("begun") int32_t begun(void) { return s_begun; }
JETTISON_EXPORT("ticks") int32_t ticks(void) { return s_ticks; }
JETTISON_EXPORT("once") int32_t once(void) { return s_once; }
JETTISON_EXPORT("asked") int32_t asked(void) { return s_asked; }
JETTISON_EXPORT("milliseconds") int32_t milliseconds(void)
{
	return (int32_t)(jettison_time_seconds() * 1000.0);
}
JETTISON_EXPORT("step") int32_t step(void) { return (int32_t)jettison_time_step(); }

/* A timer of its own for each of count names, of so many milliseconds. */
JETTISON_EXPORT("start") void start(int32_t count, int32_t milliseconds)
{
	for (int32_t index = 0; index < count; ++index)
	{
		const char name[2] = {'a', (char)('0' + index)};
		jettison_timer_start(name, sizeof(name), milliseconds / 1000.0, 1);
	}
}

JETTISON_EXPORT("stop") void stop(void) { jettison_timer_stop(TEXT("tick")); }
JETTISON_EXPORT("start_trap") void start_trap(void) { jettison_timer_start(TEXT("x"), 0.5, 1); }
JETTISON_EXPORT("start_nan") void start_nan(void)
{
	jettison_timer_start(TEXT("a"), __builtin_nan(""), 1);
}
JETTISON_EXPORT("start_unnamed") void start_unnamed(void) { jettison_timer_start(TEXT(""), 0.5, 1); }

JETTISON_EXPORT("clock") double clock(void) { return jettison_time_seconds(); }
JETTISON_EXPORT("counts") double counts(void) { return (double)jettison_time_step(); }
JETTISON_EXPORT("starts") double starts(void)
{
	jettison_timer_start(TEXT("a"), 0.5, 1);
	return 1.0;
}
JETTISON_EXPORT("stops") double stops(void)
{
	jettison_timer_stop(TEXT("tick"));
	return 1.0;
}
