/* The script suite's module for a screen of the mod's own: every ui import called, each event of a
 * screen's answered with one, and calls the host refuses. */
#include "jettison_script.h"

#define TEXT(literal) (literal), sizeof(literal) - 1

JETTISON_EXPORT("on_ready") void on_ready(const Screen_Ready *event)
{
	(void)event;
	jettison_ui_text(TEXT("title"), 0, TEXT("Bids"));
	jettison_ui_rows(TEXT("bids"), 2);
	jettison_ui_text(TEXT("bids.who"), 1, TEXT("Anna"));
	jettison_ui_number(TEXT("bids.offer"), 1, 12.5);
	jettison_ui_flag(TEXT("open"), 0, 1);
	if (!jettison_ui_open(TEXT("ui/bids.rml"), TEXT("console")))
		jettison_log(JETTISON_INFO, TEXT("goes on without"));
}

/* Says back what was pressed: its name, and its first argument's text and number. */
JETTISON_EXPORT("on_pressed") void on_pressed(const Screen_Pressed *event)
{
	jettison_ui_text(TEXT("pressed"), 0, event->name.data, event->name.size);
	if (event->arguments.size == 0)
		return;
	const Screen_Argument *first = event->arguments.data;
	jettison_ui_text(TEXT("argument"), 0, first->text.data, first->text.size);
	jettison_ui_number(TEXT("number"), 0, first->number);
}

JETTISON_EXPORT("on_typed") void on_typed(const Screen_Typed *event)
{
	jettison_ui_text(TEXT("typed"), event->row, event->text.data, event->text.size);
	jettison_ui_number(TEXT("number"), 0, event->number);
	jettison_ui_flag(TEXT("flag"), 0, event->flag);
}

JETTISON_EXPORT("on_closed") void on_closed(const Screen_Closed *event)
{
	jettison_ui_flag(TEXT("by_player"), 0, event->byPlayer);
	jettison_ui_close(event->document.data, event->document.size);
}

/* Calls refused: a text that is not UTF-8, one past the end of memory, and one while it answers. */
JETTISON_EXPORT("bad_text") void bad_text(void)
{
	jettison_ui_text(TEXT("title"), 0, TEXT("\xc3("));
}

JETTISON_EXPORT("wild_text") void wild_text(void)
{
	jettison_ui_text(TEXT("title"), 0, (const char *)0x7ffffff0, 100);
}

JETTISON_EXPORT("asks") double asks(void)
{
	return jettison_ui_open(TEXT("ui/bids.rml"), TEXT(""));
}
