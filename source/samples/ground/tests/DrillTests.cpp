#include <jettison/sample/Drill.h>

#include <jettison/test/LogCapture.h>
#include <jettison/ui/Published.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace Jettison;

namespace
{
constexpr double kStep = 1.0 / 60.0;

// The engine's test mod that shows the drill, by the UI alone.
struct Show
{
	Test::LogCapture log{{}, Core::Severity::Warning};
	Vfs::FileSystem files;
	Sample::Drill drill;
	Ui::Published published;
	std::optional<Ui::UiSystem> ui;
	Ui::DocumentHandle wings;
	double now{0.0};


	Show()
	{
		Sample::RegisterDrillTypes();
		files.AddMount({"engine", JETTISON_ASSET_SOURCE_DIR, false});
		files.AddMount({"mod:wings", std::filesystem::path{JETTISON_TEST_MODS_DIR} / "wings", false});
		drill.Publish(published);
		ui.emplace(files, 1920, 1080);
		ui->LoadFont("fonts/Roboto-Medium.ttf");
		ui->SetLanguage("en");
		ui->Publish(published);
		const Ui::ModHandle mod = ui->AddMod({"wings", 1, {0}});
		wings = ui->OpenPanel(mod, "ui/wings/wings.rml");
		ui->OpenPanel(mod, "ui/wings/chat.rml");
		ui->OpenPanel(mod, "ui/wings/meter.rml");
		Frame();
	}


	void Frame()
	{
		now += kStep;
		drill.Update(now);
		ui->SetGameTime(now);
		ui->Update(now);
	}


	// Long enough for what a rule holds to have turned.
	void Set(std::string_view state)
	{
		drill.Set(state, now);
		Frame();
		Frame();
	}


	bool Has(std::string_view element, std::string_view name) const
	{
		const std::string classes = " " + ui->ElementAttribute(wings, element, "class") + " ";
		return classes.find(std::format(" {} ", name)) != std::string::npos;
	}


	// Whether it shows anything with the text in it.
	bool Says(std::string_view text) const
	{
		return std::ranges::any_of(
		    ui->Elements("@wings/ui/wings/wings.rml"),
		    [&](const Ui::ElementInfo &each) { return each.text.find(text) != std::string::npos; });
	}
};
} // namespace


TEST_CASE(
    "Drill: the wings are faint and green at rest, orange by the first mark and red by the second")
{
	Show show;
	CHECK_FALSE(show.Has("hud", "fighting"));
	CHECK_FALSE(show.Has("health", "hurt"));
	CHECK_FALSE(show.Says("Boulder"));
	show.Set("hurt");
	CHECK(show.Has("hud", "fighting"));
	CHECK(show.Has("health", "hurt"));
	CHECK_FALSE(show.Has("health", "low"));
	CHECK(show.ui->ElementAttribute(show.wings, "health", "value") == "0.55");
	CHECK(show.Says("Boulder"));
	show.Set("low");
	CHECK(show.Has("health", "low"));
	CHECK(show.Has("energy", "low"));
	show.Set("rest");
	CHECK_FALSE(show.Has("health", "hurt"));
	CHECK_FALSE(show.Has("health", "low"));
	CHECK_FALSE(show.Has("hud", "fighting"));
	CHECK(show.ui->Problems() == 0);
}


TEST_CASE(
    "Drill: over two bouts that shake, a wing turns once at each mark each way, and never flickers")
{
	Show show;
	show.Set("shake");
	std::map<std::string, int> turns;
	std::map<std::string, bool> before;
	constexpr double kTwoBouts = 24.0;
	const double began = show.now;
	while (show.now < began + kTwoBouts)
	{
		show.Frame();
		for (const char *element : {"health", "energy"})
			for (const char *name : {"hurt", "low"})
			{
				const std::string of = std::format("{} {}", element, name);
				const bool on = show.Has(element, name);
				turns[of] += before.contains(of) && before[of] != on ? 1 : 0;
				before[of] = on;
			}
		const double share = std::stod(show.ui->ElementAttribute(show.wings, "health", "value"));
		turns["one mark"] += before["one mark"] != (share < 0.3) ? 1 : 0;
		before["one mark"] = share < 0.3;
	}
	CHECK(turns["health hurt"] == 4);
	CHECK(turns["health low"] == 4);
	CHECK(turns["energy hurt"] == 4);
	CHECK(turns["energy low"] == 4);

	// With the one mark alone it would have.
	CHECK(turns["one mark"] > 4);
	CHECK(show.ui->Problems() == 0);
}


TEST_CASE(
    "Drill: as it plays a hit or a heal comes a second apart, and is told once, with its true value")
{
	Show show;
	show.Set("group");
	show.Set("play");
	std::string before = show.ui->ElementAttribute(show.wings, "health", "value");
	std::vector<double> changes;
	while (show.now < 13.5)
	{
		show.Frame();
		const std::string value = show.ui->ElementAttribute(show.wings, "health", "value");
		if (value != before)
			changes.push_back(show.now);
		before = value;
	}
	REQUIRE(changes.size() > 10);
	for (std::size_t each = 1; each < changes.size(); ++each)
		CHECK(changes[each] - changes[each - 1] == doctest::Approx(1.0).epsilon(0.05));
	CHECK(show.ui->Problems() == 0);
}


TEST_CASE(
    "Drill: an icon is ready, waiting, not to be paid for or at work, and a driver alone has them")
{
	Show show;
	show.Set("ready");
	for (const char *look : {"unpaid", "waiting", "working"})
		CHECK_FALSE(show.Has("dash", look));
	CHECK(show.Has("lamp", "working"));
	show.Set("low");
	CHECK_FALSE(show.Has("dash", "unpaid"));
	CHECK(show.Has("lift", "unpaid"));
	show.Set("waits");
	CHECK(show.Has("dash", "waiting"));

	// The one with charges has two left, and waits for its third, the last of twelve for the longest.
	CHECK_FALSE(show.Has("horn", "waiting"));
	CHECK(show.Says("15"));
	show.Set("walker");
	CHECK_FALSE(show.Says("15"));
	show.Set("driver");
	CHECK(show.Says("15"));
}


TEST_CASE("Drill: a group is rows, and a raid is cells")
{
	Show show;
	CHECK_FALSE(show.Has("group", "cells"));
	show.Set("group");
	CHECK_FALSE(show.Has("group", "cells"));
	show.Set("raid");
	CHECK(show.Has("group", "cells"));
	show.Set("rest");
	CHECK_FALSE(show.Has("group", "cells"));
	CHECK(show.ui->Problems() == 0);
}
