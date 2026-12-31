// The fuzz targets' seed corpora (docs/build-and-gates.md, "Fuzzing"), written at build time, a
// directory a target: the repository's own files of each format, small enough to mutate quickly, and
// files made here of the formats whose writers are the engine's (packs, saves, collision files,
// cooked models, messages).
//
// Usage: jettison_fuzz_seeds <repository> <seeds directory>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/core/Bytes.h>
#include <jettison/core/File.h>
#include <jettison/core/Log.h>
#include <jettison/geometry/Cook.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/physics/CollisionFile.h>
#include <jettison/sim/SaveGame.h>
#include <jettison/vfs/Pack.h>

#include "Bake.h"
#include "Wire.h"
#include "World.h"

using namespace Jettison;
namespace fs = std::filesystem;

namespace
{
// The largest file of the repository's taken as a seed: libFuzzer mutates up to the largest input
// it is given, and an input of a few hundred KiB already takes milliseconds to read.
constexpr std::uintmax_t kMaxSeedBytes = 256 * Core::kKibibyte;

constexpr int kSteps = 10;


void WriteFile(const fs::path &path, std::span<const std::byte> bytes)
{
	fs::create_directories(path.parent_path());
	std::ofstream out{path, std::ios::binary | std::ios::trunc};
	out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}


// The files under the directory with one of the extensions and at most kMaxSeedBytes, sorted.
std::vector<fs::path> FilesUnder(
    const fs::path &directory, std::initializer_list<std::string_view> extensions)
{
	std::vector<fs::path> found;
	for (const fs::directory_entry &entry : fs::recursive_directory_iterator{directory})
	{
		const std::string name = entry.path().filename().string();
		const bool wanted = std::ranges::any_of(
		    extensions, [&name](std::string_view extension) { return name.ends_with(extension); });
		if (entry.is_regular_file() && wanted && entry.file_size() <= kMaxSeedBytes)
			found.push_back(entry.path());
	}
	std::ranges::sort(found);
	return found;
}


// Each file copied into the corpus under its path from the directory, its separators made dashes.
void Copy(
    const fs::path &directory, std::initializer_list<std::string_view> extensions,
    const fs::path &corpus)
{
	for (const fs::path &file : FilesUnder(directory, extensions))
	{
		std::string name = fs::relative(file, directory).string();
		std::ranges::replace(name, '/', '-');
		fs::create_directories(corpus);
		fs::copy_file(file, corpus / name, fs::copy_options::overwrite_existing);
	}
}


// The models as they are, and as the cook writes them: quantised, compressed and in levels.
void Models(const fs::path &repository, const fs::path &corpus)
{
	for (const fs::path &directory :
	     {repository / "source/test/content/models",
	      repository / "source/tools/collision/tests/models"})
	{
		Copy(directory, {".glb", ".gltf"}, corpus);
		for (const fs::path &model : FilesUnder(directory, {".glb", ".gltf"}))
		{
			const std::vector<std::byte> bytes = Core::ReadFile(model);
			const std::unique_ptr<Geometry::GltfFile> pSource =
			    Geometry::GltfFile::Parse(bytes, model.filename().string(), model.parent_path());
			WriteFile(
			    corpus / ("cooked-" + model.stem().string() + ".glb"),
			    Geometry::CookModel(*pSource, {}, "fuzz-seed"));
		}
	}
}


// The models' collision shapes as the cook bakes them, and a compound of every kind a collision
// file holds.
void CollisionFiles(const fs::path &repository, const fs::path &corpus)
{
	for (const fs::path &model :
	     FilesUnder(repository / "source/tools/collision/tests/models", {".gltf", ".glb"}))
		WriteFile(
		    corpus / (model.stem().string() + ".collision"),
		    Physics::WriteCollisionFile(Bake::CollisionShape(model), model.string()));
	Physics::ShapeDefinition hull;
	hull.kind = Physics::ShapeKind::ConvexHull;
	hull.points = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 1, 1}};
	Physics::ShapeDefinition mesh;
	mesh.kind = Physics::ShapeKind::Mesh;
	mesh.vertices = {{0, 0, 0}, {1, 0, 0}, {0, 0, 1}, {1, 0, 1}};
	mesh.indices = {0, 2, 1, 1, 2, 3};
	Physics::ShapeDefinition compound;
	compound.kind = Physics::ShapeKind::Compound;
	compound.parts = {hull, mesh};
	WriteFile(
	    corpus / "compound.collision", Physics::WriteCollisionFile(compound, "compound.collision"));
	Physics::ShapeDefinition ground;
	ground.kind = Physics::ShapeKind::HeightField;
	ground.heightField = Physics::HeightField{3, 1.0f, 0.0f, 2.0f, {0, 9, 0, 9, 65535, 9, 0, 9, 0}};
	compound.parts.push_back(ground);
	WriteFile(
	    corpus / "built.collision",
	    Physics::WriteCollisionFile(Physics::BuiltParts("built", compound), "built.collision"));
}


