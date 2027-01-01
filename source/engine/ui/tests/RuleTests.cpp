#include <jettison/ui/Amount.h>
#include <jettison/ui/Published.h>
#include <jettison/ui/UiSystem.h>

#include <jettison/reflect/Reflect.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace Jettison;

namespace
{
using Names = std::vector<std::string>;

struct Member
{
	std::string id;
	Ui::Amount health;
};


// A mod's panel over what a game publishes. An element is asked for a class by what the class has it
// say.
struct Fixture
{
	Test::Scratch scratch{"rule-tests"};
	Vfs::FileSystem files;
	Test::LogCapture log{{}, Core::Severity::Warning};
	Ui::Amount health{.now = 100.0, .most = 100.0};
	Ui::Wait dash;
	bool fighting{false};
	std::vector<Member> members;
	Ui::Published published;
	std::optional<Ui::UiSystem> ui;
	Ui::ModHandle mod;
	Ui::DocumentHandle panel;
	Names heard;
	double seconds{0.0};


	explicit Fixture(const std::string &body, std::vector<Member> group = {})
	    : members{std::move(group)}
	{
		static const bool registered = []
		{
			Ui::RegisterAmountTypes();
			Reflect::RegisterType<Member>("Test.RuleMember")
			    .Field<&Member::id>("id")
			    .Field<&Member::health>("health");
			return true;
		}();
		(void)registered;
		files.AddMount({"assets", JETTISON_ASSET_SOURCE_DIR, false});
		Put(body);
		scratch.Put("mod/ui/low.wav", "a sound");
		files.AddMount({"mod", scratch.Path("mod"), false});
		published.Bind("health", &health, "What is left of the player");
		published.Bind("dash", &dash, "Until the next dash");
		published.Bind("fighting", &fighting, "Whether there is a fight");
		published.Bind("members", &members, "The group");
		ui.emplace(files, 640, 480);
		ui->LoadFont("fonts/DroidSans.ttf");
		ui->Publish(published);
		ui->SetSounds([this](const std::string &path) { heard.push_back(path); });
		mod = ui->AddMod({"copper", 1, {0}});
		panel = ui->OpenPanel(mod, "ui/a.rml");
		Frame();
	}


	void Put(const std::string &body) const
	{
		scratch.Put(
		    "mod/ui/a.rml",
		    "<rml><head><style>* { display: block; font-family: Droid Sans; font-size: 16px; }"
		    "</style></head>\n<body data-model=\"game\">\n" +
		        body + "</body></rml>");
	}


	void Frame(double length = 0.02)
	{
		ui->Update(seconds += length);
	}


	void Health(double now, double length = 0.02)
	{
		health.now = now;
		published.Changed("health");
		Frame(length);
	}


	// The classes an element has, as the document holds them.
	std::string Classes(std::string_view id) const
	{
		return ui->ElementAttribute(panel, id, "class");
	}


	bool Shows(std::string_view id) const
	{
		const std::vector<Ui::ElementInfo> elements = ui->Elements("@copper/ui/a.rml");
		return std::ranges::find(elements, id, &Ui::ElementInfo::name) != elements.end();
	}


	Names Refused() const
	{
		Names refused;
		for (const Ui::RefusedRule &each : ui->RefusedRules(mod))
			refused.push_back(each.place + ": " + each.why);
		return refused;
	}
};
} // namespace


