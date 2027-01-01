/* Who did how much: an event's amounts added up by the name each came from, with every one's share, its rate
 * a second and a bar that moves. It is put away by a key of its own, and has its colour after a restart. */
#include "jettison_script.h"

#define TEXT(literal) (literal), sizeof(literal) - 1
#define DOCUMENT TEXT("ui/meter/meter.rml")

/* How often the bars move, in seconds, and how much of the way to where they belong they go each time. */
#define FRAME 0.1
#define EASE 0.4

/* Rows, and the bytes of a name's that are kept. What has no row left is in the whole that shares are of. */
enum { kSources = 12, kName = 32 };

typedef struct Source
{
	char name[kName];
	uint32_t size;
	double amount;
	double width;
} Source;

static const char *const s_colours[] = {"#89b4fa", "#a6e3a1", "#fab387", "#cba6f7"};
enum { kColours = sizeof(s_colours) / sizeof(s_colours[0]), kColourSize = 7 };

static Source s_sources[kSources];

/* The sources' indices, the largest amount first. */
static uint32_t s_order[kSources];
static uint32_t s_count;
static double s_whole;
static double s_began;
static double s_last;

/* What the player has settled, as it is kept: the colour's index, and whether the meter is put away. */
static struct Settled
{
	uint8_t colour;
	uint8_t away;
} s_settled;

static int is(const jettison_string *text, const char *name, uint32_t size)
{
	if (text->size != size)
		return 0;
	for (uint32_t index = 0; index < size; ++index)
		if (text->data[index] != name[index])
			return 0;
	return 1;
}

/* As much of a name as is kept, cut between two characters. */
static jettison_string kept(jettison_string name)
{
	if (name.size > kName)
		for (name.size = kName; name.size > 0 && ((uint8_t)name.data[name.size] & 0xC0) == 0x80;)
			--name.size;
	return name;
}

/* The rows as the amounts are, each bar a part of the way to its width. */
static void fill(void)
{
	const double largest = s_count > 0 ? s_sources[s_order[0]].amount : 0;
	const double seconds = s_last - s_began > 1 ? s_last - s_began : 1;
	jettison_ui_rows(TEXT("sources"), s_count);
	for (uint32_t row = 0; row < s_count; ++row)
	{
		Source *source = &s_sources[s_order[row]];
		source->width += EASE * (100 * source->amount / largest - source->width);
		jettison_ui_text(TEXT("sources.name"), row, source->name, source->size);
		jettison_ui_number(TEXT("sources.amount"), row, source->amount);
		jettison_ui_number(TEXT("sources.share"), row, 100 * source->amount / s_whole);
		jettison_ui_number(TEXT("sources.rate"), row, source->amount / seconds);
		jettison_ui_number(TEXT("sources.width"), row, source->width);
	}
}

static void add(jettison_string name, double amount)
{
	/* An amount that is none, or is not a number, adds nothing. */
	if (!(amount > 0) || amount > 1e300)
		return;
	name = kept(name);
	s_last = jettison_time_seconds();
	if (s_whole == 0)
		s_began = s_last;
	s_whole += amount;
	uint32_t at = 0;
	while (at < s_count && !is(&name, s_sources[s_order[at]].name, s_sources[s_order[at]].size))
		++at;
	if (at == s_count)
	{
		if (s_count == kSources)
			return;
		Source *source = &s_sources[s_count];
		for (uint32_t index = 0; index < name.size; ++index)
			source->name[index] = name.data[index];
		source->size = name.size;
		source->amount = 0;
		source->width = 0;
		s_order[s_count] = s_count;
		++s_count;
	}
	const uint32_t index = s_order[at];
	s_sources[index].amount += amount;
	for (; at > 0 && s_sources[s_order[at - 1]].amount < s_sources[index].amount; --at)
		s_order[at] = s_order[at - 1];
	s_order[at] = index;
}

static void show(void)
{
	jettison_ui_text(TEXT("colour"), 0, s_colours[s_settled.colour], kColourSize);
	if (s_settled.away)
	{
		jettison_ui_close(DOCUMENT);
		jettison_timer_stop(TEXT("bars"));
		return;
	}
	fill();
	jettison_ui_open(DOCUMENT, TEXT("panel"));
	jettison_timer_start(TEXT("bars"), FRAME, 1);
}

/* What the player settled in a run before. What is not as this release keeps it is as if there were none. */
JETTISON_EXPORT("on_start") void on_start(const Script_Ready *event)
{
	(void)event;
	struct Settled settled;
	if (jettison_setting_load(TEXT("settled"), &settled, sizeof(settled)) == sizeof(settled) &&
	    settled.colour < kColours)
		s_settled = settled;
}

JETTISON_EXPORT("on_ready") void on_ready(const Screen_Ready *event)
{
	(void)event;
	show();
}

JETTISON_EXPORT("on_due") void on_due(const Time_Due *event)
{
	(void)event;
	fill();
}

JETTISON_EXPORT("on_action") void on_action(const Action_Pressed *event)
{
	const Screen_Argument *values = event->arguments.data;
	const uint32_t count = event->arguments.size;
	if (is(&event->name, TEXT("add")))
	{
		if (count == 2)
			add(values[0].text, values[1].number);
		return;
	}
	if (is(&event->name, TEXT("clear")))
	{
		s_count = 0;
		s_whole = 0;
		return;
	}

	/* The next colour for a key, or the one the console names by its number. */
	if (is(&event->name, TEXT("toggle")))
		s_settled.away = !s_settled.away;
	else if (count == 0)
		s_settled.colour = (s_settled.colour + 1) % kColours;
	else if (values[0].number >= 1 && values[0].number <= kColours)
		s_settled.colour = (uint8_t)(values[0].number - 1);
	jettison_setting_store(TEXT("settled"), &s_settled, sizeof(s_settled));
	show();
}

/* An event of the game's with an amount and who it came from: here the app suite's, which its definition
 * names beside these. */
JETTISON_EXPORT("on_amount") void on_amount(const Test_Ping *event)
{
	add(event->text, event->value);
}
