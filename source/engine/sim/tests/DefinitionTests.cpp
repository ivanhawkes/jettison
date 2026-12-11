#include <jettison/sim/DefinitionRegistry.h>

#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>
#include <jettison/serialise/Migration.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <yaml-cpp/yaml.h>

#include <jettison/core/Log.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>

#include <filesystem>
#include <string>
#include <vector>

using namespace Jettison;
using Reflect::Attribute;

namespace
{
enum class Role
{
	Hauler,
	Fighter,
};

struct ShipClass
{
	std::string displayName;
	double mass{0.0};
	std::uint32_t cargo{0};
	Role role{Role::Hauler};
};

struct Unreflected
{
};


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterEnum<Role>("DefinitionTests.Role")
		    .Value<Role::Hauler>("Hauler")
		    .Value<Role::Fighter>("Fighter");
		RegisterType<ShipClass>("DefinitionTests.ShipClass")
		    .Field<&ShipClass::displayName>("displayName", Attribute::Saved)
		    .Field<&ShipClass::mass>("mass", Attribute::Saved)
		    .Field<&ShipClass::cargo>("cargo", Attribute::Saved)
		    .Field<&ShipClass::role>("role", Attribute::Saved);
		return true;
	}();
	(void)registered;
}

// A base and two mods' mounts of their own per test case, removed when the fixture goes.
class Scratch : public Test::Scratch
{
  public:
	Scratch() : Test::Scratch{"definition-tests"}
	{
		for (const char *mount : {"base", "mod", "later"})
		{
			std::filesystem::create_directories(Path(mount));
			m_fileSystem.AddMount({mount, Path(mount), false});
		}
	}


	const Vfs::FileSystem &Files() const
	{
		return m_fileSystem;
	}

  private:
	Vfs::FileSystem m_fileSystem;
};


void PutBase(const Scratch &scratch)
{
	scratch.Put(
	    "base/defs/ships/hauler.yaml", "version: 1\ndisplayName: Hauler\nmass: 4.5e5\ncargo: 800\n");
	scratch.Put(
	    "base/defs/ships/fighter.yaml",
	    "version: 1\ndisplayName: Fighter\nmass: 1.2e4\nrole: Fighter\n");
	scratch.Put(
	    "base/defs/ships/military/corvette.yaml", "version: 1\ndisplayName: Corvette\nrole: Fighter\n");
	scratch.Put("base/defs/ships/README.txt", "Not a definition.");
}
} // namespace


TEST_CASE("Definitions: every file under a directory is a definition, named by its path")
{
	RegisterTypes();
	const Scratch scratch;
	PutBase(scratch);
	Sim::DefinitionRegistry registry{scratch.Files()};
	registry.Load<ShipClass>("defs/ships", {1});

	CHECK(
	    registry.Names<ShipClass>() ==
	    std::vector<std::string>{"fighter", "hauler", "military/corvette"});
	CHECK(registry.Names<ShipClass>().size() == 3);
	const auto *hauler = registry.Find<ShipClass>("hauler");
	REQUIRE(hauler != nullptr);
	CHECK(hauler->displayName == "Hauler");
	CHECK(hauler->mass == 4.5e5);
	CHECK(hauler->cargo == 800);
	CHECK(hauler->role == Role::Hauler);

	// Left out, so the default.
	CHECK(registry.Find<ShipClass>("military/corvette")->cargo == 0);
	CHECK(registry.Find<ShipClass>("military/corvette")->role == Role::Fighter);
	CHECK(registry.Find<ShipClass>("corvette") == nullptr);
	CHECK(registry.Find<ShipClass>("README") == nullptr);
}


TEST_CASE("Definitions: a mod overrides a definition by its path, and adds new ones")
{
	RegisterTypes();
	const Scratch scratch;
	PutBase(scratch);
	scratch.Put(
	    "mod/defs/ships/hauler.yaml",
	    "version: 1\ndisplayName: Heavy Hauler\nmass: 9e5\ncargo: 2000\n");
	scratch.Put("mod/defs/ships/racer.yaml", "version: 1\ndisplayName: Racer\nmass: 3000\n");
	Sim::DefinitionRegistry registry{scratch.Files()};
	registry.Load<ShipClass>("defs/ships", {1});

	CHECK(
	    registry.Names<ShipClass>() ==
	    std::vector<std::string>{"fighter", "hauler", "military/corvette", "racer"});

	// The whole definition is the mod's: nothing of the base's hauler is left.
	CHECK(registry.Find<ShipClass>("hauler")->displayName == "Heavy Hauler");
	CHECK(registry.Find<ShipClass>("hauler")->cargo == 2000);
	CHECK(registry.Find<ShipClass>("racer")->mass == 3000.0);
}


