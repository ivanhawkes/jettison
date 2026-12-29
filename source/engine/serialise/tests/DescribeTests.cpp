#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>
#include <jettison/serialise/Describe.h>

#include <doctest/doctest.h>

#include <glm/vec3.hpp>

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

using namespace Jettison::Serialise;
using Jettison::Reflect::Attribute;
using Jettison::Reflect::Limits;

namespace
{
enum class Glow
{
	Steady,
	Blinking,
};

struct Bulb
{
	float watts{40.0f};
	glm::vec3 colour{1.0f};
};

struct Lantern
{
	std::string picture;
	Glow glow{Glow::Blinking};
	Bulb bulb;
	Bulb spare{.watts = 5.0f};
	std::optional<float> range;
	std::vector<float> steps{0.5f, 1.0f};
	std::map<std::string, Bulb> named;
	std::array<std::uint8_t, 2> slots{};
	float share{1.4f};
	int seen{0};
};


void RegisterLantern()
{
	static const bool registered = []
	{
		using namespace Jettison::Reflect;
		constexpr Attribute kSaved = Attribute::Saved;
		RegisterEnum<Glow>("Describe.Glow")
		    .Value<Glow::Steady>("steady")
		    .Value<Glow::Blinking>("blinking");
		RegisterType<Bulb>("Describe.Bulb")
		    .Field<&Bulb::watts>("watts", kSaved, kPositive)
		    .Field<&Bulb::colour>("colour", kSaved, kNotNegative);
		RegisterType<Lantern>("Describe.Lantern")
		    .Field<&Lantern::picture>("picture", kSaved | Attribute::File)
		    .Field<&Lantern::glow>("glow", kSaved)
		    .Field<&Lantern::bulb>("bulb", kSaved)
		    .Field<&Lantern::spare>("spare", kSaved)
		    .Field<&Lantern::range>("range", kSaved, kPositive)
		    .Field<&Lantern::steps>("steps", kSaved, kShare)
		    .Field<&Lantern::named>("named", kSaved)
		    .Field<&Lantern::slots>("slots", kSaved)
		    .Field<&Lantern::share>(
		        "share", kSaved, Limits{.least = -1.0, .most = 1.4f, .leastIsOut = true})
		    .Field<&Lantern::seen>("seen");
		return true;
	}();
	(void)registered;
}


std::string RefusalOf(const std::string &fields)
{
	try
	{
		YamlArchive::Read<Lantern>("version: 1\n" + fields, {1});
	}
	catch (const FormatError &error)
	{
		return error.what();
	}
	return {};
}
} // namespace


TEST_CASE(
    "Describe: a type's fields are told with their types, limits and defaults, and what they hold")
{
	RegisterLantern();
	const std::array types{entt::resolve<Lantern>()};
	CHECK(
	    DescribeTypes(types) == "Describe.Lantern\n"
	                            "  picture: string, a file's virtual path\n"
	                            "  glow: one of steady, blinking = blinking\n"
	                            "  bulb: Describe.Bulb\n"
	                            "  spare: Describe.Bulb = {watts: 5, colour: [1, 1, 1]}\n"
	                            "  range: optional float, above 0\n"
	                            "  steps: list of float, from 0 to 1 = [0.5, 1]\n"
	                            "  named: map from string to Describe.Bulb\n"
	                            "  slots: list of 2 uint8_t = [0, 0]\n"
	                            "  share: float, above -1 to 1.4 = 1.4\n"
	                            "\n"
	                            "Describe.Bulb\n"
	                            "  watts: float, above 0 = 40\n"
	                            "  colour: vec3, 0 or more = [1, 1, 1]\n");
}


TEST_CASE("Limits: YAML outside a field's limits is refused where it is, and is not written")
{
	RegisterLantern();
	CHECK(
	    RefusalOf("bulb: {watts: 0}\n") ==
	    "YamlArchive: Describe.Lantern.bulb.watts: 0 is out of its limits: above 0 (line 2)");
	CHECK(
	    RefusalOf("bulb: {colour: [1, -1, 1]}\n").find("-1 is out of its limits") != std::string::npos);
	CHECK(RefusalOf("range: .inf\n").find("above 0") != std::string::npos);
	CHECK(RefusalOf("steps: [0, .nan]\n").find("from 0 to 1") != std::string::npos);
	CHECK(RefusalOf("named: {a: {watts: -2}}\n").find("named.a.watts") != std::string::npos);
	CHECK(RefusalOf("share: 1.41\n").find("above -1 to 1.4") != std::string::npos);

	// The text of the float that is the limit is within it.
	CHECK(RefusalOf("share: 1.4\n").empty());

	Lantern lantern;
	lantern.bulb.watts = -1.0f;
	CHECK_THROWS_AS(YamlArchive::Write(lantern, {1}), FormatError);
}


TEST_CASE("Check: every fault of a document is told with its line, and the rest is read")
{
	RegisterLantern();
	const YamlLayer layer{"lantern.yaml", R"(version: 1
picture: gone.png
glow: dim
bulb: {watts: 60, colour: 3, tint: 1}
range: -1
steps: [0.25, 2, 0.75]
named: {a: {watts: x}, b: {watts: 7}}
)"};
	std::vector<std::string> faults;
	std::vector<std::string> unread;
	const Check check{
	    [&faults](const FormatError &fault) { faults.emplace_back(fault.what()); },
	    [](const std::string &path) { return path == "here.png"; },
	    [&unread](std::string_view path) { unread.emplace_back(path); }};
	const Lantern read = YamlArchive::ReadLayered<Lantern>({&layer, 1}, {1}, &check);
	REQUIRE(faults.size() == 7);

	// What reads and is refused is kept, so it is not among them.
	CHECK(
	    unread == std::vector<std::string>{
	                  "Describe.Lantern.glow", "Describe.Lantern.bulb.colour",
	                  "Describe.Lantern.bulb.tint", "Describe.Lantern.named.a.watts"});
	const std::array<const char *, 7> places{
	    "picture: there is no file 'gone.png' (line 2)",
	    "glow: 'dim' is not a 'Describe.Glow', which is one of steady, blinking (line 3)",
	    "bulb.colour: expected a sequence of 3 numbers",
	    "'Describe.Bulb' has no saved field 'tint' (line 4)",
	    "range: -1 is out of its limits: above 0 (line 5)",
	    "steps[1]: 2 is out of its limits: from 0 to 1 (line 6)",
	    "named.a.watts: expected a number, found 'x' (line 7)"};
	for (std::size_t index = 0; index < places.size(); ++index)
	{
		CAPTURE(faults[index]);
		CHECK(faults[index].starts_with("lantern.yaml: "));
		CHECK(faults[index].find(places[index]) != std::string::npos);
	}
	CHECK(read.bulb.watts == 60.0f);
	CHECK(read.glow == Glow::Blinking);
	CHECK(read.steps == std::vector{0.25f, 2.0f, 0.75f});
	CHECK(read.range == -1.0f);
	CHECK(read.named.at("b").watts == 7.0f);

	// What is no document of the type is thrown, as without a check.
	const YamlLayer other{"other.yaml", "version: 2\n"};
	CHECK_THROWS(YamlArchive::ReadLayered<Lantern>({&other, 1}, {1}, &check));
}
