#include <jettison/ui/Subtitles.h>

#include <jettison/test/Checks.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/ui/StringTable.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace Jettison;
using Ui::CutSubtitle;
using Ui::SubtitlePart;

namespace
{
using Rows = std::vector<std::string>;


std::vector<Rows> RowsOf(std::string_view text)
{
	std::vector<Rows> rows;
	for (const SubtitlePart &part : CutSubtitle(text))
		rows.push_back(part.rows);
	return rows;
}


std::ptrdiff_t TimesLogged(const Test::LogCapture &log, std::string_view text)
{
	const std::vector<std::string> messages = log.Messages();
	return std::ranges::count_if(
	    messages, [text](const std::string &message) { return Test::Contains(message, text); });
}


std::string RefusalOf(std::string_view text)
{
	return Test::Refusal([text] { (void)Ui::ReadFilmText("films/a.en.srt", text); });
}

constexpr std::string_view kLong =
    "This is the harbour master. Hold where you are until the tug is clear, then follow the green "
    "lights "
    "to berth nine. Do not cross the yellow line before we have said that you may.";

// Tables and films on a scratch mount, and the lines over them.
struct Fixture : Test::Scratch
{
	Fixture() : Test::Scratch{"subtitles-tests"}
	{
		Put("strings/en/voice.yaml",
		    std::format(
		        "version: 1\nvoice:\n  hail: Hello there.\n  long: \"{}\"\n"
		        "sounds:\n  door: \"[A door closes]\"\nspeakers:\n  guide: Guide\n",
		        kLong));
		Put("strings/ja/voice.yaml",
		    "version: 1\nvoice:\n  hail: こんにちは。\nspeakers:\n  guide: 案内人\n");
		files.AddMount({"scratch", Directory(), false});
		strings.Load(files, "en");
	}


	static Ui::SubtitledSound Voice(std::string key, double at, double length)
	{
		Ui::SubtitledSound sound;
		sound.id = 1;
		sound.key = std::move(key);
		sound.speaker = "speakers.guide";
		sound.at = at;
		sound.length = length;
		return sound;
	}


	// A frame with these playing, and the rows then on the screen of the first line, if there is one.
	Rows Frame(const std::vector<Ui::SubtitledSound> &sounds, double seconds = 0.1)
	{
		subtitles.Update(sounds, {}, {}, seconds);
		return subtitles.Lines().empty() ? Rows{} : subtitles.Lines().front().rows;
	}

	Vfs::FileSystem files;
	Ui::StringTable strings;
	Ui::Subtitles subtitles{files, strings};
};
} // namespace


TEST_CASE("Subtitles: a line is cut in parts of two rows, at a sentence's end where it has one")
{
	CHECK(RowsOf("").empty());
	CHECK(RowsOf("  \n ").empty());
	CHECK(RowsOf("Hello there.") == std::vector<Rows>{{"Hello there."}});

	// Forty-two letters are a row, and one more is two, as near in length as the words let them be.
	CHECK(
	    RowsOf("Twelve crates of tea and one of good coffee") ==
	    std::vector<Rows>{{"Twelve crates of tea", "and one of good coffee"}});

	const std::vector<SubtitlePart> parts = CutSubtitle(kLong);
	REQUIRE(parts.size() == 3);
	CHECK(
	    parts[0].rows ==
	    Rows{"This is the harbour master.", "Hold where you are until the tug is clear,"});
	CHECK(parts[1].rows == Rows{"then follow the green", "lights to berth nine."});
	CHECK(parts[2].rows == Rows{"Do not cross the yellow line", "before we have said that you may."});
	CHECK(parts[0].from == 0.0);
	CHECK(parts[1].from == doctest::Approx(70.0 / 177.0).epsilon(0.02));
	CHECK(parts[2].from == doctest::Approx(114.0 / 177.0).epsilon(0.02));

	// A newline ends a row, and a word longer than one is cut.
	CHECK(RowsOf("- Ready?\n- Ready.") == std::vector<Rows>{{"- Ready?", "- Ready."}});
	const std::vector<Rows> word = RowsOf(std::string(100, 'a'));
	REQUIRE(word.size() == 2);
	CHECK(word[0] == Rows{std::string(42, 'a'), std::string(42, 'a')});
	CHECK(word[1] == Rows{std::string(16, 'a')});

	// A French mark stays with the word before its space.
	CHECK(
	    RowsOf("Avez-vous vu passer le remorqueur hier soir ?") ==
	    std::vector<Rows>{{"Avez-vous vu passer le", "remorqueur hier soir ?"}});
}