TEST_CASE("Definitions: a bad file is refused naming it, and the previous set stays")
{
	RegisterTypes();
	const Scratch scratch;
	PutBase(scratch);
	Sim::DefinitionRegistry registry{scratch.Files()};
	registry.Load<ShipClass>("defs/ships", {1});

	scratch.Put("mod/defs/ships/fighter.yaml", "version: 1\ndisplayName: Fighter\ncargo: lots\n");
	CHECK_THROWS_WITH_AS(
	    registry.Load<ShipClass>("defs/ships", {1}),
	    doctest::Contains(
	        "Definitions: defs/ships/fighter.yaml in 'mod': YamlArchive: "
	        "DefinitionTests.ShipClass.cargo: expected a whole number"),
	    Serialise::FormatError);
	CHECK(registry.Find<ShipClass>("fighter")->mass == 1.2e4);

	scratch.Put("mod/defs/ships/fighter.yaml", "version: 2\ndisplayName: Fighter\n");
	CHECK_THROWS_WITH_AS(
	    registry.Load<ShipClass>("defs/ships", {1}),
	    doctest::Contains(
	        "defs/ships/fighter.yaml in 'mod': DefinitionTests.ShipClass: version 2 found"),
	    Serialise::FormatError);
	CHECK(registry.Names<ShipClass>().size() == 3);
}


TEST_CASE("Definitions: a type of optional definitions leaves a bad one out and keeps the rest")
{
	RegisterTypes();
	const Scratch scratch;
	PutBase(scratch);
	Sim::DefinitionRegistry registry{scratch.Files()};

	// A mod's patch misspells a field of one, and another's patch has no file under it.
	scratch.Put("mod/defs/ships/fighter.patch.yaml", "version: 1\nmas: 1.0\n");
	scratch.Put("later/defs/ships/ghost.patch.yaml", "version: 1\nmass: 1.0\n");
	std::vector<std::string> refused;
	registry.Load<ShipClass>(
	    "defs/ships", {1},
	    [&](const Serialise::FormatError &error) { refused.emplace_back(error.what()); });
	CHECK(registry.Names<ShipClass>() == std::vector<std::string>{"hauler", "military/corvette"});
	REQUIRE(refused.size() == 2);
	CHECK(refused[0].find("fighter.patch.yaml in 'mod'") != std::string::npos);
	CHECK(refused[1].find("ghost") != std::string::npos);
}


TEST_CASE("Definitions: a file of an earlier version is migrated, so an old mod still loads")
{
	RegisterTypes();
	const Scratch scratch;
	PutBase(scratch);

	// Version 2 gives a mass in kilograms where version 1 gave tonnes. The base was written at
	// version 1, and a mod at 2.
	scratch.Put("mod/defs/ships/racer.yaml", "version: 2\ndisplayName: Racer\nmass: 3000\n");
	Serialise::YamlMigrations migrations{"DefinitionTests.ShipClass", {2}};
	migrations.Add(
	    1,
	    [](YAML::Node &root)
	    {
		    if (root["mass"])
			    root["mass"] = root["mass"].as<double>() * 1000.0;
	    });
	Sim::DefinitionRegistry registry{scratch.Files()};
	registry.Load<ShipClass>("defs/ships", migrations);
	CHECK(registry.Find<ShipClass>("hauler")->mass == 4.5e8);
	CHECK(registry.Find<ShipClass>("racer")->mass == 3000.0);
	CHECK(registry.Find<ShipClass>("military/corvette")->mass == 0.0);

	scratch.Put("mod/defs/ships/racer.yaml", "version: 3\ndisplayName: Racer\n");
	CHECK_THROWS_WITH_AS(
	    registry.Load<ShipClass>("defs/ships", migrations),
	    doctest::Contains(
	        "defs/ships/racer.yaml in 'mod': DefinitionTests.ShipClass: version 3 found, version "
	        "2 expected: it was written by a later build"),
	    Serialise::FormatError);
	CHECK(registry.Find<ShipClass>("racer")->mass == 3000.0);
}


