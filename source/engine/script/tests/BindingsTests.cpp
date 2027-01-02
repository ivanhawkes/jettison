#include "../src/Bindings.h"
#include "TestTypes.h"

#include <jettison/core/File.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/script/Midi.h>
#include <jettison/script/Screens.h>
#include <jettison/script/ScriptDefinition.h>
#include <jettison/script/ScriptEvents.h>

#include <doctest/doctest.h>

#include <array>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <vector>

using namespace Jettison;
using ScriptTest::Inner;
using ScriptTest::Mood;
using ScriptTest::Ping;
using ScriptTest::Pong;

namespace
{
// A marker, of no fields, and a struct holding one before a scalar, and an array of them.
struct Marker
{
};

struct Marked
{
	Marker marker;
	std::uint32_t count{0};
	std::vector<Marker> markers;
};


void RegisterMarkers()
{
	static const bool registered = []
	{
		Reflect::RegisterType<Marker>("BindingsTests.Marker");
		Reflect::RegisterType<Marked>("BindingsTests.Marked")
		    .Field<&Marked::marker>("marker")
		    .Field<&Marked::count>("count")
		    .Field<&Marked::markers>("markers");
		return true;
	}();
	(void)registered;
}


std::uint32_t OffsetOf(const Script::TypeLayout &layout, std::string_view field)
{
	for (const Script::FieldLayout &laid : layout.fields)
		if (laid.name == field)
			return laid.offset;
	FAIL("no field ", field);
	return 0;
}


} // namespace


TEST_CASE("Script bindings: a type is laid out as a C compiler for wasm32 lays out its struct")
{
	ScriptTest::RegisterTypes();
	Script::Bindings bindings;
	const Script::TypeLayout &ping = bindings.Layout(entt::resolve<Ping>());
	CHECK(ping.cName == "Test_Ping");
	CHECK(OffsetOf(ping, "ship") == 0);
	CHECK(OffsetOf(ping, "count") == 8);
	CHECK(OffsetOf(ping, "value") == 16);
	CHECK(OffsetOf(ping, "text") == 24);
	CHECK(OffsetOf(ping, "numbers") == 32);
	CHECK(OffsetOf(ping, "inner") == 40);
	CHECK(OffsetOf(ping, "where") == 48);
	CHECK(OffsetOf(ping, "flag") == 72);
	CHECK(ping.size == 80);
	CHECK(ping.align == 8);

	// An optional is not one a script's memory holds, and is said to be left out.
	REQUIRE(ping.omitted.size() == 1);
	CHECK(ping.omitted[0].starts_with("hidden"));

	const Script::TypeLayout &inner = bindings.Layout(entt::resolve<Inner>());
	CHECK(inner.size == 8);
	CHECK(OffsetOf(inner, "weight") == 4);
	CHECK_THROWS_AS(bindings.Layout(entt::resolve<int>()), Script::BindingError);
}


TEST_CASE("Script bindings: a struct of no fields is a byte, as C and Rust lay it out")
{
	RegisterMarkers();
	Script::Bindings bindings;
	const Script::TypeLayout &marker = bindings.Layout(entt::resolve<Marker>());
	CHECK(marker.size == 1);
	CHECK(marker.align == 1);
	const Script::TypeLayout &marked = bindings.Layout(entt::resolve<Marked>());
	CHECK(OffsetOf(marked, "count") == 4);
	CHECK(OffsetOf(marked, "markers") == 8);
	CHECK(marked.size == 16);
	REQUIRE(marked.fields[2].value.element);
	CHECK(marked.fields[2].value.element->size == 1);
	const Marked value{{}, 3, std::vector<Marker>(3)};
	CHECK(bindings.SizeOf(marked, &value) >= 16 + 3);

	const std::array types{entt::resolve<Marked>()};
	CHECK(
	    Script::Header(bindings, types, {}).find("_Static_assert(sizeof(BindingsTests_Marker) == 1") !=
	    std::string::npos);
	CHECK(
	    Script::RustModule(bindings, types, {})
	        .find("assert!(size_of::<BindingsTests_Marker>() == 1)") != std::string::npos);
}