TEST_CASE("Subtitles: Japanese breaks between letters, and not where a mark may not begin or end a row")
{
	// Twenty-one letters are a row. A full stop never begins the second, nor a bracket ends the first.
	constexpr std::string_view kText =
	    "こちらは港長です。曳船が離れるまで、その場で待機してください。それから緑の灯火に沿って「九番」"
	    "バースへ進んでください。黄色い線は越えないでください。";
	const std::vector<Rows> rows = RowsOf(kText);
	REQUIRE(rows.size() == 3);
	CHECK(rows[0] == Rows{"こちらは港長です。曳船が離れるまで、", "その場で待機してください。"});
	std::string whole;
	constexpr std::array<std::string_view, 9> kNotFirst{"。", "、", "」", "ー", "っ",
	                                                    "ょ", "ッ", "？", "』"};
	for (const Rows &part : rows)
	{
		CHECK(part.size() <= 2);
		for (const std::string &row : part)
		{
			INFO(row);
			CHECK(row.size() <= 21 * 3);
			CHECK_FALSE(row.ends_with("「"));
			CHECK(std::ranges::none_of(kNotFirst, [&](auto mark) { return row.starts_with(mark); }));
			whole += row;
		}
	}
	CHECK(rows[0].back().ends_with("。"));
	CHECK(whole == kText);

	// A word in Latin letters is not cut for the letters beside it, and Korean breaks at its spaces.
	for (const Rows &part : RowsOf("今日はこれからJETTISONの乗組員といっしょに出発します"))
		for (const std::string &row : part)
			CHECK(
			    (row.find("JETTISON") != std::string::npos ||
			     row.find_first_of("JETISON") == std::string::npos));
	CHECK(
	    RowsOf("안녕하세요 여러분 지금부터 우리는 항구로 돌아갑니다") ==
	    std::vector<Rows>{{"안녕하세요 여러분 지금부터", "우리는 항구로 돌아갑니다"}});
}


TEST_CASE("Subtitles: a line is up while its voice plays, and as long as it takes to read")
{
	Fixture fixture;
	CHECK(fixture.Frame({Fixture::Voice("voice.hail", 0.0, 0.3)}) == Rows{"Hello there."});
	CHECK(fixture.subtitles.Lines().front().speaker == "Guide");
	CHECK(fixture.Frame({Fixture::Voice("voice.hail", 0.2, 0.3)}) == Rows{"Hello there."});

	// Its voice is over in a third of a second, and it stays a second.
	for (int frame = 0; frame < 7; ++frame)
		CHECK(fixture.Frame({}) == Rows{"Hello there."});
	fixture.Frame({});
	CHECK(fixture.Frame({}).empty());

	// A long voice keeps a short text up.
	for (int frame = 0; frame < 50; ++frame)
		CHECK(fixture.Frame({Fixture::Voice("voice.hail", 0.1 * frame, 5.0)}) == Rows{"Hello there."});
	CHECK(fixture.Frame({}).empty());

	// One already well begun when first heard is at its part.
	CHECK(
	    fixture.Frame({Fixture::Voice("voice.long", 9.9, 10.0)}).front() ==
	    "Do not cross the yellow line");
}


