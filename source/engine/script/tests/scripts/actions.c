/* The script suite's module for keys of the mod's own: what it heard of its actions. */
#include "jettison_script.h"

static int32_t s_pressed;
static int32_t s_size;
static int32_t s_value;

JETTISON_EXPORT("on_action") void on_action(const Action_Pressed *event)
{
	++s_pressed;
	s_size = (int32_t)event->name.size;
	s_value = event->arguments.size > 0 ? (int32_t)event->arguments.data[0].number : -1;
}

JETTISON_EXPORT("pressed") int32_t pressed(void) { return s_pressed; }
JETTISON_EXPORT("size") int32_t size(void) { return s_size; }
JETTISON_EXPORT("value") int32_t value(void) { return s_value; }
