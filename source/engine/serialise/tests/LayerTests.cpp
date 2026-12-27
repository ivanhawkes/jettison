#include <jettison/core/Bytes.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>
#include <jettison/serialise/Migration.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <yaml-cpp/yaml.h>

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/test/Checks.h>

using namespace Jettison::Serialise;

// Named, not anonymous: EnTT identifies a type by its name, and the migration tests have a Cargo
// of their own in an anonymous namespace.
namespace LayerTests
{
// A market, as the sample game's definitions have one: records in a list, matched by a name.
struct Stock
{
	std::string good;
	std::uint32_t stock{0};
	std::uint32_t target{0};
	std::vector<std::string> grades;
};
struct Fees
{
	std::uint32_t docking{10};
	std::uint32_t trade{20};
};
struct Market
{
	std::string station;
	std::uint32_t feeBps{100};
	Fees fees;
	std::vector<Stock> goods;
	std::vector<std::string> tags;
	std::optional<std::string> note;
	std::map<std::string, std::uint32_t> prices;
};

// Lists and records a file may share under an anchor, and records a patch may be the first to give.
struct Store
{
	std::vector<std::string> items;
};
struct Shared
{
	std::vector<std::string> farm;
	std::vector<std::string> mill;
	Fees dock;
	Fees port;
	std::optional<Fees> extra;
	std::optional<Store> store;
	std::vector<Stock> shelf;
	std::vector<Stock> hold;
};

// A document that holds patches of another.
struct Holder
{
	std::optional<std::vector<YamlTree>> patches;
};

// A format with a rename in its history: version 1 called the tonnes "mass".
struct Cargo
{
	std::string label;
	std::uint32_t tonnes{0};
};


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Jettison::Reflect;
		RegisterType<Stock>("LayerTests.Stock")
		    .Field<&Stock::good>("good", Attribute::Saved)
		    .Field<&Stock::stock>("stock", Attribute::Saved)
		    .Field<&Stock::target>("target", Attribute::Saved)
		    .Field<&Stock::grades>("grades", Attribute::Saved);
		RegisterType<Fees>("LayerTests.Fees")
		    .Field<&Fees::docking>("docking", Attribute::Saved)
		    .Field<&Fees::trade>("trade", Attribute::Saved);
		RegisterType<Market>("LayerTests.Market")
		    .Field<&Market::station>("station", Attribute::Saved)
		    .Field<&Market::feeBps>("feeBps", Attribute::Saved)
		    .Field<&Market::fees>("fees", Attribute::Saved)
		    .Field<&Market::goods>("goods", Attribute::Saved)
		    .Field<&Market::tags>("tags", Attribute::Saved)
		    .Field<&Market::note>("note", Attribute::Saved)
		    .Field<&Market::prices>("prices", Attribute::Saved);
		RegisterType<Store>("LayerTests.Store").Field<&Store::items>("items", Attribute::Saved);
		RegisterType<Shared>("LayerTests.Shared")
		    .Field<&Shared::farm>("farm", Attribute::Saved)
		    .Field<&Shared::mill>("mill", Attribute::Saved)
		    .Field<&Shared::dock>("dock", Attribute::Saved)
		    .Field<&Shared::port>("port", Attribute::Saved)
		    .Field<&Shared::extra>("extra", Attribute::Saved)
		    .Field<&Shared::store>("store", Attribute::Saved)
		    .Field<&Shared::shelf>("shelf", Attribute::Saved)
		    .Field<&Shared::hold>("hold", Attribute::Saved);
		RegisterType<Holder>("LayerTests.Holder").Field<&Holder::patches>("patches", Attribute::Saved);
		RegisterType<Cargo>("LayerTests.Cargo")
		    .Field<&Cargo::label>("label", Attribute::Saved)
		    .Field<&Cargo::tonnes>("tonnes", Attribute::Saved);
		return true;
	}();
	(void)registered;
}
} // namespace LayerTests

using namespace LayerTests;

namespace
{
constexpr std::string_view kBase = R"(version: 1
station: Ostra Highport
feeBps: 150
fees: {docking: 15, trade: 25}
goods:
  - {good: wheat-seeds, stock: 90, target: 60}
  - {good: beer, stock: 55, target: 40}
tags: [farming, hub]
note: the base's
prices: {wheat-seeds: 12, beer: 4}
)";


Market Layered(std::initializer_list<std::string_view> patches)
{
	RegisterTypes();
	std::vector<YamlLayer> layers{{"base", kBase}};
	int index = 0;
	for (const std::string_view patch : patches)
	{
		static const char *const kNames[] = {"first", "second", "third"};
		layers.push_back({kNames[index++], patch});
	}
	return YamlArchive::ReadLayered<Market>(layers, {1});
}


