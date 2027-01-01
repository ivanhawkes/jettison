/* A window for sharing out goods: a table with a filter over it, and an offer for the one chosen. The
 * definition grants "ui" alone, and the document (ui/loot/loot.rml) shows what is set here by the data
 * model of the script's name. */
#include "jettison_script.h"

#define TEXT(literal) (literal), sizeof(literal) - 1
#define DOCUMENT TEXT("ui/loot/loot.rml")
#define OFFERS TEXT("ui/loot/offers.rml")

typedef struct Good
{
	const char *name;
	uint32_t size;
	double offer;
} Good;

static Good s_goods[] = {
    {TEXT("copper wire"), 0.0}, {TEXT("copper sheet"), 0.0}, {TEXT("cobalt"), 0.0},
    {TEXT("lamp oil"), 0.0},    {TEXT("sailcloth"), 0.0},    {TEXT("tin sheet"), 0.0}};
enum { kGoods = sizeof(s_goods) / sizeof(s_goods[0]) };

static char s_filter[32];
static uint32_t s_filterSize;
static int32_t s_chosen = -1;
static double s_offer;

static int starts(const char *text, const char *part, uint32_t size)
{
	for (uint32_t index = 0; index < size; ++index)
		if (text[index] != part[index])
			return 0;
	return 1;
}

static int passes(const Good *good)
{
	for (uint32_t at = 0; at + s_filterSize <= good->size; ++at)
		if (starts(good->name + at, s_filter, s_filterSize))
			return 1;
	return 0;
}

/* The rows that pass the filter: the count first, and then each one's values. */
static void fill(void)
{
	uint32_t rows = 0;
	for (int index = 0; index < kGoods; ++index)
		rows += passes(&s_goods[index]);
	jettison_ui_rows(TEXT("goods"), rows);
	uint32_t row = 0;
	for (int index = 0; index < kGoods; ++index)
	{
		const Good *good = &s_goods[index];
		if (!passes(good))
			continue;
		jettison_ui_text(TEXT("goods.name"), row, good->name, good->size);
		jettison_ui_number(TEXT("goods.offer"), row, good->offer);
		++row;
	}
}

/* The goods with an offer, on a panel of the HUD that the player puts where they like. */
static void show_offers(void)
{
	uint32_t rows = 0;
	for (int index = 0; index < kGoods; ++index)
		rows += s_goods[index].offer > 0;
	jettison_ui_rows(TEXT("offers"), rows);
	uint32_t row = 0;
	for (int index = 0; index < kGoods; ++index)
	{
		const Good *good = &s_goods[index];
		if (good->offer <= 0)
			continue;
		jettison_ui_text(TEXT("offers.name"), row, good->name, good->size);
		jettison_ui_number(TEXT("offers.amount"), row, good->offer);
		++row;
	}
	jettison_ui_open(OFFERS, TEXT("panel"));
}

/* Where there is nothing to show it on, as on a server, the window does not open, and nothing is lost. */
static void show(void)
{
	fill();
	jettison_ui_open(DOCUMENT, TEXT(""));
}

/* What a field is bound to is set before the player can type in it. */
JETTISON_EXPORT("on_ready") void on_ready(const Screen_Ready *event)
{
	(void)event;
	jettison_ui_text(TEXT("filter"), 0, s_filter, s_filterSize);
	jettison_ui_text(TEXT("chosen"), 0, TEXT(""));
	jettison_ui_number(TEXT("offer"), 0, s_offer);
}

static int is(const jettison_string *text, const char *name, uint32_t size)
{
	return text->size == size && starts(text->data, name, size);
}

JETTISON_EXPORT("on_pressed") void on_pressed(const Screen_Pressed *event)
{
	if (is(&event->name, TEXT("open")))
		show();
	else if (is(&event->name, TEXT("close")))
		jettison_ui_close(DOCUMENT);
	else if (is(&event->name, TEXT("choose")) && event->arguments.size == 1)
	{
		const jettison_string *name = &event->arguments.data[0].text;
		for (int index = 0; index < kGoods; ++index)
			if (is(name, s_goods[index].name, s_goods[index].size))
				s_chosen = index;
		jettison_ui_text(TEXT("chosen"), 0, name->data, name->size);
	}
	else if (is(&event->name, TEXT("bid")) && s_chosen >= 0)
	{
		s_goods[s_chosen].offer = s_offer;
		fill();
		show_offers();
	}
}

/* The document shows what is typed already; the filter's rows are this script's to change. */
JETTISON_EXPORT("on_typed") void on_typed(const Screen_Typed *event)
{
	if (is(&event->name, TEXT("offer")))
		s_offer = event->number;
	else if (is(&event->name, TEXT("filter")) && event->text.size <= sizeof(s_filter))
	{
		s_filterSize = event->text.size;
		for (uint32_t index = 0; index < s_filterSize; ++index)
			s_filter[index] = event->text.data[index];
		fill();
	}
}

/* The game says that there is something to share out: an event of the app suite's, which its definition
 * names beside these. */
JETTISON_EXPORT("on_called") void on_called(const Test_Ping *event)
{
	(void)event;
	show();
}
