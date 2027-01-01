/* A panel of the list that the library larder keeps, asked of it whenever it has changed. Its key adds apples, or
 * what the console gives: basket add pears 3. */
#include "larder.h"

#define TEXT(literal) (literal), sizeof(literal) - 1

/* How often it looks whether the larder is there, in seconds. */
#define LOOK 1.0

static void fill(void)
{
	const Script_Values *list = jettison_call_larder_all(0);
	const uint32_t count = list ? list->values.size : 0;
	jettison_ui_flag(TEXT("without"), 0, list == 0);
	jettison_ui_rows(TEXT("rows"), count);
	for (uint32_t row = 0; row < count; ++row)
	{
		const Screen_Argument *line = &list->values.data[row];
		jettison_ui_text(TEXT("rows.what"), row, line->text.data, line->text.size);
		jettison_ui_number(TEXT("rows.many"), row, line->number);
	}
}

JETTISON_EXPORT("on_ready") void on_ready(const Screen_Ready *event)
{
	(void)event;
	fill();
	jettison_ui_open(TEXT("ui/basket/basket.rml"), TEXT("panel"));
	jettison_timer_start(TEXT("look"), LOOK, 1);
}

/* No event says that the larder is off, so it is seen by asking. */
JETTISON_EXPORT("on_due") void on_due(const Time_Due *event)
{
	(void)event;
	fill();
}

JETTISON_EXPORT("on_larder") void on_larder(const Mod_Ready *event)
{
	(void)event;
	fill();
}

JETTISON_EXPORT("on_changed") void on_changed(const Script_Values *event)
{
	(void)event;
	fill();
}

JETTISON_EXPORT("on_action") void on_action(const Action_Pressed *event)
{
	Screen_Argument one = {.text = {TEXT("apples")}, .number = 1};
	if (event->arguments.size > 0)
		one.text = event->arguments.data[0].text;
	if (event->arguments.size > 1)
		one.number = event->arguments.data[1].number;
	const Script_Values wanted = {{&one, 1}};
	if (!jettison_call_larder_add(&wanted))
		fill();
}
