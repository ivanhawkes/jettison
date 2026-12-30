#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>
#include <jettison/serialise/Json.h>

#include <doctest/doctest.h>

#include <glm/vec3.hpp>

#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <vector>

using namespace Jettison::Serialise;

namespace
{
enum class Doing
{
	Waiting,
	Playing,
	Unregistered,
};

struct Section
{
	std::string name;
	int notes{0};
};

struct Now
{
	Doing doing{Doing::Playing};
	std::string song{"a \"b\"\n{"};
	bool heard{true};
	double speed{0.5};
	std::uint64_t step{18'446'744'073'709'551'615u};
	std::int8_t semitones{-3};
	glm::vec3 at{1.0f, -2.5f, 1e30f};
	std::optional<int> bar{};
	std::optional<int> beat{2};
	std::vector<Section> sections{{"verse", 3}, {"[", 0}};
	std::vector<std::string> ports{};
	std::map<std::string, Section> parts{{"right", {"piano", 1}}, {"left", {}}};
};

struct Holder
{
	YamlTree tree;
};


void RegisterNow()
{
	static const bool registered = []
	{
		using namespace Jettison::Reflect;
		RegisterEnum<Doing>("Json.Doing")
		    .Value<Doing::Waiting>("waiting")
		    .Value<Doing::Playing>("playing");
		RegisterType<Section>("Json.Section")
		    .Field<&Section::name>("name", Attribute::Saved)
		    .Field<&Section::notes>("notes");
		RegisterType<Now>("Json.Now")
		    .Field<&Now::doing>("doing", Attribute::Saved)
		    .Field<&Now::song>("song", Attribute::Saved)
		    .Field<&Now::heard>("heard")
		    .Field<&Now::speed>("speed", Attribute::Saved, Limits{.most = 1.0})
		    .Field<&Now::step>("step")
		    .Field<&Now::semitones>("semitones")
		    .Field<&Now::at>("at")
		    .Field<&Now::bar>("bar")
		    .Field<&Now::beat>("beat")
		    .Field<&Now::sections>("sections")
		    .Field<&Now::ports>("ports")
		    .Field<&Now::parts>("parts");
		RegisterType<Holder>("Json.Holder").Field<&Holder::tree>("tree");
		return true;
	}();
	(void)registered;
}
} // namespace


TEST_CASE("ToJson: every field registered, in order, on one line, an empty optional left out")
{
	RegisterNow();
	CHECK(
	    ToJson(Now{}) ==
	    R"({"doing": "playing", "song": "a \"b\"\u000a{", "heard": true, "speed": 0.5, )"
	    R"("step": 18446744073709551615, "semitones": -3, "at": [1, -2.5, 1e+30], "beat": 2, )"
	    R"("sections": [{"name": "verse", "notes": 3}, {"name": "[", "notes": 0}], "ports": [], )"
	    R"("parts": {"left": {"name": "", "notes": 0}, "right": {"name": "piano", "notes": 1}}})");
}


TEST_CASE("ToJson: a list or a number alone, and null for what JSON has no number for")
{
	RegisterNow();
	constexpr double kInfinity = std::numeric_limits<double>::infinity();
	CHECK(
	    ToJson(
	        std::vector<double>{
	            0.25, kInfinity, -kInfinity, std::numeric_limits<double>::quiet_NaN()}) ==
	    "[0.25, null, null, null]");
	CHECK(ToJson(std::vector<std::vector<int>>{{1, 2}, {}}) == "[[1, 2], []]");
	CHECK(ToJson(-0.5f) == "-0.5");

	// What is told is not held to a field's limits: it is as it is.
	CHECK(ToJson(Now{.speed = 3.0}).find("\"speed\": 3,") != std::string::npos);
}


TEST_CASE("ToJson: what it cannot write is refused by its path")
{
	RegisterNow();
	CHECK_THROWS_WITH_AS(
	    ToJson(Now{.doing = Doing::Unregistered}),
	    "ToJson: the value.doing: the value is not an enumerator registered for 'Json.Doing'",
	    UnsupportedTypeError);
	CHECK_THROWS_WITH_AS(
	    ToJson(Holder{}), "ToJson: the value.tree: a YamlTree is written as YAML alone",
	    UnsupportedTypeError);
	struct Unknown
	{
	};
	CHECK_THROWS_AS(ToJson(Unknown{}), UnsupportedTypeError);
}