TEST_CASE("Script bindings: a value written into a script's memory reads back as it was")
{
	ScriptTest::RegisterTypes();
	Script::Bindings bindings;
	const Script::TypeLayout &layout = bindings.Layout(entt::resolve<Pong>());
	Pong pong{
	    entt::entity{7},
	    -40,
	    "copper",
	    {{Mood::Cross, 3}, {Mood::Calm, -2}},
	    {},
	    {},
	    {},
	    {"too_far", {Sim::ReasonArgument::Identifier("ostra")}}};
	const std::uint32_t size = bindings.SizeOf(layout, &pong);
	CHECK(size >= layout.size + 6 + 2 * 8);

	std::vector<std::byte> memory(4096);
	constexpr std::uint32_t kAt = 1000;
	bindings.Write(layout, &pong, memory, kAt);

	// The struct holds pointers into the same memory, as a script sees them.
	std::uint32_t text = 0;
	std::memcpy(&text, memory.data() + kAt + 16, 4);
	CHECK(text >= kAt + layout.size);
	CHECK(std::string_view{reinterpret_cast<const char *>(memory.data() + text), 6} == "copper");

	Pong read;
	bindings.Read(layout, memory, kAt, &read);
	CHECK(read.ship == pong.ship);
	CHECK(read.total == -40);
	CHECK(read.text == "copper");
	CHECK(read.items == pong.items);
	CHECK(read.why == pong.why);

	SUBCASE("a pointer past the end of memory is refused, naming the field")
	{
		const std::uint32_t wild = 4093;
		std::memcpy(memory.data() + kAt + 16, &wild, 4);
		CHECK_THROWS_WITH_AS(
		    bindings.Read(layout, memory, kAt, &read), doctest::Contains("Test.Pong.text"),
		    Script::BindingError);
	}
	SUBCASE("an array whose count would wrap is refused before anything is added")
	{
		const std::uint32_t count = 0x40000000;
		std::memcpy(memory.data() + kAt + 28, &count, 4);
		CHECK_THROWS_WITH_AS(
		    bindings.Read(layout, memory, kAt, &read), doctest::Contains("Test.Pong.items"),
		    Script::BindingError);
	}
	SUBCASE("strings and arrays reading more than memory holds in all are refused")
	{
		// The text points at the whole memory, so the items have nothing left to read.
		const std::uint32_t whole = 0;
		const auto count = static_cast<std::uint32_t>(memory.size());
		std::memcpy(memory.data() + kAt + 16, &whole, 4);
		std::memcpy(memory.data() + kAt + 20, &count, 4);
		CHECK_THROWS_WITH_AS(
		    bindings.Read(layout, memory, kAt, &read), doctest::Contains("Test.Pong.items"),
		    Script::BindingError);
	}
	SUBCASE("an enumerator not registered is refused")
	{
		std::uint32_t items = 0;
		std::memcpy(&items, memory.data() + kAt + 24, 4);
		memory[items] = std::byte{9};
		CHECK_THROWS_WITH_AS(
		    bindings.Read(layout, memory, kAt, &read), doctest::Contains("Test.Pong.items[0].mood"),
		    Script::BindingError);
	}
	SUBCASE("a struct past the end of memory is refused")
	{
		CHECK_THROWS_AS(bindings.Read(layout, memory, 4090, &read), Script::BindingError);
		CHECK_THROWS_AS(bindings.Write(layout, &pong, memory, 4090), Script::BindingError);
	}
}


TEST_CASE("Script bindings: a bool that is neither 0 nor 1 is refused")
{
	ScriptTest::RegisterTypes();
	Script::Bindings bindings;
	const Script::TypeLayout &layout = bindings.Layout(entt::resolve<Ping>());
	std::vector<std::byte> memory(256);
	memory[72] = std::byte{2};
	Ping read;
	CHECK_THROWS_WITH_AS(
	    bindings.Read(layout, memory, 0, &read), doctest::Contains("Test.Ping.flag"),
	    Script::BindingError);
}