TEST_CASE("Subtitles: a long line's parts keep to the voice, and to its marks where it has them")
{
	const auto secondAt = [](std::vector<double> marks, double length)
	{
		Fixture fixture;
		double at = 0.0;
		for (; at < length; at += 0.1)
		{
			Ui::SubtitledSound voice = Fixture::Voice("voice.long", at, length);
			voice.marks = marks;
			if (fixture.Frame({voice}).front() == "then follow the green")
				return at;
		}
		return at;
	};

	// By its share of the text, 40%; by the marks, one for each part after the first; and by the
	// nearest of more than that.
	CHECK(secondAt({}, 20.0) == doctest::Approx(8.0).epsilon(0.03));
	CHECK(secondAt({7.0, 12.0}, 20.0) == doctest::Approx(7.1).epsilon(0.02));
	CHECK(secondAt({2.0, 5.0, 9.0, 16.0}, 20.0) == doctest::Approx(9.1).epsilon(0.02));

	// A voice too quick to read by waits for the reader, and the rest follows once it has ended.
	Fixture fixture;
	std::vector<std::string> firsts;
	double seconds = 0.0;
	for (double at = 0.0;; at += 0.1, seconds += 0.1)
	{
		const Rows rows =
		    at < 3.0 ? fixture.Frame({Fixture::Voice("voice.long", at, 3.0)}) : fixture.Frame({});
		if (rows.empty())
			break;
		if (firsts.empty() || firsts.back() != rows.front())
			firsts.push_back(rows.front());
	}
	CHECK(firsts.size() == 3);
	CHECK(seconds == doctest::Approx(177.0 / 17.0).epsilon(0.05));

	// One cut short goes no further than it had got.
	CHECK(fixture.Frame({Fixture::Voice("voice.long", 1.0, 20.0)}).front().starts_with("This is"));
	for (int frame = 0; frame < 30; ++frame)
		CHECK(fixture.Frame({}).front().starts_with("This is"));
	for (int frame = 0; frame < 20; ++frame)
		fixture.Frame({});
	CHECK(fixture.Frame({}).empty());
}


TEST_CASE("Subtitles: captions are off until asked for, and a loop is named as it begins")
{
	Fixture fixture;
	Ui::SubtitledSound door;
	door.id = 2;
	door.key = "sounds.door";
	door.caption = true;
	door.length = 0.4;
	CHECK(fixture.Frame({door}).empty());
	fixture.subtitles.Show(true, true);
	CHECK(fixture.Frame({door}) == Rows{"[A door closes]"});
	CHECK(fixture.subtitles.Lines().front().caption);

	// The same again is one line, not two.
	door.id = 3;
	fixture.Frame({door});
	CHECK(fixture.subtitles.Lines().size() == 1);
	fixture.subtitles.Show(false, false);
	CHECK(fixture.Frame({door, Fixture::Voice("voice.hail", 0.0, 1.0)}).empty());
	fixture.subtitles.Clear();
	fixture.subtitles.Show(true, true);

	door.loops = true;
	door.id = 4;
	int up = 0;
	for (int frame = 0; frame < 100; ++frame)
		up += fixture.Frame({door}).empty() ? 0 : 1;
	CHECK(up >= 9);
	CHECK(up <= 11);
}


TEST_CASE("Subtitles: a text no table has is logged once, and one refused says why")
{
	Fixture fixture;
	const Test::LogCapture log;
	CHECK(fixture.Frame({Fixture::Voice("voice.nobody", 0.0, 1.0)}).empty());
	CHECK(fixture.Frame({Fixture::Voice("voice.nobody", 0.1, 1.0)}).empty());
	CHECK(TimesLogged(log, "No table has the text 'voice.nobody'") == 1);
	CHECK(fixture.subtitles.Missing().contains("voice.nobody"));
	CHECK(fixture.strings.Problems() == 0);

	CHECK_THROWS_WITH_AS((void)CutSubtitle("caf\xc3"), "it is not UTF-8", std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    (void)CutSubtitle(std::string(5000, 'a')), "it is 5000 bytes, more than the 4096 a line may be",
	    std::runtime_error);

	// A name no table has is itself, but for a scene's entity's, which is nobody.
	Ui::SubtitledSound voice = Fixture::Voice("voice.hail", 0.0, 1.0);
	voice.speaker = "Mara Voss";
	fixture.Frame({voice});
	CHECK(fixture.subtitles.Lines().front().speaker == "Mara Voss");
	fixture.subtitles.Clear();
	voice.speaker = "speakers.crate-7";
	fixture.Frame({voice});
	CHECK(fixture.subtitles.Lines().front().speaker.empty());
}


