#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Sim
{
class DefinitionRegistry;
class SimWorld;
} // namespace Jettison::Sim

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

	// The console's commands, each with its help.
	std::vector<std::string> commands;
};

// The text files the engine and its game read, each kind and where it is found, every component and
// definition with its fields, and how to draw what was written: all that an agent or an editor needs to
// write them, from the registrations alone.
std::string DescribeRun(const DescribedRun &run);
} // namespace Jettison::App