constexpr std::string_view kShared = R"(version: 1
farm: &food [rice, wheat, beans]
mill: *food
dock: &fees {docking: 5, trade: 6}
port: *fees
)";


Shared SharedLayered(std::string_view patch)
{
	RegisterTypes();
	const std::vector<YamlLayer> layers{{"base", kShared}, {"patch", patch}};
	return YamlArchive::ReadLayered<Shared>(layers, {1});
}


std::string Refusal(std::string_view patch)
{
	const std::string refusal = Jettison::Test::Refusal<FormatError>([&] { (void)Layered({patch}); });
	if (refusal.empty())
		FAIL("the patch was read: " << patch);
	return refusal;
}
} // namespace


TEST_CASE("Layers: one layer reads as the document does")
{
	RegisterTypes();
	const std::vector<YamlLayer> layers{{"base", kBase}};
	const auto market = YamlArchive::ReadLayered<Market>(layers, {1});
	CHECK(market.station == "Ostra Highport");
	CHECK(market.feeBps == 150);
	CHECK(market.goods.size() == 2);
	CHECK(market.note == "the base's");
	CHECK_THROWS_AS((void)YamlArchive::ReadLayered<Market>({}, {1}), std::invalid_argument);
}


TEST_CASE("Layers: a patch changes the fields it names and keeps the rest")
{
	const Market market = Layered({"version: 1\nfeeBps: 200\nfees: {trade: 30}\n"});
	CHECK(market.station == "Ostra Highport");
	CHECK(market.feeBps == 200);

	// A mapping is merged key by key.
	CHECK(market.fees.docking == 15);
	CHECK(market.fees.trade == 30);
	CHECK(market.goods.size() == 2);
	CHECK(market.tags == std::vector<std::string>{"farming", "hub"});
}


TEST_CASE("Layers: a null removes the field, which reads as its default")
{
	const Market market = Layered({"version: 1\nfeeBps: ~\nnote:\nfees: {docking: null}\n"});
	CHECK(market.feeBps == 100);
	CHECK_FALSE(market.note.has_value());
	CHECK(market.fees.docking == 10);
	CHECK(market.fees.trade == 25);
}


TEST_CASE("Layers: a map is merged key by key, a null removing its key")
{
	const Market market = Layered({"version: 1\nprices: {beer: 6, wheat-seeds: ~, wine: 9}\n"});
	CHECK(market.prices == std::map<std::string, std::uint32_t>{{"beer", 6}, {"wine", 9}});
	CHECK(Layered({}).prices == std::map<std::string, std::uint32_t>{{"beer", 4}, {"wheat-seeds", 12}});
}


TEST_CASE("Layers: a sequence replaces the one below, or adds to it when tagged !append")
{
	CHECK(Layered({"version: 1\ntags: [refinery]\n"}).tags == std::vector<std::string>{"refinery"});
	CHECK(
	    Layered({"version: 1\ntags: !append [refinery]\n"}).tags ==
	    std::vector<std::string>{"farming", "hub", "refinery"});
	const Market block =
	    Layered({"version: 1\ngoods: !append\n  - {good: wine, stock: 5, target: 10}\n"});
	REQUIRE(block.goods.size() == 3);
	CHECK(block.goods[2].good == "wine");
	CHECK(block.goods[0].good == "wheat-seeds");

	// Over nothing, it is the sequence.
	const Market removed = Layered({"version: 1\ntags: ~\n", "version: 1\ntags: !append [new]\n"});
	CHECK(removed.tags == std::vector<std::string>{"new"});
}