TEST_CASE("Subtitles: which way a line is said from, while that is off the screen")
{
	Fixture fixture;
	const auto towards = [&](const glm::dvec3 &place)
	{
		fixture.subtitles.Clear();
		Ui::SubtitledSound voice = Fixture::Voice("voice.hail", 0.0, 1.0);
		voice.place = place;

		// From (0, 0, 10), looking along +X.
		const glm::dquat along = glm::angleAxis(glm::radians(-90.0), glm::dvec3{0.0, 1.0, 0.0});
		fixture.subtitles.Update({&voice, 1}, {}, {{0.0, 0.0, 10.0}, along, {1.0, 0.5}}, 0.1);
		return fixture.subtitles.Lines().front().towards;
	};
	CHECK_FALSE(towards({5.0, 0.0, 10.0}));
	CHECK_FALSE(towards({5.0, 0.0, 14.0}));
	const auto right = towards({0.0, 0.0, 14.0});
	REQUIRE(right);
	CHECK(right->x == doctest::Approx(1.0f));
	const auto behind = towards({-5.0, 0.0, 10.0});
	REQUIRE(behind);
	CHECK(behind->z == doctest::Approx(1.0f));
	const auto above = towards({5.0, 4.0, 10.0});
	REQUIRE(above);
	CHECK(above->y > 0.6f);

	// The player's own voice is from no way.
	CHECK_FALSE(towards({-0.1, 0.0, 10.0}));
}


TEST_CASE("Subtitles: a film's lines are by its own time, in the player's language or the nearest")
{
	Fixture fixture;
	fixture.Put(
	    "films/a.en.srt", "\xef\xbb\xbf"
	                      "1\r\n00:00:01,000 --> 00:00:03,000\r\n<i>One</i> < two\r\n\r\n\r\n"
	                      "2\r\n00:00:03,000 --> 00:00:11,000\r\n- Ready?\r\n- Ready.\r\n");
	fixture.Put("films/a.ja.srt", "1\n00:00:01.000 --> 00:00:03.000\n一つ\n");
	fixture.Put("films/bad.en.srt", "1\n00:00:01,000 -> 00:00:03,000\nOne\n");
	const auto at = [&](std::string_view path, double seconds)
	{
		const Ui::SubtitledFilm film{7, path, seconds, std::nullopt};
		fixture.subtitles.Update({}, {&film, 1}, {}, 0.1);
		return fixture.subtitles.Lines().empty() ? Rows{} : fixture.subtitles.Lines().front().rows;
	};
	CHECK(at("films/a.webm", 0.9).empty());
	CHECK(at("films/a.webm", 1.0) == Rows{"One < two"});
	CHECK(at("films/a.webm", 5.0) == Rows{"- Ready?", "- Ready."});

	// Sought back, and past the end.
	CHECK(at("films/a.webm", 2.9) == Rows{"One < two"});
	CHECK(at("films/a.webm", 11.0).empty());

	fixture.strings.Load(fixture.files, "ja");
	CHECK(at("films/a.webm", 1.0) == Rows{"一つ"});
	fixture.strings.Load(fixture.files, "de-AT");
	CHECK(at("films/a.webm", 1.0) == Rows{"One < two"});

	const Test::LogCapture log;
	CHECK(at("films/bad.webm", 1.0).empty());
	CHECK(at("films/bad.webm", 2.0).empty());
	CHECK(TimesLogged(log, "films/bad.en.srt:2: a line's times are written") == 1);
	CHECK(at("films/none.webm", 1.0).empty());
}


TEST_CASE("Subtitles: a film's file that is not one is refused, naming it, the row and why")
{
	CHECK(RefusalOf("").empty());
	CHECK(RefusalOf("Hello\n") == "Subtitles: films/a.en.srt:1: a line begins with its number");
	CHECK(
	    RefusalOf("1\n") ==
	    "Subtitles: films/a.en.srt:1: a line's times are written 00:01:02,500 --> 00:01:04,000");
	CHECK(
	    RefusalOf("1\n00:00:01,000 --> 00:61:00,000\nA\n").find(":2: a line's times") !=
	    std::string::npos);
	CHECK(
	    RefusalOf("1\n00:00:02,000 --> 00:00:02,000\nA\n") ==
	    "Subtitles: films/a.en.srt:2: a line ends before it begins");
	CHECK(RefusalOf("1\n00:00:01,000 --> 00:00:02,000\n\xff\n").ends_with("it is not UTF-8"));
	CHECK(
	    RefusalOf(std::string(std::size_t{1024} * 1024 + 1, ' ')).find("more than the 1048576") !=
	    std::string::npos);
	std::string many;
	for (int line = 0; line <= 7200; ++line)
		many += "1\n00:00:01,000 --> 00:00:02,000\nA\n\n";
	CHECK(RefusalOf(many).ends_with("it has more than the 7200 lines it may"));
}
