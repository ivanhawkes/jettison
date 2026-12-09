#include "Bake.h"

#include <jettison/core/File.h>
#include <jettison/core/Log.h>
#include <jettison/physics/CollisionFile.h>

#include <exception>
#include <filesystem>
#include <vector>

// jettison_bake_collision <model> <collision file>: a glTF or GLB model's collision shape
// (Bake::CollisionShape) into the file physics reads (Physics::ReadCollisionFile), directories made
// as needed. The cook (source/tools/cook) does the same for every model it cooks.

namespace
{
constexpr Jettison::Core::Category kBake{"bake"};
} // namespace


int main(int argc, char **argv)
{
	using Jettison::Core::Log;
	using Jettison::Core::Severity;

	if (argc != 3)
	{
		Log(Severity::Error, kBake, "Usage: jettison_bake_collision <model> <collision file>");
		return Jettison::Core::kUsageExitCode;
	}
	const std::filesystem::path model{argv[1]};
	const std::filesystem::path output{argv[2]};
	try
	{
		const Jettison::Physics::ShapeDefinition shape = Jettison::Bake::CollisionShape(model);
		const std::vector<std::byte> bytes =
		    Jettison::Physics::WriteCollisionFile(shape, output.string());
		Jettison::Core::WriteFileDurably(output, bytes);
		Log(Severity::Info, kBake, "{}: {} parts from {}, {} bytes", output.string(),
		    shape.parts.size(), model.string(), bytes.size());
	}
	catch (const std::exception &error)
	{
		Log(Severity::Error, kBake, "{}", error.what());
		return 1;
	}
	return 0;
}