TEST_CASE(
    "Script bindings: the C header and the Rust module the suite's scripts compile against are the "
    "ones its types make")
{
	ScriptTest::RegisterTypes();
	Script::RegisterTypes();
	Script::Bindings bindings;
	const std::array types{
	    entt::resolve<Ping>(),
	    entt::resolve<Script::ScriptReady>(),
	    entt::resolve<Script::ScriptValues>(),
	    entt::resolve<Script::ModReady>(),
	    entt::resolve<Script::TimerDue>(),
	    entt::resolve<Script::ActionPressed>(),
	    entt::resolve<Script::ScreenReady>(),
	    entt::resolve<Script::ScreenPressed>(),
	    entt::resolve<Script::ScreenTyped>(),
	    entt::resolve<Script::ScreenClosed>(),
	    entt::resolve<Script::MidiPort>(),
	    entt::resolve<Script::MidiHeard>(),
	    entt::resolve<Script::MidiAnswered>(),
	    entt::resolve<Script::MidiSent>()};
	const std::array commands{entt::resolve<Pong>()};
	const std::array reads{entt::resolve<ScriptTest::Hold>()};
	const std::string header = Script::Header(bindings, types, commands, reads);
	CHECK(
	    header.find(
	        "JETTISON_IMPORT(\"send:Test.Pong\") void jettison_send_Test_Pong(const Test_Pong "
	        "*command);") != std::string::npos);
	CHECK(
	    header.find(
	        "JETTISON_IMPORT(\"read:Test.Hold\") const Test_Hold "
	        "*jettison_read_Test_Hold(jettison_entity "
	        "entity);") != std::string::npos);
	CHECK(header.find("#define Test_Mood_Cross ((Test_Mood)1u)") != std::string::npos);
	CHECK(header.find("hidden (") != std::string::npos);

	const std::string module = Script::RustModule(bindings, types, commands, reads);
	CHECK(
	    module.find(
	        "#[link_name = \"send:Test.Pong\"]\n    pub fn jettison_send_Test_Pong(command: *const "
	        "Test_Pong<'_>);") != std::string::npos);

	// A component that holds a string is given to f for any lifetime, so f cannot answer with it.
	CHECK(
	    module.find(
	        "pub fn read_Test_Hold<R>(entity: jettison_entity, f: impl for<'a> FnOnce(&'a "
	        "Test_Hold<'a>) -> R) -> Option<R>") != std::string::npos);
	CHECK(module.find("pub const Test_Mood_Cross: Test_Mood = 1;") != std::string::npos);

	// A field named for a keyword is a raw identifier.
	CHECK(module.find("pub r#where: jettison_dvec3,") != std::string::npos);

	// Both are checked in beside the suite's scripts, which compile against them.
	for (const auto &[name, text] :
	     {std::pair{"jettison_script.h", header}, std::pair{"jettison_script.rs", module}})
	{
		CAPTURE(name);
		const std::filesystem::path checked =
		    std::filesystem::path{JETTISON_SCRIPT_TEST_SOURCES} / name;
		const std::filesystem::path written = std::filesystem::path{JETTISON_SCRIPT_TEST_OUTPUT} / name;
		if (Core::ReadTextFile(checked) != text)
		{
			std::ofstream{written, std::ios::binary} << text;
			FAIL_CHECK(
			    "tests/scripts/", name, " is not what the suite's types make; what they make is at ",
			    written.string());
		}
	}
}


TEST_CASE(
    "Script bindings: a layout's identifier is the same each time, and changes with its fields' order")
{
	ScriptTest::RegisterTypes();
	Script::Bindings bindings;
	const Script::TypeLayout &layout = bindings.Layout(entt::resolve<Ping>());
	Script::Bindings again;
	CHECK(
	    Script::LayoutIdentifier(again.Layout(entt::resolve<Ping>())) ==
	    Script::LayoutIdentifier(layout));
	CHECK(
	    Script::LayoutLine(layout) ==
	    std::format("Test.Ping {:016x}", Script::LayoutIdentifier(layout)));

	// Two fields the other way round, as an older build might have had them.
	Script::TypeLayout swapped = layout;
	REQUIRE(swapped.fields.size() >= 2);
	std::swap(swapped.fields[0], swapped.fields[1]);
	CHECK(Script::LayoutIdentifier(swapped) != Script::LayoutIdentifier(layout));
}