// A save of the save target's world with a body falling in it, and a game's section.
void Saves(const fs::path &corpus)
{
	Sim::SimWorld world{Fuzz::kStep, Fuzz::kSeed};
	Fuzz::Compose(world);
	entt::registry &registry = world.Registry();
	const entt::entity crate = registry.create();
	registry.emplace<Sim::Transform>(crate, Sim::Transform{.position = {0.0, 10.0, 0.0}});
	registry.emplace<Sim::InFrame>(crate, Sim::InFrame{Sim::FrameId("system")});
	registry.emplace<Physics::Body>(crate, Physics::Body{.shape = Fuzz::kCrate, .mass = 1.0f});
	for (int step = 0; step < kSteps; ++step)
		world.Step();
	Sim::SaveGame save = Sim::SaveGame::Of(world, "fuzz");
	save.info.mods = {{"base", "1"}};
	save.info.details = {{"place", "seed"}};
	const std::string_view purse = "credits";
	save.AddSection("game", {Core::AsBytes(purse).begin(), Core::AsBytes(purse).end()});
	WriteFile(corpus / "falling.save", save.Write());
	WriteFile(
	    corpus / "empty.save",
	    Sim::SaveGame::Of(Sim::SimWorld{Fuzz::kStep, Fuzz::kSeed}, "empty").Write());
}


std::vector<std::byte> Message(Net::Wire::EngineKind kind, std::span<const std::byte> body)
{
	const auto number = static_cast<std::uint16_t>(kind);
	std::vector<std::byte> message{std::byte(number & 0xffu), std::byte(number >> 8)};
	message.insert(message.end(), body.begin(), body.end());
	return message;
}


// Each engine message's plaintext, and the client's offer as it goes on the wire.
void Messages(const fs::path &corpus)
{
	const std::string_view credential = "0123456789abcdef";
	WriteFile(
	    corpus / "hello",
	    Message(
	        Net::Wire::EngineKind::Hello,
	        Net::Wire::EncodeHello(
	            {"jettison",
	             1,
	             {Core::AsBytes(credential).begin(), Core::AsBytes(credential).end()}})));
	WriteFile(corpus / "welcome", Message(Net::Wire::EngineKind::Welcome, Core::AsBytes("welcome")));
	WriteFile(
	    corpus / "snapshot",
	    Message(
	        Net::Wire::EngineKind::Snapshot,
	        Core::AsBytes(std::string_view{"\x2a\0\0\0\0\0\0\0\x01\0\0\0state", 17})));
	ENetPacket *pOffer = Net::Wire::MakeOffer(Net::Seal::Key{});
	WriteFile(corpus / "offer", std::as_bytes(std::span{pOffer->data, pOffer->dataLength}));
	enet_packet_destroy(pOffer);
}
} // namespace


int main(int argc, char **argv)
{
	if (argc != 3)
	{
		std::cerr << "usage: jettison_fuzz_seeds <repository> <seeds directory>\n";
		return Core::kUsageExitCode;
	}
	const fs::path repository{argv[1]};
	const fs::path seeds{argv[2]};
	try
	{
		const fs::path content = repository / "source/test/content";
		const fs::path assets = repository / "assets";
		Models(repository, seeds / "gltf");
		fs::create_directories(seeds / "pack");
		for (const char *directory : {"animations", "grades", "materials"})
			Vfs::WritePack(content / directory, seeds / "pack" / (std::string{directory} + ".pack"));
		Saves(seeds / "save");
		Messages(seeds / "net");
		CollisionFiles(repository, seeds / "collision");
		Copy(content / "animations", {".clip.yaml"}, seeds / "clip");
		Copy(assets / "strings", {".yaml"}, seeds / "strings");
		Copy(content / "audio", {".ogg"}, seeds / "vorbis");
	}
	catch (const std::exception &error)
	{
		std::cerr << "jettison_fuzz_seeds: " << error.what() << "\n";
		return 1;
	}
	return 0;
}