TEST_CASE(
    "Rules: a class goes on at one mark and off at the other, and a value between them turns nothing")
{
	Fixture fixture{
	    "<p id=\"bar\" data-rule-lit=\"health.share < 0.25; until: health.share > 0.3\">bar</p>\n"
	    "<p id=\"word\" data-rule-shown=\"health.share < 0.25 && !fighting\">low</p>\n"};
	CHECK(fixture.Classes("bar").empty());
	CHECK_FALSE(fixture.Shows("word"));
	fixture.Health(24.0);
	CHECK(fixture.Classes("bar") == "lit");
	CHECK(fixture.Shows("word"));

	// To and fro over the first mark, and up to the second.
	int turns = 0;
	std::string before = "lit";
	for (int frame = 0; frame < 100; ++frame)
	{
		fixture.Health(frame % 2 == 0 ? 26.0 : 24.0);
		turns += fixture.Classes("bar") != before ? 1 : 0;
		before = fixture.Classes("bar");
	}
	CHECK(turns == 0);
	fixture.Health(31.0);
	CHECK(fixture.Classes("bar").empty());
	fixture.Health(29.0);
	CHECK(fixture.Classes("bar").empty());

	fixture.Health(10.0);
	fixture.fighting = true;
	fixture.published.Changed("fighting");
	fixture.Frame();
	CHECK_FALSE(fixture.Shows("word"));
	CHECK(fixture.Classes("bar") == "lit");
	CHECK(fixture.ui->Problems() == 0);
}


TEST_CASE("Rules: one stays for its least time each way, and then is as it should be with nothing told")
{
	Fixture fixture{"<p id=\"bar\" data-rule-lit=\"health.now < 25; least: 0.5\">bar</p>\n"};
	fixture.Health(10.0);
	REQUIRE(fixture.Classes("bar") == "lit");
	fixture.Health(90.0, 0.1);
	CHECK(fixture.Classes("bar") == "lit");
	fixture.Frame(0.3);
	CHECK(fixture.Classes("bar") == "lit");
	fixture.Frame(0.2);
	CHECK(fixture.Classes("bar").empty());
	fixture.Health(10.0, 0.1);
	CHECK(fixture.Classes("bar").empty());

	// Back before the time is up, it has not turned at all.
	fixture.Health(90.0, 0.1);
	fixture.Frame(1.0);
	CHECK(fixture.Classes("bar").empty());
}


TEST_CASE("Rules: marks the wrong way round hold one on, and do not have it turn for ever")
{
	Fixture fixture{
	    "<p id=\"bar\" data-rule-lit=\"health.now < 50; until: health.now > 20\">bar</p>\n"};
	fixture.Health(30.0);
	fixture.Health(31.0);
	CHECK(fixture.Classes("bar") == "lit");
	fixture.Health(60.0);
	CHECK(fixture.Classes("bar").empty());
}


TEST_CASE("Rules: a wait that runs turns one at its time, with nothing sent")
{
	Fixture fixture{"<p id=\"ready\" data-rule-shown=\"dash.left == 0\">ready</p>\n"
	                "<p id=\"soon\" data-rule-shown=\"dash.left > 0 && dash.left < 3\">soon</p>\n"};
	CHECK(fixture.Shows("ready"));
	fixture.dash = {.began = 0.0, .ends = 10.0};
	fixture.published.Changed("dash");
	fixture.ui->SetGameTime(1.0);
	fixture.Frame();
	CHECK_FALSE(fixture.Shows("ready"));
	CHECK_FALSE(fixture.Shows("soon"));
	fixture.ui->SetGameTime(7.5);
	fixture.Frame();
	CHECK(fixture.Shows("soon"));
	fixture.ui->SetGameTime(10.0);
	fixture.Frame();
	CHECK(fixture.Shows("ready"));
	CHECK_FALSE(fixture.Shows("soon"));
}


TEST_CASE("Rules: a sound is heard once as one turns on, and not for what was so from the first")
{
	const std::string rule = "<p id=\"bar\" data-rule-lit=\"health.now < 25; until: health.now > 30; "
	                         "sound: low.wav\">bar</p>\n";
	Fixture fixture{rule + "<p data-rule-lit=\"health.now < 25; sound: /ui/low.wav\">and again</p>\n"};
	CHECK(fixture.heard.empty());
	fixture.Health(10.0);
	CHECK(fixture.heard == Names{"ui/low.wav"});
	fixture.Health(5.0);
	CHECK(fixture.heard.size() == 1);

	// Read again as its language changes or its file is saved, it has turned nothing.
	fixture.Health(27.0);
	fixture.scratch.Put("mod/ui/b.rcss", "p { color: red; }");
	fixture.Put(rule + "<p>more</p>");
	REQUIRE(fixture.ui->ReloadChanged() == 1);
	fixture.Frame();
	CHECK(fixture.Classes("bar") == "lit");
	CHECK(fixture.heard.size() == 1);

	// A panel the player has put away is not heard.
	fixture.Health(90.0);
	fixture.ui->PlacePanel(fixture.panel, {.at = {}, .size = {}, .hidden = true});
	fixture.Health(10.0);
	CHECK(fixture.heard.size() == 1);
}


