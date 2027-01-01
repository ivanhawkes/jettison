/* One list for every mod that has a use for it: what is wanted, how much of it and which mod asked. It is the
 * player's, so it is there after the library was off, and after a restart. */
#include "jettison_script.h"

#define TEXT(literal) (literal), sizeof(literal) - 1

/* Lines, and the bytes of one that are kept: what it is and who wants it. What is past either is not kept. */
enum { kLines = 24, kText = 48 };

typedef struct Line
{
	char text[kText];
	uint32_t size;
	double many;
} Line;

static struct List
{
	Line lines[kLines];
	uint32_t count;
} s_list;

/* The list as it is handed over. */
static Screen_Argument s_rows[kLines];
static Script_Values s_values = {{s_rows, 0}};

static const Script_Values *rows(void)
{
	for (uint32_t index = 0; index < s_list.count; ++index)
	{
		s_rows[index].text = (jettison_string){s_list.lines[index].text, s_list.lines[index].size};
		s_rows[index].number = s_list.lines[index].many;
	}
	s_values.values.size = s_list.count;
	return &s_values;
}

static uint32_t append(Line *line, jettison_string text)
{
	if (line->size + text.size > kText)
		return 0;
	for (uint32_t index = 0; index < text.size; ++index)
		line->text[line->size++] = text.data[index];
	return 1;
}

static Line *find(const Line *like)
{
	for (uint32_t index = 0; index < s_list.count; ++index)
	{
		Line *line = &s_list.lines[index];
		uint32_t same = 0;
		while (line->size == like->size && same < line->size && line->text[same] == like->text[same])
			++same;
		if (line->size == like->size && same == like->size)
			return line;
	}
	return 0;
}

JETTISON_EXPORT("on_start") void on_start(const Script_Ready *event)
{
	(void)event;
	struct List kept;
	if (jettison_setting_load(TEXT("list"), &kept, sizeof(kept)) == sizeof(kept) && kept.count <= kLines)
		s_list = kept;
	jettison_publish(TEXT("list"), rows());
}

JETTISON_EXPORT("on_add") void on_add(const Script_Values *value, const jettison_string *caller)
{
	for (uint32_t index = 0; index < value->values.size; ++index)
	{
		const Screen_Argument *wanted = &value->values.data[index];
		Line line = {.many = wanted->number};
		if (!append(&line, wanted->text) || !append(&line, (jettison_string){TEXT(", for ")}) ||
		    !append(&line, *caller))
			continue;
		Line *before = find(&line);
		if (before)
			before->many += line.many;
		else if (s_list.count < kLines)
			s_list.lines[s_list.count++] = line;
	}
	jettison_setting_store(TEXT("list"), &s_list, sizeof(s_list));
	jettison_publish(TEXT("list"), rows());
	jettison_tell(TEXT("changed"), value);
}

JETTISON_EXPORT("on_all") const Script_Values *on_all(const void *none, const jettison_string *caller)
{
	(void)none;
	(void)caller;
	return rows();
}