TEST_CASE("Definitions: a mod's patch changes the fields it names, and every mod's applies")
{
	RegisterTypes();
	const Scratch scratch;
	PutBase(scratch);
	scratch.Put("mod/defs/ships/hauler.patch.yaml", "version: 1\ncargo: 1000\n");
	scratch.Put("later/defs/ships/hauler.patch.yaml", "version: 1\ndisplayName: Big Hauler\n");

	// A mod's patch goes over its own whole file too.
	scratch.Put("mod/defs/ships/racer.yaml", "version: 1\ndisplayName: Racer\nmass: 3000\n");
	scratch.Put("mod/defs/ships/racer.patch.yaml", "version: 1\nmass: ~\nrole: Fighter\n");

	const Test::LogCapture capture{"definitions"};
	Sim::DefinitionRegistry registry{scratch.Files()};
	registry.Load<ShipClass>("defs/ships", {1});
	const std::vector<std::string> said = capture.Messages();

	CHECK(
	    registry.Names<ShipClass>() ==
	    std::vector<std::string>{"fighter", "hauler", "military/corvette", "racer"});
	const auto *hauler = registry.Find<ShipClass>("hauler");
	CHECK(hauler->displayName == "Big Hauler");
	CHECK(hauler->mass == 4.5e5);
	CHECK(hauler->cargo == 1000);
	const auto *racer = registry.Find<ShipClass>("racer");
	CHECK(racer->mass == 0.0);
	CHECK(racer->role == Role::Fighter);

	// What each mod changed in another's definition, or in its own, is said, naming the mods; a
	// definition a mod adds is not another's. Replacing one is said too.
	CHECK(
	    said ==
	    std::vector<std::string>{
	        "defs/ships/hauler: patched by 'mod', 'later'", "defs/ships/racer: patched by 'mod'"});
}


TEST_CASE("Definitions: a whole file replaces the patches below it")
{
	RegisterTypes();
	const Scratch scratch;
	PutBase(scratch);
	scratch.Put("mod/defs/ships/hauler.patch.yaml", "version: 1\ncargo: 1000\n");
	scratch.Put("later/defs/ships/hauler.yaml", "version: 1\ndisplayName: Replaced\n");
	const Test::LogCapture capture{"definitions"};
	Sim::DefinitionRegistry registry{scratch.Files()};
	registry.Load<ShipClass>("defs/ships", {1});
	const std::vector<std::string> said = capture.Messages();
	CHECK(said == std::vector<std::string>{"defs/ships/hauler: replaced by 'later'"});
	CHECK(registry.Find<ShipClass>("hauler")->displayName == "Replaced");
	CHECK(registry.Find<ShipClass>("hauler")->cargo == 0);
	CHECK(registry.Find<ShipClass>("hauler")->mass == 0.0);
}


TEST_CASE("Definitions: a definition keeps the files selected: a replacement and the patches over it")
{
	RegisterTypes();
	const Scratch scratch;
	PutBase(scratch);

	// Below the replacement: a patch in the base's own mount and another in the mod's. Neither is read.
	scratch.Put("base/defs/ships/hauler.patch.yaml", "version: 1\ncargo: 1\n");
	scratch.Put("mod/defs/ships/hauler.yaml", "version: 1\ndisplayName: Replaced\n");
	scratch.Put("mod/defs/ships/hauler.patch.yaml", "version: 1\ncargo: 2\n");
	scratch.Put("later/defs/ships/hauler.patch.yaml", "version: 1\ncargo: 3\n");
	Sim::DefinitionRegistry registry{scratch.Files()};
	registry.Load<ShipClass>("defs/ships", {1});

	const std::span<const Sim::DefinitionSource> sources = registry.Sources<ShipClass>("hauler");
	REQUIRE(sources.size() == 3);
	CHECK(sources[0].path == "defs/ships/hauler.yaml");
	CHECK(sources[0].mount == 1);
	CHECK_FALSE(sources[0].patch);
	CHECK(sources[1].path == "defs/ships/hauler.patch.yaml");
	CHECK(sources[1].mount == 1);
	CHECK(sources[1].patch);
	CHECK(sources[2].path == "defs/ships/hauler.patch.yaml");
	CHECK(sources[2].mount == 2);
	CHECK(sources[2].patch);
	CHECK(scratch.Files().Mounts()[sources[2].mount].name == "later");
	CHECK(registry.Find<ShipClass>("hauler")->cargo == 3);

	// A file nobody changed comes from one mount, and a name not loaded has none.
	const std::span<const Sim::DefinitionSource> plain = registry.Sources<ShipClass>("fighter");
	REQUIRE(plain.size() == 1);
	CHECK(plain[0].mount == 0);
	CHECK(
	    registry.Sources<ShipClass>("military/corvette")[0].path ==
	    "defs/ships/military/corvette.yaml");
	CHECK(registry.Sources<ShipClass>("ghost").empty());

	// The sources are the ones the set was loaded from, though the files change after.
	scratch.Put("later/defs/ships/hauler.yaml", "version: 1\ndisplayName: Later\n");
	CHECK(registry.Sources<ShipClass>("hauler").size() == 3);
	registry.Load<ShipClass>("defs/ships", {1});
	REQUIRE(registry.Sources<ShipClass>("hauler").size() == 2);
	CHECK(registry.Sources<ShipClass>("hauler")[0].mount == 2);
	CHECK(registry.Sources<ShipClass>("hauler")[0].path == "defs/ships/hauler.yaml");
	CHECK(registry.Sources<ShipClass>("hauler")[1].patch);
}