TEST_CASE("Rules: in a list each row has its own, which goes with the row and not with its place")
{
	Fixture fixture{
	    "<p data-for=\"member, i : members\" data-attr-id=\"'row-' + i\" "
	    "data-rule-low=\"member.health.share < 0.25; until: member.health.share > 0.5; sound: "
	    "low.wav\">"
	    "{{member.id}}</p>\n<p id=\"gone\" data-rule-shown=\"!members.tin\">tin is away</p>\n",
	    {{"ore", {90.0, 0.0, 100.0}}, {"tin", {10.0, 0.0, 100.0}}, {"zinc", {90.0, 0.0, 100.0}}}};
	const auto change = [&]
	{
		fixture.published.Changed("members");
		fixture.Frame();
	};
	CHECK(fixture.Classes("row-0").empty());
	CHECK(fixture.Classes("row-1") == "low");
	CHECK_FALSE(fixture.Shows("gone"));
	fixture.members[1].health.now = 40.0;
	change();
	CHECK(fixture.Classes("row-1") == "low");

	// Tin is the first now, between the marks and still low, and zinc never was.
	fixture.members.erase(fixture.members.begin());
	change();
	CHECK(fixture.Classes("row-0") == "low");
	CHECK(fixture.Classes("row-1").empty());
	CHECK(fixture.heard.empty());
	fixture.members.erase(fixture.members.begin());
	change();
	CHECK(fixture.Classes("row-0").empty());
	CHECK(fixture.Shows("gone"));
	CHECK(fixture.ui->Problems() == 0);
}


TEST_CASE("Rules: one that is wrong is left out, by its line and in words, and the rest go on")
{
	Fixture fixture{
	    "<p id=\"fine\" data-rule-lit=\"health.now < 25\">fine</p>\n"
	    "<p id=\"typo\" data-rule-lit=\"helth.now < 25\">typo</p>\n"
	    "<p data-rule-lit=\"health.noww &lt; 25\">field</p>\n"
	    "<p data-rule-lit=\"(health.now < 25\">bracket</p>\n"
	    "<p data-rule-lit=\"health.now < 25; untill: health.now > 30\">part</p>\n"
	    "<p data-rule-lit=\"health.now < 25; least: soon\">least</p>\n"
	    "<p data-rule-lit=\"health.now < 25; sound: none.wav\">sound</p>\n"
	    "<p data-rule=\"health.now < 25\">what</p>\n"
	    "<p data-rule-lit=\"\">when</p>\n"
	    "<p data-for=\"member : members\" data-rule-lit=\"member.helth.now < 25\">row</p>\n"
	    "<p data-rule-gone=\"!members.tin.helth\">absent</p>\n"
	    "<p data-rule-odd=\"odd(health.now)\">odd</p>\n"
	    "<p data-rule-none=\"!health.now.more\">none</p>\n",
	    {{"ore", {}}, {"zinc", {}}}};
	const Names refused = fixture.Refused();
	const Names expected{
	    "4, data-rule-lit: there is no 'helth' here; there is dash, fighting, health, members",
	    "5, data-rule-lit: 'Ui.Amount' has no field 'noww': it has now, least, most, share",
	    "6, data-rule-lit: at its character 16: Expected ')' but found end of string.",
	    "7, data-rule-lit: 'untill' is not a part of a rule: after what it is on by come until:, "
	    "least: "
	    "and sound:",
	    "8, data-rule-lit: 'soon' is not how many seconds it stays at the least",
	    "9, data-rule-lit: there is no sound 'none.wav'",
	    "10, data-rule: it does not say what it sets: a class, as data-rule-low, or data-rule-shown",
	    "11, data-rule-lit: it does not say when",
	    "13, data-rule-gone: 'Test.RuleMember' has no field 'helth': it has id, health",
	    "14, data-rule-odd: there is no function 'odd'",
	    "15, data-rule-none: Could not get value from data variable 'health.now.more'.",
	    "12, data-rule-lit: 'Test.RuleMember' has no field 'helth': it has id, health"};
	REQUIRE(refused.size() == expected.size());
	for (std::size_t each = 0; each < refused.size(); ++each)
		CHECK(refused[each] == "ui/a.rml, line " + expected[each]);
	fixture.Health(10.0);
	CHECK(fixture.Classes("fine") == "lit");
	CHECK(fixture.Classes("typo").empty());
	CHECK(fixture.ui->Problems() == refused.size());
	CHECK(fixture.log.Contains(
	    "The mod 'copper', ui/a.rml, line 4, data-rule-lit: the rule is left out"));

	// Mended, it is no longer told of.
	fixture.Put("<p id=\"typo\" data-rule-lit=\"health.now < 25\">typo</p>\n");
	REQUIRE(fixture.ui->ReloadChanged() == 1);
	fixture.Frame();
	CHECK(fixture.Refused().empty());
	CHECK(fixture.Classes("typo") == "lit");
}