TEST_CASE("Layers: a sequence tagged !merge= merges its elements into those below by a field")
{
	const Market market = Layered({R"(version: 1
goods: !merge=good
  - {good: beer, target: 25}
  - {good: wine, stock: 5, target: 10}
)"});
	REQUIRE(market.goods.size() == 3);
	CHECK(market.goods[0].good == "wheat-seeds");
	CHECK(market.goods[0].stock == 90);

	// Beer keeps its place and its stock, and takes the patch's target.
	CHECK(market.goods[1].good == "beer");
	CHECK(market.goods[1].stock == 55);
	CHECK(market.goods[1].target == 25);
	CHECK(market.goods[2].good == "wine");
	CHECK(market.goods[2].stock == 5);
}


TEST_CASE("Layers: a sequence tagged !remove or !remove= takes elements out of the one below")
{
	CHECK(Layered({"version: 1\ntags: !remove [hub]\n"}).tags == std::vector<std::string>{"farming"});

	// By a field: beer goes, the wheat seeds stay, and the order of what is left is kept.
	const Market market = Layered({"version: 1\ngoods: !remove=good [beer]\n"});
	REQUIRE(market.goods.size() == 1);
	CHECK(market.goods[0].good == "wheat-seeds");

	// Layers compose: a later patch may remove what an earlier one appended.
	const Market appended = Layered(
	    {"version: 1\ntags: !append [refinery]\n", "version: 1\ntags: !remove [farming, refinery]\n"});
	CHECK(appended.tags == std::vector<std::string>{"hub"});

	// Everything may go.
	CHECK(Layered({"version: 1\ngoods: !remove=good [wheat-seeds, beer]\n"}).goods.empty());
}


TEST_CASE("Layers: a !remove of what is not below is refused, naming its layer and the value")
{
	const std::string missing = Refusal("version: 1\ntags: !remove [farming, mining]\n");
	CHECK(missing.find("first: ") == 0);
	CHECK(missing.find("'mining' is not in the sequence below it") != std::string::npos);
	CHECK(missing.find("Market.tags[1]") != std::string::npos);
	CHECK(
	    Refusal("version: 1\ngoods: !remove=good [wine]\n").find("'wine' is not in") !=
	    std::string::npos);
	CHECK(Refusal("version: 1\ngoods: !remove [beer]\n").find("'beer' is not in") != std::string::npos);
	CHECK(
	    Refusal("version: 1\ntags: !remove hub\n").find("tagged !remove is a sequence") !=
	    std::string::npos);
	CHECK(
	    Refusal("version: 1\nstation: !remove [x]\n").find("is over 'Ostra Highport' below it") !=
	    std::string::npos);
	CHECK(
	    Refusal("version: 1\ngoods: !remove=good [{good: beer}]\n").find("is a scalar") !=
	    std::string::npos);
}


TEST_CASE("Layers: a patch changes only the key it names where the layer below shares an anchor")
{
	using Names = std::vector<std::string>;
	const Shared removed = SharedLayered("version: 1\nfarm: !remove [rice]\n");
	CHECK(removed.farm == Names{"wheat", "beans"});
	CHECK(removed.mill == Names{"rice", "wheat", "beans"});

	const Shared appended = SharedLayered("version: 1\nmill: !append [oats]\n");
	CHECK(appended.farm == Names{"rice", "wheat", "beans"});
	CHECK(appended.mill == Names{"rice", "wheat", "beans", "oats"});

	const Shared changed = SharedLayered("version: 1\ndock: {docking: 9}\n");
	CHECK(changed.dock.docking == 9);
	CHECK(changed.port.docking == 5);
	CHECK(changed.port.trade == 6);
}


TEST_CASE("Layers: a record a patch is the first to give follows the rules a patch's edits do")
{
	// A null inside it leaves the field at its default, as it does over a record below.
	const Shared added = SharedLayered("version: 1\nextra: {docking: ~, trade: 30}\n");
	REQUIRE(added.extra.has_value());
	CHECK(added.extra->docking == 10);
	CHECK(added.extra->trade == 30);
	const Shared edited = SharedLayered("version: 1\ndock: {docking: ~, trade: 30}\n");
	CHECK(edited.dock.docking == 10);
	CHECK(edited.dock.trade == 30);

	// A removal inside it has nothing to remove from.
	const std::string refusal = Jettison::Test::Refusal<FormatError>(
	    [] { (void)SharedLayered("version: 1\nstore: {items: !remove [food]}\n"); });
	CHECK(
	    Jettison::Test::Contains(
	        refusal, "store.items: a sequence tagged !remove is over nothing below it"));

	// The same for a record a keyed merge adds.
	const Market merged =
	    Layered({"version: 1\ngoods: !merge=good [{good: wine, stock: ~, target: 10}]\n"});
	REQUIRE(merged.goods.size() == 3);
	CHECK(merged.goods[2].stock == 0);
	CHECK(merged.goods[2].target == 10);
	CHECK(
	    Refusal("version: 1\ngoods: !merge=good [{good: wine, grades: !remove [fine]}]\n")
	        .find("is over nothing below it") != std::string::npos);
}


TEST_CASE("Layers: a keyed merge changes its own record where the layer below shares it")
{
	RegisterTypes();
	const std::vector<YamlLayer> layers{
	    {"base", "version: 1\nshelf: [&beer {good: beer, stock: 5}]\nhold: [*beer]\n"},
	    {"patch", "version: 1\nshelf: !merge=good [{good: beer, stock: 9}]\n"}};
	const auto shared = YamlArchive::ReadLayered<Shared>(layers, {1});
	REQUIRE(shared.shelf.size() == 1);
	REQUIRE(shared.hold.size() == 1);
	CHECK(shared.shelf[0].stock == 9);
	CHECK(shared.hold[0].stock == 5);
}


TEST_CASE("Layers: patches apply in order, each over the layers below it")
{
	const Market market = Layered(
	    {"version: 1\nfeeBps: 200\ngoods: !merge=good\n  - {good: beer, target: 25}\n",
	     "version: 1\nfeeBps: 300\ngoods: !merge=good\n  - {good: beer, stock: 1}\n",
	     "version: 1\nnote: the third's\n"});
	CHECK(market.feeBps == 300);
	CHECK(market.goods[1].target == 25);
	CHECK(market.goods[1].stock == 1);
	CHECK(market.note == "the third's");
}


TEST_CASE("Layers: a patch that does not fit is refused, naming its layer")
{
	CHECK(Refusal("- not a mapping\n").find("first: ") == 0);
	CHECK(Refusal("feeBps: 200\n").find("has no version") != std::string::npos);
	CHECK(Refusal("version: 2\nfeeBps: 200\n").find("first: ") == 0);
	CHECK(Refusal("version: 1\nfeeBps: [200\n").find("first: ") == 0);
	CHECK(
	    Refusal("version: 1\ntags: !append refinery\n").find("tagged !append is a sequence") !=
	    std::string::npos);
	CHECK(
	    Refusal("version: 1\nstation: !append [x]\n").find("is over 'Ostra Highport' below it") !=
	    std::string::npos);
	CHECK(
	    Refusal("version: 1\ngoods: !merge= [{good: x}]\n").find("names the field") !=
	    std::string::npos);
	const std::string unmatched = Refusal("version: 1\ngoods: !merge=good\n  - {stock: 3}\n");
	CHECK(unmatched.find("has no 'good'") != std::string::npos);
	CHECK(unmatched.find("Market.goods[0]") != std::string::npos);

	// A key given twice, whatever is below it and whatever it is given.
	for (const char *twice :
	     {"version: 1\nfeeBps: 200\nfeeBps: 300\n", "version: 1\nfees:\n  {docking: 1, docking: 2}\n",
	      "version: 1\nprices:\n  {wine: 1, wine: 2}\n", "version: 1\nnote: ~\nnote: ours\n"})
	{
		CAPTURE(twice);
		const std::string refusal = Refusal(twice);
		CHECK(refusal.find("first: ") == 0);
		CHECK(refusal.find("given twice (line 3)") != std::string::npos);
	}

	// A misspelt field is found once the layers are merged, at its line in the patch.
	const std::string misspelt = Refusal("version: 1\n\nfeeBsp: 200\n");
	CHECK(misspelt.find("feeBsp") != std::string::npos);
	CHECK(misspelt.find("(line 3)") != std::string::npos);
}


TEST_CASE("Layers: each layer is migrated on its own before it is merged")
{
	RegisterTypes();
	YamlMigrations migrations{"LayerTests.Cargo", {2}};

	// A step edits what the data has: a patch that does not name the old field is left alone.
	migrations.Add(
	    1,
	    [](YAML::Node &root)
	    {
		    if (root["mass"])
		    {
			    root["tonnes"] = root["mass"];
			    root.remove("mass");
		    }
	    });
	const std::vector<YamlLayer> layers{
	    {"base", "version: 2\nlabel: Halcyon ore\ntonnes: 40\n"},
	    {"old mod", "version: 1\nmass: 12\n"},
	    {"older label", "version: 1\nlabel: Vesper ice\n"}};
	const entt::meta_any value = YamlArchive::ReadLayered(layers, entt::resolve<Cargo>(), migrations);
	const Cargo &cargo = value.cast<const Cargo &>();
	CHECK(cargo.tonnes == 12);
	CHECK(cargo.label == "Vesper ice");

	const std::vector<YamlLayer> later{
	    {"base", "version: 2\nlabel: x\n"}, {"from a later build", "version: 3\ntonnes: 1\n"}};
	CHECK_THROWS_WITH_AS(
	    (void)YamlArchive::ReadLayered(later, entt::resolve<Cargo>(), migrations),
	    doctest::Contains("from a later build: "), FormatError);
}


TEST_CASE("Layers: a patched file's layers are read in its order, each by its name")
{
	RegisterTypes();
	const auto bytes = [](std::string_view text)
	{
		const std::span<const std::byte> view = Jettison::Core::AsBytes(text);
		return std::vector<std::byte>{view.begin(), view.end()};
	};
	Jettison::Vfs::PatchedFile file;
	file.layers.push_back({0, false, "market.yaml in 'base'", bytes(kBase)});
	file.layers.push_back({1, true, "market.patch.yaml in 'mod'", bytes("version: 1\nfeeBps: 90\n")});
	const std::vector<YamlLayer> layers = LayersOf(file);
	REQUIRE(layers.size() == 2);
	CHECK(layers[1].name == "market.patch.yaml in 'mod'");
	CHECK(YamlArchive::ReadLayered<Market>(layers, {1}).feeBps == 90);
}


TEST_CASE("Layers: a document read by name has its refusal preceded by the name")
{
	RegisterTypes();
	CHECK(
	    Jettison::Test::Refusal<FormatError>(
	        [] { (void)YamlArchive::ReadNamed<Cargo>("version: 2\nlabel: ore\n", {1}, "Cargo 'ore'"); })
	        .starts_with("Cargo 'ore': "));
	CHECK(
	    Jettison::Test::Refusal<FormatError>(
	        [] { (void)YamlArchive::ReadNamed<Cargo>("version: 1\nmass: 3\n", {1}, "Cargo 'ore'"); })
	        .starts_with("Cargo 'ore': "));
	CHECK(YamlArchive::ReadNamed<Cargo>("version: 1\ntonnes: 3\n", {1}, "Cargo 'ore'").tonnes == 3);
}


TEST_CASE("Layers: a patch held in another document is applied and written back as it was given")
{
	RegisterTypes();
	const std::string text = R"(version: 1
patches:
  - goods: !merge=good
      - {good: beer, stock: 5, grades: ~}
    note: ~
  - tags: !append [market]
    station: "7"
)";
	const auto holder = YamlArchive::Read<Holder>(text, {1});
	REQUIRE(holder.patches);
	REQUIRE(holder.patches->size() == 2);
	CHECK(YamlArchive::Write(holder, {1}) == text);

	std::vector<YamlLayer> layers{{"base", kBase}};
	for (const YamlTree &tree : *holder.patches)
		layers.push_back({"held", {}, tree.pNode.get()});
	const auto market = YamlArchive::ReadLayered<Market>(layers, {1});
	CHECK(market.goods[1].stock == 5);
	CHECK(market.goods[1].target == 40);
	CHECK_FALSE(market.note);
	CHECK(market.tags == std::vector<std::string>{"farming", "hub", "market"});
	CHECK(market.station == "7");

	// A mod adds to the patches held as to any list, their own tags kept for when they are applied.
	const std::vector<YamlLayer> modded{
	    {"base", "version: 1\n"}, {"mod", "version: 1\npatches: !append [{tags: !remove [hub]}]\n"}};
	const auto added = YamlArchive::ReadLayered<Holder>(modded, {1});
	REQUIRE(added.patches);
	layers.push_back({"added", {}, added.patches->front().pNode.get()});
	CHECK(
	    YamlArchive::ReadLayered<Market>(layers, {1}).tags ==
	    std::vector<std::string>{"farming", "market"});

	// One that gives a version is held to it; the binary archive has no trees.
	const auto old = YamlArchive::Read<Holder>("version: 1\npatches: [{version: 3}]\n", {1});
	const std::vector<YamlLayer> refused{
	    {"base", kBase}, {"held", {}, old.patches->front().pNode.get()}};
	CHECK_THROWS_WITH_AS(
	    (void)YamlArchive::ReadLayered<Market>(refused, {1}), doctest::Contains("version 3"),
	    FormatError);
	CHECK_THROWS_AS((void)BinaryArchive::Write(holder, {1}), UnsupportedTypeError);
}


TEST_CASE("Layers: a document that says far more than it holds, by its aliases, is refused")
{
	RegisterTypes();
	std::string text = "version: 1\nfarm: &farm [";
	for (int index = 0; index < 3000; ++index)
		text += "x, ";
	text += "x]\nshelf:\n  - &shelf {grades: *farm}\n";
	for (int index = 0; index < 1500; ++index)
		text += "  - *shelf\n";
	CHECK_THROWS_WITH_AS(
	    (void)YamlArchive::Read<Shared>(text, {1}), doctest::Contains("more than 4000000 values"),
	    FormatError);
}
