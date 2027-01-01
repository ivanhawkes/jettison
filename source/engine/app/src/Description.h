#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/script/ScriptHost.h>

namespace Jettison::Sim
{
class DefinitionRegistry;
class SimWorld;
} // namespace Jettison::Sim

namespace Jettison::Ui
{
class Published;
}

namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::App
{
// What a description is made from: a run brought as far as its world, with no window.
struct DescribedRun
{
	std::string_view title;

	// The virtual path of the scene the game starts in.
	std::string_view scene;

	// The world's definitions, read through every mount, and presentation's.
	const Sim::DefinitionRegistry &world;
	const Sim::DefinitionRegistry &presentation;
	const Sim::SimWorld &simulation;

	// What the game publishes for mods to show.
	const Ui::Published &published;

	// What the mods' scripts offer each other.
	std::vector<Script::ScriptOffer> offers;

	// The console's commands, each with its help.
	std::vector<std::string> commands;
};

// The text files the engine and its game read, each kind and where it is found, every component and
// definition with its fields, and how to draw what was written: all that an agent or an editor needs to
// write them, from the registrations alone.
std::string DescribeRun(const DescribedRun &run);

// The values, each by its name, its type and what it is, and a class's fields under it.
std::string DescribePublished(const Ui::Published &published);

// What a mod's author names it by, and its shapes' names: "call:tally/add, which takes Script.Values".
std::string DescribeOffer(const Script::ScriptOffer &offer);

// Tells everything wrong with the files of those kinds: each scene, with the groups it places and the
// files it names, and the text of each other. A scene's file on disk, where one is given, is in place
// of the mounts' scenes. Returns how many files were read.
std::size_t CheckFiles(
    const Vfs::FileSystem &files, const std::filesystem::path &scene,
    const std::function<void(const std::string &fault)> &told);
} // namespace Jettison::App