TEST_CASE("Rules: a document has so many at work, and the rest are left out")
{
	std::string body;
	for (int rule = 0; rule < 510; ++rule)
		body += std::format("<p id=\"p{0}\" data-rule-lit=\"health.now < {0}\">{0}</p>\n", rule + 1);
	Fixture fixture{body};
	fixture.Health(0.0);
	CHECK(fixture.Classes("p500") == "lit");
	CHECK(fixture.Classes("p501").empty());
	REQUIRE(fixture.Refused().size() == 10);
	CHECK(
	    fixture.Refused().front() == "ui/a.rml, line 503, data-rule-lit: it is past the 500 rules that "
	                                 "one document may have at work");

	// The document read again beside itself has room for as many.
	fixture.Put(body + "<p>more</p>");
	REQUIRE(fixture.ui->ReloadChanged() == 1);
	fixture.Frame();
	CHECK(fixture.Refused().size() == 10);
}


TEST_CASE(
    "Rules benchmark: a hundred, at rest, told of a change, and by waits that run" * doctest::skip())
{
	std::string with;
	std::string without;
	for (int rule = 0; rule < 100; ++rule)
	{
		with += std::format(
		    "<p data-rule-lit=\"{1}.share < 0.{0:02} && !fighting; until: {1}.share > 0.5\">x</p>\n",
		    rule / 2, rule % 2 == 0 ? "health" : "dash");
		without += "<p>x</p>\n";
	}
	for (const std::string_view shown : {"no rules", "rules", "rules in a hidden group"})
	{
		const bool hidden = shown.ends_with("group");
		Fixture fixture{
		    hidden             ? "<div data-rule-shown=\"fighting\">" + with + "</div>"
		    : shown == "rules" ? with
		                       : without};
		const auto time = [&](auto before)
		{
			constexpr int kFrames = 2000;
			const auto start = std::chrono::steady_clock::now();
			for (int frame = 0; frame < kFrames; ++frame)
			{
				before(frame);
				fixture.Frame();
			}
			return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start)
			           .count() /
			       kFrames;
		};
		const double rest = time([](int) {});
		const double told = time(
		    [&](int frame)
		    {
			    fixture.health.now = 60.0 + frame % 7;
			    fixture.published.Changed("health");
		    });
		fixture.dash = {.began = 0.0, .ends = 1e6};
		fixture.published.Changed("dash");
		const double waits = time([&](int frame) { fixture.ui->SetGameTime(frame); });
		MESSAGE(
		    std::string{shown}, ": at rest ", rest, " us a frame, fifty told of a change ", told,
		    ", fifty by a wait that runs ", waits);
	}
}