TEST_CASE("Definitions: a patch is refused, naming it and its mount, when it does not fit")
{
	RegisterTypes();
	const Scratch scratch;
	PutBase(scratch);
	Sim::DefinitionRegistry registry{scratch.Files()};
	registry.Load<ShipClass>("defs/ships", {1});

	scratch.Put("later/defs/ships/hauler.patch.yaml", "version: 1\n\ncargo: lots\n");
	CHECK_THROWS_WITH_AS(
	    registry.Load<ShipClass>("defs/ships", {1}),
	    doctest::Contains(
	        "Definitions: defs/ships/hauler.yaml in 'base', defs/ships/hauler.patch.yaml in 'later': "
	        "YamlArchive: DefinitionTests.ShipClass.cargo: expected a whole number"),
	    Serialise::FormatError);
	scratch.Put("later/defs/ships/hauler.patch.yaml", "displayName: no version\n");
	CHECK_THROWS_WITH_AS(
	    registry.Load<ShipClass>("defs/ships", {1}),
	    doctest::Contains("defs/ships/hauler.patch.yaml in 'later': YamlArchive: "),
	    Serialise::FormatError);
	std::filesystem::remove(scratch.Files().Mounts()[2].source / "defs/ships/hauler.patch.yaml");

	// A patch of nothing.
	scratch.Put("mod/defs/ships/ghost.patch.yaml", "version: 1\ncargo: 1\n");
	CHECK_THROWS_WITH_AS(
	    registry.Load<ShipClass>("defs/ships", {1}),
	    doctest::Contains("defs/ships/ghost.patch.yaml patches a file that no mount has"),
	    Serialise::FormatError);
	CHECK(registry.Names<ShipClass>().size() == 3);
}


TEST_CASE("Definitions: a patch of an earlier version is migrated before it is merged")
{
	RegisterTypes();
	const Scratch scratch;
	PutBase(scratch);
	scratch.Put("mod/defs/ships/hauler.patch.yaml", "version: 1\nmass: 2\n");
	scratch.Put("later/defs/ships/hauler.patch.yaml", "version: 2\ncargo: 5\n");
	Serialise::YamlMigrations migrations{"DefinitionTests.ShipClass", {2}};
	migrations.Add(
	    1,
	    [](YAML::Node &root)
	    {
		    if (root["mass"])
			    root["mass"] = root["mass"].as<double>() * 1000.0;
	    });
	Sim::DefinitionRegistry registry{scratch.Files()};
	registry.Load<ShipClass>("defs/ships", migrations);
	CHECK(registry.Find<ShipClass>("hauler")->mass == 2000.0);
	CHECK(registry.Find<ShipClass>("hauler")->cargo == 5);
	CHECK(registry.Find<ShipClass>("hauler")->displayName == "Hauler");
}


TEST_CASE("Definitions: an empty directory is an empty set, and an unreflected type is a defect")
{
	RegisterTypes();
	const Scratch scratch;
	Sim::DefinitionRegistry registry{scratch.Files()};
	registry.Load<ShipClass>("defs/ships", {1});
	CHECK(registry.Names<ShipClass>().empty());
	CHECK(registry.Find<ShipClass>("hauler") == nullptr);
	CHECK_THROWS_AS(registry.Load<Unreflected>("defs", {1}), Serialise::UnsupportedTypeError);
	CHECK(registry.Find<Unreflected>("anything") == nullptr);
}
