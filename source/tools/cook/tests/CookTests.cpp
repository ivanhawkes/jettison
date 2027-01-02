#include <doctest/doctest.h>

#include <dna/BinaryStreamWriter.h>
#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/tools.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/packing.hpp>
#include <glm/gtc/quaternion.hpp>
#include <ktx.h>
#include <unistd.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include "CookLog.h"
#include "CookTree.h"
#include "FarGround.h"
#include "Garments.h"
#include "GroundMaps.h"
#include "MetaHuman.h"
#include "Pictures.h"
#include "Profile.h"
#include "Roadside.h"
#include "Terrain.h"
#include "Texture.h"
#include "ThreadBudget.h"
#include "Watch.h"
#include <jettison/ai/Navigation.h>
#include <jettison/animation/Components.h>
#include <jettison/animation/ControlRig.h>
#include <jettison/animation/Playback.h>
#include <jettison/animation/RigLoader.h>
#include <jettison/core/File.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/geometry/Material.h>
#include <jettison/geometry/Meshlets.h>
#include <jettison/geometry/Opacity.h>
#include <jettison/geometry/Terrain.h>
#include <jettison/geometry/Tree.h>
#include <jettison/math/Colour.h>
#include <jettison/physics/CollisionFile.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/Shape.h>
#include <jettison/serialise/Archive.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/test/Checks.h>
#include <jettison/test/Glb.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/TreeSource.h>
#include <jettison/vfs/FileSystem.h>

using namespace Jettison;
namespace fs = std::filesystem;

namespace Frames
{
using namespace glm;
#include "picture_frames.glsl"
} // namespace Frames

namespace
{
std::string ReadText(const fs::path &path)
{
	const auto bytes = Core::ReadFile(path);
	return {reinterpret_cast<const char *>(bytes.data()), bytes.size()};
}


void Write(const fs::path &path, const void *pData, std::size_t size)
{
	fs::create_directories(path.parent_path());
	std::ofstream stream{path, std::ios::binary};
	stream.write(static_cast<const char *>(pData), static_cast<std::streamsize>(size));
	REQUIRE(stream.flush());
}


void WriteText(const fs::path &path, const std::string &text)
{
	Write(path, text.data(), text.size());
}


// Pixels of so many channels, side by side rows of them, as a PNG.
std::vector<unsigned char> PngBytes(
    const std::vector<unsigned char> &pixels, int side, int channels = 3)
{
	std::vector<unsigned char> png;
	stbi_write_png_to_func(
	    [](void *pContext, void *pData, int size)
	    {
		    auto &out = *static_cast<std::vector<unsigned char> *>(pContext);
		    const auto *pBytes = static_cast<const unsigned char *>(pData);
		    out.insert(out.end(), pBytes, pBytes + size);
	    },
	    &png, side, side, channels, pixels.data(), side * channels);
	return png;
}


// A PNG of side by side pixels, its colours shifted by shade.
void WritePng(const fs::path &path, int shade, int side = 8)
{
	std::vector<unsigned char> pixels;
	for (int y = 0; y < side; ++y)
		for (int x = 0; x < side; ++x)
			pixels.insert(
			    pixels.end(), {static_cast<unsigned char>(x * 32), static_cast<unsigned char>(y * 32),
			                   static_cast<unsigned char>(shade)});
	const std::vector<unsigned char> png = PngBytes(pixels, side);
	Write(path, png.data(), png.size());
}


// A white PNG of one alpha.
void WriteAlphaPng(const fs::path &path, unsigned char alpha)
{
	constexpr int kSide = 8;
	std::vector<unsigned char> pixels(static_cast<std::size_t>(kSide * kSide * 4), 255);
	for (std::size_t pixel = 3; pixel < pixels.size(); pixel += 4)
		pixels[pixel] = alpha;
	const std::vector<unsigned char> png = PngBytes(pixels, kSide, 4);
	Write(path, png.data(), png.size());
}


// A bumpy grid of 16 by 16 quads, 512 triangles the simplifier can take from, its positions, texture
// coordinates and indices in the .bin beside it, its base colour in an image below it.
void WriteTerrain(const fs::path &directory, float bump)
{
	constexpr int kQuads = 16;
	std::vector<glm::vec3> positions;
	std::vector<glm::vec2> texCoords;
	for (int y = 0; y <= kQuads; ++y)
		for (int x = 0; x <= kQuads; ++x)
		{
			const float u = static_cast<float>(x) / kQuads;
			const float v = static_cast<float>(y) / kQuads;
			positions.emplace_back(u, v, bump * std::sin(u * 7.0f) * std::cos(v * 5.0f));
			texCoords.emplace_back(u, v);
		}
	std::vector<std::uint32_t> indices;
	for (int y = 0; y < kQuads; ++y)
		for (int x = 0; x < kQuads; ++x)
		{
			const auto corner = static_cast<std::uint32_t>((y * (kQuads + 1)) + x);
			const auto above = corner + kQuads + 1;
			indices.insert(indices.end(), {corner, corner + 1, above, corner + 1, above + 1, above});
		}
	std::vector<std::byte> bin(
	    (positions.size() * sizeof(glm::vec3)) + (texCoords.size() * sizeof(glm::vec2)) +
	    (indices.size() * sizeof(std::uint32_t)));
	const std::size_t positionBytes = positions.size() * sizeof(glm::vec3);
	const std::size_t texCoordBytes = texCoords.size() * sizeof(glm::vec2);
	std::memcpy(bin.data(), positions.data(), positionBytes);
	std::memcpy(bin.data() + positionBytes, texCoords.data(), texCoordBytes);
	std::memcpy(
	    bin.data() + positionBytes + texCoordBytes, indices.data(),
	    indices.size() * sizeof(std::uint32_t));
	Write(directory / "terrain.bin", bin.data(), bin.size());

	// Its material's factors are the mesh program's defaults, so it gives its library material none of
	// the core's values (Cook::MaterialValues).
	WriteText(
	    directory / "terrain.gltf",
	    std::format(
	        R"({{"asset":{{"version":"2.0"}},"buffers":[{{"uri":"terrain.bin","byteLength":{}}}],)"
	        R"("bufferViews":[{{"buffer":0,"byteLength":{}}},{{"buffer":0,"byteOffset":{},"byteLength":{}}},)"
	        R"({{"buffer":0,"byteOffset":{},"byteLength":{}}}],)"
	        R"("accessors":[{{"bufferView":0,"componentType":5126,"count":{},"type":"VEC3"}},)"
	        R"({{"bufferView":1,"componentType":5126,"count":{},"type":"VEC2"}},)"
	        R"({{"bufferView":2,"componentType":5125,"count":{},"type":"SCALAR"}}],)"
	        R"("images":[{{"uri":"textures/terrain-color.png"}}],"textures":[{{"source":0}}],)"
	        R"("materials":[{{"name":"panel","pbrMetallicRoughness":{{)"
	        R"("baseColorTexture":{{"index":0}},)"
	        R"("metallicFactor":0,"roughnessFactor":0.6}}}}],)"
	        R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":0,"TEXCOORD_0":1}},"indices":2,"material":0}}]}}],)"
	        R"("nodes":[{{"mesh":0}}],"scenes":[{{"nodes":[0]}}],"scene":0}})",
	        bin.size(), positionBytes, positionBytes, texCoordBytes, positionBytes + texCoordBytes,
	        indices.size() * sizeof(std::uint32_t), positions.size(), texCoords.size(),
	        indices.size()));
}


// A source tree of each kind of source, and an output beside it, in a directory of this run's own, so
// two runs at once (two lanes' builds) do not write each other's trees. Its model's material binds the
// library's panel.
struct Fixture
{
	explicit Fixture(const char *name)
	    : root{fs::temp_directory_path() / ("jettison-cook-tests-" + std::to_string(getpid())) / name},
	      source{root / "source"}, output{root / "output"}
	{
		fs::remove_all(root);
		WriteText(source / "cook.yaml", "version: 1\nlod:\n  maxLevels: 1\n");
		WriteTerrain(source / "models", 0.1f);
		WritePng(source / "models" / "textures" / "terrain-color.png", 0);
		WriteText(source / "models" / "terrain.gltf.yaml", "version: 1\nlod:\n  maxLevels: 2\n");
		WritePng(source / "textures" / "panel-color.png", 64);
		WriteText(source / "materials" / "panel.material.yaml", "version: 1\nprogram: mesh\n");
		WriteText(source / "notes" / "read-me.txt", "Not cooked, copied.\n");
	}


	~Fixture()
	{
		fs::remove_all(root);
	}


	Fixture(const Fixture &) = delete;


	Fixture &operator=(const Fixture &) = delete;


	Cook::CookReport Run() const
	{
		return Cook::CookTree(source, output);
	}


	std::unique_ptr<Geometry::GltfFile> Model() const
	{
		return Geometry::GltfFile::Parse(
		    Core::ReadFile(output / "models" / "terrain.glb"), "terrain.glb");
	}

	fs::path root;
	fs::path source;
	fs::path output;
};


bool IsKtx2(const std::vector<std::byte> &bytes)
{
	constexpr unsigned char kIdentifier[] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB};
	return bytes.size() > sizeof kIdentifier &&
	       std::memcmp(bytes.data(), kIdentifier, sizeof kIdentifier) == 0;
}


// A KTX 2 file's colour primaries, from its data format descriptor's first block (KHR_DF_PRIMARIES_:
// 0 unspecified, 1 BT.709).
int Primaries(std::span<const std::byte> ktx2)
{
	std::uint32_t descriptor{};
	REQUIRE(ktx2.size() > 52);
	std::memcpy(&descriptor, ktx2.data() + 48, sizeof descriptor);
	REQUIRE(ktx2.size() > descriptor + 13);
	return std::to_integer<int>(ktx2[descriptor + 13]);
}


// The model's first image, the KTX 2 file in its GLB.
std::vector<std::byte> ModelImage(const Fixture &fixture)
{
	const auto model = fixture.Model();
	const auto &asset = model->Asset();
	const auto &view = std::get<fastgltf::sources::BufferView>(asset.images[0].data);
	const auto bytes = fastgltf::DefaultBufferDataAdapter{}(asset, view.bufferViewIndex);
	return {bytes.begin(), bytes.end()};
}


// The fixture's model with one edit to its text.
void EditModel(const Fixture &fixture, const std::string &from, const std::string &to)
{
	const fs::path gltf = fixture.source / "models" / "terrain.gltf";
	std::string text = ReadText(gltf);
	const auto found = text.find(from);
	REQUIRE(found != std::string::npos);
	text.replace(found, from.size(), to);
	WriteText(gltf, text);
}


// A 16-bit PNG, grey or of three colours, which stb_image_write cannot write: its rows in one of zlib's
// uncompressed blocks.
void WritePng16(
    const fs::path &path, std::span<const std::uint16_t> values, std::uint32_t side,
    std::uint32_t channels = 1)
{
	const auto crc = [](std::span<const unsigned char> bytes)
	{
		std::uint32_t c = 0xFFFFFFFFu;
		for (const unsigned char byte : bytes)
		{
			c ^= byte;
			for (int bit = 0; bit < 8; ++bit)
				c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
		}
		return c ^ 0xFFFFFFFFu;
	};
	const auto big = [](std::vector<unsigned char> &out, std::uint32_t word)
	{
		for (int shift = 24; shift >= 0; shift -= 8)
			out.push_back(static_cast<unsigned char>(word >> shift));
	};
	std::vector<unsigned char> png{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
	const auto chunk = [&](const char *type, const std::vector<unsigned char> &data)
	{
		big(png, static_cast<std::uint32_t>(data.size()));
		std::vector<unsigned char> typed(type, type + 4);
		typed.insert(typed.end(), data.begin(), data.end());
		png.insert(png.end(), typed.begin(), typed.end());
		big(png, crc(typed));
	};

	// Width, height, 16 bits, grey or colour, deflate, adaptive filtering, no interlace.
	std::vector<unsigned char> header;
	big(header, side);
	big(header, side);
	header.insert(header.end(), {16, static_cast<unsigned char>(channels == 1 ? 0 : 2), 0, 0, 0});
	chunk("IHDR", header);

	std::vector<unsigned char> rows;
	for (std::uint32_t y = 0; y < side; ++y)
	{
		rows.push_back(0);
		for (const std::uint16_t value :
		     values.subspan(std::size_t{y} * side * channels, std::size_t{side} * channels))
			rows.insert(
			    rows.end(),
			    {static_cast<unsigned char>(value >> 8), static_cast<unsigned char>(value & 0xFF)});
	}
	const auto length = static_cast<std::uint16_t>(rows.size());
	const auto inverse = static_cast<std::uint16_t>(~length);
	std::vector<unsigned char> deflated{
	    0x78,
	    0x01,
	    0x01,
	    static_cast<unsigned char>(length & 0xFF),
	    static_cast<unsigned char>(length >> 8),
	    static_cast<unsigned char>(inverse & 0xFF),
	    static_cast<unsigned char>(inverse >> 8)};
	deflated.insert(deflated.end(), rows.begin(), rows.end());
	std::uint32_t a = 1;
	std::uint32_t b = 0;
	for (const unsigned char byte : rows)
	{
		a = (a + byte) % 65521;
		b = (b + a) % 65521;
	}
	big(deflated, (b << 16) | a);
	chunk("IDAT", deflated);
	chunk("IEND", {});
	Write(path, png.data(), png.size());
}


void WritePng16(const fs::path &path, std::uint16_t value, std::uint32_t side)
{
	WritePng16(path, std::vector<std::uint16_t>(std::size_t{side} * side, value), side);
}


// The red of a KTX 2 file's first texel, transcoded to RGBA8.
int FirstRed(const std::vector<std::byte> &ktx2)
{
	ktxTexture2 *pTexture = nullptr;
	REQUIRE(
	    ktxTexture2_CreateFromMemory(
	        reinterpret_cast<const ktx_uint8_t *>(ktx2.data()), ktx2.size(),
	        KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT, &pTexture) == KTX_SUCCESS);
	REQUIRE(ktxTexture2_TranscodeBasis(pTexture, KTX_TTF_RGBA32, 0) == KTX_SUCCESS);
	ktx_size_t offset = 0;
	REQUIRE(ktxTexture_GetImageOffset(ktxTexture(pTexture), 0, 0, 0, &offset) == KTX_SUCCESS);
	const int red = ktxTexture_GetData(ktxTexture(pTexture))[offset];
	ktxTexture2_Destroy(pTexture);
	return red;
}


// The number of levels in a KTX 2 file.
ktx_uint32_t Levels(const std::vector<std::byte> &ktx2)
{
	ktxTexture2 *pTexture = nullptr;
	REQUIRE(
	    ktxTexture2_CreateFromMemory(
	        reinterpret_cast<const ktx_uint8_t *>(ktx2.data()), ktx2.size(),
	        KTX_TEXTURE_CREATE_NO_FLAGS, &pTexture) == KTX_SUCCESS);
	const ktx_uint32_t levels = pTexture->numLevels;
	ktxTexture2_Destroy(pTexture);
	return levels;
}


// Whether the condition holds within a bound far past any cook of the fixture, the sanitised build's
// included.
template <typename Condition> bool Eventually(Condition condition)
{
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{30};
	while (std::chrono::steady_clock::now() < deadline)
	{
		if (condition())
			return true;
		std::this_thread::sleep_for(std::chrono::milliseconds{20});
	}
	return false;
}


// The cook key the model's GLB carries, or empty when there is none.
std::string ModelKey(const Fixture &fixture)
{
	const fs::path path = fixture.output / "models" / "terrain.glb";
	return fs::exists(path) ? fixture.Model()->CookKey() : std::string{};
}


// The watch on its own thread, stopped and joined as it goes.
class Watching
{
  public:
	explicit Watching(const Fixture &fixture)
	    : m_thread{[&] { Cook::WatchTree(fixture.source, fixture.output, m_stop); }}
	{
	}


	~Watching()
	{
		m_stop = true;
	}


	Watching(const Watching &) = delete;


	Watching &operator=(const Watching &) = delete;

  private:
	std::atomic<bool> m_stop{false};
	std::jthread m_thread;
};
} // namespace


TEST_CASE(
    "The cook mirrors a tree: models with their textures, collision and meshlets, loose images, copies")
{
	const Fixture fixture{"tree"};
	const Cook::CookReport report = fixture.Run();
	CHECK(report.refusals.empty());
	CHECK(report.cooked.size() == 4);

	for (const char *output :
	     {"models/terrain.glb", "collision/terrain.collision", "models/terrain.meshlets",
	      "textures/panel-color.ktx2", "materials/panel.material.yaml", "notes/read-me.txt",
	      "cook-record.yaml"})
		CHECK_MESSAGE(fs::exists(fixture.output / output), output);
	for (const char *notOutput :
	     {"cook.yaml", "models/terrain.gltf.yaml", "models/terrain.bin",
	      "models/textures/terrain-color.png", "models/textures/terrain-color.ktx2"})
		CHECK_MESSAGE(!fs::exists(fixture.output / notOutput), notOutput);
	CHECK(
	    Core::ReadFile(fixture.output / "notes" / "read-me.txt") ==
	    Core::ReadFile(fixture.source / "notes" / "read-me.txt"));
	CHECK(IsKtx2(Core::ReadFile(fixture.output / "textures" / "panel-color.ktx2")));

	const auto model = fixture.Model();
	const auto &asset = model->Asset();
	CHECK(
	    std::ranges::find(asset.extensionsRequired, "KHR_texture_basisu") !=
	    asset.extensionsRequired.end());
	REQUIRE(asset.textures.size() == 1);
	CHECK(asset.textures[0].basisuImageIndex == 0u);
	CHECK_FALSE(asset.textures[0].imageIndex.has_value());
	const auto &view = std::get<fastgltf::sources::BufferView>(asset.images[0].data);
	CHECK(view.mimeType == fastgltf::MimeType::KTX2);
	const auto image = fastgltf::DefaultBufferDataAdapter{}(asset, view.bufferViewIndex);
	CHECK(IsKtx2({image.begin(), image.end()}));

	// The record names the model by the key its GLB carries.
	CHECK(!model->CookKey().empty());
	CHECK(ReadText(fixture.output / "cook-record.yaml").find(model->CookKey()) != std::string::npos);

	const auto shape = Physics::ReadCollisionFile(
	    Core::ReadFile(fixture.output / "collision" / "terrain.collision"),
	    "collision/terrain.collision");
	CHECK(shape.parts.size() == 1);

	// The page file repeats the GLB's key, so a reader can tell the two are one cook's.
	const auto meshlets = Geometry::ReadMeshletFile(
	    Core::ReadFile(fixture.output / "models" / "terrain.meshlets"), "models/terrain.meshlets");
	CHECK(meshlets.cookKey == model->CookKey());
	CHECK(meshlets.parts.size() == asset.meshes.size());
}


TEST_CASE("A source's settings file goes over cook.yaml, which goes over the engine's defaults")
{
	const Fixture fixture{"layers"};
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(fixture.Model()->Levels(0).size() == 2);

	fs::remove(fixture.source / "models" / "terrain.gltf.yaml");
	const Cook::CookReport report = fixture.Run();
	CHECK(report.cooked == std::vector<std::string>{"models/terrain.gltf"});
	CHECK(fixture.Model()->Levels(0).size() == 1);
}


TEST_CASE(
    "Settings with a key the cook does not know, or a value out of range, are refused, naming the file")
{
	const Fixture fixture{"bad-settings"};
	WriteText(fixture.source / "models" / "terrain.gltf.yaml", "version: 1\nlod:\n  reduction: 1.5\n");
	Cook::CookReport report = fixture.Run();
	CHECK(report.refusals.size() == 1);
	CHECK(Test::Contains(report.refusals, "models/terrain.gltf.yaml"));
	CHECK(!fs::exists(fixture.output / "models" / "terrain.glb"));

	WriteText(
	    fixture.source / "models" / "terrain.gltf.yaml",
	    "version: 1\nmeshlets:\n  maxTriangles: 512\n");
	report = fixture.Run();
	CHECK(Test::Contains(report.refusals, "maxTriangles of 4 to 256"));
	CHECK(!fs::exists(fixture.output / "models" / "terrain.meshlets"));

	WriteText(fixture.source / "cook.yaml", "version: 1\nlod:\n  maxLevelz: 2\n");
	report = fixture.Run();
	CHECK(report.refusals.size() == 2);
	CHECK(Test::Contains(report.refusals, "cook.yaml"));
	CHECK(Test::Contains(report.refusals, "maxLevelz"));
}


TEST_CASE(
    "An unchanged source is skipped, and a model is cooked again when only its buffer, image or "
    "cook.yaml changes")
{
	const Fixture fixture{"unchanged"};
	REQUIRE(fixture.Run().refusals.empty());
	const std::string key = fixture.Model()->CookKey();

	Cook::CookReport report = fixture.Run();
	CHECK(report.cooked.empty());
	CHECK(report.skipped.size() == 4);

	// The bumps move the positions alone: the .gltf is the same text.
	WriteTerrain(fixture.source / "models", 0.2f);
	report = fixture.Run();
	CHECK(report.cooked == std::vector<std::string>{"models/terrain.gltf"});
	const std::string bufferKey = fixture.Model()->CookKey();
	CHECK(bufferKey != key);

	WritePng(fixture.source / "models" / "textures" / "terrain-color.png", 128);
	report = fixture.Run();
	CHECK(report.cooked == std::vector<std::string>{"models/terrain.gltf"});
	CHECK(fixture.Model()->CookKey() != bufferKey);

	WriteText(
	    fixture.source / "cook.yaml", "version: 1\nlod:\n  maxLevels: 1\ntextures:\n  quality: 1\n");
	report = fixture.Run();
	CHECK(report.cooked == std::vector<std::string>{"models/terrain.gltf", "textures/panel-color.png"});
	CHECK(report.skipped.size() == 2);
}


TEST_CASE("An image under ui/ is the game UI's, and is copied as it is, its name with no map word")
{
	const Fixture fixture{"ui"};
	WritePng(fixture.source / "ui" / "leaf.png", 0);
	CHECK(fixture.Run().refusals.empty());
	CHECK(
	    Core::ReadFile(fixture.output / "ui" / "leaf.png") ==
	    Core::ReadFile(fixture.source / "ui" / "leaf.png"));
	CHECK(!fs::exists(fixture.output / "ui" / "leaf.ktx2"));
}


TEST_CASE("An output deleted or changed since it was cooked, or a record of another cook, cooks again")
{
	const Fixture fixture{"stale"};
	REQUIRE(fixture.Run().refusals.empty());
	const auto model = Core::ReadFile(fixture.output / "models" / "terrain.glb");
	const auto notes = Core::ReadFile(fixture.output / "notes" / "read-me.txt");

	fs::remove(fixture.output / "models" / "terrain.meshlets");
	WriteText(fixture.output / "notes" / "read-me.txt", "Not what the cook wrote.\n");
	Cook::CookReport report = fixture.Run();
	CHECK(report.cooked == std::vector<std::string>{"models/terrain.gltf", "notes/read-me.txt"});
	CHECK(Core::ReadFile(fixture.output / "models" / "terrain.glb") == model);
	CHECK(fs::exists(fixture.output / "models" / "terrain.meshlets"));
	CHECK(Core::ReadFile(fixture.output / "notes" / "read-me.txt") == notes);

	// The program cooking is named by its build ID; one built from other code finds this one's record.
	const std::string record = ReadText(fixture.output / "cook-record.yaml");
	const std::size_t cook = record.find("cook: ");
	REQUIRE(cook != std::string::npos);
	WriteText(
	    fixture.output / "cook-record.yaml",
	    record.substr(0, cook) + "cook: another\n" + record.substr(record.find('\n', cook) + 1));
	report = fixture.Run();
	CHECK(report.cooked.size() == 3);
	CHECK(report.skipped == std::vector<std::string>{"textures/panel-color.png"});
	CHECK(ReadText(fixture.output / "cook-record.yaml") == record);

	report = fixture.Run();
	CHECK(report.cooked.empty());
	CHECK(report.skipped.size() == 4);

	// The code that makes a picture is a part of the cook, named apart: another cooks the images too,
	// and a record with none named, from before there was a name, as much.
	const std::size_t code = record.find("textureCode: ");
	REQUIRE(code != std::string::npos);
	for (const std::string_view line : {"textureCode: another\n", ""})
	{
		WriteText(
		    fixture.output / "cook-record.yaml",
		    record.substr(0, code) + std::string{line} + record.substr(record.find('\n', code) + 1));
		report = fixture.Run();
		CHECK(report.cooked.size() == 4);
		CHECK(report.skipped.empty());
		CHECK(ReadText(fixture.output / "cook-record.yaml") == record);
	}
}


TEST_CASE("An output whose source has gone is deleted, and no other file in the output is touched")
{
	const Fixture fixture{"lost"};
	REQUIRE(fixture.Run().refusals.empty());
	WriteText(fixture.output / "notes" / "mine.txt", "Not the cook's.\n");

	fs::remove(fixture.source / "notes" / "read-me.txt");
	fs::remove(fixture.source / "models" / "terrain.gltf");
	const Cook::CookReport report = fixture.Run();
	CHECK(report.refusals.empty());
	CHECK(
	    report.deleted == std::vector<std::string>{
	                          "models/terrain.glb", "collision/terrain.collision",
	                          "models/terrain.meshlets", "notes/read-me.txt"});
	CHECK(!fs::exists(fixture.output / "notes" / "read-me.txt"));
	CHECK(!fs::exists(fixture.output / "models" / "terrain.glb"));
	CHECK(fs::exists(fixture.output / "notes" / "mine.txt"));

	// With no model to reference them, its buffer and image are sources of their own.
	CHECK(fs::exists(fixture.output / "models" / "terrain.bin"));
	CHECK(fs::exists(fixture.output / "models" / "textures" / "terrain-color.ktx2"));
}


TEST_CASE("The same tree cooks to the same bytes twice")
{
	const Fixture fixture{"twice"};
	REQUIRE(Cook::CookTree(fixture.source, fixture.root / "first").refusals.empty());
	REQUIRE(Cook::CookTree(fixture.source, fixture.root / "second").refusals.empty());
	std::size_t compared = 0;
	for (const auto &entry : fs::recursive_directory_iterator{fixture.root / "first"})
		if (entry.is_regular_file())
		{
			const fs::path relative = entry.path().lexically_relative(fixture.root / "first");
			CHECK_MESSAGE(
			    Core::ReadFile(entry.path()) == Core::ReadFile(fixture.root / "second" / relative),
			    relative.string());
			++compared;
		}
	CHECK(compared == 7);
}


TEST_CASE(
    "A control file is copied as it is, and one the game would refuse is refused, the last good one "
    "kept")
{
	const Fixture fixture{"control"};
	const fs::path source = fixture.source / "animations" / "person.control.yaml";
	const fs::path output = fixture.output / "animations" / "person.control.yaml";
	const std::string good = "version: 1\n"
	                         "layers: [{name: body}]\n"
	                         "rules: [{layer: body, machine: moves}]\n"
	                         "machines: # what follows what\n"
	                         "  - name: moves\n"
	                         "    states: [{name: ground, ways: [{to: ground, after: 1}]}]\n";
	WriteText(source, good);
	CHECK(fixture.Run().refusals.empty());
	CHECK(ReadText(output) == good);

	std::string broken = good;
	broken.replace(broken.find("to: ground"), 10, "to: jump");
	WriteText(source, broken);
	const Cook::CookReport report = fixture.Run();
	REQUIRE(report.refusals.size() == 1);
	CHECK(
	    Test::Contains(
	        report.refusals, "Control file 'animations/person.control.yaml': machine 'moves', state "
	                         "'ground' has a way to "
	                         "'jump', which is no state of its machine"));
	CHECK(ReadText(output) == good);
	WriteText(source, good);
	CHECK(fixture.Run().refusals.empty());
}


TEST_CASE("A source whose name breaks the rule, or a glTF the cook cannot read, is refused, naming it")
{
	const Fixture fixture{"refused"};
	WritePng(fixture.source / "textures" / "Panel_Two.png", 0);
	WriteText(fixture.source / "models" / "broken.gltf", "not a model");
	const Cook::CookReport report = fixture.Run();
	CHECK(report.refusals.size() == 2);
	CHECK(Test::Contains(report.refusals, "textures/Panel_Two.png"));
	CHECK(Test::Contains(report.refusals, "models/broken.gltf"));
	CHECK(!fs::exists(fixture.output / "textures" / "Panel_Two.ktx2"));
	CHECK(fs::exists(fixture.output / "models" / "terrain.glb"));
}


TEST_CASE("A model whose pose driver cannot be solved is refused, naming it, the joint and the poses")
{
	const Fixture fixture{"pose-driver"};
	const std::string mesh = R"("indices":2,"material":0})";
	const std::string nodes = R"("nodes":[{"mesh":0}])";
	EditModel(fixture, nodes, R"("nodes":[{"mesh":0,"name":"elbow"}])");
	EditModel(
	    fixture, mesh + "]",
	    R"("indices":2,"material":0,"targets":[{"POSITION":0}]}],"extras":{"targetNames":["bulge"],)"
	    R"("poseDrivers":[{"joint":"elbow","poses":[{"rotation":[0,0,0,1],"shapes":{}},)"
	    R"({"rotation":[0,1,0,0],"shapes":{"bulge":1}}]}]})");
	const Cook::CookReport report = fixture.Run();
	REQUIRE(report.refusals.size() == 1);
	CHECK(Test::Contains(report.refusals, "models/terrain.gltf"));
	CHECK(
	    Test::Contains(
	        report.refusals, "a pose driver on joint 'elbow', whose poses 0 and 1 are within 1 degree "
	                         "of each other by its "
	                         "swing"));

	// Measured by its twist, the half turn is a pose of its own.
	EditModel(fixture, R"("joint":"elbow",)", R"("joint":"elbow","measure":"twist",)");
	CHECK(fixture.Run().refusals.empty());
	CHECK(fixture.Model()->PoseDrivers(0).size() == 1);
}


TEST_CASE("Two sources with one output are refused, a file a model references being no source")
{
	const Fixture fixture{"clash"};
	const fs::path gltf = fixture.source / "models" / "terrain.gltf";
	std::string text = ReadText(gltf);
	const std::string image = R"({"uri":"textures/terrain-color.png"})";
	text.replace(text.find(image), image.size(), image + R"(,{"uri":"textures/terrain-color.jpg"})");
	WriteText(gltf, text);
	WritePng(fixture.source / "models" / "textures" / "terrain-color.jpg", 32);
	WritePng(fixture.source / "textures" / "panel-color.jpg", 32);
	WriteText(fixture.source / "collision" / "terrain.collision", "not the model's");
	const Cook::CookReport report = fixture.Run();
	CHECK(report.refusals.size() == 3);
	CHECK(Test::Contains(report.refusals, "textures/panel-color.png"));
	CHECK(Test::Contains(report.refusals, "textures/panel-color.jpg"));
	CHECK(Test::Contains(report.refusals, "collision/terrain.collision: it and another source"));
	CHECK(fixture.Model()->Asset().images.size() == 2);
	CHECK(!fs::exists(fixture.output / "models" / "textures" / "terrain-color.ktx2"));
	CHECK_NOTHROW(
	    Physics::ReadCollisionFile(
	        Core::ReadFile(fixture.output / "collision" / "terrain.collision"),
	        "collision/terrain.collision"));
}


TEST_CASE("A link in the source is followed within the tree, and one that leads out of it is refused")
{
	const Fixture fixture{"source-links"};
	fs::create_symlink("read-me.txt", fixture.source / "notes" / "linked.txt");
	WriteText(fixture.root / "outside" / "secret.txt", "Not the cook's.\n");
	fs::create_symlink(
	    fixture.root / "outside" / "secret.txt", fixture.source / "notes" / "secret.txt");
	fs::create_directory_symlink(fixture.root / "outside", fixture.source / "elsewhere");
	const Cook::CookReport report = fixture.Run();
	CHECK(report.refusals.size() == 2);
	CHECK(Test::Contains(report.refusals, "notes/secret.txt: it is a symbolic link"));
	CHECK(Test::Contains(report.refusals, "elsewhere: it is a symbolic link"));
	CHECK(ReadText(fixture.output / "notes" / "linked.txt") == "Not cooked, copied.\n");
	CHECK(!fs::exists(fixture.output / "notes" / "secret.txt"));
	CHECK(!fs::exists(fixture.output / "elsewhere"));
}


TEST_CASE("A model's image linked out of the tree is refused, on its first cook and on a later one")
{
	const Fixture fixture{"image-link"};
	CHECK(fixture.Run().refusals.empty());
	const fs::path image = fixture.source / "models" / "textures" / "terrain-color.png";
	WritePng(fixture.root / "outside" / "terrain-color.png", 99);
	fs::remove(image);
	fs::create_symlink(fixture.root / "outside" / "terrain-color.png", image);
	const Cook::CookReport report = fixture.Run();
	CHECK(
	    Test::Contains(
	        report.refusals,
	        "models/terrain.gltf: it references 'textures/terrain-color.png', which is not"));
	CHECK(Test::Contains(report.refusals, "models/textures/terrain-color.png: it is a symbolic link"));

	const Fixture fresh{"image-link-fresh"};
	fs::remove(fresh.source / "models" / "textures" / "terrain-color.png");
	WritePng(fresh.root / "outside" / "terrain-color.png", 99);
	fs::create_symlink(
	    fresh.root / "outside" / "terrain-color.png",
	    fresh.source / "models" / "textures" / "terrain-color.png");
	CHECK(Test::Contains(fresh.Run().refusals, "models/terrain.gltf: it references"));
	CHECK(!fs::exists(fresh.output / "models" / "terrain.glb"));
}


TEST_CASE("The output root may be a link, and the cook writes and deletes through no link inside it")
{
	const Fixture fixture{"output-links"};
	fs::create_directories(fixture.root / "real-output");
	fs::create_directory_symlink(fixture.root / "real-output", fixture.root / "output-link");
	CHECK(Cook::CookTree(fixture.source, fixture.root / "output-link").refusals.empty());
	CHECK(fs::exists(fixture.root / "real-output" / "models" / "terrain.glb"));

	// The copy's directory moved aside and linked back: the copy is not written through the link.
	const fs::path output = fixture.root / "real-output";
	fs::rename(output / "notes", fixture.root / "aside");
	fs::create_directory_symlink(fixture.root / "aside", output / "notes");
	WriteText(fixture.source / "notes" / "read-me.txt", "Changed.\n");
	Cook::CookReport report = Cook::CookTree(fixture.source, output);
	CHECK(
	    Test::Contains(
	        report.refusals, "notes/read-me.txt: its output notes/read-me.txt would be written"));
	CHECK(ReadText(fixture.root / "aside" / "read-me.txt") == "Not cooked, copied.\n");

	// Nor deleted through it once its source has gone, and the next run tries again.
	fs::remove(fixture.source / "notes" / "read-me.txt");
	for (int run = 0; run < 2; ++run)
	{
		report = Cook::CookTree(fixture.source, output);
		CHECK(
		    Test::Contains(
		        report.refusals, "notes/read-me.txt: not deleted, since notes in the output"));
		CHECK(fs::exists(fixture.root / "aside" / "read-me.txt"));
	}
}


TEST_CASE("A material naming an image the cook encodes names its KTX 2, and one naming none is copied")
{
	const Fixture fixture{"material-textures"};
	WriteText(
	    fixture.source / "materials" / "trims" / "hull.material.yaml",
	    "version: 1\nprogram: mesh\ntextures:\n  - slot: baseColor\n    path: "
	    "textures/panel-color.png\n"
	    "  - slot: emissive\n    path: textures/trims/glow-emissive.ktx2\n");
	const Cook::CookReport report = fixture.Run();
	CHECK(report.refusals.empty());

	const std::string hull = ReadText(fixture.output / "materials" / "trims" / "hull.material.yaml");
	CHECK(hull.find("path: textures/panel-color.ktx2") != std::string::npos);
	CHECK(hull.find(".png") == std::string::npos);
	CHECK(fs::exists(fixture.output / "textures" / "panel-color.ktx2"));
	CHECK(hull.find("path: textures/trims/glow-emissive.ktx2") != std::string::npos);
	CHECK(hull.find("slot: emissive") != std::string::npos);
	CHECK(hull.find("program: mesh") != std::string::npos);
	CHECK(
	    Core::ReadFile(fixture.output / "materials" / "panel.material.yaml") ==
	    Core::ReadFile(fixture.source / "materials" / "panel.material.yaml"));

	// A slot that names a screen names no file, so it stays as it was beside one that is renamed.
	WriteText(
	    fixture.source / "materials" / "display.material.yaml",
	    "version: 1\nprogram: mesh\ntextures:\n  - slot: baseColor\n    path: "
	    "textures/panel-color.png\n  - slot: emissive\n    screen: left\n");
	CHECK(fixture.Run().refusals.empty());
	const Geometry::MaterialDefinition display = Geometry::ReadMaterial(
	    ReadText(fixture.output / "materials" / "display.material.yaml"), "display.material.yaml");
	CHECK(display.textures.at(0).path == "textures/panel-color.ktx2");
	CHECK(display.textures.at(1).screen == "left");

	// An image the model references as well is cooked loose too, for the material to read.
	WriteText(
	    fixture.source / "materials" / "shared.material.yaml",
	    "version: 1\nprogram: mesh\ntextures:\n  - slot: baseColor\n    path: "
	    "models/textures/terrain-color.png\n");
	CHECK(fixture.Run().refusals.empty());
	CHECK(fs::exists(fixture.output / "models" / "textures" / "terrain-color.ktx2"));
}


TEST_CASE("A library material a refused model binds keeps its last cooked file, as the model its GLB")
{
	const Fixture fixture{"library-held"};
	REQUIRE(fixture.Run().refusals.empty());
	const fs::path cooked = fixture.output / "materials" / "panel.material.yaml";
	const std::string before = ReadText(cooked);
	WriteText(
	    fixture.source / "materials" / "panel.material.yaml",
	    "version: 1\nprogram: mesh\nvertexColor: wear\n");
	const Cook::CookReport report = fixture.Run();
	REQUIRE(report.refusals.size() == 1);
	CHECK(Test::Contains(report.refusals, "the colour set 'wear'"));
	CHECK(ReadText(cooked) == before);

	// Once the model takes it again, the material is cooked as it is now.
	WriteText(fixture.source / "materials" / "panel.material.yaml", "version: 1\nprogram: mesh\n");
	CHECK(fixture.Run().refusals.empty());
	CHECK(ReadText(cooked) == "version: 1\nprogram: mesh\n");
}


TEST_CASE("A font keeps its upstream name and is copied, though its directory follows the rule")
{
	const Fixture fixture{"font"};
	WriteText(fixture.source / "fonts" / "Roboto-Medium.ttf", "a font");
	WriteText(fixture.source / "Fonts" / "inter.otf", "a font");
	const Cook::CookReport report = fixture.Run();
	CHECK(report.refusals.size() == 1);
	CHECK(Test::Contains(report.refusals, "Fonts/inter.otf"));
	CHECK(
	    Core::ReadFile(fixture.output / "fonts" / "Roboto-Medium.ttf") ==
	    Core::ReadFile(fixture.source / "fonts" / "Roboto-Medium.ttf"));
}


TEST_CASE("A sequence's camera from Blender is copied, though it is a glTF with no mesh")
{
	const Fixture fixture{"camera"};
	const auto drawn =
	    Core::ReadFile(fs::path{JETTISON_GROUND_ASSETS_DIR} / "cinematics" / "drawn.glb");
	Core::WriteFileDurably(fixture.source / "cinematics" / "drawn.glb", drawn);
	const Cook::CookReport report = fixture.Run();
	CHECK(report.refusals.empty());
	CHECK(Core::ReadFile(fixture.output / "cinematics" / "drawn.glb") == drawn);
	CHECK_FALSE(fs::exists(fixture.output / "collision" / "cinematics" / "drawn.collision"));
}


TEST_CASE(
    "A maker's profile is cooked to shares of a light alike all round, and a bad one refused by its "
    "line")
{
	// Alike over the lower half and nothing over the upper: twice as bright there as one alike all
	// round.
	const std::string head{"IESNA:LM-63-1995\r\n[TEST] none\r\nTILT=NONE\r\n"};
	const auto texel = [](const std::vector<glm::vec4> &image, std::uint32_t across, std::uint32_t down)
	{ return image[down * Cook::kProfileSide + across].x; };
	const auto half = Cook::ReadProfile(
	    head + "1 1000 2.5 2 1 1 2 0 0 0\r\n1 1 10\r\n0, 90\r\n0\r\n100 100\r\n", "half.ies");
	REQUIRE(half.size() == std::size_t{Cook::kProfileSide} * Cook::kProfileSide);
	CHECK(texel(half, 0, 0) == doctest::Approx(2.0).epsilon(0.01));
	CHECK(texel(half, 77, 60) == texel(half, 0, 0));
	CHECK(texel(half, 0, 70) == 0.0f);

	// By a quarter: bright along its width, 0 and 180 degrees, and dark across it.
	const auto quarter = Cook::ReadProfile(
	    head + "1 1000 1 2 3 1 2 0 0 0\n1 1 10\n0 180\n0 45 90\n200 200\n100 100\n0 0\n",
	    "quarter.ies");
	const std::uint32_t turn = Cook::kProfileSide;
	CHECK(texel(quarter, 0, 64) == doctest::Approx(2.0).epsilon(0.01));
	CHECK(texel(quarter, turn / 4, 64) == 0.0f);
	CHECK(texel(quarter, turn / 2, 64) == doctest::Approx(2.0).epsilon(0.01));
	CHECK(texel(quarter, turn * 3 / 8, 64) == doctest::Approx(1.0).epsilon(0.01));
	CHECK(texel(quarter, turn * 5 / 8, 64) == doctest::Approx(1.0).epsilon(0.01));

	const auto refuses = [&](const std::string &text, const char *reason)
	{
		CAPTURE(text);
		CHECK_THROWS_WITH_AS(
		    Cook::ReadProfile(text, "bad.ies"), doctest::Contains(reason), std::runtime_error);
	};
	refuses("IESNA91\n", "bad.ies, line 2: it has no TILT= line");
	refuses("IESNA91\nTILT=INCLUDE\n1\n", "line 2: its lamp is measured tilted");
	refuses(
	    head + "1 1000 1 2 1 2 2 0 0 0\n1 1 10\n0 90\n0\n1 1\n", "line 4: its photometric type is 2");
	refuses(head + "1 1000 1 2 1 1 2 0 0 0\n1 1 10\n0 lots\n", "line 6: 'lots' is no number");
	refuses(
	    head + "1 1000 1 3 1 1 2 0 0 0\n1 1 10\n0 90 80\n0\n1 1 1\n",
	    "line 6: the vertical angles do not rise");
	refuses(head + "1 1000 1 2 1 1 2 0 0 0\n1 1 10\n0 60\n0\n1 1\n", "vertical angles are 0 to 60");
	refuses(
	    head + "1 1000 1 2 2 1 2 0 0 0\n1 1 10\n0 90\n0 30\n1 1 1 1\n",
	    "horizontal angles are 0 to 30");
	refuses(head + "1 1000 1 2 1 1 2 0 0 0\n1 1 10\n0 90\n0\n1\n", "it ends before the candelas");
	refuses(head + "1 1000 1 1e9 1 1 2 0 0 0\n1 1 10\n", "line 4: the number of vertical angles");
	refuses(head + "1 1000 1 2 1 1 2 0 0 0\n1 1 10\n0 90\n0\n0 0\n", "it shines no way");
	refuses(head + "1 1000 1 2 1 1 2 0 0 0\n1 1 10\n0 90\n0\n5 -5\n", "line 8: it shines -5 candelas");
}


TEST_CASE("The watch follows sources edited, added, renamed and deleted, and a buffer edited alone")
{
	const Fixture fixture{"watch"};
	const fs::path notes = fixture.source / "notes";
	const fs::path cooked = fixture.output / "notes";
	const Watching watching{fixture};
	REQUIRE(Eventually([&] { return fs::exists(fixture.output / "cook-record.yaml"); }));
	const std::string key = ModelKey(fixture);
	REQUIRE(!key.empty());

	WriteText(notes / "read-me.txt", "Edited.\n");
	CHECK(Eventually([&] { return ReadText(cooked / "read-me.txt") == "Edited.\n"; }));

	WriteText(notes / "added.txt", "Added.\n");
	CHECK(Eventually([&] { return fs::exists(cooked / "added.txt"); }));

	// An editor's save: written to a temporary name, then renamed over the source.
	WriteText(notes / "read-me.txt.tmp", "Saved.\n");
	fs::rename(notes / "read-me.txt.tmp", notes / "read-me.txt");
	CHECK(Eventually([&] { return ReadText(cooked / "read-me.txt") == "Saved.\n"; }));

	fs::rename(notes / "added.txt", notes / "renamed.txt");
	CHECK(Eventually(
	    [&] { return fs::exists(cooked / "renamed.txt") && !fs::exists(cooked / "added.txt"); }));

	fs::remove(notes / "renamed.txt");
	CHECK(Eventually([&] { return !fs::exists(cooked / "renamed.txt"); }));

	// A new directory is watched: a file written into it later is cooked too.
	fs::create_directories(fixture.source / "more");
	WriteText(fixture.source / "more" / "later.txt", "Later.\n");
	CHECK(Eventually([&] { return fs::exists(fixture.output / "more" / "later.txt"); }));

	// The buffer alone: the .gltf is not written.
	WriteTerrain(fixture.root / "staging", 0.3f);
	fs::copy_file(
	    fixture.root / "staging" / "terrain.bin", fixture.source / "models" / "terrain.bin",
	    fs::copy_options::overwrite_existing);
	CHECK(Eventually([&] { return ModelKey(fixture) != key; }));
}


TEST_CASE("The watch reports a source it refuses, keeps its outputs and goes on")
{
	const Fixture fixture{"watch-refused"};
	const Watching watching{fixture};
	REQUIRE(Eventually([&] { return fs::exists(fixture.output / "cook-record.yaml"); }));
	const std::string key = ModelKey(fixture);
	REQUIRE(!key.empty());

	// Half written, as an exporter leaves it mid-save, with another source changed beside it so the
	// cook that took it is known to be done.
	WriteText(fixture.source / "models" / "terrain.gltf", "{\"asset\":");
	WriteText(fixture.source / "notes" / "read-me.txt", "Edited.\n");
	REQUIRE(
	    Eventually([&] { return ReadText(fixture.output / "notes" / "read-me.txt") == "Edited.\n"; }));
	CHECK(ModelKey(fixture) == key);
	CHECK(fs::exists(fixture.output / "collision" / "terrain.collision"));

	WriteTerrain(fixture.source / "models", 0.3f);
	CHECK(Eventually([&] { return !ModelKey(fixture).empty() && ModelKey(fixture) != key; }));
}


TEST_CASE(
    "An output inside the source, or holding it, is refused naming both, before anything is cooked")
{
	const Fixture fixture{"overlap"};
	const std::atomic<bool> stop{true};
	for (const fs::path &output :
	     {fixture.source, fixture.source / "cooked", fixture.source / "models" / "", fixture.root})
	{
		CAPTURE(output);
		const std::string source = fs::weakly_canonical(fixture.source).string();
		std::string cooked = fs::weakly_canonical(output).string();
		if (cooked.ends_with('/'))
			cooked.pop_back();
		CHECK_THROWS_WITH_AS(
		    Cook::CookTree(fixture.source, output), doctest::Contains(cooked), std::runtime_error);
		CHECK_THROWS_WITH_AS(
		    Cook::CookTree(fixture.source, output), doctest::Contains(source), std::runtime_error);
		CHECK_THROWS_WITH_AS(
		    Cook::WatchTree(fixture.source, output, stop), doctest::Contains(source),
		    std::runtime_error);
		CHECK(!fs::exists(output / "cook-record.yaml"));
	}
	CHECK(!fs::exists(fixture.source / "cooked"));

	// Beside it, with a name that starts as the source's does, is no overlap.
	CHECK(Cook::CookTree(fixture.source, fixture.root / "source-cooked").refusals.empty());
}


TEST_CASE("A model's image whose sides are not multiples of 4 is refused, naming the model and image")
{
	const Fixture fixture{"image-sides"};
	WritePng(fixture.source / "models" / "textures" / "terrain-color.png", 0, 6);
	WritePng(fixture.source / "textures" / "odd-color.png", 0, 6);
	const Cook::CookReport report = fixture.Run();
	CHECK(report.refusals.size() == 1);
	CHECK(Test::Contains(report.refusals, "models/terrain.gltf image 0: it is 6 by 6"));
	CHECK(!fs::exists(fixture.output / "models" / "terrain.glb"));

	// A loose image is no model's, so KHR_texture_basisu's rule is not its.
	CHECK(IsKtx2(Core::ReadFile(fixture.output / "textures" / "odd-color.ktx2")));
}


// The terrain's material as the fixture writes it (WriteTerrain), for a test to edit.
constexpr const char kPanelPbr[] =
    R"("pbrMetallicRoughness":{"baseColorTexture":{"index":0},"metallicFactor":0,)"
    R"("roughnessFactor":0.6})";


TEST_CASE("A data image's colour primaries are unspecified, in a model and loose, and colour's BT.709")
{
	const Fixture fixture{"primaries"};
	WritePng(fixture.source / "textures" / "panel-normal.png", 64);
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(Primaries(Core::ReadFile(fixture.output / "textures" / "panel-color.ktx2")) == 1);
	CHECK(Primaries(Core::ReadFile(fixture.output / "textures" / "panel-normal.ktx2")) == 0);
	CHECK(Primaries(ModelImage(fixture)) == 1);

	EditModel(fixture, kPanelPbr, R"("normalTexture":{"index":0})");
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(Primaries(ModelImage(fixture)) == 0);
}


namespace
{
// Leaves words that differ, or that are all nought, on the stack below the caller's, for a call that
// reads there what it has not written.
[[gnu::noinline]] void LeaveOnTheStack(std::uint32_t step)
{
	std::array<volatile std::uint32_t, 65536> words;
	for (std::uint32_t index = 0; index < words.size(); ++index)
		words[index] = index * step;
}
} // namespace


// The ktx-uastc-rdo-hash patch (docs/faults-of-others.md): the pass that looks for blocks alike read
// four bytes of each key that nothing had written, and so missed some it held.
TEST_CASE("An image is encoded to the same bytes whatever was on the stack before")
{
	constexpr int kSide = 64;
	std::vector<unsigned char> pixels(std::size_t{kSide} * kSide * 3);
	std::uint32_t state = 1;
	for (std::size_t index = 0; index < pixels.size(); ++index)
	{
		state = state * 1664525U + 1013904223U;
		const int gradient = static_cast<int>((index / 3) % kSide) * 247 / kSide;
		pixels[index] = static_cast<unsigned char>(gradient + static_cast<int>(state >> 29));
	}
	const std::vector<unsigned char> png = PngBytes(pixels, kSide);
	const auto encode = [&png](std::uint32_t step)
	{
		LeaveOnTheStack(step);
		return Cook::EncodeTexture(
		    std::as_bytes(std::span{png}), "same-color.png", Cook::ColourSpace::Srgb, {});
	};
	CHECK(encode(0) == encode(2654435761U));
}


// The ktx-short-header-leak patch (docs/faults-of-others.md), seen in the sanitised tree: libktx left
// behind the stream of a file it could read no header from.
TEST_CASE("A model's KTX 2 image cut short of its header is refused, naming it")
{
	constexpr std::array<unsigned char, 12> kIdentifier{0xab, 'K',  'T',  'X',  ' ',  '2',
	                                                    '0',  0xbb, '\r', '\n', 0x1a, '\n'};
	CHECK_THROWS_WITH_AS(
	    Cook::CheckModelImage(
	        std::as_bytes(std::span{kIdentifier}), "cut.ktx2", Cook::ColourSpace::Srgb),
	    "cut.ktx2: it is not a KTX 2 file libktx reads", std::runtime_error);
}


TEST_CASE("Each texture setting changes the encoded file as it says")
{
	// A gradient under light noise: pure noise or a plain gradient leaves RDO nothing to trade.
	constexpr int kSide = 16;
	constexpr int kNoise = 8;
	std::vector<unsigned char> pixels(std::size_t{kSide} * kSide * 3);
	std::uint32_t state = 1;
	for (std::size_t index = 0; index < pixels.size(); ++index)
	{
		state = state * 1664525U + 1013904223U;
		const int gradient = static_cast<int>((index / 3) % kSide) * 255 / kSide;
		const int noise = static_cast<int>(state >> 24) % kNoise - kNoise / 2;
		pixels[index] = static_cast<unsigned char>(std::clamp(gradient + noise, 0, 255));
	}
	const std::vector<unsigned char> png = PngBytes(pixels, kSide);
	const std::span<const std::byte> image = std::as_bytes(std::span{png});
	const auto encode = [&](const Cook::TextureSettings &settings)
	{ return Cook::EncodeTexture(image, "settings-color.png", Cook::ColourSpace::Srgb, settings); };
	const Cook::TextureSettings defaults;
	const std::vector<std::byte> cooked = encode(defaults);

	Cook::TextureSettings fastest = defaults;
	fastest.zstdLevel = 1;
	Cook::TextureSettings smallest = defaults;
	smallest.zstdLevel = Cook::TextureSettings::kMaxZstdLevel;
	CHECK(encode(smallest).size() <= encode(fastest).size());

	Cook::TextureSettings noRdo = defaults;
	noRdo.rdo = false;
	CHECK(encode(noRdo) != cooked);

	Cook::TextureSettings oneLevel = defaults;
	oneLevel.mipmaps = false;
	CHECK(Levels(cooked) == 5);
	CHECK(Levels(encode(oneLevel)) == 1);

	Cook::TextureSettings best = defaults;
	best.quality = Cook::TextureSettings::kMaxQuality;
	CHECK(encode(best) != cooked);
}


TEST_CASE("A cut-out's levels each cover as much as the first where its cutoff is given")
{
	// Leaves of two texels each way over an eighth of it, whose mean passes nowhere two levels down.
	constexpr int kSide = 64;
	std::vector<unsigned char> pixels(std::size_t{kSide} * kSide * 4, 255);
	for (std::size_t texel = 0; texel < pixels.size() / 4; ++texel)
	{
		const std::size_t x = texel % kSide / 2;
		const std::size_t y = texel / kSide / 2;
		pixels[(texel * 4) + 3] = (x + (y * 3)) % 8 == 0 ? 255 : 0;
	}
	const std::vector<unsigned char> png = PngBytes(pixels, kSide, 4);
	const auto covered = [&](float cutoff)
	{
		Cook::TextureSettings settings;
		settings.cutoff = cutoff;
		std::vector<double> shares;
		for (const Geometry::AlphaLevel &level : Cook::AlphaLevels(
		         Cook::EncodeTexture(
		             std::as_bytes(std::span{png}), "leaves-color.png", Cook::ColourSpace::Srgb,
		             settings),
		         "leaves-color.png"))
			shares.push_back(
			    static_cast<double>(std::ranges::count_if(
			        level.alpha, [](std::uint8_t alpha) { return alpha >= 128; })) /
			    static_cast<double>(level.alpha.size()));
		return shares;
	};
	const std::vector<double> thinned = covered(0.0f);
	const std::vector<double> kept = covered(0.5f);
	REQUIRE(kept.size() == 7);
	CHECK(kept[0] == doctest::Approx(0.125));
	CHECK(thinned[2] == 0.0);
	CHECK(kept[1] == doctest::Approx(0.125));
	CHECK(kept[2] >= 0.1);
}


TEST_CASE("A model's KTX 2 image is kept only as KHR_texture_basisu allows, and refused naming it")
{
	const Fixture fixture{"model-ktx2"};
	const fs::path image = fixture.source / "models" / "textures" / "given-color.ktx2";
	EditModel(fixture, "textures/terrain-color.png", "textures/given-color.ktx2");

	// The cook's own UASTC, its primaries BT.709, kept as it is for a base colour.
	const auto uastc = Cook::EncodeTexture(
	    Core::ReadFile(fixture.source / "models" / "textures" / "terrain-color.png"),
	    "given-color.ktx2", Cook::ColourSpace::Srgb, {});
	Write(image, uastc.data(), uastc.size());
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(ModelImage(fixture) == uastc);

	// As a normal map, data, whose primaries the extension needs unspecified.
	const std::string baseColour = kPanelPbr;
	const std::string normal = R"("normalTexture":{"index":0})";
	EditModel(fixture, baseColour, normal);
	CHECK(
	    Test::Contains(
	        fixture.Run().refusals,
	        "models/terrain.gltf image 0: KHR_texture_basisu needs a data image in a model to have its "
	        "colour primaries unspecified"));

	// Plain RGBA8, uncompressed (tile.gltf's plain.ktx2), which was kept and named as Basis Universal.
	EditModel(fixture, normal, baseColour);
	ktxTextureCreateInfo info{};
	info.vkFormat = 37;
	info.baseWidth = 4;
	info.baseHeight = 4;
	info.baseDepth = 1;
	info.numDimensions = 2;
	info.numLevels = 1;
	info.numLayers = 1;
	info.numFaces = 1;
	ktxTexture2 *pTexture = nullptr;
	REQUIRE(ktxTexture2_Create(&info, KTX_TEXTURE_CREATE_ALLOC_STORAGE, &pTexture) == KTX_SUCCESS);
	std::vector<ktx_uint8_t> pixels(std::size_t{4} * 4 * 4, 0x80);
	REQUIRE(
	    ktxTexture_SetImageFromMemory(ktxTexture(pTexture), 0, 0, 0, pixels.data(), pixels.size()) ==
	    KTX_SUCCESS);
	ktx_uint8_t *pBytes = nullptr;
	ktx_size_t size = 0;
	REQUIRE(ktxTexture_WriteToMemory(ktxTexture(pTexture), &pBytes, &size) == KTX_SUCCESS);
	ktxTexture2_Destroy(pTexture);
	const std::unique_ptr<ktx_uint8_t, decltype(&std::free)> pOwned{pBytes, &std::free};
	Write(image, pOwned.get(), size);
	CHECK(
	    Test::Contains(
	        fixture.Run().refusals,
	        "models/terrain.gltf image 0: KHR_texture_basisu needs an image in a model to be Basis "
	        "Universal"));
}


TEST_CASE("A name with a leading dot is hidden, at any depth, and the source itself is not")
{
	CHECK(Cook::IsHidden(".swap"));
	CHECK(Cook::IsHidden("models/.data/terrain.bin"));
	CHECK_FALSE(Cook::IsHidden("models/terrain.bin"));

	// What a watch reports for a change it lost, relative to the source.
	CHECK_FALSE(Cook::IsHidden(fs::path{"/tree/source"}.lexically_relative("/tree/source")));
}


TEST_CASE("A model's reference with a hidden part is refused, naming it, as the watch would miss it")
{
	const Fixture fixture{"hidden-reference"};
	fs::create_directories(fixture.source / "models" / ".data");
	fs::rename(
	    fixture.source / "models" / "terrain.bin", fixture.source / "models" / ".data" / "terrain.bin");
	EditModel(fixture, R"("uri":"terrain.bin")", R"("uri":".data/terrain.bin")");
	const Cook::CookReport report = fixture.Run();
	CHECK(report.refusals.size() == 1);
	CHECK(
	    Test::Contains(
	        report.refusals,
	        "models/terrain.gltf: it references '.data/terrain.bin', which is hidden"));
	CHECK(!fs::exists(fixture.output / "models" / "terrain.glb"));
}


TEST_CASE("The watch cooks within a bound while a file changes without end, hidden or not")
{
	for (const char *churned : {".swap", "notes/churn.txt"})
	{
		CAPTURE(churned);
		const Fixture fixture{"watch-churn"};
		const Watching watching{fixture};
		REQUIRE(Eventually([&] { return fs::exists(fixture.output / "cook-record.yaml"); }));

		// Written every 50 ms, inside the settle, until the edit beside it is cooked.
		std::jthread churn{[&](const std::stop_token &stop)
		                   {
			                   for (int count = 0; !stop.stop_requested(); ++count)
			                   {
				                   WriteText(fixture.source / churned, std::to_string(count));
				                   std::this_thread::sleep_for(std::chrono::milliseconds{50});
			                   }
		                   }};
		std::this_thread::sleep_for(std::chrono::milliseconds{300});
		WriteText(fixture.source / "notes" / "read-me.txt", "Edited.\n");
		CHECK(Eventually(
		    [&] { return ReadText(fixture.output / "notes" / "read-me.txt") == "Edited.\n"; }));
	}
}


TEST_CASE("uvSets names a model's texture coordinate sets by role, in their order, in its GLB")
{
	const Fixture fixture{"uv-sets"};
	EditModel(fixture, R"("TEXCOORD_0":1)", R"("TEXCOORD_0":1,"TEXCOORD_1":1)");
	WriteText(
	    fixture.source / "models" / "terrain.gltf.yaml",
	    "version: 1\nlod:\n  maxLevels: 2\nuvSets: [unique, trim]\n");
	REQUIRE(fixture.Run().refusals.empty());
	const auto model = fixture.Model();
	const auto &sets = model->Sets(0);
	REQUIRE(sets.texCoords.size() == 2);
	CHECK(sets.texCoords[0].role == "unique");
	CHECK(sets.texCoords[1].role == "trim");
	CHECK(sets.colors.empty());

	// A single set named by none is the default role's.
	EditModel(fixture, R"(,"TEXCOORD_1":1)", "");
	WriteText(fixture.source / "models" / "terrain.gltf.yaml", "version: 1\n");
	REQUIRE(fixture.Run().refusals.empty());
	REQUIRE(fixture.Model()->Sets(0).texCoords.size() == 1);
	CHECK(fixture.Model()->Sets(0).texCoords[0].role == Geometry::kDefaultTexCoordRole);
}


TEST_CASE(
    "A mesh with more than one set and no uvSets, with more than eight, or a material reading a set "
    "its mesh lacks, is refused, naming the model and its settings")
{
	const Fixture fixture{"uv-sets-refused"};
	const auto refusal = [&]
	{
		const Cook::CookReport report = fixture.Run();
		REQUIRE(report.refusals.size() == 1);
		CHECK(Test::Contains(report.refusals, "models/terrain.gltf"));
		CHECK(Test::Contains(report.refusals, "models/terrain.gltf.yaml"));
		return report.refusals.front();
	};

	EditModel(fixture, R"("TEXCOORD_0":1)", R"("TEXCOORD_0":1,"TEXCOORD_1":1)");
	std::string refused = refusal();
	CHECK(refused.find("2 texture coordinate sets") != std::string::npos);
	CHECK(refused.find("uvSets") != std::string::npos);

	std::string nine = R"("TEXCOORD_0":1)";
	for (int set = 1; set < 9; ++set)
		nine += std::format(R"(,"TEXCOORD_{}":1)", set);
	EditModel(fixture, R"("TEXCOORD_0":1,"TEXCOORD_1":1)", nine);
	refused = refusal();
	CHECK(refused.find("9 texture coordinate sets, more than the 8") != std::string::npos);

	EditModel(fixture, nine, R"("TEXCOORD_0":1)");
	EditModel(
	    fixture, R"("baseColorTexture":{"index":0})", R"("baseColorTexture":{"index":0,"texCoord":1})");
	refused = refusal();
	CHECK(
	    refused.find("reads texture coordinate set 1 for its base colour texture") !=
	    std::string::npos);

	// The settings' own: a role named twice, or more than eight.
	EditModel(fixture, R"("texCoord":1)", R"("texCoord":0)");
	WriteText(
	    fixture.source / "models" / "terrain.gltf.yaml", "version: 1\nuvSets: [unique, unique]\n");
	CHECK(refusal().find("uvSets names the role 'unique' twice") != std::string::npos);
	WriteText(
	    fixture.source / "models" / "terrain.gltf.yaml",
	    "version: 1\ncolorSets: [a, b, c, d, e, f, g, h, i]\n");
	CHECK(refusal().find("colorSets names more than the 8 sets") != std::string::npos);
}


TEST_CASE("A model's material binds the library material of its name, whose path its GLB carries")
{
	const Fixture fixture{"library"};
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(fixture.Model()->LibraryMaterial(0) == "materials/panel.material.yaml");
	const std::string key = ModelKey(fixture);

	// Found below materials/, by its file's name alone; a file of that name elsewhere is not the
	// library's.
	fs::remove(fixture.source / "materials" / "panel.material.yaml");
	WriteText(
	    fixture.source / "materials" / "trims" / "panel.material.yaml", "version: 1\nprogram: mesh\n");
	WriteText(fixture.source / "notes" / "panel.material.yaml", "version: 1\nprogram: mesh\n");
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(fixture.Model()->LibraryMaterial(0) == "materials/trims/panel.material.yaml");
	CHECK(ModelKey(fixture) != key);

	// Its file edited cooks the model again.
	const std::string moved = ModelKey(fixture);
	WriteText(
	    fixture.source / "materials" / "trims" / "panel.material.yaml",
	    "version: 1\nprogram: mesh\n# Edited.\n");
	CHECK(
	    fixture.Run().cooked ==
	    std::vector<std::string>{"models/terrain.gltf", "materials/trims/panel.material.yaml"});
	CHECK(ModelKey(fixture) != moved);
}


TEST_CASE(
    "A model a material cuts out has an opacity file, made again with its material or its texture")
{
	const Fixture fixture{"opacity"};
	const fs::path opacity = fixture.output / "models" / "terrain.opacity";
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(!fs::exists(opacity));

	const fs::path material = fixture.source / "materials" / "panel.material.yaml";
	const auto cutAt = [&](std::string_view cutoff)
	{
		WriteText(
		    material,
		    "version: 1\nprogram: mesh\nparameters:\n  - {name: alphaTest, value: [" +
		        std::string{cutoff} +
		        ", 0, 0, 0]}\ntextures:\n  - {slot: baseColor, path: textures/panel-color.png}\n");
	};
	const auto read = [&]
	{ return Geometry::ReadOpacityFile(Core::ReadFile(opacity), "terrain.opacity"); };
	const auto states = [](const Geometry::OpacityPart &part, std::int32_t state)
	{ return std::ranges::count(part.indices, ~state); };
	cutAt("0.5");
	REQUIRE(fixture.Run().refusals.empty());
	Geometry::OpacityFile file = read();
	CHECK(file.cookKey == ModelKey(fixture));

	// Each of its two levels.
	REQUIRE(file.parts.size() == 2);
	const auto triangles = static_cast<std::ptrdiff_t>(file.parts[0].indices.size());
	REQUIRE(triangles > 0);

	// An image with no alpha is there throughout, and one of none is not anywhere.
	CHECK(states(file.parts[0], 1) == triangles);
	CHECK(fixture.Run().cooked.empty());
	WriteAlphaPng(fixture.source / "textures" / "panel-color.png", 0);
	CHECK(
	    fixture.Run().cooked ==
	    std::vector<std::string>{"textures/panel-color.png", "models/terrain.opacity"});
	CHECK(states(read().parts.at(0), 0) == triangles);

	// Its material's own values, by which the renderer knows a bake for it.
	const std::uint64_t cutOut = read().parts.at(0).cutOut;
	cutAt("0.25");
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(read().parts.at(0).cutOut != cutOut);
	CHECK(read().cookKey == ModelKey(fixture));

	// One lost is made again, and one with nothing left to cut out goes.
	fs::remove(opacity);
	CHECK(fixture.Run().cooked == std::vector<std::string>{"models/terrain.opacity"});
	WriteText(material, "version: 1\nprogram: mesh\n");
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(!fs::exists(opacity));
}


TEST_CASE("A model whose library material is skin that lets light through has its thickness baked")
{
	const Fixture fixture{"thickness"};
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(fixture.Model()->Sets(0).colors.empty());

	// Skin that scatters: one colour set more, the thickness's (J105).
	const fs::path material = fixture.source / "materials" / "panel.material.yaml";
	WriteText(
	    material, "version: 1\nprogram: mesh\nparameters:\n  - name: skin\n    value: [0.002, 0.0004, "
	              "0.0002, 1]\n");
	REQUIRE(fixture.Run().refusals.empty());
	REQUIRE(fixture.Model()->Sets(0).colors.size() == 1);
	CHECK(fixture.Model()->Sets(0).colors[0] == Geometry::kThicknessRole);

	// Skin that scatters nothing bakes none.
	WriteText(
	    material, "version: 1\nprogram: mesh\nparameters:\n  - name: skin\n    value: [0.002, 0.0004, "
	              "0.0002, 0]\n");
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(fixture.Model()->Sets(0).colors.empty());
}


TEST_CASE(
    "A material whose name the library has no file for, or two, is refused, naming the model and name")
{
	const Fixture fixture{"library-refused"};
	EditModel(fixture, R"("name":"panel")", R"("name":"hull")");
	Cook::CookReport report = fixture.Run();
	REQUIRE(report.refusals.size() == 1);
	CHECK(
	    Test::Contains(
	        report.refusals,
	        "models/terrain.gltf: material 'hull' has no library material: no hull.material.yaml under "
	        "materials/"));
	CHECK(!fs::exists(fixture.output / "models" / "terrain.glb"));

	// Found twice, in two directories of the library; and, once one goes, cooked.
	WriteText(fixture.source / "materials" / "hull.material.yaml", "version: 1\nprogram: mesh\n");
	WriteText(
	    fixture.source / "materials" / "ships" / "hull.material.yaml", "version: 1\nprogram: mesh\n");
	report = fixture.Run();
	REQUIRE(report.refusals.size() == 1);
	CHECK(
	    Test::Contains(
	        report.refusals,
	        "models/terrain.gltf: material 'hull' is found more than once in the library: "
	        "materials/hull.material.yaml, materials/ships/hull.material.yaml"));
	fs::remove(fixture.source / "materials" / "ships" / "hull.material.yaml");
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(fixture.Model()->LibraryMaterial(0) == "materials/hull.material.yaml");

	// A material with no name binds none.
	EditModel(fixture, R"("name":"hull",)", "");
	CHECK(Test::Contains(fixture.Run().refusals, "models/terrain.gltf: material 0 has no name"));
}


TEST_CASE(
    "A library material reading a role its primitive's mesh lacks is refused, naming the model, the "
    "material file and the role")
{
	const Fixture fixture{"library-roles"};
	const fs::path material = fixture.source / "materials" / "panel.material.yaml";
	const auto refusal = [&]
	{
		const Cook::CookReport report = fixture.Run();
		REQUIRE(report.refusals.size() == 1);
		CHECK(Test::Contains(report.refusals, "models/terrain.gltf"));
		CHECK(Test::Contains(report.refusals, "materials/panel.material.yaml"));
		return report.refusals.front();
	};
	WriteText(
	    material, "version: 1\nprogram: mesh\ntextures:\n  - slot: baseColor\n    path: a.ktx2\n"
	              "    uv: trim\n");
	CHECK(
	    refusal().find("the texture coordinate set 'trim', which mesh '' primitive 0 lacks") !=
	    std::string::npos);
	WriteText(material, "version: 1\nprogram: mesh\nvertexColor: wear\n");
	CHECK(refusal().find("the colour set 'wear'") != std::string::npos);

	// The mesh naming the role, the material binds; the default roles it lacks are read as nothing.
	EditModel(fixture, R"("TEXCOORD_0":1)", R"("TEXCOORD_0":1,"TEXCOORD_1":1)");
	WriteText(fixture.source / "models" / "terrain.gltf.yaml", "version: 1\nuvSets: [unique, trim]\n");
	WriteText(
	    material, "version: 1\nprogram: mesh\ntextures:\n  - slot: baseColor\n    path: a.ktx2\n"
	              "    uv: trim\n");
	CHECK(fixture.Run().refusals.empty());
	WriteText(
	    material, "version: 1\nprogram: mesh\ntextures:\n  - slot: baseColor\n    path: a.ktx2\n");
	CHECK(fixture.Run().refusals.empty());

	// Fields of the wrong type are refused, as the material cache refuses them
	// (Geometry::ReadMaterial), not read as absent.
	WriteText(material, "version: 1\nprogram: mesh\ntextures: broken\n");
	CHECK(refusal().find("textures: expected a sequence") != std::string::npos);
	WriteText(material, "version: 1\nprogram: mesh\nvertexColor: [wear]\n");
	CHECK(refusal().find("vertexColor: expected a string") != std::string::npos);
	WriteText(
	    material, "version: 1\nprogram: mesh\ntextures:\n  - slot: baseColor\n    path: a.ktx2\n"
	              "    uv: {set: trim}\n");
	CHECK(refusal().find("uv: expected a string") != std::string::npos);

	// A file that does not read is refused, naming it.
	WriteText(material, "textures: [");
	CHECK(
	    refusal().find("binds materials/panel.material.yaml, which does not read") !=
	    std::string::npos);
}


TEST_CASE("A loose image's map word sets its colour space, and one whose name has none is refused")
{
	const Fixture fixture{"map-words"};
	WritePng(fixture.source / "textures" / "panel.png", 0);
	WritePng(fixture.source / "textures" / "panel-detail-color.png", 0);
	WritePng(fixture.source / "textures" / "panel-mask-b.png", 0);
	const Cook::CookReport report = fixture.Run();
	CHECK(report.refusals.size() == 1);
	CHECK(Test::Contains(report.refusals, "textures/panel.png: its name ends in no map word"));
	CHECK(!fs::exists(fixture.output / "textures" / "panel.ktx2"));
	CHECK(Primaries(Core::ReadFile(fixture.output / "textures" / "panel-detail-color.ktx2")) == 0);
	CHECK(Primaries(Core::ReadFile(fixture.output / "textures" / "panel-mask-b.ktx2")) == 0);
	CHECK(Primaries(Core::ReadFile(fixture.output / "textures" / "panel-color.ktx2")) == 1);
}


TEST_CASE("A 16-bit data image is rounded to the 8 bits it is encoded in, not truncated")
{
	const Fixture fixture{"wide"};

	// 0x10F0 is 16.88 in 8 bits: rounded, 17, where stb_image's 8-bit read truncates it to 16.
	WritePng16(fixture.source / "textures" / "plate-height.png", 0x10F0, 4);
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(FirstRed(Core::ReadFile(fixture.output / "textures" / "plate-height.ktx2")) == 17);
}


TEST_CASE("A model that uses a material extension the library does not take is refused, naming it")
{
	const Fixture fixture{"material-extensions"};
	EditModel(
	    fixture, R"({"asset":{"version":"2.0"},)",
	    R"({"asset":{"version":"2.0"},"extensionsUsed":["KHR_materials_iridescence"],)");
	const Cook::CookReport report = fixture.Run();
	CHECK(
	    Test::Contains(
	        report.refusals,
	        "models/terrain.gltf: it uses the material extension KHR_materials_iridescence"));
	CHECK(!fs::exists(fixture.output / "models" / "terrain.glb"));
}


namespace
{
// The terrain's material with its normal map and every material extension a library material takes
// (J74b), a texture each: the images in files of the model's own, named for the map words that set
// their colour space. Image 1 is a normal map, 2 holds data, 3 to 5 colour.
void UseEveryExtension(const Fixture &fixture)
{
	for (const char *name :
	     {"trim-normal", "trim-mask", "trim-specular-color", "trim-sheen-color",
	      "trim-diffuse-transmission-color"})
		WritePng(fixture.source / "models" / "textures" / (std::string{name} + ".png"), 0);
	EditModel(
	    fixture, R"("images":[{"uri":"textures/terrain-color.png"}],"textures":[{"source":0}],)",
	    R"("images":[{"uri":"textures/terrain-color.png"},{"uri":"textures/trim-normal.png"},)"
	    R"({"uri":"textures/trim-mask.png"},{"uri":"textures/trim-specular-color.png"},)"
	    R"({"uri":"textures/trim-sheen-color.png"},)"
	    R"({"uri":"textures/trim-diffuse-transmission-color.png"}],)"
	    R"("textures":[{"source":0},{"source":1},{"source":2},{"source":3},{"source":4},{"source":5}],)");
	EditModel(
	    fixture, R"({"asset":{"version":"2.0"},)",
	    R"({"asset":{"version":"2.0"},"extensionsUsed":["KHR_materials_emissive_strength",)"
	    R"("KHR_materials_ior","KHR_materials_specular","KHR_materials_clearcoat",)"
	    R"("KHR_materials_sheen","KHR_materials_anisotropy","KHR_materials_transmission",)"
	    R"("KHR_materials_volume","KHR_materials_diffuse_transmission"],)");
	EditModel(
	    fixture, R"("roughnessFactor":0.6})",
	    R"("roughnessFactor":0.6},)"
	    R"("normalTexture":{"index":1,"scale":0.5},"extensions":{)"
	    R"("KHR_materials_emissive_strength":{"emissiveStrength":3},)"
	    R"("KHR_materials_ior":{"ior":1.25},)"
	    R"("KHR_materials_specular":{"specularFactor":0.5,"specularTexture":{"index":2},)"
	    R"("specularColorFactor":[0.25,0.5,0.75],"specularColorTexture":{"index":3}},)"
	    R"("KHR_materials_clearcoat":{"clearcoatFactor":0.75,"clearcoatTexture":{"index":2},)"
	    R"("clearcoatRoughnessFactor":0.25,"clearcoatRoughnessTexture":{"index":2},)"
	    R"("clearcoatNormalTexture":{"index":1,"scale":0.125}},)"
	    R"("KHR_materials_sheen":{"sheenColorFactor":[0.125,0.25,0.5],)"
	    R"("sheenColorTexture":{"index":4},"sheenRoughnessFactor":0.625,)"
	    R"("sheenRoughnessTexture":{"index":2}},)"
	    R"("KHR_materials_anisotropy":{"anisotropyStrength":0.75,"anisotropyRotation":1.5,)"
	    R"("anisotropyTexture":{"index":2}},)"
	    R"("KHR_materials_transmission":{"transmissionFactor":0.875,"transmissionTexture":{"index":2}},)"
	    R"("KHR_materials_volume":{"thicknessFactor":2,"thicknessTexture":{"index":2},)"
	    R"("attenuationDistance":4,"attenuationColor":[0.5,0.25,1]},)"
	    R"("KHR_materials_diffuse_transmission":{"diffuseTransmissionFactor":0.375,)"
	    R"("diffuseTransmissionTexture":{"index":2},)"
	    R"("diffuseTransmissionColorFactor":[0.875,0.75,0.5],)"
	    R"("diffuseTransmissionColorTexture":{"index":5}}})");
}


// A cooked library material's parameters by name, and its textures' paths by slot.
struct CookedLibrary
{
	explicit CookedLibrary(const fs::path &path)
	{
		const YAML::Node node = YAML::LoadFile(path.string());
		for (const YAML::Node &parameter : node["parameters"])
			parameters[parameter["name"].as<std::string>()] =
			    parameter["value"].as<std::vector<float>>();
		for (const YAML::Node &texture : node["textures"])
		{
			paths[texture["slot"].as<std::string>()] = texture["path"].as<std::string>();
			roles[texture["slot"].as<std::string>()] =
			    texture["uv"] ? texture["uv"].as<std::string>() : std::string{};
		}
	}

	std::map<std::string, std::vector<float>> parameters;
	std::map<std::string, std::string> paths;
	std::map<std::string, std::string> roles;
};
} // namespace


TEST_CASE(
    "A glTF material's normal map and material extensions are read into its library material, with "
    "their textures")
{
	const Fixture fixture{"principled"};
	WriteText(fixture.source / "materials" / "panel.material.yaml", "version: 1\nprogram: mesh\n");
	UseEveryExtension(fixture);
	REQUIRE(fixture.Run().refusals.empty());

	// The GLB binds the library material the cook made beside it, and every value is the glTF's.
	const std::string derived = "models/terrain--panel.material.yaml";
	CHECK(fixture.Model()->LibraryMaterial(0) == derived);
	const CookedLibrary library{fixture.output / derived};
	using Values = std::vector<float>;
	CHECK(library.parameters.size() == 13);
	CHECK(library.parameters.at("normalScale") == Values{0.5f, 0, 0, 0});
	CHECK(library.parameters.at("emissiveStrength") == Values{3, 0, 0, 0});
	CHECK(library.parameters.at("ior") == Values{1.25f, 0, 0, 0});
	CHECK(library.parameters.at("specular") == Values{0.25f, 0.5f, 0.75f, 0.5f});
	CHECK(library.parameters.at("clearcoat") == Values{0.75f, 0.25f, 0.125f, 0});
	CHECK(library.parameters.at("sheen") == Values{0.125f, 0.25f, 0.5f, 0.625f});
	CHECK(library.parameters.at("anisotropy") == Values{0.75f, 1.5f, 0, 0});
	CHECK(library.parameters.at("transmission") == Values{0.875f, 0, 0, 0});
	CHECK(library.parameters.at("thickness") == Values{2, 0, 0, 0});
	CHECK(library.parameters.at("volume") == Values{0.5f, 0.25f, 1, 4});

	// What diffuse transmission lets through is no longer sent back: 0.375 of the light to 0.625.
	CHECK(library.parameters.at("baseColor") == Values{0.625f, 0.625f, 0.625f, 1});
	CHECK(library.parameters.at("through") == Values{0.6f, 0, 0, 0});
	CHECK(library.parameters.at("throughColor") == Values{0.875f, 0.75f, 0.5f, 1});

	// Its textures are the images the glTF names, as the KTX 2 files the cook makes of them loose.
	CHECK(library.paths.size() == 11);
	const std::string textures = "models/textures/";
	CHECK(library.paths.at("normal") == textures + "trim-normal.ktx2");
	CHECK(library.paths.at("clearcoatNormal") == textures + "trim-normal.ktx2");
	for (const char *slot :
	     {"specular", "clearcoat", "clearcoatRoughness", "sheenRoughness", "anisotropy", "transmission",
	      "thickness"})
		CHECK(library.paths.at(slot) == textures + "trim-mask.ktx2");
	CHECK(library.paths.at("specularColor") == textures + "trim-specular-color.ktx2");
	CHECK(library.paths.at("sheenColor") == textures + "trim-sheen-color.ktx2");
	CHECK_FALSE(library.paths.contains("diffuseTransmissionColor"));
	for (const auto &[slot, path] : library.paths)
	{
		CAPTURE(slot);
		CHECK(IsKtx2(Core::ReadFile(fixture.output / path)));
		CHECK(library.roles.at(slot).empty());
	}
	CHECK(Primaries(Core::ReadFile(fixture.output / library.paths.at("normal"))) == 0);
	CHECK(Primaries(Core::ReadFile(fixture.output / library.paths.at("sheenColor"))) == 1);

	// Unchanged, nothing is cooked again; with the extensions gone, the material is the file's, and the
	// one the cook made is deleted.
	const Cook::CookReport again = fixture.Run();
	CHECK(again.cooked.empty());
	CHECK(fs::exists(fixture.output / derived));
	EditModel(fixture, R"("normalTexture":{"index":1,"scale":0.5},"extensions":{)", R"("unused":{)");
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(fixture.Model()->LibraryMaterial(0) == "materials/panel.material.yaml");
	CHECK(!fs::exists(fixture.output / derived));
}


TEST_CASE("A glTF material's factor outside what glTF allows is refused, naming the file and the field")
{
	// The extensions' values, each made one glTF's schema does not allow.
	struct Broken
	{
		const char *from;
		const char *to;
		const char *field;
	};
	for (const Broken &broken :
	     {Broken{R"("metallicFactor":0,)", R"("metallicFactor":-1,)", "metallicFactor -1"},
	      Broken{R"("ior":1.25)", R"("ior":0.5)", "ior 0.5"},
	      Broken{R"("specularFactor":0.5)", R"("specularFactor":2)", "specularFactor 2"},
	      Broken{
	          R"("sheenRoughnessFactor":0.625)", R"("sheenRoughnessFactor":1.5)",
	          "sheenRoughnessFactor 1.5"},
	      Broken{
	          R"("attenuationColor":[0.5,0.25,1])", R"("attenuationColor":[-0.5,0.25,1])",
	          "attenuationColor -0.5"},
	      Broken{R"("attenuationDistance":4)", R"("attenuationDistance":0)", "attenuationDistance 0"}})
	{
		CAPTURE(broken.to);
		const Fixture fixture{"principled-broken"};
		WriteText(fixture.source / "materials" / "panel.material.yaml", "version: 1\nprogram: mesh\n");
		UseEveryExtension(fixture);
		EditModel(fixture, broken.from, broken.to);
		const Cook::CookReport report = fixture.Run();
		CHECK(Test::Contains(report.refusals, "models/terrain.gltf"));
		CHECK(Test::Contains(report.refusals, broken.field));
	}

	// The attenuation distance left out is infinity, glTF's default, which stands.
	const Fixture fixture{"principled-default-distance"};
	WriteText(fixture.source / "materials" / "panel.material.yaml", "version: 1\nprogram: mesh\n");
	UseEveryExtension(fixture);
	EditModel(fixture, R"("attenuationDistance":4,)", "");
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(
	    CookedLibrary{fixture.output / "models" / "terrain--panel.material.yaml"}.parameters.at(
	        "volume")[3] == std::numeric_limits<float>::infinity());
}


TEST_CASE(
    "A glTF material's subsurface, as Blender's custom properties carry it, is read into its library "
    "material as skin")
{
	const Fixture fixture{"subsurface"};
	WriteText(fixture.source / "materials" / "panel.material.yaml", "version: 1\nprogram: mesh\n");
	const std::string material = kPanelPbr;
	const auto subsurface = [&](const std::string &extras)
	{ return R"("extras":{)" + extras + "}," + material; };
	EditModel(
	    fixture, material,
	    subsurface(
	        R"("subsurfaceWeight":0.75,"subsurfaceRadius":[1,0.2,0.1],"subsurfaceScale":0.004)"));
	REQUIRE(fixture.Run().refusals.empty());

	// The radius by colour is Blender's times its scale, and the share its weight.
	const std::string derived = "models/terrain--panel.material.yaml";
	CHECK(fixture.Model()->LibraryMaterial(0) == derived);
	const std::vector<float> skin = CookedLibrary{fixture.output / derived}.parameters.at("skin");
	REQUIRE(skin.size() == 4);
	CHECK(skin[0] == doctest::Approx(0.004));
	CHECK(skin[1] == doctest::Approx(0.0008));
	CHECK(skin[2] == doctest::Approx(0.0004));
	CHECK(skin[3] == 0.75f);

	// What the extras leave out is Blender's default: the radius (1, 0.2, 0.1) and the scale 0.05.
	EditModel(
	    fixture, R"("subsurfaceWeight":0.75,"subsurfaceRadius":[1,0.2,0.1],"subsurfaceScale":0.004)",
	    R"("subsurfaceWeight":1)");
	REQUIRE(fixture.Run().refusals.empty());
	const std::vector<float> defaults = CookedLibrary{fixture.output / derived}.parameters.at("skin");
	CHECK(defaults[0] == doctest::Approx(0.05));
	CHECK(defaults[1] == doctest::Approx(0.01));
	CHECK(defaults[2] == doctest::Approx(0.005));
	CHECK(defaults[3] == 1.0f);

	// No weight is no skin: the material is the file's.
	EditModel(fixture, R"("subsurfaceWeight":1)", R"("subsurfaceWeight":0)");
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(fixture.Model()->LibraryMaterial(0) == "materials/panel.material.yaml");

	// A weight past one, a radius of two numbers, a negative scale, and a radius and scale each a float
	// whose product is not are refused, naming the file.
	for (const char *broken :
	     {R"("subsurfaceWeight":1.5)", R"("subsurfaceRadius":[1,0.2])", R"("subsurfaceScale":-1)",
	      R"("subsurfaceWeight":1,"subsurfaceRadius":[1e30,1,1],"subsurfaceScale":1e30)"})
	{
		CAPTURE(broken);
		const Fixture refused{"subsurface-broken"};
		WriteText(refused.source / "materials" / "panel.material.yaml", "version: 1\nprogram: mesh\n");
		EditModel(refused, material, subsurface(broken));
		const Cook::CookReport report = refused.Run();
		CHECK(Test::Contains(report.refusals, "models/terrain.gltf"));
		CHECK(Test::Contains(report.refusals, "glTF material 0's extras give a subsurface"));
	}
}


TEST_CASE(
    "A material's subsurface set only on Blender's Principled BSDF node, exported with the add-on, "
    "cooks to the same skin as one set by hand as custom properties, which stand over the node's")
{
	// Both files are Blender's own (scripts/make-export-fixtures.py), a quad whose material is
	// panel.
	const auto skin = [](const char *name)
	{
		const Fixture fixture{name};
		WriteText(fixture.source / "materials" / "panel.material.yaml", "version: 1\nprogram: mesh\n");
		const std::string model = std::string{name} + ".glb";
		fs::copy_file(fs::path{JETTISON_COOK_TEST_DATA} / model, fixture.source / "models" / model);
		REQUIRE(fixture.Run().refusals.empty());
		return CookedLibrary{fixture.output / "models" / (std::string{name} + "--panel.material.yaml")}
		    .parameters.at("skin");
	};
	const std::vector<float> byNode = skin("subsurface-node");
	const std::vector<float> byHand = skin("subsurface-props");

	// The radius times the scale by colour, and the weight: exact in single precision.
	CHECK(byNode == std::vector<float>{0.0625f, 0.015625f, 0.0078125f, 0.75f});
	CHECK(byNode == byHand);

	// Typed by hand over other values on the node, exported with the add-on, the typed values win
	// with the exporter's Custom Properties off as well as on.
	CHECK(skin("subsurface-override-off") == byHand);
	CHECK(skin("subsurface-override-on") == byHand);
}


TEST_CASE(
    "Blender's anisotropy and volume absorption, converted by the add-on on export, cook to the glTF "
    "values that draw what Blender draws")
{
	// Blender's own export (scripts/make-export-fixtures.py) of a panel of Roughness 0.5 and
	// Anisotropic 0.8, transmitting, over a Volume Absorption of colour (0.8, 0.5, 0.2) and density 2.
	const Fixture fixture{"export-conversion"};
	WriteText(fixture.source / "materials" / "panel.material.yaml", "version: 1\nprogram: mesh\n");
	const fs::path source = fs::path{JETTISON_COOK_TEST_DATA} / "export-conversion.glb";
	fs::copy_file(source, fixture.source / "models" / "export-conversion.glb");
	REQUIRE(fixture.Run().refusals.empty());
	const CookedLibrary library{fixture.output / "models" / "export-conversion--panel.material.yaml"};

	// Cycles stretches alpha to alpha / aspect along the tangent and narrows it to alpha * aspect
	// across, aspect = sqrt(1 - 0.9 * 0.8); glTF's roughness is across, and its strength stretches it
	// along.
	const double alpha = 0.25;
	const double aspect = std::sqrt(1.0 - (0.9 * 0.8));
	const double across = alpha * aspect;
	const auto file = Geometry::GltfFile::Parse(Core::ReadFile(source), "export-conversion.glb");
	CHECK(file->Asset().materials[0].pbrData.roughnessFactor == doctest::Approx(std::sqrt(across)));
	CHECK(
	    library.parameters.at("anisotropy")[0] ==
	    doctest::Approx(std::sqrt(((alpha / aspect) - across) / (1.0 - across))));

	// Cycles lets through exp(-(1 - colour) * density * distance), glTF colour^(distance / 0.5).
	const std::vector<float> volume = library.parameters.at("volume");
	CHECK(volume[0] == doctest::Approx(std::exp(-0.2)));
	CHECK(volume[1] == doctest::Approx(std::exp(-0.5)));
	CHECK(volume[2] == doctest::Approx(std::exp(-0.8)));
	CHECK(volume[3] == 0.5f);
	CHECK(library.parameters.at("thickness")[0] == 0.5f);
}


TEST_CASE(
    "Blender's empties for rooms and doors, turned, scaled and hung on a hull, are the cooked model's")
{
	// Blender's own export (scripts/make-export-fixtures.py), its Y being the model's -Z.
	const Fixture fixture{"rooms-and-doors"};
	fs::copy_file(
	    fs::path{JETTISON_COOK_TEST_DATA} / "rooms-and-doors.glb",
	    fixture.source / "models" / "rooms-and-doors.glb");
	REQUIRE(fixture.Run().refusals.empty());
	const Animation::Rig rig = Animation::ReadGltfRig(*Geometry::GltfFile::Parse(
	    Core::ReadFile(fixture.output / "models" / "rooms-and-doors.glb"), "rooms-and-doors.glb"));
	const auto same =
	    [](const glm::mat4 &box, const glm::vec3 &place, float degrees, const glm::vec3 &half)
	{
		const glm::mat4 made = glm::scale(
		    glm::rotate(
		        glm::translate(glm::mat4{1.0f}, place), glm::radians(degrees), {0.0f, 1.0f, 0.0f}),
		    half);
		for (int column = 0; column < 4; ++column)
			CHECK(glm::distance(box[column], made[column]) < 1e-4f);
	};
	REQUIRE(rig.rooms.size() == 2);
	CHECK(rig.rooms[0].name == "ship.cabin");
	CHECK(rig.rooms[1].name == "ship.cabin");
	same(rig.rooms[0].transform, {1.0f, 1.5f, -2.0f}, 30.0f, {2.0f, 1.0f, 3.0f});
	same(rig.rooms[1].transform, {1.0f, 1.5f, -6.0f}, 0.0f, {1.0f, 1.0f, 1.0f});
	REQUIRE(rig.doors.size() == 1);
	CHECK(rig.doors[0].name == "hatch");
	same(rig.doors[0].transform, {3.0f, 1.0f, -2.0f}, 30.0f, {0.125f, 1.0f, 0.5f});
}


TEST_CASE("A glTF material's BLEND alpha mode is read into its library material as alphaBlend")
{
	const Fixture fixture{"alpha-blend"};
	WriteText(fixture.source / "materials" / "panel.material.yaml", "version: 1\nprogram: mesh\n");
	const std::string material = kPanelPbr;
	EditModel(fixture, material, R"("alphaMode":"BLEND",)" + material);
	REQUIRE(fixture.Run().refusals.empty());
	const std::string derived = "models/terrain--panel.material.yaml";
	CHECK(fixture.Model()->LibraryMaterial(0) == derived);
	CHECK(
	    CookedLibrary{fixture.output / derived}.parameters.at("alphaBlend") ==
	    std::vector<float>{1, 0, 0, 0});

	// MASK gives alphaTest at its cutoff, glTF's 0.5 where none is given, and doubleSided gives
	// doubleSided.
	EditModel(fixture, R"("alphaMode":"BLEND",)", R"("alphaMode":"MASK","doubleSided":true,)");
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(fixture.Model()->LibraryMaterial(0) == derived);
	const CookedLibrary masked{fixture.output / derived};
	CHECK(masked.parameters.at("alphaTest") == std::vector<float>{0.5f, 0, 0, 0});
	CHECK(masked.parameters.at("doubleSided") == std::vector<float>{1, 0, 0, 0});
	CHECK_FALSE(masked.parameters.contains("alphaBlend"));
	EditModel(fixture, R"("alphaMode":"MASK",)", R"("alphaMode":"MASK","alphaCutoff":0.25,)");
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(
	    CookedLibrary{fixture.output / derived}.parameters.at("alphaTest") ==
	    std::vector<float>{0.25f, 0, 0, 0});

	// One past 1, which no alpha reaches, draws nothing: it is not taken as 1, which an alpha of 1
	// passes at half its coverage, but kept past 1, within mesh's alphaTest's range of 2.
	EditModel(fixture, R"("alphaCutoff":0.25,)", R"("alphaCutoff":1.01,)");
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(
	    CookedLibrary{fixture.output / derived}.parameters.at("alphaTest") ==
	    std::vector<float>{1.01f, 0, 0, 0});
	EditModel(fixture, R"("alphaCutoff":1.01,)", R"("alphaCutoff":5,)");
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(
	    CookedLibrary{fixture.output / derived}.parameters.at("alphaTest") ==
	    std::vector<float>{2, 0, 0, 0});
	EditModel(fixture, R"("alphaCutoff":5,)", R"("alphaCutoff":0.25,)");

	// A cutoff of 0 passes everything, as OPAQUE does; one sided, the material is the file's.
	EditModel(fixture, R"("alphaCutoff":0.25,"doubleSided":true,)", R"("alphaCutoff":0,)");
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(fixture.Model()->LibraryMaterial(0) == "materials/panel.material.yaml");

	// glTF's cutoff is not negative.
	EditModel(fixture, R"("alphaCutoff":0,)", R"("alphaCutoff":-1,)");
	CHECK_FALSE(fixture.Run().refusals.empty());
}


TEST_CASE(
    "A glTF material's base colour, metallic-roughness and emissive factors are read into its library "
    "material, the file's own standing over them")
{
	const Fixture fixture{"core-factors"};
	WriteText(fixture.source / "materials" / "panel.material.yaml", "version: 1\nprogram: mesh\n");
	const std::string defaults = R"("metallicFactor":0,"roughnessFactor":0.6})";
	EditModel(
	    fixture, defaults,
	    R"("baseColorFactor":[0.5,0.25,0.125,0.75],"metallicFactor":1,"roughnessFactor":0.25},)"
	    R"("emissiveFactor":[1,0.5,0])");
	REQUIRE(fixture.Run().refusals.empty());
	const std::string derived = "models/terrain--panel.material.yaml";
	CHECK(fixture.Model()->LibraryMaterial(0) == derived);
	using Values = std::vector<float>;
	const CookedLibrary library{fixture.output / derived};
	CHECK(library.parameters.size() == 3);
	CHECK(library.parameters.at("baseColor") == Values{0.5f, 0.25f, 0.125f, 0.75f});
	CHECK(library.parameters.at("metallicRoughness") == Values{1, 0.25f, 0, 0});
	CHECK(library.parameters.at("emissive") == Values{1, 0.5f, 0, 1});

	// The file's base colour stands; the rest is still the glTF's.
	WriteText(
	    fixture.source / "materials" / "panel.material.yaml",
	    "version: 1\nprogram: mesh\nparameters:\n  - name: baseColor\n    value: [0, 1, 0, 1]\n");
	REQUIRE(fixture.Run().refusals.empty());
	const CookedLibrary over{fixture.output / derived};
	CHECK(over.parameters.at("baseColor") == Values{0, 1, 0, 1});
	CHECK(over.parameters.at("metallicRoughness") == Values{1, 0.25f, 0, 0});

	// glTF's own defaults, a white metal of roughness 1, are not the program's, so they are given too.
	EditModel(
	    fixture,
	    R"("baseColorFactor":[0.5,0.25,0.125,0.75],"metallicFactor":1,"roughnessFactor":0.25},)"
	    R"("emissiveFactor":[1,0.5,0])",
	    R"("baseColorFactor":[1,1,1,1]})");
	REQUIRE(fixture.Run().refusals.empty());
	const CookedLibrary absent{fixture.output / derived};
	CHECK(absent.parameters.at("metallicRoughness") == Values{1, 1, 0, 0});
	CHECK(!absent.parameters.contains("emissive"));
}


TEST_CASE(
    "A library material the cook fills for a model is at a path no source and no other model's has, "
    "and two materials of one name share it only when alike")
{
	// terrain.gltf binds panel.trim and terrain.panel.gltf binds trim, which a dot once joined into one
	// path, models/terrain.panel.trim.material.yaml, where a source of its own lies too; each gives
	// its library material a roughness of its own.
	const Fixture fixture{"filled-paths"};
	for (const char *name : {"panel.trim", "trim"})
		WriteText(
		    fixture.source / "materials" / (std::string{name} + ".material.yaml"),
		    "version: 1\nprogram: mesh\n");
	EditModel(fixture, R"("name":"panel")", R"("name":"trim")");
	EditModel(fixture, R"("roughnessFactor":0.6)", R"("roughnessFactor":0.5)");
	WriteText(
	    fixture.source / "models" / "terrain.panel.gltf",
	    ReadText(fixture.source / "models" / "terrain.gltf"));
	EditModel(fixture, R"("name":"trim")", R"("name":"panel.trim")");
	EditModel(fixture, R"("roughnessFactor":0.5)", R"("roughnessFactor":0.25)");
	const std::string loose = "version: 1\nprogram: unlit\n";
	WriteText(fixture.source / "models" / "terrain.panel.trim.material.yaml", loose);
	const auto check = [&]
	{
		CHECK(fixture.Model()->LibraryMaterial(0) == "models/terrain--panel.trim.material.yaml");
		const auto other = Geometry::GltfFile::Parse(
		    Core::ReadFile(fixture.output / "models" / "terrain.panel.glb"), "terrain.panel.glb");
		CHECK(other->LibraryMaterial(0) == "models/terrain.panel--trim.material.yaml");
		using Values = std::vector<float>;
		CHECK(
		    CookedLibrary{fixture.output / "models" / "terrain--panel.trim.material.yaml"}
		        .parameters.at("metallicRoughness") == Values{0, 0.25f, 0, 0});
		CHECK(
		    CookedLibrary{fixture.output / "models" / "terrain.panel--trim.material.yaml"}
		        .parameters.at("metallicRoughness") == Values{0, 0.5f, 0, 0});
		CHECK(ReadText(fixture.output / "models" / "terrain.panel.trim.material.yaml") == loose);
	};
	REQUIRE(fixture.Run().refusals.empty());
	check();

	// Cooked again, nothing changes; with one model edited, the other's material stands.
	CHECK(fixture.Run().cooked.empty());
	check();
	EditModel(fixture, R"("roughnessFactor":0.25)", R"("roughnessFactor":0.75)");
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(
	    CookedLibrary{fixture.output / "models" / "terrain--panel.trim.material.yaml"}.parameters.at(
	        "metallicRoughness") == std::vector<float>{0, 0.75f, 0, 0});
	CHECK(ReadText(fixture.output / "models" / "terrain.panel.trim.material.yaml") == loose);

	// A source cannot take that path: its name breaks the rule.
	WriteText(fixture.source / "models" / "terrain--panel.trim.material.yaml", loose);
	CHECK(
	    Test::Contains(
	        fixture.Run().refusals, "models/terrain--panel.trim.material.yaml: its name breaks"));
	fs::remove(fixture.source / "models" / "terrain--panel.trim.material.yaml");

	// A second material of the same name shares the path when it gives the same values, and the model
	// is refused when it gives others.
	const std::string second =
	    R"(,{"name":"panel.trim","pbrMetallicRoughness":{"metallicFactor":0,"roughnessFactor":0.75}}])";
	EditModel(fixture, R"("roughnessFactor":0.75}}],)", R"("roughnessFactor":0.75}})" + second + ",");
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(fixture.Model()->LibraryMaterial(1) == "models/terrain--panel.trim.material.yaml");
	EditModel(
	    fixture, second,
	    R"(,{"name":"panel.trim","pbrMetallicRoughness":{"metallicFactor":0,"roughnessFactor":0.5}}])");
	CHECK(Test::Contains(fixture.Run().refusals, "two materials named 'panel.trim'"));
}


TEST_CASE("A library material file's own values and textures stand over the glTF material's")
{
	const Fixture fixture{"principled-file"};
	WriteText(
	    fixture.source / "materials" / "panel.material.yaml",
	    "version: 1\nprogram: mesh\nparameters:\n  - name: ior\n    value: [2, 0, 0, 0]\n"
	    "textures:\n  - slot: normal\n    path: textures/panel-normal.png\n"
	    "  - slot: clearcoatNormal\n    path: textures/panel-normal.png\n");
	WritePng(fixture.source / "textures" / "panel-normal.png", 0);
	UseEveryExtension(fixture);
	REQUIRE(fixture.Run().refusals.empty());
	const CookedLibrary library{fixture.output / "models" / "terrain--panel.material.yaml"};
	CHECK(library.parameters.at("ior") == std::vector<float>{2, 0, 0, 0});

	// The file's normal maps are its own, and the glTF's scales are for the glTF's maps: the coat's
	// weight and roughness are still the glTF's, its normal scale the default.
	CHECK(library.paths.at("normal") == "textures/panel-normal.ktx2");
	CHECK(!library.parameters.contains("normalScale"));
	CHECK(library.paths.at("clearcoatNormal") == "textures/panel-normal.ktx2");
	CHECK(library.parameters.at("clearcoat") == std::vector<float>{0.75f, 0.25f, 1, 0});

	// A library material of another program takes none of it, nor does the cook make one.
	WriteText(fixture.source / "materials" / "panel.material.yaml", "version: 1\nprogram: glass\n");
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(fixture.Model()->LibraryMaterial(0) == "materials/panel.material.yaml");
	CHECK(!fs::exists(fixture.output / "models" / "terrain--panel.material.yaml"));
}


TEST_CASE(
    "A glTF material's texture set is the role of its library material's texture, and its image a file")
{
	const Fixture fixture{"principled-sets"};
	WriteText(fixture.source / "materials" / "panel.material.yaml", "version: 1\nprogram: mesh\n");
	UseEveryExtension(fixture);
	EditModel(
	    fixture, R"("sheenColorTexture":{"index":4})",
	    R"("sheenColorTexture":{"index":4,"texCoord":1})");
	CHECK(
	    Test::Contains(
	        fixture.Run().refusals, "reads texture coordinate set 1 for its sheenColor texture"));

	EditModel(fixture, R"("TEXCOORD_0":1)", R"("TEXCOORD_0":1,"TEXCOORD_1":1)");
	WriteText(fixture.source / "models" / "terrain.gltf.yaml", "version: 1\nuvSets: [unique, trim]\n");
	REQUIRE(fixture.Run().refusals.empty());
	const CookedLibrary library{fixture.output / "models" / "terrain--panel.material.yaml"};
	CHECK(library.roles.at("sheenColor") == "trim");
	CHECK(library.roles.at("normal") == "unique");

	// An image inside the file has no path for a library material to name.
	const std::vector<std::byte> png =
	    Core::ReadFile(fixture.source / "models" / "textures" / "trim-normal.png");
	constexpr std::string_view kDigits =
	    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	std::string encoded;
	for (std::size_t at = 0; at < png.size(); at += 3)
	{
		const std::size_t left = std::min<std::size_t>(3, png.size() - at);
		std::uint32_t word = 0;
		for (std::size_t byte = 0; byte < 3; ++byte)
			word = (word << 8) | (byte < left ? std::to_integer<std::uint32_t>(png[at + byte]) : 0u);
		for (std::size_t digit = 0; digit < 4; ++digit)
			encoded += digit <= left ? kDigits[(word >> (18 - (6 * digit))) & 63u] : '=';
	}
	EditModel(
	    fixture, R"({"uri":"textures/trim-normal.png"})",
	    R"({"uri":"data:image/png;base64,)" + encoded + R"("})");
	CHECK(Test::Contains(fixture.Run().refusals, "which its library material cannot name"));
}


TEST_CASE(
    "A walk's foot contacts and velocity are found from its feet, beside its own events, and the "
    "settings name the feet")
{
	// models/walker.glb's Walk (scripts/make-test-models.py): a one-second lap at 24 frames a second,
	// the left foot landing at frame 3, the right at frame 15, each planted foot sliding back at
	// 1.2 m/s; it faces -Y in Blender, +Z once exported.
	const Fixture fixture{"walker"};
	fs::copy_file(
	    fs::path{JETTISON_TEST_CONTENT_DIR} / "models" / "walker.glb",
	    fixture.source / "models" / "walker.glb");
	const auto walk = [&]
	{
		REQUIRE(fixture.Run().refusals.empty());
		const auto model = Geometry::GltfFile::Parse(
		    Core::ReadFile(fixture.output / "models" / "walker.glb"), "walker.glb");
		const auto &animations = model->Asset().animations;
		const auto found = std::ranges::find(animations, "Walk", &fastgltf::Animation::name);
		REQUIRE(found != animations.end());
		return model->Marks(static_cast<std::size_t>(found - animations.begin()));
	};
	const auto timeOf = [](const Geometry::ClipMarks &marks, std::string_view name)
	{
		const auto found = std::ranges::find(marks.events, name, &Geometry::ClipMark::name);
		REQUIRE(found != marks.events.end());
		CHECK(std::ranges::count(marks.events, name, &Geometry::ClipMark::name) == 1);
		return found->time;
	};

	// Within a frame of where the foot comes down, and within 5% of the speed, straight ahead.
	constexpr float kFrame = 1.0f / 24.0f;
	const Geometry::ClipMarks marks = walk();
	CHECK(std::abs(timeOf(marks, "foot.left") - (3 * kFrame)) < kFrame);
	CHECK(std::abs(timeOf(marks, "foot.right") - (15 * kFrame)) < kFrame);
	REQUIRE(marks.velocity.has_value());
	const glm::vec3 velocity{(*marks.velocity)[0], (*marks.velocity)[1], (*marks.velocity)[2]};
	CHECK(std::abs(glm::length(velocity) - 1.2f) < 0.06f);
	CHECK(glm::dot(glm::normalize(velocity), glm::vec3{0.0f, 0.0f, 1.0f}) > 0.999f);

	// The events written in Blender are kept.
	CHECK(timeOf(marks, "cycle") == 0.0f);
	CHECK(timeOf(marks, "hold:body.stride") == 0.25f);
	CHECK(timeOf(marks, "release:body.stride") == 0.75f);

	// Feet named the other way about swap the contacts; feet the rig lacks find none.
	WriteText(
	    fixture.source / "models" / "walker.glb.yaml",
	    "version: 1\nfeet: {left: foot.R, right: foot.L}\n");
	const Geometry::ClipMarks swapped = walk();
	CHECK(std::abs(timeOf(swapped, "foot.left") - (15 * kFrame)) < kFrame);
	CHECK(std::abs(timeOf(swapped, "foot.right") - (3 * kFrame)) < kFrame);
	WriteText(
	    fixture.source / "models" / "walker.glb.yaml",
	    "version: 1\nfeet: {left: toe.L, right: toe.R}\n");
	const Geometry::ClipMarks none = walk();
	CHECK(none.events.size() == 3);
	CHECK(!none.velocity.has_value());
}


namespace
{
// A joint of a DNA the suite writes: its name, its parent's index (its own for a root), and its
// neutral pose in centimetres and degrees.
struct DnaJoint
{
	const char *name;
	std::uint16_t parent;
	dna::Vector3 translation;
	dna::Vector3 rotation;
};


// One mesh of a DNA the suite writes, a vertex a layout, each vertex's influences and one blend shape
// moving some vertices, as Unreal writes a MetaHuman's: centimetres and degrees, in glTF's axes.
struct DnaMesh
{
	const char *name;
	std::vector<dna::Position> positions;
	std::vector<dna::TextureCoordinate> texCoords;
	std::vector<std::vector<std::uint32_t>> faces;
	std::vector<std::vector<std::pair<std::uint16_t, float>>> influences;
	const char *shape = nullptr;
	std::vector<std::uint32_t> shapeVertices{};
	std::vector<dna::Delta> shapeDeltas{};
	std::uint16_t level = 0;
};


// The joints a level lists, by their index in the DNA's joints, and the DNA's meshes, each of a level.
// The levels are as many as the joint lists.
void WriteDna(
    const fs::path &path, const std::vector<DnaJoint> &joints, const std::vector<DnaMesh> &meshes,
    const std::vector<std::vector<std::uint16_t>> &levelJoints,
    const std::function<void(dna::BinaryStreamWriter &)> &behaviour = {})
{
	fs::create_directories(path.parent_path());
	auto stream = dna::makeScoped<dna::FileStream>(
	    path.string().c_str(), dna::FileStream::AccessMode::Write, dna::FileStream::OpenMode::Binary);
	auto writer = dna::makeScoped<dna::BinaryStreamWriter>(stream.get());
	writer->setTranslationUnit(dna::TranslationUnit::cm);
	writer->setRotationUnit(dna::RotationUnit::degrees);
	writer->setCoordinateSystem({dna::Direction::left, dna::Direction::up, dna::Direction::front});
	writer->setLODCount(static_cast<std::uint16_t>(levelJoints.size()));
	std::vector<std::uint16_t> parents;
	std::vector<dna::Vector3> translations;
	std::vector<dna::Vector3> rotations;
	for (const DnaJoint &joint : joints)
	{
		writer->setJointName(static_cast<std::uint16_t>(parents.size()), joint.name);
		parents.push_back(joint.parent);
		translations.push_back(joint.translation);
		rotations.push_back(joint.rotation);
	}
	writer->setJointHierarchy(parents.data(), static_cast<std::uint16_t>(parents.size()));
	for (std::uint16_t level = 0; level < static_cast<std::uint16_t>(levelJoints.size()); ++level)
	{
		writer->setJointIndices(
		    level, levelJoints[level].data(), static_cast<std::uint16_t>(levelJoints[level].size()));
		writer->setLODJointMapping(level, level);
	}
	writer->setNeutralJointTranslations(
	    translations.data(), static_cast<std::uint16_t>(translations.size()));
	writer->setNeutralJointRotations(rotations.data(), static_cast<std::uint16_t>(rotations.size()));

	std::vector<std::vector<std::uint16_t>> levelMeshes(levelJoints.size());
	std::vector<std::vector<std::uint16_t>> levelChannels(levelJoints.size());
	std::uint16_t channels = 0;
	for (std::uint16_t index = 0; index < static_cast<std::uint16_t>(meshes.size()); ++index)
	{
		const DnaMesh &mesh = meshes[index];
		levelMeshes.at(mesh.level).push_back(index);
		writer->setMeshName(index, mesh.name);
		const auto count = static_cast<std::uint32_t>(mesh.positions.size());
		writer->setVertexPositions(index, mesh.positions.data(), count);
		writer->setVertexTextureCoordinates(index, mesh.texCoords.data(), count);
		const std::vector<dna::Normal> normals(count, dna::Normal{0.0f, 0.0f, 1.0f});
		writer->setVertexNormals(index, normals.data(), count);
		std::vector<dna::VertexLayout> layouts;
		layouts.reserve(count);
		for (std::uint32_t vertex = 0; vertex < count; ++vertex)
			layouts.push_back({vertex, vertex, vertex});
		writer->setVertexLayouts(index, layouts.data(), count);
		for (std::uint32_t face = 0; face < mesh.faces.size(); ++face)
			writer->setFaceVertexLayoutIndices(
			    index, face, mesh.faces[face].data(),
			    static_cast<std::uint32_t>(mesh.faces[face].size()));
		std::uint16_t most = 0;
		for (std::uint32_t vertex = 0; vertex < count; ++vertex)
		{
			std::vector<float> weights;
			std::vector<std::uint16_t> indices;
			for (const auto &[joint, weight] : mesh.influences[vertex])
			{
				indices.push_back(joint);
				weights.push_back(weight);
			}
			most = std::max(most, static_cast<std::uint16_t>(weights.size()));
			writer->setSkinWeightsValues(
			    index, vertex, weights.data(), static_cast<std::uint16_t>(weights.size()));
			writer->setSkinWeightsJointIndices(
			    index, vertex, indices.data(), static_cast<std::uint16_t>(indices.size()));
		}
		writer->setMaximumInfluencePerVertex(index, most);
		if (mesh.shape)
		{
			writer->setBlendShapeChannelName(channels, mesh.shape);
			levelChannels.at(mesh.level).push_back(channels);
			writer->setMeshBlendShapeChannelMapping(channels, index, channels);
			writer->setBlendShapeChannelIndex(index, 0, channels);
			writer->setBlendShapeTargetDeltas(
			    index, 0, mesh.shapeDeltas.data(), static_cast<std::uint32_t>(mesh.shapeDeltas.size()));
			writer->setBlendShapeTargetVertexIndices(
			    index, 0, mesh.shapeVertices.data(),
			    static_cast<std::uint32_t>(mesh.shapeVertices.size()));
			++channels;
		}
	}
	for (std::uint16_t level = 0; level < static_cast<std::uint16_t>(levelJoints.size()); ++level)
	{
		writer->setMeshIndices(
		    level, levelMeshes[level].data(), static_cast<std::uint16_t>(levelMeshes[level].size()));
		writer->setLODMeshMapping(level, level);
		if (!levelChannels[level].empty())
		{
			writer->setBlendShapeChannelIndices(
			    level, levelChannels[level].data(),
			    static_cast<std::uint16_t>(levelChannels[level].size()));
			writer->setLODBlendShapeChannelMapping(level, level);
		}
	}
	if (behaviour)
		behaviour(*writer);
	writer->write();
	REQUIRE(dna::Status::isOk());
}


// A DNA of one level, every joint listed.
void WriteDna(
    const fs::path &path, const std::vector<DnaJoint> &joints, const DnaMesh &mesh,
    const std::function<void(dna::BinaryStreamWriter &)> &behaviour = {})
{
	std::vector<std::uint16_t> all(joints.size());
	std::iota(all.begin(), all.end(), std::uint16_t{0});
	WriteDna(path, joints, {mesh}, {all}, behaviour);
}


// A head's behaviour as Unreal writes one, in centimetres and degrees: jawOpen lowers j1, the head's
// second joint, 2 cm and turns it 10 degrees about X a unit, and weighs jaw_open, its one shape, and
// head_wm1_normal.head_wm1_jawOpen, its one animated map, as it is.
void WriteJawRig(dna::BinaryStreamWriter &writer)
{
	writer.setRawControlName(0, "CTRL_expressions.jawOpen");
	writer.setJointRowCount(90);
	writer.setJointColumnCount(1);
	const std::uint16_t in[] = {0};
	const std::uint16_t out[] = {10, 12};
	const float values[] = {-2, 10};
	const std::uint16_t lods[] = {2};
	const std::uint16_t joints[] = {1};
	writer.setJointGroupInputIndices(0, in, 1);
	writer.setJointGroupOutputIndices(0, out, 2);
	writer.setJointGroupValues(0, values, 2);
	writer.setJointGroupLODs(0, lods, 1);
	writer.setJointGroupJointIndices(0, joints, 1);
	const std::uint16_t shapeLods[] = {1};
	writer.setBlendShapeChannelInputIndices(in, 1);
	writer.setBlendShapeChannelOutputIndices(in, 1);
	writer.setBlendShapeChannelLODs(shapeLods, 1);
	writer.setAnimatedMapName(0, "head_wm1_normal.head_wm1_jawOpen");
	writer.setAnimatedMapIndices(0, in, 1);
	writer.setLODAnimatedMapMapping(0, 0);
	const float from[] = {0};
	const float to[] = {1};
	const float slope[] = {1};
	const float cut[] = {0};
	writer.setAnimatedMapInputIndices(in, 1);
	writer.setAnimatedMapOutputIndices(in, 1);
	writer.setAnimatedMapLODs(shapeLods, 1);
	writer.setAnimatedMapFromValues(from, 1);
	writer.setAnimatedMapToValues(to, 1);
	writer.setAnimatedMapSlopeValues(slope, 1);
	writer.setAnimatedMapCutValues(cut, 1);
}


// WriteJawRig and a twist of j1 over the controls j1.qx to j1.qw, as Unreal's quaternion inputs are
// named, which a rig starts at the identity; the first count of them, four being whole.
void WriteTwistRigInputs(dna::BinaryStreamWriter &writer, std::size_t count)
{
	WriteJawRig(writer);
	constexpr std::array kNames{"j1.qx", "j1.qy", "j1.qz", "j1.qw"};
	std::uint16_t inputs[kNames.size()]{};
	for (std::size_t at = 0; at < count; ++at)
	{
		inputs[at] = static_cast<std::uint16_t>(at + 1);
		writer.setRawControlName(inputs[at], kNames[at]);
	}
	const std::uint16_t joints[] = {1};
	const float blend[] = {1.0f};
	writer.setTwistSetupTwistAxis(0, dna::TwistAxis::X);
	writer.setTwistInputControlIndices(0, inputs, static_cast<std::uint16_t>(count));
	writer.setTwistOutputJointIndices(0, joints, 1);
	writer.setTwistBlendWeights(0, blend, 1);
}


void WriteTwistRig(dna::BinaryStreamWriter &writer)
{
	WriteTwistRigInputs(writer, 4);
}


// A body of two joints, the root turned as Unreal's is, -90 degrees about X, and the pelvis a metre
// along the root's Z turned back, so it stands a metre up, unturned; its mesh a quad under the pelvis,
// one corner weighed to both. A head whose root is the pelvis again, as a MetaHuman's head DNA repeats
// the body's spine, and nine joints of its own, its triangle's first corner weighed to all ten, a
// tenth each from 0.19 down to 0.01, and jaw_open moving its third corner a centimetre forward; a
// fourth corner off its plane gives the collision bake a hull.
void WriteMetaHuman(
    const fs::path &directory, const std::string &materials = "",
    const std::function<void(dna::BinaryStreamWriter &)> &headBehaviour = {})
{
	WriteDna(
	    directory / "person-body.dna",
	    {{"root", 0, {0, 0, 0}, {-90, 0, 0}}, {"pelvis", 0, {0, 0, 100}, {90, 0, 0}}},
	    {"body_lod0_mesh",
	     {{-10, 90, 0}, {10, 90, 0}, {10, 110, 0}, {-10, 110, 0}},
	     {{0, 0}, {1, 0}, {1, 1}, {0, 1}},
	     {{0, 1, 2, 3}},
	     {{{0, 0.25f}, {1, 0.75f}}, {{1, 1.0f}}, {{1, 1.0f}}, {{1, 1.0f}}}});
	std::vector<DnaJoint> headJoints{{"pelvis", 0, {0, 100, 0}, {0, 0, 0}}};
	constexpr std::array kNames{"j1", "j2", "j3", "j4", "j5", "j6", "j7", "j8", "j9"};
	for (const char *name : kNames)
		headJoints.push_back({name, 0, {0, 5, 0}, {0, 0, 0}});
	std::vector<std::pair<std::uint16_t, float>> ten;
	ten.reserve(10);
	for (std::uint16_t joint = 0; joint < 10; ++joint)
		ten.emplace_back(joint, 0.19f - (0.02f * static_cast<float>(joint)));
	WriteDna(
	    directory / "person-head.dna", headJoints,
	    {"head_lod0_mesh",
	     {{0, 150, 0}, {5, 150, 0}, {0, 155, 0}, {0, 150, 5}},
	     {{0, 0}, {1, 0}, {0, 1}, {1, 1}},
	     {{0, 1, 2}, {0, 3, 1}},
	     {ten, {{1, 1.0f}}, {{2, 1.0f}}, {{3, 1.0f}}},
	     "jaw_open",
	     {2},
	     {{0, 0, 1}}},
	    headBehaviour);
	WriteText(
	    directory / "person.metahuman.yaml",
	    "body: person-body.dna\nhead: person-head.dna\n" + materials);
}


// A body and a head of two levels each: the body's second level has the pelvis alone, the head's three
// joints, pelvis, j1 and j2, and no shape; the head's second level is its first without the fourth
// corner, one of its vertices weighing j1, j2 and j5, which that level does not list, as Betty's head
// does at its finest level.
void WriteMetaHumanLevels(const fs::path &directory)
{
	const std::vector<std::pair<std::uint16_t, float>> pelvis{{1, 1.0f}};
	const std::vector<dna::Position> bodyCorners{
	    {-10, 90, 0}, {10, 90, 0}, {10, 110, 0}, {-10, 110, 0}};
	const std::vector<dna::TextureCoordinate> bodyUvs{{0, 0}, {1, 0}, {1, 1}, {0, 1}};
	WriteDna(
	    directory / "person-body.dna",
	    {{"root", 0, {0, 0, 0}, {-90, 0, 0}}, {"pelvis", 0, {0, 0, 100}, {90, 0, 0}}},
	    {{"body_lod0_mesh",
	      bodyCorners,
	      bodyUvs,
	      {{0, 1, 2, 3}},
	      {{{0, 0.25f}, {1, 0.75f}}, pelvis, pelvis, pelvis}},
	     {"body_lod1_mesh",
	      bodyCorners,
	      bodyUvs,
	      {{0, 1, 2, 3}},
	      {pelvis, pelvis, pelvis, pelvis},
	      nullptr,
	      {},
	      {},
	      1}},
	    {{0, 1}, {1}});
	std::vector<DnaJoint> headJoints{{"pelvis", 0, {0, 100, 0}, {0, 0, 0}}};
	for (const char *name : {"j1", "j2", "j3", "j4", "j5"})
		headJoints.push_back({name, 0, {0, 5, 0}, {0, 0, 0}});
	WriteDna(
	    directory / "person-head.dna", headJoints,
	    {{"head_lod0_mesh",
	      {{0, 150, 0}, {5, 150, 0}, {0, 155, 0}, {0, 150, 5}},
	      {{0, 0}, {1, 0}, {0, 1}, {1, 1}},
	      {{0, 1, 2}, {0, 3, 1}},
	      {{{1, 1.0f}}, {{1, 1.0f}}, {{2, 1.0f}}, {{3, 1.0f}}},
	      "jaw_open",
	      {2},
	      {{0, 0, 1}}},
	     {"head_lod1_mesh",
	      {{0, 150, 0}, {5, 150, 0}, {0, 155, 0}},
	      {{0, 0}, {1, 0}, {0, 1}},
	      {{0, 1, 2}},
	      {{{1, 0.5f}, {2, 0.25f}, {5, 0.25f}}, {{1, 1.0f}}, {{2, 1.0f}}},
	      nullptr,
	      {},
	      {},
	      1}},
	    {{0, 1, 2, 3, 4, 5}, {0, 1, 2}});
	WriteText(
	    directory / "person.metahuman.yaml",
	    "body: person-body.dna\nhead: person-head.dna\nmaterials:\n  head: panel\n");
}


const fastgltf::Primitive &MeshPrimitive(const fastgltf::Asset &asset, std::string_view name)
{
	const auto found = std::ranges::find(asset.meshes, name, &fastgltf::Mesh::name);
	REQUIRE(found != asset.meshes.end());
	return found->primitives.front();
}
} // namespace


TEST_CASE("A MetaHuman's body and head DNA cook to one model, its joints merged by name")
{
	const Fixture fixture{"metahuman"};
	WriteMetaHuman(fixture.source / "models" / "person", "materials:\n  head: panel\n");
	const Cook::CookReport report = fixture.Run();
	REQUIRE(report.refusals.empty());
	CHECK(
	    std::ranges::find(report.cooked, "models/person/person.metahuman.yaml") != report.cooked.end());
	CHECK(!fs::exists(fixture.output / "models" / "person" / "person-head.dna"));
	const auto file = Geometry::GltfFile::Parse(
	    Core::ReadFile(fixture.output / "models" / "person" / "person.glb"), "person.glb");
	const fastgltf::Asset &asset = file->Asset();

	// The head's pelvis is the body's: one node, where the body's pose puts it, a metre up.
	CHECK(std::ranges::count(asset.nodes, std::string_view{"pelvis"}, &fastgltf::Node::name) == 1);
	CHECK(std::ranges::count(asset.nodes, std::string_view{"j9"}, &fastgltf::Node::name) == 1);
	std::map<std::string, glm::vec3> placed;
	fastgltf::iterateSceneNodes(
	    asset, 0, fastgltf::math::fmat4x4{},
	    [&](const fastgltf::Node &node, const fastgltf::math::fmat4x4 &matrix)
	    { placed[std::string{node.name}] = {matrix[3][0], matrix[3][1], matrix[3][2]}; });
	CHECK(glm::length(placed.at("pelvis") - glm::vec3{0.0f, 1.0f, 0.0f}) < 1e-5f);
	CHECK(glm::length(placed.at("j1") - glm::vec3{0.0f, 1.05f, 0.0f}) < 1e-5f);

	// In metres, its texture coordinates' V flipped.
	const fastgltf::Primitive &body = MeshPrimitive(asset, "body_lod0_mesh");
	std::vector<glm::vec3> positions;
	fastgltf::iterateAccessor<glm::vec3>(
	    asset, asset.accessors[body.findAttribute("POSITION")->accessorIndex],
	    [&](glm::vec3 value) { positions.push_back(value); });
	const auto near = [](const std::vector<glm::vec3> &values, const glm::vec3 &at)
	{
		return static_cast<std::size_t>(
		    std::ranges::find_if(
		        values, [&](const glm::vec3 &value) { return glm::length(value - at) < 1e-5f; }) -
		    values.begin());
	};
	CHECK(near(positions, {-0.1f, 0.9f, 0.0f}) < positions.size());
	CHECK(near(positions, {0.1f, 1.1f, 0.0f}) < positions.size());

	// The head's ten influences kept to the eight heaviest, renormalised: the lightest two gone.
	const fastgltf::Primitive &head = MeshPrimitive(asset, "head_lod0_mesh");
	REQUIRE(head.findAttribute("JOINTS_1") != head.attributes.end());
	CHECK(file->TargetNames(1) == std::vector<std::string>{"jaw_open"});
	std::vector<glm::vec3> heads;
	fastgltf::iterateAccessor<glm::vec3>(
	    asset, asset.accessors[head.findAttribute("POSITION")->accessorIndex],
	    [&](glm::vec3 value) { heads.push_back(value); });
	std::array<std::vector<glm::u16vec4>, 2> joints;
	std::array<std::vector<glm::vec4>, 2> weights;
	for (const std::size_t set : {0u, 1u})
	{
		fastgltf::iterateAccessor<glm::u16vec4>(
		    asset, asset.accessors[head.findAttribute(std::format("JOINTS_{}", set))->accessorIndex],
		    [&](glm::u16vec4 value) { joints[set].push_back(value); });
		fastgltf::iterateAccessor<glm::vec4>(
		    asset, asset.accessors[head.findAttribute(std::format("WEIGHTS_{}", set))->accessorIndex],
		    [&](glm::vec4 value) { weights[set].push_back(value); });
	}
	const std::size_t first = near(heads, {0.0f, 1.5f, 0.0f});
	REQUIRE(first < heads.size());
	std::map<std::uint16_t, float> kept;
	for (const std::size_t set : {0u, 1u})
		for (glm::length_t slot = 0; slot < 4; ++slot)
			if (weights[set][first][slot] > 0.0f)
				kept[joints[set][first][slot]] = weights[set][first][slot];
	CHECK(kept.size() == 8);
	float total = 0.0f;
	for (const auto &[joint, weight] : kept)
		total += weight;
	CHECK(total == doctest::Approx(1.0f).epsilon(1e-3));
	const auto headNode =
	    std::ranges::find(asset.nodes, std::string_view{"head_lod0_mesh"}, &fastgltf::Node::name);
	REQUIRE(headNode != asset.nodes.end());
	const auto &skinJoints = asset.skins[headNode->skinIndex.value()].joints;
	for (const auto &[joint, weight] : kept)
		CHECK(asset.nodes[skinJoints[joint]].name != "j8");

	// jaw_open moves the third corner alone, a centimetre forward, sparse in the cooked file.
	const auto &target = asset.accessors[head.targets[0][0].accessorIndex];
	REQUIRE(target.sparse);
	CHECK(target.sparse->count == 1);
	std::vector<glm::vec3> deltas;
	fastgltf::iterateAccessor<glm::vec3>(
	    asset, target, [&](glm::vec3 value) { deltas.push_back(value); });
	const std::size_t third = near(heads, {0.0f, 1.55f, 0.0f});
	REQUIRE(third < heads.size());
	CHECK(glm::length(deltas[third] - glm::vec3{0.0f, 0.0f, 0.01f}) < 1e-6f);
	CHECK(
	    std::ranges::count_if(
	        deltas, [](const glm::vec3 &delta) { return delta != glm::vec3{0.0f}; }) == 1);

	// The head binds the library material its source names; the body none.
	REQUIRE(head.materialIndex);
	CHECK(file->LibraryMaterial(*head.materialIndex) == "materials/panel.material.yaml");
	CHECK(!body.materialIndex);
}


TEST_CASE(
    "A MetaHuman's head and body rigs cook beside its model, in metres, as the engine evaluates them")
{
	const Fixture fixture{"metahuman-rig"};
	const fs::path person = fixture.source / "models" / "person";
	WriteMetaHuman(person, "", WriteJawRig);
	const Cook::CookReport report = fixture.Run();
	REQUIRE(report.refusals.empty());
	const fs::path output = fixture.output / "models" / "person";
	const auto pHead =
	    Animation::ControlRig::Read(Core::ReadFile(output / "person.head.rig"), "person.head.rig");
	const auto pBody =
	    Animation::ControlRig::Read(Core::ReadFile(output / "person.body.rig"), "person.body.rig");
	CHECK(pHead->Controls() == std::vector<std::string>{"CTRL_expressions.jawOpen"});
	CHECK(pHead->Shapes() == std::vector<std::string>{"jaw_open"});
	CHECK(pHead->Joints().size() == 10);
	CHECK(pBody->Controls().empty());
	CHECK(pBody->Joints() == std::vector<std::string>{"root", "pelvis"});

	// j1 stands 5 cm over the pelvis and jawOpen lowers it 2 cm a unit; in metres, and turned about X.
	Animation::ControlRigState state{pHead};
	state.SetControl(0, 1.0f);
	state.Evaluate();
	REQUIRE(state.Joints().size() == 1);
	CHECK(state.Joints()[0].joint == 1);
	CHECK(state.Joints()[0].translation.y == doctest::Approx(0.03f));
	CHECK(
	    std::abs(
	        glm::dot(
	            state.Joints()[0].rotation, glm::angleAxis(glm::radians(10.0f), glm::vec3{1, 0, 0}))) ==
	    doctest::Approx(1.0f));
	CHECK(state.ShapeWeights()[0] == doctest::Approx(1.0f));

	// The same DNA gives the same bytes.
	CHECK(
	    Cook::MetaHumanRig(person / "person-head.dna", "person-head.dna", "person.metahuman.yaml") ==
	    Core::ReadFile(output / "person.head.rig"));
}

TEST_CASE(
    "A MetaHuman's clips of controls cook to channels on its head, which drive its rig and its wrinkle "
    "regions")
{
	const Fixture fixture{"metahuman-clips"};
	const fs::path person = fixture.source / "models" / "person";
	WriteMetaHuman(
	    person,
	    "clips:\n  - name: talk\n    tracks:\n      - control: CTRL_expressions.jawOpen\n"
	    "        times: [0, 1]\n        values: [0, 1]\n"
	    "wrinkleRegions:\n  head: ['', head_wm1_normal.head_wm1_jawOpen]\n",
	    WriteJawRig);
	const Cook::CookReport report = fixture.Run();
	REQUIRE(report.refusals.empty());
	const fs::path output = fixture.output / "models" / "person";
	const Animation::Rig rig = Animation::ReadGltfRig(
	    *Geometry::GltfFile::Parse(Core::ReadFile(output / "person.glb"), "person.glb"));
	const auto named = [&](std::string_view name)
	{
		return static_cast<std::size_t>(std::ranges::find(rig.nodeNames, name) - rig.nodeNames.begin());
	};
	const auto head =
	    std::ranges::find(rig.meshes, named("head_lod0_mesh"), &Animation::RigMesh::nodeIndex);
	REQUIRE(head != rig.meshes.end());
	CHECK(head->shapes == std::vector<std::string>{"jaw_open", "ctrl.CTRL_expressions.jawOpen"});
	REQUIRE(Animation::FindClip(rig.clips, "talk") != nullptr);

	// Halfway through talk, jawOpen at 0.5 lowers j1 a centimetre from its 5 cm over the pelvis, and
	// weighs jaw_open half.
	Animation::ControlRigComponent controlRigs;
	controlRigs.rigs.push_back(
	    Animation::BindControlRig(
	        rig,
	        Animation::ControlRig::Read(Core::ReadFile(output / "person.head.rig"), "person.head.rig"),
	        1));
	Animation::AnimationPlayerComponent player;
	player.clipName = "talk";
	Animation::SkeletonComponent skeleton;
	Animation::PoseRig(rig, &player, nullptr, nullptr, nullptr, 0.5f, skeleton, nullptr, &controlRigs);
	CHECK(skeleton.pose.nodes[named("j1")].translation.y == doctest::Approx(0.04f));
	const auto mesh = static_cast<std::size_t>(head - rig.meshes.begin());
	CHECK(skeleton.meshes[mesh].weights[0] == doctest::Approx(0.5f));

	// Its wrinkle regions as its source names them, the second weighed by its map, as jawOpen is.
	REQUIRE(head->regions.size() == 2);
	CHECK(head->regions[0].name.empty());
	CHECK(head->regions[1].name == "head_wm1_normal.head_wm1_jawOpen");
	CHECK(skeleton.meshes[mesh].regions == std::vector<float>{0.0f, 0.5f});

	// A control neither DNA has, and a track whose times fall back, are refused.
	WriteText(
	    person / "person.metahuman.yaml",
	    "body: person-body.dna\nhead: person-head.dna\nclips:\n  - name: talk\n    tracks:\n"
	    "      - {control: CTRL_expressions.wink, times: [0], values: [1]}\n");
	CHECK(
	    Test::Contains(
	        fixture.Run().refusals, "keys CTRL_expressions.wink, a control neither DNA has"));
	WriteText(
	    person / "person.metahuman.yaml",
	    "body: person-body.dna\nhead: person-head.dna\nclips:\n  - name: talk\n    tracks:\n"
	    "      - {control: CTRL_expressions.jawOpen, times: [1, 0], values: [0, 1]}\n");
	CHECK(Test::Contains(fixture.Run().refusals, "not negative and rising"));
	WriteText(
	    person / "person.metahuman.yaml",
	    "body: person-body.dna\nhead: person-head.dna\nclips:\n  - tracks: []\n");
	CHECK(Test::Contains(fixture.Run().refusals, "its clips are not each a name and a list of tracks"));

	// A clip with no track is refused, alone and beside a clip with one.
	WriteText(
	    person / "person.metahuman.yaml",
	    "body: person-body.dna\nhead: person-head.dna\nclips:\n  - name: empty\n    tracks: []\n");
	CHECK(Test::Contains(fixture.Run().refusals, "its clips have empty, which keys no control"));
	WriteText(
	    person / "person.metahuman.yaml",
	    "body: person-body.dna\nhead: person-head.dna\nclips:\n  - name: talk\n    tracks:\n"
	    "      - {control: CTRL_expressions.jawOpen, times: [0, 1], values: [0, 1]}\n"
	    "  - name: empty\n    tracks: []\n");
	CHECK(Test::Contains(fixture.Run().refusals, "its clips have empty, which keys no control"));

	// Wrinkle regions for a mesh neither DNA has, or named for a map neither has, are refused.
	WriteText(
	    person / "person.metahuman.yaml",
	    "body: person-body.dna\nhead: person-head.dna\nwrinkleRegions:\n  tail: ['']\n");
	CHECK(Test::Contains(fixture.Run().refusals, "wrinkle regions for tail, a mesh neither DNA has"));
	WriteText(
	    person / "person.metahuman.yaml",
	    "body: person-body.dna\nhead: person-head.dna\nwrinkleRegions:\n  head: [head_cm1_color]\n");
	CHECK(
	    Test::Contains(
	        fixture.Run().refusals, "head_cm1_color of head is no animated map either DNA has"));
	WriteText(
	    person / "person.metahuman.yaml",
	    "body: person-body.dna\nhead: person-head.dna\nwrinkleRegions:\n  head: x\n");
	CHECK(
	    Test::Contains(fixture.Run().refusals, "wrinkleRegions are not a map of mesh names to lists"));
}


TEST_CASE(
    "A clip file dropped into a MetaHuman's clips folder is cooked into its model by the next cook")
{
	const Fixture fixture{"metahuman-clip-files"};
	const fs::path person = fixture.source / "models" / "person";
	WriteMetaHuman(person, "", WriteJawRig);
	REQUIRE(fixture.Run().refusals.empty());
	const std::string metaHuman = "models/person/person.metahuman.yaml";
	const auto clipsOf = [&]
	{
		return Animation::ReadGltfRig(
		           *Geometry::GltfFile::Parse(
		               Core::ReadFile(fixture.output / "models/person/person.glb"), "person.glb"))
		    .clips;
	};
	CHECK(clipsOf().empty());

	// As export-face-clip.py writes it, JSON being YAML.
	const std::string track =
	    R"({"control": "CTRL_expressions.jawOpen", "times": [0.0, 1.0], "values": [0.0, 1.0]})";
	WriteText(
	    person / "person.clips/hail.yaml",
	    R"({"clips": [{"name": "hail", "tracks": [)" + track + "]}]}");
	const Cook::CookReport added = fixture.Run();
	CHECK(added.refusals.empty());
	CHECK(std::ranges::find(added.cooked, metaHuman) != added.cooked.end());
	CHECK(Animation::FindClip(clipsOf(), "hail") != nullptr);
	CHECK(!fs::exists(fixture.output / "models/person/person.clips/hail.yaml"));
	const Cook::CookReport same = fixture.Run();
	CHECK(std::ranges::find(same.skipped, metaHuman) != same.skipped.end());

	// Another line, then one taken away.
	WriteText(
	    person / "person.clips/bye.yaml", R"({"clips": [{"name": "bye", "tracks": [)" + track + "]}]}");
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(clipsOf().size() == 2);
	fs::remove(person / "person.clips/hail.yaml");
	REQUIRE(fixture.Run().refusals.empty());
	CHECK(clipsOf().size() == 1);

	// Refused: a name two files give, and a file of more than clips.
	WriteText(
	    person / "person.clips/again.yaml",
	    R"({"clips": [{"name": "bye", "tracks": [)" + track + "]}]}");
	CHECK(
	    Test::Contains(fixture.Run().refusals, "its clip bye is named again in person.clips/bye.yaml"));
	WriteText(person / "person.clips/again.yaml", "body: x\n");
	CHECK(
	    Test::Contains(
	        fixture.Run().refusals, "person.clips/again.yaml: it is not a map of clips alone"));
}


TEST_CASE("A clip that does not key a quaternion's w leaves it at 1, where the rig starts it")
{
	const Fixture fixture{"metahuman-clips-identity"};
	const fs::path person = fixture.source / "models" / "person";
	WriteMetaHuman(
	    person,
	    "clips:\n  - name: tilt\n    tracks:\n"
	    "      - {control: j1.qw, times: [0, 1], values: [0.5, 0.5]}\n"
	    "  - name: talk\n    tracks:\n"
	    "      - {control: CTRL_expressions.jawOpen, times: [0, 1], values: [0, 1]}\n",
	    WriteTwistRig);
	const Cook::CookReport report = fixture.Run();
	REQUIRE(report.refusals.empty());
	const Animation::Rig rig = Animation::ReadGltfRig(*Geometry::GltfFile::Parse(
	    Core::ReadFile(fixture.output / "models" / "person" / "person.glb"), "person.glb"));
	const auto head = std::ranges::find_if(
	    rig.meshes, [](const Animation::RigMesh &mesh) { return !mesh.shapes.empty(); });
	REQUIRE(head != rig.meshes.end());
	const auto shape =
	    static_cast<std::size_t>(std::ranges::find(head->shapes, "ctrl.j1.qw") - head->shapes.begin());
	REQUIRE(shape < head->shapes.size());
	const Animation::Clip *pTalk = Animation::FindClip(rig.clips, "talk");
	const Animation::Clip *pTilt = Animation::FindClip(rig.clips, "tilt");
	REQUIRE(pTalk != nullptr);
	REQUIRE(pTilt != nullptr);
	const auto weight = [&](const Animation::Clip &clip)
	{
		const auto track = std::ranges::find(clip.tracks, shape, &Animation::Track::shape);
		REQUIRE(track != clip.tracks.end());
		return track->values.front().x;
	};
	CHECK(weight(*pTalk) == doctest::Approx(1.0f));
	CHECK(weight(*pTilt) == doctest::Approx(0.5f));
}


TEST_CASE(
    "A MetaHuman's levels cook to a group of nodes each, with a skin of the joints its level lists")
{
	const Fixture fixture{"metahuman-levels"};
	const fs::path person = fixture.source / "models" / "person";
	WriteMetaHumanLevels(person);
	const Cook::CookReport report = fixture.Run();
	REQUIRE(report.refusals.empty());
	const std::vector<std::byte> bytes =
	    Core::ReadFile(fixture.output / "models" / "person" / "person.glb");
	const auto file = Geometry::GltfFile::Parse(bytes, "person.glb");
	const fastgltf::Asset &asset = file->Asset();
	const auto nodeOf = [&](std::string_view name)
	{
		const auto found = std::ranges::find(asset.nodes, name, &fastgltf::Node::name);
		REQUIRE(found != asset.nodes.end());
		return static_cast<std::uint32_t>(found - asset.nodes.begin());
	};
	const auto skinJoints = [&](std::string_view name)
	{ return asset.skins[asset.nodes[nodeOf(name)].skinIndex.value()].joints.size(); };

	// Each mesh's two levels are a group, a mesh's name less its level's mark its group's.
	const auto groups = file->LevelGroups();
	REQUIRE(groups.size() == 2);
	CHECK(groups[0].name == "body_mesh");
	CHECK(groups[0].nodes == std::vector{nodeOf("body_lod0_mesh"), nodeOf("body_lod1_mesh")});
	CHECK(groups[1].name == "head_mesh");
	CHECK(groups[1].nodes == std::vector{nodeOf("head_lod0_mesh"), nodeOf("head_lod1_mesh")});
	CHECK(groups[0].errors[1] == 0.0f);

	// The head's second level lacks the fourth corner, 5 cm off the first level's triangle.
	CHECK(groups[1].errors[1] == doctest::Approx(0.05f).epsilon(1e-3));

	// A level's skin holds the joints its level lists and any its meshes weigh, and a mesh is one
	// level.
	CHECK(skinJoints("body_lod0_mesh") == 2);
	CHECK(skinJoints("body_lod1_mesh") == 1);
	CHECK(skinJoints("head_lod0_mesh") == 6);
	CHECK(skinJoints("head_lod1_mesh") == 4);
	for (const fastgltf::Node &node : asset.nodes)
		if (node.meshIndex)
			CHECK(file->Levels(*node.meshIndex).size() == 1);

	// The shape is the first level's; the second's vertex that weighs j5 has it, the skin's fourth
	// joint.
	const fastgltf::Primitive &coarse = MeshPrimitive(asset, "head_lod1_mesh");
	CHECK(MeshPrimitive(asset, "head_lod0_mesh").targets.size() == 1);
	CHECK(coarse.targets.empty());
	std::vector<glm::vec3> vertices;
	std::vector<glm::u16vec4> joints;
	std::vector<glm::vec4> weights;
	fastgltf::iterateAccessor<glm::vec3>(
	    asset, asset.accessors[coarse.findAttribute("POSITION")->accessorIndex],
	    [&](glm::vec3 value) { vertices.push_back(value); });
	fastgltf::iterateAccessor<glm::u16vec4>(
	    asset, asset.accessors[coarse.findAttribute("JOINTS_0")->accessorIndex],
	    [&](glm::u16vec4 value) { joints.push_back(value); });
	fastgltf::iterateAccessor<glm::vec4>(
	    asset, asset.accessors[coarse.findAttribute("WEIGHTS_0")->accessorIndex],
	    [&](glm::vec4 value) { weights.push_back(value); });
	const auto corner = std::ranges::find_if(
	    vertices, [](const glm::vec3 &value)
	    { return glm::length(value - glm::vec3{0.0f, 1.5f, 0.0f}) < 1e-5f; });
	REQUIRE(corner != vertices.end());
	const auto at = static_cast<std::size_t>(corner - vertices.begin());
	CHECK(weights[at][0] + weights[at][1] + weights[at][2] == doctest::Approx(1.0f));
	CHECK(weights[at][0] == doctest::Approx(0.5f));
	CHECK(joints[at][0] == 1);
	CHECK(joints[at][1] == 2);
	CHECK(joints[at][2] == 3);
	CHECK(weights[at][3] == 0.0f);

	// The same files give the same bytes.
	const Cook::MetaHumanSource source{
	    "person-body.dna", "person-head.dna", {{"head", "panel"}}, {}, {}, {}};
	CHECK(
	    Cook::MetaHumanGlb(source, person, "person.metahuman.yaml") ==
	    Cook::MetaHumanGlb(source, person, "person.metahuman.yaml"));
}


TEST_CASE(
    "A MetaHuman's DNA with a twist of fewer than four inputs is refused, naming it, even with no "
    "clips")
{
	const Fixture fixture{"metahuman-short-twist"};
	const fs::path person = fixture.source / "models" / "person";
	WriteMetaHuman(person, "", [](dna::BinaryStreamWriter &writer) { WriteTwistRigInputs(writer, 3); });
	const Cook::CookReport report = fixture.Run();
	CHECK(Test::Contains(report.refusals, "person-head.dna"));
	CHECK(Test::Contains(report.refusals, "twist 0's inputs are not a quaternion"));
}


TEST_CASE("A MetaHuman's source that names what its DNA lacks, or reads nothing, is refused, naming it")
{
	const Fixture fixture{"metahuman-refused"};
	const fs::path person = fixture.source / "models" / "person";
	WriteMetaHuman(person, "materials:\n  tail: panel\n");
	CHECK(Test::Contains(fixture.Run().refusals, "it binds panel to tail, a mesh neither DNA has"));
	WriteText(
	    person / "person.metahuman.yaml", "body: person-body.dna\nhead: person-head.dna\nhair: x\n");
	CHECK(Test::Contains(fixture.Run().refusals, "it has a key hair"));
	WriteText(person / "person.metahuman.yaml", "body: person-body.dna\nhead: absent.dna\n");
	CHECK(Test::Contains(fixture.Run().refusals, "absent.dna does not read"));
	WriteText(person / "person.metahuman.yaml", "body: person-body.dna\nhead: ../person-head.dna\n");
	CHECK(Test::Contains(fixture.Run().refusals, "which is not a file beside it or below it"));
}


namespace
{
// A glb with each text of its JSON chunk replaced by another, as an artist's rename in Blender is.
std::vector<std::byte> Renamed(
    const std::vector<std::byte> &glb, const std::vector<std::pair<std::string, std::string>> &names)
{
	constexpr std::size_t kHeader = 12;
	constexpr std::size_t kChunkHeader = 8;
	constexpr std::size_t kLengthAt = 8;
	constexpr std::size_t kWord = 4;
	std::uint32_t jsonLength{};
	std::memcpy(&jsonLength, glb.data() + kHeader, sizeof jsonLength);
	std::string json{reinterpret_cast<const char *>(glb.data() + kHeader + kChunkHeader), jsonLength};
	for (const auto &[from, to] : names)
	{
		REQUIRE(json.find(from) != std::string::npos);
		for (std::size_t at = json.find(from); at != std::string::npos;
		     at = json.find(from, at + to.size()))
			json.replace(at, from.size(), to);
	}
	json.append((kWord - (json.size() % kWord)) % kWord, ' ');
	std::vector<std::byte> out(glb.begin(), glb.begin() + kHeader + kChunkHeader);
	const auto length = static_cast<std::uint32_t>(json.size());
	std::memcpy(out.data() + kHeader, &length, sizeof length);
	const auto *pJson = reinterpret_cast<const std::byte *>(json.data());
	out.insert(out.end(), pJson, pJson + json.size());
	out.insert(out.end(), glb.begin() + kHeader + kChunkHeader + jsonLength, glb.end());
	const auto total = static_cast<std::uint32_t>(out.size());
	std::memcpy(out.data() + kLengthAt, &total, sizeof total);
	return out;
}


// The model a MetaHuman's DNAs make, with a control keyed and a wrinkle region, as an artist exports it
// from Blender: person-model.glb beside the DNAs, and the source naming it.
std::vector<std::byte> WriteEditedModel(const fs::path &person)
{
	const Cook::MetaHumanSource source{
	    "person-body.dna",
	    "person-head.dna",
	    {},
	    {{"head", {"head_wm1_normal.head_wm1_jawOpen"}}},
	    {{"talk", {{"CTRL_expressions.jawOpen", {0.0f, 1.0f}, {0.0f, 1.0f}}}}},
	    {}};
	return Cook::MetaHumanGlb(source, person, "person.metahuman.yaml");
}


void UseModel(const fs::path &person, const std::vector<std::byte> &glb)
{
	Write(person / "person-model.glb", glb.data(), glb.size());
	WriteText(
	    person / "person.metahuman.yaml",
	    "body: person-body.dna\nhead: person-head.dna\nmodel: person-model.glb\n");
}
} // namespace


TEST_CASE("A MetaHuman's model edited in Blender is cooked as its model, its rigs beside it")
{
	const Fixture fixture{"metahuman-model"};
	const fs::path person = fixture.source / "models" / "person";
	WriteMetaHuman(person, "", WriteJawRig);
	const std::vector<std::byte> glb = WriteEditedModel(person);
	UseModel(person, glb);
	const Cook::CookReport report = fixture.Run();
	REQUIRE(report.refusals.empty());
	const fs::path output = fixture.output / "models" / "person";

	// A clip file beside a model of its own, which has its own clips, is refused.
	WriteText(person / "person.clips/hail.yaml", "clips: []\n");
	CHECK(
	    Test::Contains(
	        fixture.Run().refusals, "which has its own clips, so person.clips/hail.yaml has none to"));
	fs::remove(person / "person.clips/hail.yaml");
	CHECK(fixture.Run().refusals.empty());

	// It is the MetaHuman's model, and no model of its own as well, and its rigs are written.
	CHECK(
	    std::ranges::find(report.cooked, "models/person/person.metahuman.yaml") != report.cooked.end());
	CHECK(std::ranges::find(report.cooked, "models/person/person-model.glb") == report.cooked.end());
	CHECK(!fs::exists(output / "person-model.glb"));
	CHECK(fs::exists(output / "person.head.rig"));
	CHECK(fs::exists(output / "person.body.rig"));
	const auto file = Geometry::GltfFile::Parse(Core::ReadFile(output / "person.glb"), "person.glb");
	const auto head = std::ranges::find(file->Asset().meshes, "head_lod0_mesh", &fastgltf::Mesh::name);
	REQUIRE(head != file->Asset().meshes.end());
	CHECK(
	    file->TargetNames(static_cast<std::size_t>(head - file->Asset().meshes.begin())) ==
	    std::vector<std::string>{"jaw_open", "ctrl.CTRL_expressions.jawOpen"});

	// A model that drops the head's mesh, for a prop, is kept: an edited model may drop a level.
	UseModel(person, Renamed(glb, {{"\"head_lod0_mesh\"", "\"wig\""}}));
	REQUIRE(fixture.Run().refusals.empty());
}


TEST_CASE("A MetaHuman's model whose names depart from its DNA is refused, naming each")
{
	const Fixture fixture{"metahuman-model-refused"};
	const fs::path person = fixture.source / "models" / "person";
	WriteMetaHuman(person, "", WriteJawRig);
	const std::vector<std::byte> glb = WriteEditedModel(person);
	const auto refusals = [&](const std::vector<std::pair<std::string, std::string>> &names)
	{
		UseModel(person, Renamed(glb, names));
		return fixture.Run().refusals;
	};
	const std::string where =
	    "models/person/person.metahuman.yaml: its model models/person/person-model.glb does not match";

	// A joint renamed is missing under its name and extra under the new one.
	auto refused = refusals({{"\"j2\"", "\"j2x\""}});
	CHECK(Test::Contains(refused, where));
	CHECK(Test::Contains(refused, "its skins lack joint j2, which a DNA lists"));
	CHECK(Test::Contains(refused, "its skins have joint j2x, which neither DNA names"));

	// A shape renamed, and a control a DNA lacks.
	refused = refusals({{"\"jaw_open\"", "\"jaw_openx\""}});
	CHECK(
	    Test::Contains(
	        refused, "mesh head_lod0_mesh lacks shape jaw_open, a channel of its DNA's mesh"));
	CHECK(
	    Test::Contains(refused, "mesh head_lod0_mesh has shape jaw_openx, which is none of its DNA's"));
	refused = refusals({{"ctrl.CTRL_expressions.jawOpen", "ctrl.CTRL_expressions.wink"}});
	CHECK(Test::Contains(refused, "mesh head_lod0_mesh has shape ctrl.CTRL_expressions.wink"));

	// A wrinkle region that is no animated map of either DNA.
	refused = refusals({{"head_wm1_normal.head_wm1_jawOpen", "head_cm1_color"}});
	CHECK(
	    Test::Contains(
	        refused,
	        "mesh head_lod0_mesh has wrinkle region head_cm1_color, which is no animated map either "
	        "DNA has"));

	// A mesh named as a level of a mesh the DNAs lack, as Blender names a copy.
	refused = refusals({{"\"head_lod0_mesh\"", "\"head_lod0_mesh.001\""}});
	CHECK(
	    Test::Contains(
	        refused, "it has mesh head_lod0_mesh.001, named as a level of a mesh neither DNA has"));

	// Every joint renamed names the first twenty and counts the rest.
	std::vector<std::pair<std::string, std::string>> all;
	for (const char *joint : {"root", "pelvis", "j1", "j2", "j3", "j4", "j5", "j6", "j7", "j8", "j9"})
		all.emplace_back(std::format("\"{}\"", joint), std::format("\"{}x\"", joint));
	refused = refusals(all);
	CHECK(Test::Contains(refused, "its skins lack joint j1, which a DNA lists"));
	CHECK(Test::Contains(refused, "; and 2 more"));

	// A model that is not there, and one beside the materials, wrinkle regions or clips it has of its
	// own.
	WriteText(
	    person / "person.metahuman.yaml",
	    "body: person-body.dna\nhead: person-head.dna\nmodel: absent.glb\n");
	CHECK(Test::Contains(fixture.Run().refusals, "absent.glb"));
	for (const char *beside :
	     {"materials:\n  head: panel\n", "wrinkleRegions:\n  head: ['']\n",
	      "clips:\n  - name: x\n    tracks:\n      - {control: c, times: [0], values: [0]}\n"})
	{
		WriteText(
		    person / "person.metahuman.yaml",
		    std::string{"body: person-body.dna\nhead: person-head.dna\nmodel: person-model.glb\n"} +
		        beside);
		CHECK(
		    Test::Contains(
		        fixture.Run().refusals, "it names a model, person-model.glb, which has its own"));
	}
	WriteText(
	    person / "person.metahuman.yaml", "body: person-body.dna\nhead: person-head.dna\nmodel: ''\n");
	CHECK(Test::Contains(fixture.Run().refusals, "its model is empty"));
}


TEST_CASE("The cook's thread budget lends a loop inside another the threads left free, and no more")
{
	// Each body waits, up to a second, for another under way beside it, and the most under way at once
	// is counted.
	std::atomic<int> inside{0};
	std::atomic<int> most{0};
	const auto body = [&](std::size_t)
	{
		const int now = ++inside;
		for (int seen = most; seen < now && !most.compare_exchange_weak(seen, now);) {}
		const auto until = std::chrono::steady_clock::now() + std::chrono::seconds{1};
		while (inside < 2 && std::chrono::steady_clock::now() < until)
			std::this_thread::yield();
		std::this_thread::sleep_for(std::chrono::milliseconds{2});
		--inside;
	};
	Cook::ThreadBudget budget{3};

	// Four sources of eight targets each: never more under way than the budget and its caller.
	budget.ParallelFor(4, [&](std::size_t) { budget.ParallelFor(8, body); });
	CHECK(most <= 4);

	// One source alone takes no thread for itself, and its targets borrow those returned.
	most = 0;
	budget.ParallelFor(1, [&](std::size_t) { budget.ParallelFor(8, body); });
	CHECK(most >= 2);

	CHECK_THROWS_WITH_AS(
	    budget.ParallelFor(
	        8,
	        [](std::size_t index)
	        {
		        if (index == 3)
			        throw std::runtime_error{"target 3"};
	        }),
	    "target 3", std::runtime_error);
}


namespace
{
constexpr int kTerrainTile = 8;
constexpr int kTerrainCluster = 2 * kTerrainTile;


// A terrain of two clusters of two by two tiles that meet along z = 0, one of them behind the origin,
// its heights a slope with a bump that may be put anywhere.
struct Hills
{
	explicit Hills(const char *name) : fixture{name}
	{
		AddMaterial("grass");
		WriteSource("[{material: grass}]");
		Write();
	}


	void AddMaterial(const std::string &name, std::string_view ground = "[4, 0, 0, 0]") const
	{
		WriteText(
		    fixture.source / "materials" / "ground" / (name + ".material.yaml"),
		    std::format(
		        "version: 1\nprogram: mesh\nparameters:\n  - {{name: metallicRoughness, value: [0, "
		        "0.5, 0, "
		        "0]}}\n  - {{name: ground, value: {}}}\ntextures:\n  - {{slot: baseColor, path: "
		        "textures/ground/{}-color.png}}\n",
		        ground, name));
		WritePng(fixture.source / "textures" / "ground" / (name + "-color.png"), 0);
	}


	void WriteSource(std::string_view materials) const
	{
		WriteText(
		    Source(),
		    std::format(
		        "version: 1\nlowest: -8\nhighest: 24\nspacing: 2\nsquares: 8\ntiles: 2\nerror: 0.01\n"
		        "materials: {}\n",
		        materials));
	}


	fs::path Source() const
	{
		return fixture.source / "terrain" / "hills.terrain.yaml";
	}


	// Paint of a material over the cluster of a row, whole over the texels from and to, theirs over the
	// whole terrain, and nowhere else.
	void Paint(
	    const std::string &material, int row, glm::ivec2 from, glm::ivec2 to, int texels = 2) const
	{
		const int across = kTerrainCluster * texels;
		std::vector<std::uint16_t> paint;
		for (int z = row * across; z < (row + 1) * across; ++z)
			for (int x = 0; x < across; ++x)
				paint.push_back(x >= from.x && x < to.x && z >= from.y && z < to.y ? 65535 : 0);
		WritePng16(
		    fixture.source / "terrain" / "hills" / material / std::format("r{}-c0.png", row), paint,
		    static_cast<std::uint32_t>(across));
	}


	void Write(int bumpX = 1000, int bumpZ = 1000) const
	{
		for (const int row : {-1, 0})
			WriteCluster(row, bumpX, bumpZ);
	}


	void WriteCluster(int row, int bumpX, int bumpZ) const
	{
		std::vector<std::uint16_t> heights;
		for (int z = row * kTerrainCluster; z <= (row + 1) * kTerrainCluster; ++z)
			for (int x = 0; x <= kTerrainCluster; ++x)
				heights.push_back(Height(x, z, bumpX, bumpZ));
		WritePng16(Image(row), heights, kTerrainCluster + 1);
	}


	static std::uint16_t Height(int x, int z, int bumpX = 1000, int bumpZ = 1000)
	{
		return static_cast<std::uint16_t>(
		    30000 + (x * 40) + (z * z * 9) + (x == bumpX && z == bumpZ ? 2000 : 0));
	}


	fs::path Image(int row) const
	{
		return fixture.source / "terrain" / "hills" / std::format("r{}-c0.png", row);
	}


	Geometry::TerrainIndex Index() const
	{
		return Serialise::YamlArchive::Read<Geometry::TerrainIndex>(
		    ReadText(fixture.output / "defs" / "terrain" / "hills.yaml"),
		    Serialise::FormatVersion{Geometry::kTerrainIndexVersion});
	}

	Fixture fixture;
};


std::vector<std::string> Sorted(std::vector<std::string> names)
{
	std::ranges::sort(names);
	return names;
}


// What was cooked but the far images and their materials, sorted, and those alone.
std::vector<std::string> Near(std::vector<std::string> names)
{
	std::erase_if(names, [](const std::string &name) { return name.find("far") != name.npos; });
	return Sorted(std::move(names));
}


std::vector<std::string> Far(std::vector<std::string> names)
{
	std::erase_if(names, [](const std::string &name) { return name.find("far") == name.npos; });
	return Sorted(std::move(names));
}
} // namespace


TEST_CASE("The cook makes a terrain's tiles, its clusters' collision and an index of both")
{
	const Hills hills{"hills"};
	WriteText(hills.fixture.source / "groups/terrain/hills/r0-c0.yaml", "version: 3\nentities: []\n");
	const fs::path &output = hills.fixture.output;
	const Cook::CookReport report = hills.fixture.Run();
	CHECK(report.refusals.empty());

	const Geometry::TerrainIndex index = hills.Index();
	CHECK(index.start == glm::dvec2{0.0, -32.0});
	CHECK(index.spacing == 2.0f);
	REQUIRE(index.clusters.size() == 2);
	CHECK(index.clusters[0].row == -1);
	CHECK(index.clusters[0].collision == "collision/terrain/hills/r-1-c0.collision");
	CHECK(Geometry::PlaceOf(index, index.clusters[0]) == glm::dvec3{0.0, 0.0, -32.0});
	REQUIRE(index.clusters[0].tiles.size() == 4);
	CHECK(index.clusters[0].tiles[1].model == "models/terrain/hills/r-2-c1.glb");
	CHECK(Geometry::PlaceOf(index, index.clusters[0].tiles[1]) == glm::dvec3{16.0, 0.0, -32.0});
	CHECK(index.clusters[1].tiles[3].model == "models/terrain/hills/r1-c1.glb");

	// What stands for a cluster far off, its box and the group placed on it.
	CHECK(index.clusters[0].far == "models/terrain/hills/far-r-1-c0.glb");
	CHECK(index.clusters[0].groups.empty());
	CHECK(index.clusters[1].groups == std::vector<std::string>{"groups/terrain/hills/r0-c0.yaml"});
	const Physics::HeightField range{0, 2.0f, -8.0f, 24.0f, {}};
	CHECK(index.clusters[0].lowest == Physics::HeightOf(range, Hills::Height(0, 0)));
	CHECK(
	    index.clusters[0].highest ==
	    Physics::HeightOf(range, Hills::Height(kTerrainCluster, -kTerrainCluster)));
	CHECK(index.clusters[0].least == glm::vec3{0.0f, index.clusters[0].lowest, 0.0f});
	const auto relief = Geometry::ReliefOf(index);
	REQUIRE(relief);
	CHECK(relief->start == index.start);
	CHECK(relief->cell == 0.5);
	const auto heightAt = [&](int x, int z) { return Physics::HeightOf(range, Hills::Height(x, z)); };
	CHECK(relief->heights.front() == doctest::Approx(heightAt(0, -kTerrainCluster)).epsilon(0.001));
	CHECK(
	    relief->heights.back() == doctest::Approx(
	                                  (heightAt(kTerrainCluster, kTerrainCluster) +
	                                   heightAt(kTerrainCluster - 1, kTerrainCluster) +
	                                   heightAt(kTerrainCluster, kTerrainCluster - 1) +
	                                   heightAt(kTerrainCluster - 1, kTerrainCluster - 1)) /
	                                  4.0f)
	                                  .epsilon(0.001));
	CHECK(index.clusters[0].greatest == glm::vec3{32.0f, index.clusters[0].highest, 32.0f});
	for (const Geometry::TerrainCluster &cluster : index.clusters)
	{
		const fs::path path = output / cluster.far;
		const auto far = Geometry::GltfFile::Parse(Core::ReadFile(path), cluster.far);
		CHECK(
		    Geometry::ReadMeshletFile(
		        Core::ReadFile(fs::path{path}.replace_extension(".meshlets")), cluster.far)
		        .cookKey == far->CookKey());
	}
	CHECK(fs::exists(output / "materials/terrain/hills/far-r-1-c0.material.yaml"));

	// Each tile from its own corner, its vertices the heights that collide.
	for (const Geometry::TerrainCluster &cluster : index.clusters)
	{
		const auto shape =
		    Physics::ReadCollisionFile(Core::ReadFile(output / cluster.collision), cluster.collision);
		REQUIRE(shape.parts.size() == 1);
		REQUIRE(shape.parts[0].heightField);
		const Physics::HeightField &field = *shape.parts[0].heightField;
		const std::vector<std::optional<float>> heights =
		    Physics::SampleHeights(cluster.collision, shape.parts[0]);
		CHECK(field.samples == kTerrainCluster + 1);
		CHECK(field.spacing == 2.0f);
		for (const Geometry::TerrainTile &tile : cluster.tiles)
		{
			CAPTURE(tile.model);
			const fs::path path = output / tile.model;
			const auto model = Geometry::GltfFile::Parse(Core::ReadFile(path), tile.model);
			const auto meshlets = Geometry::ReadMeshletFile(
			    Core::ReadFile(fs::path{path}.replace_extension(".meshlets")), tile.model);
			CHECK(meshlets.cookKey == model->CookKey());
			const auto &asset = model->Asset();
			const auto &primitive = asset.meshes.at(0).primitives.at(0);
			std::size_t vertices = 0;
			fastgltf::iterateAccessor<glm::vec3>(
			    asset, asset.accessors[primitive.findAttribute("POSITION")->accessorIndex],
			    [&](const glm::vec3 &position)
			    {
				    const auto x = static_cast<int>(position.x / 2.0f);
				    const auto z = static_cast<int>(position.z / 2.0f);
				    const int along = x + (tile.column * kTerrainTile);
				    const int down = z + (tile.row * kTerrainTile);
				    const int inCluster = down - (cluster.row * kTerrainCluster);
				    const std::uint16_t sample = Hills::Height(along, down);
				    const auto index =
				        static_cast<std::size_t>((inCluster * (kTerrainCluster + 1)) + along);
				    CHECK(position.y == Physics::HeightOf(field, sample));
				    CHECK(std::abs(heights.at(index).value() - position.y) <= 0.001f);
				    ++vertices;
			    });
			CHECK(vertices >= 4 * kTerrainTile);
		}
	}

	// Its sources are neither copied nor cooked as images.
	CHECK_FALSE(fs::exists(output / "terrain"));

	// Nothing again for the same sources, and the same bytes for a new output.
	CHECK(hills.fixture.Run().cooked.empty());
	(void)Cook::CookTree(hills.fixture.source, hills.fixture.root / "again");
	for (const Geometry::TerrainCluster &cluster : index.clusters)
	{
		CHECK(
		    Core::ReadFile(output / cluster.collision) ==
		    Core::ReadFile(hills.fixture.root / "again" / cluster.collision));
		CHECK(
		    Core::ReadFile(output / cluster.tiles[2].model) ==
		    Core::ReadFile(hills.fixture.root / "again" / cluster.tiles[2].model));
	}
}


TEST_CASE("A change to a terrain cooks the tiles it touches and their cluster's collision alone")
{
	const Hills hills{"hills-change"};
	REQUIRE(hills.fixture.Run().refusals.empty());

	// Inside one tile. The index has the ground's coarse heights.
	hills.Write(4, 4);
	const std::vector<std::string> inside = hills.fixture.Run().cooked;
	CHECK(
	    Near(inside) == std::vector<std::string>{
	                        "collision/terrain/hills/r0-c0.collision", "defs/terrain/hills.yaml",
	                        "models/terrain/hills/r0-c0.glb"});

	// But it may hide the sky from those beside it, and not from the one two rows off.
	CHECK(
	    Far(inside) ==
	    std::vector<std::string>{
	        "materials/terrain/hills/far-r-1-c0.material.yaml",
	        "materials/terrain/hills/far-r0-c0.material.yaml", "models/terrain/hills/far-r0-c0.glb",
	        "textures/terrain/hills/r-1-c0-far.ktx2", "textures/terrain/hills/r-1-c1-far.ktx2",
	        "textures/terrain/hills/r0-c0-far.ktx2", "textures/terrain/hills/r0-c1-far.ktx2",
	        "textures/terrain/hills/r1-c0-far.ktx2", "textures/terrain/hills/r1-c1-far.ktx2"});

	// Beside another's edge, whose slope there it changes: back to how the first was, too.
	hills.Write(7, 12);
	CHECK(
	    Near(hills.fixture.Run().cooked) ==
	    std::vector<std::string>{
	        "collision/terrain/hills/r0-c0.collision", "defs/terrain/hills.yaml",
	        "models/terrain/hills/r0-c0.glb", "models/terrain/hills/r1-c0.glb",
	        "models/terrain/hills/r1-c1.glb"});

	// What it is drawn within is the tiles' alone.
	const fs::path source = hills.Source();
	std::string text = ReadText(source);
	text.replace(text.find("0.01"), 4, "0.02");
	WriteText(source, text);
	CHECK(hills.fixture.Run().cooked.size() == 8);

	// A cluster gone takes what was made of it.
	fs::remove(hills.Image(-1));
	const Cook::CookReport report = hills.fixture.Run();
	CHECK(report.refusals.empty());
	CHECK_FALSE(fs::exists(hills.fixture.output / "models/terrain/hills/r-1-c0.glb"));
	CHECK_FALSE(fs::exists(hills.fixture.output / "models/terrain/hills/r-1-c0.meshlets"));
	CHECK_FALSE(fs::exists(hills.fixture.output / "models/terrain/hills/far-r-1-c0.glb"));
	CHECK_FALSE(fs::exists(hills.fixture.output / "collision/terrain/hills/r-1-c0.collision"));
	CHECK_FALSE(fs::exists(hills.fixture.output / "textures/terrain/hills/far-r-1-c0.ktx2"));
	CHECK(hills.Index().clusters.size() == 1);
}


namespace
{
// A KTX 2 file's texels, level by level, of one that is not encoded.
std::vector<Cook::TextureLevel> Texels(const fs::path &path)
{
	const std::vector<std::byte> bytes = Core::ReadFile(path);
	ktxTexture2 *pTexture = nullptr;
	REQUIRE(
	    ktxTexture2_CreateFromMemory(
	        reinterpret_cast<const ktx_uint8_t *>(bytes.data()), bytes.size(),
	        KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT, &pTexture) == KTX_SUCCESS);
	REQUIRE_FALSE(ktxTexture2_NeedsTranscoding(pTexture));
	std::vector<Cook::TextureLevel> levels;
	for (std::uint32_t index = 0; index < pTexture->numLevels; ++index)
	{
		const std::uint32_t side = pTexture->baseWidth >> index;
		ktx_size_t offset = 0;
		REQUIRE(ktxTexture2_GetImageOffset(pTexture, index, 0, 0, &offset) == KTX_SUCCESS);
		const ktx_uint8_t *pTexels = ktxTexture_GetData(ktxTexture(pTexture)) + offset;
		levels.push_back({side, side, {pTexels, pTexels + (std::size_t{side} * side * 4)}});
	}
	ktxTexture2_Destroy(pTexture);
	return levels;
}


// A terrain of five materials: grass under all, rock where it leans, mud where it is low, and gravel
// and tar painted across the tiles' joins and the clusters'.
void Paint(const Hills &hills)
{
	for (const char *pName : {"rock", "mud", "gravel", "tar"})
		hills.AddMaterial(pName);
	hills.WriteSource(
	    "[{material: grass}, {material: rock, slope: [2, 6]}, {material: mud, surface: earth, height: "
	    "[7.5, 7]}, {material: gravel}, {material: tar, surface: road}]");
	hills.Paint("gravel", -1, {3, -20}, {21, 9});
	hills.Paint("gravel", 0, {3, -20}, {21, 9});
	hills.Paint("tar", 0, {13, 6}, {18, 30});
}


// What a square of a cluster's ground is of, its samples two metres apart.
std::string SurfaceAt(const Physics::ShapeDefinition &ground, int x, int z)
{
	const std::vector<Physics::SurfaceTriangle> triangles = Physics::SurfaceTriangles("ground", ground);
	const auto found = std::ranges::find_if(
	    triangles,
	    [&](const Physics::SurfaceTriangle &triangle)
	    {
		    const glm::vec3 middle =
		        (triangle.corners[0] + triangle.corners[1] + triangle.corners[2]) / 6.0f;
		    return static_cast<int>(middle.x) == x && static_cast<int>(middle.z) == z;
	    });
	return found == triangles.end() ? std::string{} : std::string{found->surface};
}


// What a cooked tile's material says of its layers and weights.
struct Laid
{
	Laid(const Hills &hills, const std::string &tile)
	    : material{Geometry::ReadMaterial(
	          ReadText(hills.fixture.output / "materials/terrain/hills" / (tile + ".material.yaml")),
	          tile)}
	{
		for (const Geometry::MaterialTexture &texture : material.textures)
			if (texture.slot.starts_with("weights"))
				weights.push_back(Texels(hills.fixture.output / texture.path));
			else if (texture.slot.starts_with("color"))
				names.push_back(
				    texture.path.substr(sizeof "textures/ground/" - 1)
				        .substr(0, texture.path.find("-color") - sizeof "textures/ground/" + 1));
	}


	// The weight of a material at a texel of a level.
	int At(const std::string &name, std::size_t level, std::uint32_t row, std::uint32_t column) const
	{
		const auto found = std::ranges::find(names, name);
		if (found == names.end())
			return 0;
		const auto index = static_cast<std::size_t>(found - names.begin());
		const Cook::TextureLevel &read = weights[index / 4][level];
		return read.pixels[(((std::size_t{row} * read.width) + column) * 4) + (index % 4)];
	}

	Geometry::MaterialDefinition material;
	std::vector<std::string> names;
	std::vector<std::vector<Cook::TextureLevel>> weights;
};
} // namespace


TEST_CASE("A terrain's tiles have its materials by slope, height and paint, alike where they meet")
{
	const Hills hills{"hills-paint"};
	Paint(hills);
	const Cook::CookReport report = hills.fixture.Run();
	REQUIRE(report.refusals.empty());

	std::map<std::pair<int, int>, Laid> tiles;
	for (int row = -2; row < 2; ++row)
		for (int column = 0; column < 2; ++column)
			tiles.emplace(std::pair{row, column}, Laid{hills, std::format("r{}-c{}", row, column)});
	const Laid &corner = tiles.at({0, 0});
	CHECK(corner.material.program == "ground");
	CHECK(
	    corner.material.parameters.at(0).value ==
	    glm::vec4{1.0f / 16.0f, corner.names.size(), 1.0f, 0.0f});
	CHECK(corner.material.parameters.at(1).value == glm::vec4{0.25f, 0.0f, 1.0f, 0.5f});
	CHECK(std::ranges::find(corner.names, "gravel") != corner.names.end());
	CHECK(corner.weights.at(0).size() == 3);

	// Painted over all it had, which the paint's middle has none left of.
	CHECK(corner.At("gravel", 0, 4, 8) > 250);
	CHECK(tiles.at({1, 0}).At("gravel", 0, 8, 8) < 5);

	// Either side of each join, at every level, as a device reads them.
	const std::vector<std::string> names{"grass", "rock", "mud", "gravel", "tar"};
	int apart = 0;
	std::size_t compared = 0;
	for (const auto &[place, tile] : tiles)
		for (const bool below : {true, false})
		{
			const auto beside = tiles.find(
			    below ? std::pair{place.first + 1, place.second}
			          : std::pair{place.first, place.second + 1});
			if (beside == tiles.end())
				continue;
			for (std::size_t level = 0; level < 3; ++level)
				for (std::uint32_t along = 0; along < 16u >> level; ++along)
					for (const std::string &name : names)
					{
						const std::uint32_t last = (16u >> level) - 1;
						const int here = below ? tile.At(name, level, last, along)
						                       : tile.At(name, level, along, last);
						const int there = below ? beside->second.At(name, level, 0, along)
						                        : beside->second.At(name, level, along, 0);
						apart = std::max(apart, std::abs(here - there));
						++compared;
					}
		}
	CHECK(compared > 1000);
	CHECK(apart == 0);

	// What a foot meets, a square of two texels a side: tar over gravel, mud by its other name.
	const auto shape = Physics::ReadCollisionFile(
	    Core::ReadFile(hills.fixture.output / "collision/terrain/hills/r0-c0.collision"), "r0-c0");
	const Physics::HeightField &field = *shape.parts.at(0).heightField;
	CHECK(field.surfaces == std::vector<std::string>{"grass", "rock", "earth", "gravel", "road"});
	const auto surface = [&](int x, int z) { return SurfaceAt(shape.parts.at(0), x, z); };
	CHECK(surface(4, 2) == "gravel");
	CHECK(surface(7, 5) == "road");
	CHECK(surface(12, 1) == "earth");
}


TEST_CASE("Two tiles' weights are the same to the byte on the line they meet on, at every level")
{
	Cook::TerrainSource source;
	source.lowest = -8.0f;
	source.highest = 24.0f;
	source.squares = 16;
	source.tiles = 1;
	source.materials = {
	    {"grass", {}, {}, {}},
	    {"rock", {}, glm::vec2{3.0f, 30.0f}, {}},
	    {"dirt", {}, {}, glm::vec2{9.0f, 6.0f}},
	    {"gravel", {}, {}, {}},
	    {"tar", {}, {}, {}}};
	constexpr int kSamples = 17;
	constexpr int kTexels = 32;
	std::map<Cook::GridPlace, std::vector<std::uint16_t>> clusters;
	std::map<Cook::TerrainPaint::Place, std::vector<std::uint8_t>> paint;
	const auto noise = [](int x, int z, int seed)
	{ return std::sin((x * 0.7) + seed) * std::cos((z * 0.9) + (seed * 2)) * 0.5 + 0.5; };
	for (int row = -1; row < 1; ++row)
		for (int column = -1; column < 1; ++column)
		{
			std::vector<std::uint16_t> &heights = clusters[{row, column}];
			for (int z = 0; z < kSamples; ++z)
				for (int x = 0; x < kSamples; ++x)
					heights.push_back(
					    static_cast<std::uint16_t>(
					        30000 + (6000 * noise(x + (column * 16), z + (row * 16), 1))));
			for (const std::size_t material : {3u, 4u})
				for (int texel = 0; texel < kTexels * kTexels; ++texel)
					paint[{material, {row, column}}].push_back(
					    static_cast<std::uint8_t>(
					        255 * noise(
					                  (texel % kTexels) + (column * kTexels),
					                  (texel / kTexels) + (row * kTexels),
					                  static_cast<int>(material))));
		}
	const Cook::TerrainField field{source, clusters, "terrain/test/"};
	const Cook::Roads none{{}, 1.0};
	const Cook::TerrainPaint terrain{source, field, none, paint};
	std::map<Cook::GridPlace, std::vector<std::vector<Cook::TextureLevel>>> tiles;
	const std::vector<std::uint8_t> all{0, 1, 2, 3, 4};
	for (int row = -1; row < 1; ++row)
		for (int column = -1; column < 1; ++column)
		{
			const Cook::TileWeights weights = terrain.Tile({row, column});
			CHECK(Cook::MaterialsOf(weights) == all);
			tiles[{row, column}] = Cook::WeightImages(weights, all);
		}

	std::size_t apart = 0;
	std::size_t uneven = 0;
	for (std::size_t level = 0; level < tiles[{0, 0}][0].size(); ++level)
	{
		const std::uint32_t side = 32u >> level;
		const auto at =
		    [&](const Cook::GridPlace &tile, std::size_t image, std::uint32_t z, std::uint32_t x)
		{
			const auto *pTexel =
			    &tiles.at(tile)[image][level].pixels[((std::size_t{z} * side) + x) * 4];
			return std::array<int, 4>{pTexel[0], pTexel[1], pTexel[2], pTexel[3]};
		};
		for (std::uint32_t along = 0; along < side; ++along)
			for (const std::size_t image : {0u, 1u})
				for (const int other : {-1, 0})
				{
					apart += at({-1, other}, image, side - 1, along) != at({0, other}, image, 0, along);
					apart += at({other, -1}, image, along, side - 1) != at({other, 0}, image, along, 0);
				}
		for (std::uint32_t texel = 0; texel < side * side; ++texel)
		{
			const std::array<int, 4> first = at({0, 0}, 0, texel / side, texel % side);
			const std::array<int, 4> second = at({0, 0}, 1, texel / side, texel % side);
			uneven += first[0] + first[1] + first[2] + first[3] + second[0] != 255 || second[1] != 0;
		}
	}
	CHECK(tiles[{0, 0}][0].size() == 4);
	CHECK(apart == 0);
	CHECK(uneven == 0);
}


namespace
{
// Level ground of tiles of 64 squares of a metre, a tile a cluster, but as heights are given by place.
struct FarField
{
	explicit FarField(const std::function<double(double, double)> &height)
	{
		source.lowest = 0.0f;
		source.highest = 65.535f;
		source.squares = kSquares;
		source.tiles = 1;
		source.materials = {{"grass", {}, {}, {}}, {"rock", {}, {}, {}}};
		std::map<Cook::GridPlace, std::vector<std::uint16_t>> clusters;
		for (const int column : {0, 1})
			for (int z = 0; z <= kSquares; ++z)
				for (int x = 0; x <= kSquares; ++x)
					clusters[{0, column}].push_back(
					    static_cast<std::uint16_t>(
					        std::lround(1000 * height(x + (column * kSquares), z))));
		field.emplace(source, std::move(clusters), "terrain/test/");
	}

	static constexpr int kSquares = 64;
	Cook::TerrainSource source;
	std::optional<Cook::TerrainField> field;
};


// A repeat of 4 m of a colour, 32 texels a side, but for one spot of white, a 64th of it.
Cook::FarMaterial Spotted(const glm::vec3 &colour, float occlusion)
{
	Cook::FarMaterial material{4.0, 0.1f, 32, 32, {}, occlusion};
	for (int texel = 0; texel < 32 * 32; ++texel)
	{
		const bool spot = texel % 32 < 4 && texel / 32 < 4;
		material.texels.emplace_back(spot ? glm::vec3{1.0f} : colour, spot ? 1.0f : 0.5f);
	}
	return material;
}
} // namespace


TEST_CASE("Ground from far off is its materials' mean, repeats nothing, and is alike where tiles meet")
{
	const FarField ground{[](double, double) { return 8.0; }};
	const std::array<Cook::FarMaterial, 2> materials{
	    Spotted({0.1f, 0.2f, 0.05f}, 0.5f), Spotted({0.3f, 0.1f, 0.2f}, 1.0f)};
	const std::array<const Cook::FarMaterial *, 2> made{&materials[0], &materials[1]};
	const std::vector<std::uint8_t> both{0, 1};
	const std::vector<float> sky(65 * 65, 0.5f);
	const auto image = [&](int column, const std::function<double(int, int)> &rock)
	{
		constexpr int kSide = FarField::kSquares * 2;
		Cook::TileWeights weights{kSide, 2, {}};
		for (int row = 0; row < kSide; ++row)
			for (int at = 0; at < kSide; ++at)
			{
				const auto share = static_cast<std::uint8_t>(std::lround(255 * rock(at, row)));
				weights.weights.push_back(static_cast<std::uint8_t>(255 - share));
				weights.weights.push_back(share);
			}
		return Cook::FarImage(ground.source, {0, column}, weights, both, made, sky);
	};
	const auto linear = [](const Cook::TextureLevel &level, std::size_t texel, std::size_t channel)
	{ return Math::SrgbToLinear(static_cast<float>(level.pixels[(texel * 4) + channel]) / 255.0f); };

	// Grass alone: its mean colour, and its occlusion of a half where half the sky is seen.
	const std::vector<Cook::TextureLevel> grass = image(0, [](int, int) { return 0.0; });
	REQUIRE(grass.size() == 6);
	CHECK(grass.back().width == 4);
	constexpr float kSpots = 1.0f / 64.0f;
	const glm::vec3 mean = (glm::vec3{0.1f, 0.2f, 0.05f} * (1.0f - kSpots)) + kSpots;
	for (glm::length_t channel = 0; channel < 3; ++channel)
	{
		double sum = 0.0;
		for (std::size_t texel = 0; texel < 128 * 128; ++texel)
			sum += linear(grass[0], texel, static_cast<std::size_t>(channel));
		CHECK(sum / (128 * 128) == doctest::Approx(mean[channel]).epsilon(0.06));
	}
	CHECK(grass[0].pixels[3] == 64);

	// Moved by a repeat, 8 texels, it is no more like itself than chance has it, where the material is
	// the same.
	double alike = 0.0;
	double own = 0.0;
	for (std::size_t row = 0; row < 120; ++row)
		for (std::size_t column = 0; column < 120; ++column)
		{
			const double here = linear(grass[0], (row * 128) + column, 1) - mean.y;
			own += here * here;
			alike += here * (linear(grass[0], (row * 128) + column + 8, 1) - mean.y);
			alike += here * (linear(grass[0], ((row + 8) * 128) + column, 1) - mean.y);
		}
	CHECK(own > 0.0);
	CHECK(std::abs(alike / 2.0) < 0.2 * own);

	// Where two tiles meet, of paint that is alike there, every level's edge is the same to the byte.
	const auto rock = [](int, int row) { return 0.5 + (0.5 * std::sin(row * 0.2)); };
	const std::vector<Cook::TextureLevel> left = image(0, rock);
	const std::vector<Cook::TextureLevel> right = image(1, rock);
	int apart = 0;
	int unlike = 0;
	for (std::size_t level = 0; level < left.size(); ++level)
		for (std::size_t row = 0; row < left[level].width; ++row)
			for (std::size_t channel = 0; channel < 4; ++channel)
			{
				const std::size_t first = row * left[level].width * 4;
				const std::size_t last = first + ((left[level].width - 1) * 4);
				apart += left[level].pixels[last + channel] != right[level].pixels[first + channel];
				unlike += left[level].pixels[first + channel] != right[level].pixels[first + channel];
			}
	CHECK(apart == 0);
	CHECK(unlike > 0);

	// Six tiles along a cluster's side, each at the level that comes to 512 texels at most.
	const std::vector<std::vector<Cook::TextureLevel>> tiles(36, grass);
	const std::vector<Cook::TextureLevel> cluster = Cook::ClusterFarImage(tiles, 6);
	CHECK(cluster[0].width == 6 * 64);
	CHECK(cluster[0].pixels[4 * 65] == grass[1].pixels[4]);
}


TEST_CASE("Ground sees all the sky but what stands above its own slope")
{
	const auto seen = [](const std::function<double(double, double)> &height)
	{
		const FarField ground{height};
		return Cook::SkySeen(ground.source, *ground.field, {0, 0});
	};
	const auto at = [](const std::vector<float> &sky, int x, int z)
	{ return sky.at(static_cast<std::size_t>((z * 65) + x)); };
	CHECK(std::ranges::min(seen([](double, double) { return 8.0; })) == 1.0f);

	// A slope hides none of its own, to the rounding of the heights to a millimetre.
	CHECK(std::ranges::min(seen([](double x, double) { return x * 0.5; })) > 0.999f);

	// A valley of two slopes of 45 degrees, its bed at 32: half of each side's light, and nothing at
	// its brim.
	const std::vector<float> valley =
	    seen([](double x, double) { return std::min(std::abs(x - 32.0), 24.0); });
	CHECK(at(valley, 32, 32) < 0.8f);
	CHECK(at(valley, 32, 32) > 0.5f);
	CHECK(at(valley, 2, 32) > 0.98f);
	CHECK(at(valley, 32, 32) < at(valley, 20, 32));
}


TEST_CASE("A terrain's tiles and clusters have far images, but where a colour is another mount's")
{
	const Hills hills{"hills-far"};
	Paint(hills);
	REQUIRE(hills.fixture.Run().refusals.empty());
	const fs::path textures = hills.fixture.output / "textures/terrain/hills";
	const auto far = [](const Geometry::MaterialDefinition &material)
	{
		const auto found =
		    std::ranges::find(material.textures, "far", &Geometry::MaterialTexture::slot);
		return found == material.textures.end() ? std::string{} : found->path;
	};
	CHECK(far(Laid{hills, "r0-c0"}.material) == "textures/terrain/hills/r0-c0-far.ktx2");
	CHECK(Texels(textures / "r0-c0-far.ktx2").at(0).width == 16);

	// A cluster's is laid by a material of nothing else.
	const Geometry::MaterialDefinition cluster = Laid{hills, "far-r0-c0"}.material;
	CHECK(cluster.program == "ground");
	REQUIRE(cluster.parameters.size() == 1);
	CHECK(cluster.parameters[0].value == glm::vec4{1.0f / 32.0f, 0.0f, 1.0f, 0.0f});
	CHECK(cluster.textures.size() == 1);
	CHECK(far(cluster) == "textures/terrain/hills/far-r0-c0.ktx2");
	const std::vector<Cook::TextureLevel> image = Texels(textures / "far-r0-c0.ktx2");
	const std::vector<Cook::TextureLevel> tile = Texels(textures / "r0-c1-far.ktx2");
	REQUIRE(image.at(0).width == 32);
	for (std::size_t channel = 0; channel < 4; ++channel)
		CHECK(image[0].pixels[(16 * 4) + channel] == tile.at(0).pixels[channel]);

	// Another colour for a material makes again those of the tiles that have it.
	WritePng(hills.fixture.source / "textures" / "ground" / "tar-color.png", 1);
	const std::vector<std::string> cooked = hills.fixture.Run().cooked;
	CHECK(Test::Contains(cooked, "textures/terrain/hills/r0-c0-far.ktx2"));
	CHECK(Test::Contains(cooked, "materials/terrain/hills/far-r0-c0.material.yaml"));
	CHECK_FALSE(Test::Contains(cooked, "textures/terrain/hills/r-2-c0-far.ktx2"));

	// A colour that is not here: the tiles that have it are drawn by their materials at any distance.
	fs::remove(hills.fixture.source / "textures" / "ground" / "tar-color.png");
	REQUIRE(hills.fixture.Run().refusals.empty());
	const Geometry::MaterialDefinition without = Laid{hills, "r0-c0"}.material;
	CHECK(far(without).empty());
	CHECK(without.parameters.at(0).value.z == 0.0f);
	CHECK_FALSE(fs::exists(textures / "r0-c0-far.ktx2"));
	CHECK_FALSE(fs::exists(textures / "far-r0-c0.ktx2"));
	CHECK(Laid{hills, "far-r0-c0"}.material.program == "mesh");
	CHECK(fs::exists(textures / "r-2-c0-far.ktx2"));
}


namespace
{
// A picture by the place of each texel in it, x and z from nought to one, red, green, blue and alpha.
using Drawn = std::function<std::array<int, 4>(double x, double z)>;


std::vector<std::byte> MapBytes(int side, const Drawn &drawn, bool isShared = false)
{
	std::vector<unsigned char> pixels;
	for (int row = 0; row < side; ++row)
		for (int column = 0; column < side; ++column)
			for (const int value : isShared ? drawn(column / (side - 1.0), row / (side - 1.0))
			                                : drawn((column + 0.5) / side, (row + 0.5) / side))
				pixels.push_back(static_cast<unsigned char>(value));
	const std::vector<unsigned char> png = PngBytes(pixels, side, 4);
	const std::span<const std::byte> bytes = std::as_bytes(std::span{png});
	return {bytes.begin(), bytes.end()};
}


Drawn Plain(int red, int green, int blue, int alpha = 255)
{
	return [=](double, double) { return std::array{red, green, blue, alpha}; };
}


void OneByOne(std::size_t count, const std::function<void(std::size_t)> &body)
{
	for (std::size_t index = 0; index < count; ++index)
		body(index);
}


// Two by two tiles of 32 squares of a metre, a tile a cluster, of one grey material, with maps of the
// names they have under a terrain's directory.
struct Mapped
{
	explicit Mapped(
	    std::map<std::string, std::vector<std::byte>> given, std::vector<Cook::RoadSource> laid = {},
	    Cook::MapSettings over = {})
	    : pictures{std::move(given)}, roads{std::move(laid), 1.0}
	{
		source.lowest = 0.0f;
		source.highest = 65.535f;
		source.squares = kSquares;
		source.tiles = 1;
		source.materials = {{"grey", {}, {}, {}}};
		source.over = over;
		Cook::GroundMaps::Files files;
		Cook::MapKind kind{};
		for (const auto &[name, picture] : pictures)
		{
			const auto named = Cook::MapNamed(name).value();
			kind = named.first;
			files.emplace(named.second, name);
		}
		maps.emplace(
		    kind, source, tiles, roads, files,
		    [this](const std::string &file) { return pictures.at(file); }, OneByOne);
		weights = {
		    kSquares * 2, 1, std::vector<std::uint8_t>(std::size_t{4} * kSquares * kSquares, 255)};
	}


	// By how much what is laid on a tile multiplies its grey.
	std::vector<glm::vec3> Tint(const Cook::GridPlace &tile, std::uint32_t side) const
	{
		std::vector<glm::vec3> tints;
		for (const glm::vec4 &laid : maps->Lay(tile, side, OneByOne))
			tints.emplace_back(1.0f - laid.a + (glm::vec3{laid} / kMean));
		return tints;
	}


	static constexpr int kSquares = 32;
	static constexpr float kMean = 0.2f;
	std::vector<Cook::GridPlace> tiles{{0, 0}, {0, 1}, {1, 0}, {1, 1}};
	std::map<std::string, std::vector<std::byte>> pictures;
	Cook::Roads roads;
	Cook::TerrainSource source;
	Cook::TileWeights weights;
	std::optional<Cook::GroundMaps> maps;
};


// Texel by texel along the lines that four tiles of so many texels a side meet on, how far what is laid
// on them is apart at most.
float ApartOnJoins(const Mapped &mapped, std::uint32_t side)
{
	std::vector<std::vector<glm::vec4>> laid;
	for (const Cook::GridPlace &tile : mapped.tiles)
		laid.push_back(mapped.maps->Lay(tile, side, OneByOne));
	const auto at = [&](std::size_t tile, std::size_t row, std::size_t column)
	{ return laid[tile][(row * side) + column]; };
	float apart = 0.0f;
	for (std::size_t along = 0; along < side; ++along)
		for (const std::size_t half : {0u, 1u})
			for (const glm::vec4 &off :
			     {at(half * 2, along, side - 1) - at((half * 2) + 1, along, 0),
			      at(half, side - 1, along) - at(half + 2, 0, along)})
				apart = std::max(apart, glm::length(off));
	return apart;
}


// What the cook says of a map over ground that rolls along x and z, given the mean colour of what lies
// there.
std::vector<std::string> WarningsOf(
    const std::string &name, const Drawn &drawn, float mean = Mapped::kMean, bool isAlongZ = false)
{
	const Mapped mapped{{{name, MapBytes(64, drawn)}}};
	std::map<Cook::GridPlace, std::vector<std::uint16_t>> clusters;
	for (const Cook::GridPlace &tile : mapped.tiles)
		for (int z = 0; z <= Mapped::kSquares; ++z)
			for (int x = 0; x <= Mapped::kSquares; ++x)
				clusters[tile].push_back(
				    static_cast<std::uint16_t>(std::lround(
				        20000 + (4000 * std::sin((x + (tile.column * Mapped::kSquares)) * 0.2)) +
				        (isAlongZ ? 4000 * std::sin((z + (tile.row * Mapped::kSquares)) * 0.2)
				                  : 0.0))));
	const Cook::TerrainField field{mapped.source, std::move(clusters), "terrain/test/"};
	for (const Cook::GridPlace &tile : mapped.tiles)
		mapped.maps->Judge(tile, field.Patch(tile), mapped.weights, std::array{glm::vec3{mean}});
	return mapped.maps->Warnings();
}
} // namespace


TEST_CASE("A map over the ground makes the mean of its materials its colour, by how much it covers")
{
	const float red = Math::SrgbToLinear(120.0f / 255.0f);

	// Half of it covers a half.
	const Mapped mapped{
	    {{"whole-color",
	      MapBytes(
	          64, [](double x, double) { return std::array{120, 60, 30, x < 0.5 ? 255 : 128}; })}}};
	CHECK(mapped.maps->On({0, 0}).side == 64);
	const std::vector<glm::vec3> tint = mapped.Tint({0, 0}, 64);
	CHECK(tint[(20 * 64) + 20].r == doctest::Approx(red / 0.2f));
	const std::vector<glm::vec3> half = mapped.Tint({0, 1}, 64);
	CHECK(half[(20 * 64) + 20].r == doctest::Approx((0.5f * red / 0.2f) + 0.5f).epsilon(0.01));

	// So much of the terrain's maps as it says.
	const Mapped faint{{{"whole-color", MapBytes(64, Plain(120, 60, 30))}}, {}, {.color = 0.25f}};
	CHECK(faint.Tint({0, 0}, 64)[70].r == doctest::Approx((0.25f * red / 0.2f) + 0.75f));
}


TEST_CASE("A finer map over the ground lies over a coarser, and a tile is as fine as the finest it has")
{
	const Mapped mapped{
	    {{"whole-color", MapBytes(64, Plain(0, 0, 255))},
	     {"clusters/r0-c0-color", MapBytes(100, Plain(0, 255, 0))},
	     {"clusters/r0-c1-color", MapBytes(16, Plain(0, 255, 0))},
	     {"tiles/r0-c0-color",
	      MapBytes(256, [](double x, double) { return std::array{255, 0, 0, x < 0.5 ? 255 : 0}; })}}};
	CHECK(mapped.maps->On({0, 0}).side == 256);
	CHECK(mapped.maps->On({0, 1}).side == 64);
	const std::vector<glm::vec3> tint = mapped.Tint({0, 0}, 64);
	const glm::vec3 left = tint[(8 * 64) + 8];
	const glm::vec3 right = tint[(8 * 64) + 40];
	CHECK(left.r == doctest::Approx(5.0f));
	CHECK(left.g < 0.01f);
	CHECK(right.g == doctest::Approx(5.0f));
	CHECK(right.b < 0.01f);
	CHECK(mapped.Tint({1, 1}, 64)[2000].b == doctest::Approx(5.0f));

	// One that covers nothing is none.
	const Mapped bare{{{"tiles/r0-c0-color", MapBytes(64, Plain(9, 9, 9, 0))}}};
	CHECK(bare.maps->On({0, 0}).side == 0);
}


TEST_CASE("Maps cut from one picture meet with no line, their samples apart or on the edges they share")
{
	// Over all four tiles, x and z from nought to two.
	const auto wavy = [](double x, double z)
	{
		return std::array{
		    static_cast<int>(std::lround(120 + (60 * std::sin((x * 9) + (z * 4))))),
		    static_cast<int>(std::lround(120 + (60 * std::cos((z * 11) - (x * 3))))), 90, 255};
	};
	const auto cut = [&](int side, bool isShared)
	{
		std::map<std::string, std::vector<std::byte>> maps;
		for (const int row : {0, 1})
			for (const int column : {0, 1})
				maps.emplace(
				    std::format("tiles/r{}-c{}-color", row, column),
				    MapBytes(
				        side, [&](double x, double z) { return wavy(x + column, z + row); }, isShared));
		return maps;
	};
	const Mapped apart{cut(128, false)};
	const Mapped odd{cut(129, true)};
	const Mapped stretched{cut(128, true), {}, {.edges = Cook::MapEdges::Shared}};
	CHECK(odd.maps->On({0, 0}).side == 128);
	for (const Mapped *pMapped : {&apart, &odd, &stretched})
	{
		CHECK(ApartOnJoins(*pMapped, 128) == 0.0f);

		// And to the texel beside the line there is no more of a step than between any two.
		const std::vector<glm::vec3> tint = pMapped->Tint({0, 0}, 128);
		const std::vector<glm::vec3> right = pMapped->Tint({0, 1}, 128);
		float step = 0.0f;
		float across = 0.0f;
		for (std::size_t row = 0; row < 128; ++row)
		{
			for (std::size_t column = 40; column < 80; ++column)
				step = std::max(
				    step, std::abs(tint[(row * 128) + column + 1].r - tint[(row * 128) + column].r));
			across = std::max(
			    {across, std::abs(tint[(row * 128) + 127].r - tint[(row * 128) + 126].r),
			     std::abs(right[(row * 128) + 1].r - right[row * 128].r)});

			// Where the picture has it, whichever way its samples lie.
			CHECK(
			    tint[(row * 128) + 60].r ==
			    doctest::Approx(apart.Tint({0, 0}, 128)[(row * 128) + 60].r).epsilon(0.03));
		}
		CHECK(across < 1.5f * step);
		CHECK(pMapped->maps->Warnings().empty());
	}

	// Made apart they meet still, on a line that shows, and both are named.
	std::map<std::string, std::vector<std::byte>> strangers = cut(128, false);
	strangers["tiles/r0-c1-color"] = MapBytes(64, Plain(250, 250, 250));
	const Mapped strange{strangers};
	CHECK(ApartOnJoins(strange, 128) == 0.0f);
	const std::vector<std::string> warnings = strange.maps->Warnings();
	REQUIRE(warnings.size() == 2);
	CHECK(warnings[0].starts_with("tiles/r0-c0-color and tiles/r0-c1-color are "));
	CHECK(warnings[1].starts_with("tiles/r0-c1-color and tiles/r1-c1-color are "));
}


TEST_CASE("A map beside ground that has none ends before it, and at the terrain's edge does not")
{
	const Mapped mapped{{{"tiles/r0-c0-color", MapBytes(64, Plain(200, 200, 200))}}};
	CHECK(mapped.maps->On({0, 1}).side == 0);
	const std::vector<glm::vec3> tint = mapped.Tint({0, 0}, 64);
	const float whole = Math::SrgbToLinear(200.0f / 255.0f) / 0.2f;
	for (std::size_t along = 0; along < 64; ++along)
	{
		CHECK(tint[(along * 64) + 63] == glm::vec3{1.0f});
		CHECK(tint[(63 * 64) + along] == glm::vec3{1.0f});
	}
	CHECK(tint[0].r == doctest::Approx(whole));
	CHECK(tint[(30 * 64) + 30].r == doctest::Approx(whole));

	// With one beside it both go on, but towards the two that have none.
	const Mapped pair{
	    {{"tiles/r0-c0-color", MapBytes(64, Plain(200, 200, 200))},
	     {"tiles/r0-c1-color", MapBytes(64, Plain(200, 200, 200))}}};
	const std::vector<glm::vec3> left = pair.Tint({0, 0}, 64);
	const std::vector<glm::vec3> right = pair.Tint({0, 1}, 64);
	for (std::size_t row = 0; row < 64; ++row)
		CHECK(left[(row * 64) + 63].r == doctest::Approx(right[row * 64].r));
	CHECK(left[(20 * 64) + 63].r == doctest::Approx(whole));
	CHECK(left[(63 * 64) + 63].r == doctest::Approx(1.0f));
}


TEST_CASE("The maps over the ground leave its roads as they are")
{
	Cook::RoadSource road;
	road.path = "defs/roads/test/road.yaml";
	road.material = "grey";
	road.nodes.resize(2);
	road.nodes[0].place = {-20.0, 0.0, 16.0};
	road.nodes[1].place = {90.0, 0.0, 16.0};
	for (auto &node : road.nodes)
	{
		node.width = 6.0;
		node.shoulder = 4.0;
	}
	const Mapped mapped{{{"whole-color", MapBytes(64, Plain(200, 200, 200))}}, {road}};
	const std::vector<glm::vec3> tint = mapped.Tint({0, 0}, 64);
	const auto at = [&](int metres)
	{ return tint[(static_cast<std::size_t>(metres) * 2 * 64) + 30].r; };
	CHECK(at(16) == 1.0f);
	CHECK(at(14) == 1.0f);
	CHECK(at(11) > 1.1f);
	CHECK(at(11) < at(8));
	CHECK(at(8) == doctest::Approx(Math::SrgbToLinear(200.0f / 255.0f) / 0.2f));
}


TEST_CASE("The cook says what looks wrong with a map over the ground")
{
	const auto warnings = [](const Drawn &drawn, float mean = Mapped::kMean)
	{ return WarningsOf("whole-color", drawn, mean); };
	CHECK(warnings(Plain(120, 110, 80)).empty());

	// A tint is 8 at most, and 0.2 times that is past any colour, but not over a dark material.
	CHECK(warnings([](double x, double z)
	               { return std::array{int(x * 90) + 60, int(z * 90) + 60, 80, 255}; })
	          .empty());
	const std::vector<std::string> dark = warnings(Plain(9, 9, 9));
	REQUIRE(dark.size() == 1);
	CHECK(dark[0].find("darker or lighter than ground is") != std::string::npos);
	const std::vector<std::string> baked = warnings(
	    [](double x, double)
	    {
		    const int light = static_cast<int>(std::lround(120 - (50 * std::cos(x * 64 * 0.2))));
		    return std::array{light, light, light, 255};
	    });
	REQUIRE(baked.size() == 1);
	CHECK(baked[0].find("as if the sun were in it") != std::string::npos);

	const std::vector<std::string> cut = warnings(Plain(200, 200, 200), 0.05f);
	REQUIRE(cut.size() == 1);
	CHECK(cut[0].starts_with("whole-color: over 100% of what it covers it is more than 8 times"));
}


TEST_CASE("A normal map over the ground faces as its image does, green up or down, of 8 bits or 16")
{
	// Three of five along the red, four up.
	const Mapped right{{{"whole-normal", MapBytes(64, Plain(204, 128, 230))}}};
	const glm::vec4 way = right.maps->Lay({0, 0}, 64, OneByOne)[70];
	CHECK(way.x == doctest::Approx(0.6f).epsilon(0.01));
	CHECK(way.y == doctest::Approx(0.8f).epsilon(0.01));
	CHECK(way.z == 0.0f);
	CHECK(way.a == 1.0f);

	// The top of the image is towards -Z.
	const Mapped up{{{"whole-normal", MapBytes(64, Plain(128, 204, 230))}}};
	CHECK(up.maps->Lay({0, 0}, 64, OneByOne)[70].z == doctest::Approx(-0.6f).epsilon(0.01));
	const Mapped down{
	    {{"whole-normal", MapBytes(64, Plain(128, 204, 230))}}, {}, {.green = Cook::MapGreen::Down}};
	CHECK(down.maps->Lay({0, 0}, 64, OneByOne)[70].z == doctest::Approx(0.6f).epsilon(0.01));

	// Half of it covers a half, and texels that face apart have a shorter mean.
	const Mapped half{{{"whole-normal", MapBytes(64, Plain(204, 128, 230))}}, {}, {.normal = 0.5f}};
	CHECK(half.maps->Lay({0, 0}, 64, OneByOne)[70].y == doctest::Approx(0.4f).epsilon(0.01));
	const Mapped rough{
	    {{"tiles/r0-c0-normal",
	      MapBytes(
	          256, [](double x, double)
	          { return std::array{int(x * 256) % 2 == 0 ? 204 : 52, 128, 230, 255}; })}}};
	const glm::vec4 mean = rough.maps->Lay({0, 0}, 64, OneByOne)[70];
	CHECK(std::abs(mean.x) < 0.01f);
	CHECK(mean.y == doctest::Approx(0.8f).epsilon(0.01));

	// A lean that 8 bits have no step for.
	const Fixture fixture{"normal16"};
	std::vector<std::uint16_t> fine;
	for (int texel = 0; texel < 16 * 16; ++texel)
		fine.insert(fine.end(), {32768 + 50, 32768, 65535});
	WritePng16(fixture.source / "fine.png", fine, 16, 3);
	const Mapped faint{{{"whole-normal", Core::ReadFile(fixture.source / "fine.png")}}};
	CHECK(
	    faint.maps->Lay({0, 0}, 64, OneByOne)[70].x ==
	    doctest::Approx(50.0f / 32767.0f).epsilon(0.001));

	WritePng16(fixture.source / "grey.png", 0x1000, 16);
	CHECK_THROWS_WITH_AS(
	    (Mapped{{{"whole-normal", Core::ReadFile(fixture.source / "grey.png")}}}),
	    "whole-normal: it is grey, and no normal map", std::runtime_error);
}


TEST_CASE("Normal maps cut from one picture meet with no line, and end softly beside ground with none")
{
	std::map<std::string, std::vector<std::byte>> maps;
	for (const int row : {0, 1})
		for (const int column : {0, 1})
			maps.emplace(
			    std::format("tiles/r{}-c{}-normal", row, column),
			    MapBytes(
			        128,
			        [=](double x, double z)
			        {
				        return std::array{
				            static_cast<int>(
				                128 + (60 * std::sin(((x + column) * 9) + ((z + row) * 4)))),
				            static_cast<int>(128 + (60 * std::cos((z + row) * 11))), 220, 255};
			        }));
	const Mapped mapped{maps};
	CHECK(ApartOnJoins(mapped, 128) == 0.0f);
	CHECK(mapped.maps->Warnings().empty());

	maps.erase("tiles/r0-c1-normal");
	const Mapped fewer{maps};
	const std::vector<glm::vec4> laid = fewer.maps->Lay({0, 0}, 128, OneByOne);
	CHECK(laid[(40 * 128) + 127] == glm::vec4{0.0f});
	CHECK(laid[(40 * 128) + 60].a == 1.0f);
}


TEST_CASE("The cook says which way a normal map is wrong by the ground it is over")
{
	// The ground's own normals, over its 64 m, but for how much they turn along x and along z.
	const auto turned = [](double byX, double byZ)
	{
		return [=](double x, double z)
		{
			const double slope = 0.001 * 4000 * 0.2;
			const glm::dvec3 way = glm::normalize(
			    glm::dvec3{
			        -slope * std::cos(x * 64 * 0.2) * byX, 1.0, -slope * std::cos(z * 64 * 0.2) * byZ});
			const auto byte = [](double part)
			{ return static_cast<int>(std::lround(128 + (part * 127))); };
			return std::array{byte(way.x), byte(-way.z), byte(way.y), 255};
		};
	};
	const auto warnings = [](const Drawn &drawn)
	{ return WarningsOf("whole-normal", drawn, Mapped::kMean, true); };
	CHECK(warnings(turned(1, 1)).empty());
	const auto one = [&](const Drawn &drawn, const std::string &words)
	{
		const std::vector<std::string> said = warnings(drawn);
		REQUIRE(said.size() == 1);
		CHECK_MESSAGE(said[0].find(words) != std::string::npos, said[0]);
	};
	one(turned(1, -1), "say 'over: {green: down}'");
	one(turned(-1, 1), "it is mirrored");
	one(turned(0, 0), "not of its detail alone");
	one(Plain(128, 128, 20), "would face down");
}


TEST_CASE("The levels of a map are encoded to the same bytes on one thread and on many")
{
	std::vector<glm::vec4> laid;
	for (int texel = 0; texel < 256 * 256; ++texel)
		laid.push_back(
		    texel % 256 < 128 ? glm::vec4{0.0f}
		                      : glm::vec4{glm::dvec4{
		                            0.4 + (0.3 * std::sin(texel * 0.013)), 0.5, texel / 65536.0, 1}});
	const std::vector<Cook::TextureLevel> levels = Cook::LevelsOf(laid, 256);
	const std::vector<std::byte> one = Cook::EncodeLevels(levels, "map", Cook::ColourSpace::Srgb, 1);
	for (const std::uint32_t threads : {2u, 7u, 24u})
		CHECK(Cook::EncodeLevels(levels, "map", Cook::ColourSpace::Srgb, threads) == one);
	const std::vector<Cook::TextureLevel> read = Cook::ColourLevels(one, "map");
	REQUIRE(read.size() == levels.size());
	int covered = 0;
	for (std::size_t row = 0; row < 256; ++row)
		for (std::size_t column = 0; column < 128; ++column)
			covered += read[0].pixels[(((row * 256) + column) * 4) + 3];
	CHECK(covered == 0);
}


TEST_CASE("A terrain's maps are cooked into the tiles they are over, near and far alike, and no others")
{
	const Hills hills{"hills-over"};
	Paint(hills);
	REQUIRE(hills.fixture.Run().refusals.empty());
	const fs::path output = hills.fixture.output;
	const fs::path textures = output / "textures/terrain/hills";
	const auto material = [&](const std::string &tile)
	{ return ReadText(output / "materials/terrain/hills" / (tile + ".material.yaml")); };
	const std::string bare = material("r0-c0");
	const std::string beside = material("r-2-c1");
	const std::vector<Cook::TextureLevel> plain = Texels(textures / "r0-c0-far.ktx2");

	// Over two of the front cluster's tiles.
	const auto draw = [&](int red)
	{
		const std::vector<std::byte> map = MapBytes(
		    64, [red](double x, double) { return std::array{red, 90, 60, x < 0.4 ? 255 : 0}; });
		Write(
		    hills.fixture.source / "terrain/hills/over/clusters/r0-c0-color.png", map.data(),
		    map.size());
	};
	draw(140);
	const std::vector<std::string> cooked = Sorted(hills.fixture.Run().cooked);
	CHECK(
	    cooked ==
	    std::vector<std::string>{
	        "materials/terrain/hills/far-r0-c0.material.yaml",
	        "materials/terrain/hills/r0-c0.material.yaml",
	        "materials/terrain/hills/r1-c0.material.yaml", "textures/terrain/hills/r0-c0-far.ktx2",
	        "textures/terrain/hills/r0-c0-over-color.ktx2", "textures/terrain/hills/r1-c0-far.ktx2",
	        "textures/terrain/hills/r1-c0-over-color.ktx2"});
	CHECK(material("r-2-c1") == beside);
	const Laid laid{hills, "r0-c0"};
	CHECK(laid.material.parameters.back().name == "over");
	CHECK(laid.material.textures.back().path == "textures/terrain/hills/r0-c0-over-color.ktx2");

	// Far off, the mean of the ground is the map's colour where it covers it, and as it was elsewhere.
	const std::vector<Cook::TextureLevel> far = Texels(textures / "r0-c0-far.ktx2");
	const std::uint32_t side = far[0].width;
	double sum = 0.0;
	int count = 0;
	for (std::size_t row = side / 4; row < side; ++row)
		for (std::size_t column = 0; column < side / 4; ++column, ++count)
			sum += Math::SrgbToLinear(
			    static_cast<float>(far[0].pixels[((row * side) + column) * 4]) / 255.0f);
	CHECK(sum / count == doctest::Approx(Math::SrgbToLinear(140.0f / 255.0f)).epsilon(0.05));
	for (std::size_t row = 0; row < side; ++row)
		CHECK(
		    far[0].pixels[(((row + 1) * side) - 1) * 4] ==
		    plain[0].pixels[(((row + 1) * side) - 1) * 4]);

	// Another colour cooks what it is over alone, and a map taken away leaves all as it was.
	draw(150);
	CHECK(Sorted(hills.fixture.Run().cooked).size() == 5);
	CHECK(hills.fixture.Run().cooked.empty());
	fs::remove_all(hills.fixture.source / "terrain/hills/over");
	REQUIRE(hills.fixture.Run().refusals.empty());
	CHECK(material("r0-c0") == bare);
	CHECK_FALSE(fs::exists(textures / "r0-c0-over-color.ktx2"));
	CHECK(Texels(textures / "r0-c0-far.ktx2")[0].pixels == plain[0].pixels);

	const auto refused = [&](const std::string &name, int side, const std::string &words)
	{
		const fs::path path = hills.fixture.source / "terrain/hills/over" / name;
		const std::vector<std::byte> map = MapBytes(side, Plain(1, 2, 3));
		Write(path, map.data(), map.size());
		CHECK(Test::Contains(hills.fixture.Run().refusals, words));
		fs::remove(path);
	};
	refused("whole-colour.png", 4, "over/whole-colour.png: a map laid over the ground is named");
	refused(
	    "tiles/r9-c0-color.png", 4, "r9-c0-color.png: it is a map of a tile the terrain does not have");
	refused("whole-color.png", 1, "whole-color.png: it is 1 by 1, and a map is 2 to 8192 a side");
}


TEST_CASE("A normal map is cooked into the tiles it is over and into their cluster's for its far model")
{
	const Hills hills{"hills-leant"};
	Paint(hills);
	REQUIRE(hills.fixture.Run().refusals.empty());
	const fs::path output = hills.fixture.output;
	const std::vector<std::byte> map = MapBytes(64, Plain(204, 128, 230));
	Write(hills.fixture.source / "terrain/hills/over/tiles/r0-c0-normal.png", map.data(), map.size());
	const std::vector<std::string> cooked = Sorted(hills.fixture.Run().cooked);
	CHECK(
	    cooked == std::vector<std::string>{
	                  "materials/terrain/hills/far-r0-c0.material.yaml",
	                  "materials/terrain/hills/r0-c0.material.yaml",
	                  "textures/terrain/hills/far-r0-c0-over-normal.ktx2",
	                  "textures/terrain/hills/r0-c0-over-normal.ktx2"});
	const Geometry::MaterialDefinition far = Geometry::ReadMaterial(
	    ReadText(output / "materials/terrain/hills/far-r0-c0.material.yaml"), "far-r0-c0");
	CHECK(far.parameters.back().name == "over");
	CHECK(far.parameters.back().value == glm::vec4{0.0f, 1.0f, 0.0f, 0.0f});
	CHECK(far.textures.back().path == "textures/terrain/hills/far-r0-c0-over-normal.ktx2");

	// The middle of its tile in the cluster's faces as the tile's does, fading a little already, and
	// the rest has nothing.
	const fs::path textures = output / "textures/terrain/hills";
	const std::vector<Cook::TextureLevel> near =
	    Cook::ColourLevels(Core::ReadFile(textures / "r0-c0-over-normal.ktx2"), "r0-c0");
	const std::vector<Cook::TextureLevel> whole =
	    Cook::ColourLevels(Core::ReadFile(textures / "far-r0-c0-over-normal.ktx2"), "far-r0-c0");
	const auto texel = [](const Cook::TextureLevel &level, std::size_t row, std::size_t column)
	{
		const std::uint8_t *pTexel = &level.pixels[((row * level.width) + column) * 4];
		return glm::ivec4{pTexel[0], pTexel[1], pTexel[2], pTexel[3]};
	};
	for (const glm::ivec4 &off :
	     {texel(near[0], near[0].width / 2, near[0].width / 2) - glm::ivec4{204, 230, 128, 255},
	      texel(whole[0], whole[0].width / 4, whole[0].width / 4) - glm::ivec4{204, 230, 128, 255}})
		CHECK(glm::all(glm::lessThanEqual(glm::abs(off), glm::ivec4{8})));
	const std::size_t last = whole[0].width - 1;
	CHECK(texel(whole[0], last, last) == glm::ivec4{128, 128, 128, 0});
}


TEST_CASE("Paint cooks the ground it is on again, and its neighbour's across a join, and no model")
{
	const Hills hills{"hills-repaint"};
	Paint(hills);
	REQUIRE(hills.fixture.Run().refusals.empty());
	CHECK(hills.fixture.Run().cooked.empty());

	hills.Paint("tar", 0, {13, 7}, {18, 30});
	const std::vector<std::string> painted = hills.fixture.Run().cooked;
	CHECK(
	    Near(painted) == std::vector<std::string>{
	                         "collision/terrain/hills/r0-c0.collision",
	                         "materials/terrain/hills/r0-c0.material.yaml",
	                         "materials/terrain/hills/r0-c1.material.yaml"});
	CHECK(
	    Far(painted) == std::vector<std::string>{
	                        "materials/terrain/hills/far-r0-c0.material.yaml",
	                        "textures/terrain/hills/r0-c0-far.ktx2",
	                        "textures/terrain/hills/r0-c1-far.ktx2"});

	// On the clusters' own join, whose squares are most of what they were.
	hills.Paint("tar", 0, {13, 7}, {18, 30});
	hills.Paint("tar", -1, {4, -1}, {5, 0});
	const std::vector<std::string> across = hills.fixture.Run().cooked;
	CHECK(Test::Contains(across, "materials/terrain/hills/r0-c0.material.yaml"));
	CHECK(Test::Contains(across, "materials/terrain/hills/r-1-c0.material.yaml"));
	CHECK(std::ranges::none_of(across, [](const std::string &path) { return path.ends_with(".glb"); }));

	// Paint gone, and a tile of one material has no weights.
	fs::remove_all(hills.fixture.source / "terrain" / "hills" / "tar");
	fs::remove_all(hills.fixture.source / "terrain" / "hills" / "gravel");
	hills.WriteSource("[{material: grass}, {material: gravel}, {material: tar}]");
	REQUIRE(hills.fixture.Run().refusals.empty());
	CHECK(Laid{hills, "r0-c0"}.weights.empty());
	CHECK_FALSE(fs::exists(hills.fixture.output / "textures/terrain/hills/r0-c0-mask.ktx2"));
}


namespace
{
void WritePlant(const Hills &hills, const std::string &name, std::string_view rules)
{
	const fs::path model = hills.fixture.source / "models" / "clump.glb";
	fs::create_directories(model.parent_path());
	fs::copy_file(
	    fs::path{JETTISON_COOK_TEST_DATA} / "export-conversion.glb", model,
	    fs::copy_options::skip_existing);
	WriteText(
	    hills.fixture.source / "defs" / "plants" / (name + ".yaml"),
	    std::format("version: 1\nmodels: [models/clump.glb]\n{}", rules));
}


// How much of a kind grows at a tile's texel, of 255.
int Grown(
    const Hills &hills, const std::string &tile, std::size_t kind, std::uint32_t row,
    std::uint32_t column)
{
	const std::vector<Cook::TextureLevel> cover =
	    Texels(hills.fixture.output / "textures/terrain/hills" / (tile + "-plants.ktx2"));
	return cover.at(0).pixels.at((((std::size_t{row} * cover[0].width) + column) * 4) + kind);
}


glm::vec4 ParameterOf(const Laid &tile, std::string_view name)
{
	const auto found =
	    std::ranges::find(tile.material.parameters, name, &Geometry::MaterialParameter::name);
	return found == tile.material.parameters.end() ? glm::vec4{0.0f} : found->value;
}
} // namespace


TEST_CASE("A terrain's plants grow by its ground, slope, height and paint")
{
	const Hills hills{"hills-plants"};
	Paint(hills);
	REQUIRE(hills.fixture.Run().refusals.empty());
	const std::string materials = "materials/terrain/hills/r0-c0.material.yaml";
	const std::string without = ReadText(hills.fixture.output / materials);
	CHECK(without.find("plants") == std::string::npos);

	WritePlant(hills, "grass", "material: grass\nshade: 0.4\ndistance: 60\n");
	WritePlant(hills, "fern", "slope: [90, 80]\n");
	WritePlant(hills, "reed", "material: grass\nheight: [-7, -8]\n");
	const std::string source = ReadText(hills.Source());
	WriteText(hills.Source(), source + "plants: [grass, fern, reed]\n");
	hills.Paint("plants/fern", 0, {0, 0}, {6, 6});
	const Cook::CookReport report = hills.fixture.Run();
	CHECK(report.refusals == std::vector<std::string>{});
	CHECK(
	    std::ranges::none_of(
	        report.cooked,
	        [](const std::string &path) { return path.starts_with("models/terrain/"); }));

	const Geometry::TerrainIndex index = hills.Index();
	REQUIRE(index.plants.size() == 3);
	CHECK(index.plants[0].name == "grass");
	CHECK(index.plants[0].models == std::vector<std::string>{"models/clump.glb"});
	CHECK(index.plants[2].material == "grass");

	// Grass as the ground is of it, ferns where they are painted, reeds nowhere, as low as the ground
	// gets.
	const Laid tile{hills, "r0-c0"};
	CHECK(ParameterOf(tile, "plants") == glm::vec4{3.0f, -8.0f, 24.0f, 60.0f});
	CHECK(ParameterOf(tile, "shade0").x == 0.4f);
	int apart = 0;
	int most = 0;
	const Laid open{hills, "r0-c1"};
	for (std::uint32_t row = 0; row < 16; ++row)
		for (std::uint32_t column = 0; column < 16; ++column)
		{
			apart = std::max(
			    apart,
			    std::abs(Grown(hills, "r0-c0", 0, row, column) - tile.At("grass", 0, row, column)));
			CHECK(Grown(hills, "r0-c0", 1, row, column) == (row < 6 && column < 6 ? 255 : 0));
			CHECK(Grown(hills, "r0-c0", 2, row, column) == 0);
			most = std::max(most, Grown(hills, "r0-c1", 0, row, column));
			CHECK(
			    std::abs(Grown(hills, "r0-c1", 0, row, column) - open.At("grass", 0, row, column)) <=
			    1);
		}
	CHECK(apart <= 1);
	CHECK(most > 100);

	// Its heights, to the sixteen bits they are stored in.
	const std::vector<Cook::TextureLevel> heights =
	    Texels(hills.fixture.output / "textures/terrain/hills/r0-c0-heights.ktx2");
	REQUIRE(heights.size() == 1);
	REQUIRE(heights[0].width == kTerrainTile + 1);
	for (const int at : {0, 5, 8})
	{
		const std::size_t texel =
		    ((std::size_t{3} * (kTerrainTile + 1)) + static_cast<std::size_t>(at)) * 4;
		CHECK((heights[0].pixels[texel] * 256) + heights[0].pixels[texel + 1] == Hills::Height(at, 3));
	}

	// A stroke cooks the tile it is on and no other, nor any model.
	CHECK(hills.fixture.Run().cooked.empty());
	hills.Paint("plants/fern", 0, {0, 0}, {6, 7});
	CHECK(
	    Sorted(hills.fixture.Run().cooked) ==
	    std::vector<std::string>{"materials/terrain/hills/r0-c0.material.yaml"});
	CHECK(Grown(hills, "r0-c0", 1, 6, 2) == 255);

	// Paint over what grows by itself: white is all, black is none and the middle grey leaves it as it
	// was.
	hills.Paint("plants/grass", 0, {16, 0}, {32, 32});
	REQUIRE(hills.fixture.Run().refusals.empty());
	CHECK(ParameterOf(Laid{hills, "r0-c0"}, "plants").x == 2.0f);
	CHECK(Grown(hills, "r0-c1", 0, 8, 8) == 255);
	const int alone = open.At("grass", 0, 8, 8);
	WritePng16(
	    hills.fixture.source / "terrain/hills/plants/grass/r0-c0.png",
	    std::vector<std::uint16_t>(std::size_t{32} * 32, 128 * 257), 32);
	REQUIRE(hills.fixture.Run().refusals.empty());
	CHECK(std::abs(Grown(hills, "r0-c1", 0, 8, 8) - alone) <= 1);

	// By itself it is as much as its file says, more where its material gives way to another.
	WritePlant(hills, "grass", "material: grass\ngrows: [0.2, 0.8]\n");
	REQUIRE(hills.fixture.Run().refusals.empty());
	int wrong = 0;
	for (std::uint32_t row = 0; row < 16; ++row)
		for (std::uint32_t column = 0; column < 16; ++column)
		{
			const double share = open.At("grass", 0, row, column) / 255.0;
			const double grows = std::min((share * 0.2) + (4.0 * share * (1.0 - share) * 0.8), 1.0);
			wrong += std::abs(Grown(hills, "r0-c1", 0, row, column) - (grows * 255.0)) > 2.0 ? 1 : 0;
		}
	CHECK(wrong == 0);

	// With none it is as it was, to the byte.
	WriteText(hills.Source(), source);
	fs::remove_all(hills.fixture.source / "terrain" / "hills" / "plants");
	REQUIRE(hills.fixture.Run().refusals.empty());
	CHECK(ReadText(hills.fixture.output / materials) == without);
	CHECK_FALSE(fs::exists(hills.fixture.output / "textures/terrain/hills/r0-c0-plants.ktx2"));
}


namespace
{
// The hills with ground of a test's own, in metres by x and z.
void Mould(const Hills &hills, const std::function<double(double, double)> &height)
{
	for (const int row : {-1, 0})
	{
		std::vector<std::uint16_t> heights;
		for (int z = row * kTerrainCluster; z <= (row + 1) * kTerrainCluster; ++z)
			for (int x = 0; x <= kTerrainCluster; ++x)
				heights.push_back(
				    static_cast<std::uint16_t>(
				        std::lround((height(x * 2.0, z * 2.0) + 8.0) / 32.0 * 65535.0)));
		WritePng16(hills.Image(row), heights, kTerrainCluster + 1);
	}
}


// Cooks kinds of plant that all grow wherever the ground is grass but for the rules given, by the
// terrain's water, and gives what it warns of them.
std::vector<std::string> CookWaters(
    const Hills &hills, std::span<const std::string> rules, std::string_view water)
{
	std::string names;
	for (std::size_t kind = 0; kind < rules.size(); ++kind)
	{
		WritePlant(hills, std::format("kind{}", kind), "material: grass\n" + rules[kind] + "\n");
		names += std::format("{}kind{}", kind == 0 ? "" : ", ", kind);
	}
	hills.AddMaterial("ash");
	hills.WriteSource("[{material: grass}, {material: ash}]");
	WriteText(
	    hills.Source(),
	    std::format("{}plants: [{}]\nwater: [{}]\n", ReadText(hills.Source()), names, water));
	const Test::LogCapture log{Cook::kCook.name, Core::Severity::Warning};
	const Cook::CookReport report = hills.fixture.Run();
	CHECK(report.refusals == std::vector<std::string>{});
	std::vector<std::string> warnings = log.Messages();
	std::erase_if(
	    warnings, [](const std::string &warning) { return !warning.ends_with("so it grows nowhere"); });
	return warnings;
}


// How much of a kind grows at a place in metres, of 255, to the nearest of a texel a metre.
int GrownAt(const Hills &hills, std::size_t kind, double x, double z)
{
	const double tile = kTerrainTile * 2.0;
	const double row = std::floor(z / tile);
	const double column = std::floor(x / tile);
	const std::string name = std::format("r{}-c{}", static_cast<int>(row), static_cast<int>(column));
	const std::string_view image = std::array{"plants", "plants-b", "plants-c"}.at(kind / 4);

	// A tile where nothing grows has none.
	if (ParameterOf(Laid{hills, name}, "plants").x == 0.0f)
		return 0;
	const std::vector<Cook::TextureLevel> cover = Texels(
	    hills.fixture.output / "textures/terrain/hills" / std::format("{}-{}.ktx2", name, image));
	const auto texel = [&](double at, double of) { return static_cast<std::size_t>(at - (of * tile)); };
	return cover.at(0).pixels.at(
	    (((texel(z, row) * cover[0].width) + texel(x, column)) * 4) + (kind % 4));
}


// Level ground five centimetres over a pool a metre deep, whose shore is at x 13.9 on this side.
double PoolGround(double x, double z)
{
	return x >= 4.0 && x <= 12.0 && z >= 4.0 && z <= 12.0 ? -1.0 : 0.05;
}


constexpr std::string_view kPool = "middle: [8, 8], size: [14, 14], height: 0";
} // namespace


TEST_CASE("Plants grow by the depth of a terrain's water, and dry land's keep out of it")
{
	const Hills hills{"hills-water-depth"};
	Mould(hills, [](double x, double /*z*/) { return (x - 16.0) * 0.25; });

	// The last of them past the eighth, whose cover is the third image's.
	std::vector<std::string> rules(9);
	rules[1] = "depth: [-0.5, 1.5]\nshore: 50";
	rules[8] = "depth: [1, 3]";
	hills.Paint("plants/kind0", 0, {0, 0}, {32, 32});
	CHECK(CookWaters(hills, rules, "{middle: [8, 0], size: [20, 64], height: 0}").empty());

	const auto at = [&](double x)
	{
		return std::array{
		    GrownAt(hills, 0, x, 8.5), GrownAt(hills, 1, x, 8.5), GrownAt(hills, 8, x, 8.5)};
	};
	CHECK(at(3.5) == std::array{0, 0, 0});
	CHECK(at(8.5) == std::array{0, 0, 255});
	CHECK(at(10.5) == std::array{0, 64, 191});
	CHECK(at(13.5) == std::array{0, 255, 0});
	CHECK(at(17.5) == std::array{255, 64, 0});
	CHECK(at(19.5) == std::array{255, 0, 0});
	REQUIRE(hills.Index().water.size() == 1);
	CHECK(hills.Index().water[0].size == glm::dvec2{20.0, 64.0});
}


TEST_CASE("A marsh's plants keep near the shore, on ground no higher further off")
{
	const Hills hills{"hills-water-shore"};
	Mould(hills, PoolGround);
	const std::vector<std::string> rules{"depth: [-1, 2.5]\nshore: 6", "depth: [-1, 2.5]\nshore: 2"};
	CookWaters(hills, rules, std::format("{{{}}}", kPool));
	CHECK(GrownAt(hills, 0, 14.5, 8.5) == 255);
	CHECK(GrownAt(hills, 0, 17.5, 8.5) == 255);
	CHECK(std::abs(GrownAt(hills, 0, 19.5, 8.5) - 69) <= 1);
	CHECK(GrownAt(hills, 0, 21.5, 8.5) == 0);

	// As far out into the water as up the bank, and across the join of two clusters.
	CHECK(GrownAt(hills, 1, 12.5, 8.5) == 255);
	CHECK(GrownAt(hills, 1, 8.5, 8.5) == 0);
	CHECK(GrownAt(hills, 0, 10.5, 8.5) == 255);
	CHECK(GrownAt(hills, 0, 8.5, -1.5) > 0);
	CHECK(GrownAt(hills, 0, 8.5, -5.5) == 0);
}


TEST_CASE("Two lakes at two heights each have their own plants, and low ground by one is dry")
{
	const Hills hills{"hills-water-lakes"};

	// One to each cluster, ten metres apart in height; past the first's bank the ground is lower than
	// it.
	Mould(
	    hills,
	    [](double x, double z)
	    {
		    if (z < 0.0)
			    return 10.0 + PoolGround(x, z + 20.0);
		    return x > 14.0 ? -0.5 : x > 12.0 ? 1.0 : PoolGround(x, z);
	    });
	const std::vector<std::string> rules{"", "depth: [0, 2]", "depth: [-1, 2.5]\nshore: 8"};
	CookWaters(
	    hills, rules, std::format("{{{}}}, {{middle: [8, -12], size: [14, 14], height: 10}}", kPool));
	const auto at = [&](double x, double z)
	{ return std::array{GrownAt(hills, 0, x, z), GrownAt(hills, 1, x, z), GrownAt(hills, 2, x, z)}; };
	CHECK(at(8.5, 8.5) == std::array{0, 255, 255});
	CHECK(at(8.5, -11.5) == std::array{0, 255, 255});
	CHECK(at(15.5, -11.5) == std::array{255, 0, 255});
	CHECK(at(19.5, 8.5) == std::array{255, 0, 0});
}


TEST_CASE("Each kind of water has the plants that name it, and barren water has none")
{
	const Hills hills{"hills-water-kinds"};
	Mould(hills, PoolGround);
	const std::vector<std::string> rules{
	    "depth: [0, 2]\nwater: [fresh]",
	    "depth: [0, 2]\nwater: [brackish]",
	    "depth: [0, 2]\nwater: [salt]",
	    "depth: [0, 2]\nwater: [brackish, salt]",
	    "depth: [0, 2]",
	    ""};
	const std::vector<std::pair<std::string, std::vector<int>>> kinds{
	    {"", {255, 0, 0, 0, 255, 0}},
	    {", kind: brackish", {0, 255, 0, 255, 255, 0}},
	    {", kind: salt", {0, 0, 255, 255, 255, 0}},
	    {", kind: barren", {0, 0, 0, 0, 0, 0}},
	    {", kind: fresh", {255, 0, 0, 0, 255, 0}}};
	for (const auto &[kind, grown] : kinds)
	{
		CAPTURE(kind);
		const std::vector<std::string> warnings =
		    CookWaters(hills, rules, std::format("{{{}{}}}", kPool, kind));
		std::size_t without = 0;
		for (std::size_t plant = 0; plant < rules.size(); ++plant)
		{
			CAPTURE(plant);
			CHECK(GrownAt(hills, plant, 8.5, 8.5) == grown[plant]);
			without += !rules[plant].empty() && grown[plant] == 0 ? 1 : 0;
		}

		// And says which of them have no water of theirs at all.
		CHECK(warnings.size() == without);
		if (kind == ", kind: salt")
			CHECK(
			    warnings.front() == "defs/plants/kind0.yaml: it grows by fresh water, and "
			                        "terrain/hills.terrain.yaml has none, "
			                        "so it grows nowhere");
	}
}


TEST_CASE("The ground round barren water is dead, and thins back to what grows")
{
	const Hills hills{"hills-water-barren"};
	Mould(hills, PoolGround);
	const std::vector<std::string> rules{"", "depth: [-1, 2.5]\nshore: 14"};
	const auto cook = [&](std::string_view water) { CookWaters(hills, rules, water); };
	cook(std::format("{{{}, kind: barren}}", kPool));
	// How far it reaches is another along its edge, from half of what it says to the whole.
	int least = 255;
	int most = 0;
	for (double z = 4.5; z < 12.0; z += 1.0)
	{
		CHECK(GrownAt(hills, 0, 13.5, z) == 0);
		CHECK(GrownAt(hills, 0, 17.5, z) == 255);
		least = std::min(least, GrownAt(hills, 0, 15.5, z));
		most = std::max(most, GrownAt(hills, 0, 15.5, z));
	}
	CHECK(most - least > 60);
	CHECK(GrownAt(hills, 1, 19.5, 8.5) == 0);

	// Its ground is as it was, unless it says what it is laid of: whole on its bed and where nothing
	// grows.
	CHECK(Laid{hills, "r0-c0"}.weights.empty());
	cook(std::format("{{{}, kind: barren, dead: 8, ground: ash}}", kPool));
	const Laid near{hills, "r0-c0"};
	const Laid beside{hills, "r0-c1"};
	CHECK(near.At("ash", 0, 8, 8) == 255);
	CHECK(near.At("ash", 0, 8, 14) == 255);
	int fading = 0;
	for (std::uint32_t column = 1; column < 7; ++column)
	{
		CAPTURE(column);
		const int grass = beside.At("grass", 0, 8, column);
		CHECK(beside.At("ash", 0, 8, column) == 255 - grass);

		// Thinned by the dead ground, and again by what of its own material that left.
		CHECK(std::abs(GrownAt(hills, 0, 16.5 + column, 8.5) - (grass * grass / 255)) <= 1);
		fading += grass > 0 && grass < 255 ? 1 : 0;
	}
	CHECK(fading > 0);
	CHECK(beside.At("grass", 0, 8, 10) == 255);

	cook(std::format("{{{}, kind: barren, dead: 0}}", kPool));
	CHECK(GrownAt(hills, 0, 14.5, 8.5) == 255);
	CHECK(GrownAt(hills, 0, 8.5, 8.5) == 0);

	// A fresh pool further off is a marsh's shore where the barren one is nearer, and the barren one's
	// dead ground cuts it.
	Mould(
	    hills, [](double x, double z) { return std::min(PoolGround(x, z), PoolGround(x - 16.0, z)); });
	const std::string fresh = "{middle: [24, 8], size: [14, 14], height: 0}";
	cook(std::format("{{{}, kind: barren, dead: 1}}, {}", kPool, fresh));
	CHECK(GrownAt(hills, 1, 14.5, 8.5) > 0);
	CHECK(GrownAt(hills, 1, 15.5, 8.5) == 255);
	cook(std::format("{{{}, kind: barren, dead: 7}}, {}", kPool, fresh));
	CHECK(GrownAt(hills, 1, 14.5, 8.5) == 0);
	CHECK(GrownAt(hills, 1, 28.5, 8.5) == 255);

	// The top of a cliff that stands in it is out of its reach.
	Mould(hills, [](double x, double z) { return x > 12.0 ? 10.0 : PoolGround(x, z); });
	cook(std::format("{{{}, kind: barren}}", kPool));
	CHECK(GrownAt(hills, 0, 14.5, 8.5) == 255);
	CHECK(GrownAt(hills, 0, 1.5, 8.5) == 0);
}


namespace
{
// A biome's file, of kinds of plant that grow wherever it is.
void WriteBiome(
    const Hills &hills, const std::string &name, const std::string &prefix, int kinds,
    std::string_view share = "1")
{
	std::string grows;
	for (int kind = 0; kind < kinds; ++kind)
	{
		WritePlant(hills, std::format("{}{}", prefix, kind), "shade: 0.1\n");
		grows += std::format("  - {{plant: {}{}, share: {}}}\n", prefix, kind, share);
	}
	WriteText(
	    hills.fixture.source / "defs" / "biomes" / (name + ".yaml"),
	    std::format("version: 1\ngrows:{}\n{}", kinds == 0 ? " []" : "", grows));
}


void CookBiomes(const Hills &hills, std::string_view source)
{
	hills.WriteSource("[{material: grass}]");
	WriteText(hills.Source(), ReadText(hills.Source()) + std::string{source});
	CHECK(hills.fixture.Run().refusals == std::vector<std::string>{});
}


// The name of the biome a place is in, by the index, as a game asks for it.
std::string BiomeNameAt(const Geometry::TerrainIndex &index, double x, double z)
{
	const Geometry::TerrainBiome *pBiome = Geometry::BiomeAt(index, {x, z});
	return pBiome == nullptr ? "none" : pBiome->name;
}
} // namespace


TEST_CASE(
    "Each of a terrain's biomes has its own plants, more of them in one tile than it has channels")
{
	const Hills hills{"hills-biomes"};
	WriteBiome(hills, "meadow", "meadow", 9);
	WriteBiome(hills, "heath", "heath", 9, "0.5");
	WriteBiome(hills, "bog", "bog", 9);
	WritePlant(hills, "moss", "material: grass\nshade: 0\n");

	// In squares: heath from x 3 and bog below z 5 of it, in the first tile as in the rest.
	hills.Paint("biomes/heath", 0, {3, 0}, {16, 16}, 1);
	hills.Paint("biomes/bog", 0, {3, 5}, {16, 16}, 1);
	CookBiomes(
	    hills, "plants: [moss]\nbiomes: [{biome: meadow}, {biome: heath}, {biome: bog}]\nborder: 0\n");

	const Geometry::TerrainIndex index = hills.Index();
	CHECK(index.plants.size() == 28);
	REQUIRE(index.biomes);
	REQUIRE(index.biomes->size() == 3);
	CHECK((*index.biomes)[1].name == "heath");
	CHECK(
	    (*index.biomes)[1].plants == std::vector<std::uint32_t>{10, 11, 12, 13, 14, 15, 16, 17, 18, 0});

	// Its number, how dark the ground is beneath, its own nine and then the moss of every one.
	const auto at = [&](double x, double z)
	{
		std::vector<int> channels;
		for (const unsigned channel : {0u, 1u, 2u, 10u, 11u})
			channels.push_back(GrownAt(hills, channel, x, z));
		return channels;
	};
	CHECK(at(4.5, 4.5) == std::vector{0, 230, 255, 255, 255});
	CHECK(at(8.5, 4.5) == std::vector{1, 115, 128, 128, 255});
	CHECK(at(8.5, 12.5) == std::vector{2, 230, 255, 255, 255});

	// All of the kinds are on the first tile, the last four past the float that has the first.
	const Laid tile{hills, "r0-c0"};
	CHECK(ParameterOf(tile, "plants").x == static_cast<float>((1 << 24) - 1));
	CHECK(ParameterOf(tile, "kinds") == glm::vec4{15.0f, 0.0f, 0.0f, 0.0f});
	CHECK(ParameterOf(tile, "shade0") == glm::vec4{0.0f, 1.0f, 0.0f, 0.0f});
	CHECK(ParameterOf(tile, "shade1") == glm::vec4{0.0f});

	// A level's texel is one biome's, and not a mean of two.
	for (const Cook::TextureLevel &level :
	     Texels(hills.fixture.output / "textures/terrain/hills/r0-c0-plants.ktx2"))
		for (std::size_t texel = 0; texel < level.pixels.size(); texel += 4)
			CHECK(level.pixels[texel + 2] == (level.pixels[texel] == 1 ? 128 : 255));

	// What is sought where: a tile is one block, and the first has all three.
	CHECK(index.clusters[1].tiles[0].biomes == "0007");
	CHECK(index.clusters[1].tiles[1].biomes == "0006");

	// What a game is told, of four squares of two metres each.
	CHECK(index.clusters[1].biomes->size() == 16);
	CHECK(BiomeNameAt(index, 1.0, 1.0) == "meadow");
	CHECK(BiomeNameAt(index, 20.0, 4.0) == "heath");
	CHECK(BiomeNameAt(index, 20.0, 20.0) == "bog");
	CHECK(BiomeNameAt(index, 20.0, -4.0) == "meadow");
	CHECK(BiomeNameAt(index, 40.0, 4.0) == "none");
	CHECK(hills.fixture.Run().cooked.empty());
}


TEST_CASE("Where two biomes meet their plants are mixed over the border, alike on both sides of a join")
{
	const Hills hills{"hills-biome-border"};
	WriteBiome(hills, "meadow", "meadow", 1);
	WriteBiome(hills, "heath", "heath", 4);

	// From x 16 on, which is the join of two tiles, in metres.
	for (const int row : {-1, 0})
		hills.Paint("biomes/heath", row, {8, -16}, {16, 16}, 1);
	CookBiomes(hills, "biomes: [{biome: meadow}, {biome: heath}]\nborder: 16\n");

	// The share that is heath, by how far along x.
	std::array<int, 32> heath{};
	for (int x = 0; x < 32; ++x)
		for (int z = -32; z < 32; ++z)
			heath.at(static_cast<std::size_t>(x)) += GrownAt(hills, 0, x + 0.5, z + 0.5);
	const auto share = [&](std::size_t from, std::size_t to)
	{
		return std::accumulate(
		           heath.begin() + static_cast<std::ptrdiff_t>(from),
		           heath.begin() + static_cast<std::ptrdiff_t>(to), 0) /
		       (64.0 * static_cast<double>(to - from));
	};
	CHECK(share(0, 8) == 0.0);
	CHECK(share(8, 12) == doctest::Approx(0.125).epsilon(0.5));
	CHECK(share(14, 18) == doctest::Approx(0.5).epsilon(0.2));
	CHECK(share(20, 24) == doctest::Approx(0.875).epsilon(0.1));
	CHECK(share(24, 32) == 1.0);

	// How dark the ground is, a tenth for each kind, goes by how much of each biome there is and not by
	// the one chance took, which would be dark squares on the lighter side, 38 off in the middle. At
	// the most it is off by the quarter of the places that lie either side of the edge, and a metre's
	// change.
	for (int x = 0; x < 32; ++x)
	{
		const double mixed = 25.5 + (76.5 * std::clamp((x + 0.5 - 8.0) / 16.0, 0.0, 1.0));
		for (int z = -32; z < 32; ++z)
			CHECK(
			    std::abs(GrownAt(hills, 1, x + 0.5, z + 0.5) - mixed) <
			    (76.5 / 4.0) + (76.5 / 16.0) + 1.0);
	}

	// The line two tiles meet on, and two clusters.
	const auto levels = [&](const char *pTile)
	{
		return Texels(
		    hills.fixture.output / "textures/terrain/hills" / std::format("{}-plants.ktx2", pTile));
	};
	const std::vector<Cook::TextureLevel> first = levels("r0-c0");
	const std::vector<Cook::TextureLevel> right = levels("r0-c1");
	const std::vector<Cook::TextureLevel> above = levels("r-1-c0");
	for (std::size_t level = 0; level < first.size(); ++level)
	{
		const std::size_t side = first[level].width;
		for (std::size_t along = 0; along < side; ++along)
			for (const std::size_t channel : {0u, 1u})
			{
				CHECK(
				    first[level].pixels[(((along * side) + side - 1) * 4) + channel] ==
				    right[level].pixels[(along * side * 4) + channel]);
				CHECK(
				    above[level].pixels[((((side - 1) * side) + along) * 4) + channel] ==
				    first[level].pixels[(along * 4) + channel]);
			}
	}

	// The map for the game has no chance in it.
	const Geometry::TerrainIndex index = hills.Index();
	for (double z = -31.0; z < 32.0; z += 8.0)
	{
		CHECK(BiomeNameAt(index, 15.0, z) == "meadow");
		CHECK(BiomeNameAt(index, 17.0, z) == "heath");
	}

	// Chance goes by the place alone, by whole numbers: the same here as on any machine, at any cook,
	// and whatever is painted further off than the border.
	const auto picks = [&]
	{
		std::string row;
		for (int x = 0; x < 32; ++x)
			row += GrownAt(hills, 0, x + 0.5, 9.5) == 0 ? '.' : '#';
		return row;
	};
	const std::string picked = picks();
	CHECK(picked == ".................#.#############");
	hills.Paint("biomes/heath", 0, {8, 0}, {16, 9}, 1);
	fs::remove_all(hills.fixture.output);
	CookBiomes(hills, "biomes: [{biome: meadow}, {biome: heath}]\nborder: 16\n");
	CHECK(picks() == picked);
}


TEST_CASE("A terrain with its biomes off is cooked as one that has none, to the byte")
{
	const Hills hills{"hills-biomes-off"};
	WriteBiome(hills, "meadow", "meadow", 2);
	WritePlant(hills, "moss", "material: grass\n");
	CookBiomes(hills, "plants: [moss]\n");
	const std::string material = "materials/terrain/hills/r0-c0.material.yaml";
	const std::string cover = "textures/terrain/hills/r0-c0-plants.ktx2";
	const auto read = [&]
	{
		return std::tuple{
		    ReadText(hills.fixture.output / material), Core::ReadFile(hills.fixture.output / cover),
		    ReadText(hills.fixture.output / "defs/terrain/hills.yaml")};
	};
	const auto without = read();
	CHECK(std::get<2>(without).find("biome") == std::string::npos);

	hills.Paint("biomes/meadow", 0, {0, 0}, {8, 8}, 1);
	CookBiomes(hills, "plants: [moss]\nbiomes: [{biome: meadow}]\ngrowByBiome: true\n");
	CHECK(read() != without);
	CookBiomes(hills, "plants: [moss]\nbiomes: [{biome: meadow}]\ngrowByBiome: false\n");
	CHECK(read() == without);
}


TEST_CASE("A biome lies by height, slope and the water near it, and paint wins over its rules")
{
	const Hills hills{"hills-biome-rules"};

	// Level and low to x 16, a slope of a half to 24, and level and high past it.
	Mould(hills, [](double x, double /*z*/) { return std::clamp((x - 16.0) * 0.5, 0.0, 4.0); });
	for (const char *pName : {"plain", "height", "scree", "marsh"})
		WriteBiome(hills, pName, pName, 1);
	hills.Paint("biomes/plain", 0, {14, 0}, {16, 16}, 1);
	CookBiomes(
	    hills,
	    "biomes: [{biome: plain}, {biome: height, height: [3, 3.5]}, {biome: scree, slope: [15, 20]}, "
	    "{biome: marsh, shore: [3, 2], water: [barren]}]\nborder: 0\n"
	    "water: [{middle: [2, 0], size: [8, 64], height: 0.5, kind: barren, dead: 0}]\n");
	const Geometry::TerrainIndex index = hills.Index();
	CHECK(GrownAt(hills, 0, 1.5, 8.5) == 3);
	CHECK(GrownAt(hills, 0, 12.5, 8.5) == 0);
	CHECK(GrownAt(hills, 0, 20.5, 8.5) == 2);
	CHECK(GrownAt(hills, 0, 26.5, 8.5) == 1);
	CHECK(GrownAt(hills, 0, 30.5, 8.5) == 0);
	CHECK(GrownAt(hills, 0, 30.5, -8.5) == 1);
}


TEST_CASE(
    "A pebble lies on dead ground, where no plant grows, and a biome's kinds keep to their own rules")
{
	const Hills hills{"hills-biome-pebbles"};
	Mould(hills, PoolGround);
	WriteText(
	    hills.fixture.source / "defs/biomes/waste.yaml",
	    "version: 1\ngrows: [{plant: pebble}, {plant: grass}, {plant: high}]\n");
	WritePlant(hills, "pebble", "living: false\n");
	WritePlant(hills, "grass", "");
	WritePlant(hills, "high", "height: [5, 6]\n");
	hills.Paint("plants/grass", 0, {24, 0}, {32, 32});
	CookBiomes(
	    hills, "biomes: [{biome: waste}]\nwater: [{middle: [8, 8], size: [14, 14], height: 0, "
	           "kind: barren, dead: 4}]\n");
	const auto at = [&](double x)
	{
		return std::array{
		    GrownAt(hills, 2, x, 8.5), GrownAt(hills, 3, x, 8.5), GrownAt(hills, 4, x, 8.5)};
	};
	CHECK(at(8.5) == std::array{0, 0, 0});
	CHECK(at(14.5) == std::array{255, 0, 0});

	// Its paint, where a cluster has any: black is none and white all.
	CHECK(at(20.5) == std::array{255, 0, 0});
	CHECK(at(28.5) == std::array{255, 255, 0});
}


TEST_CASE("The cook refuses biomes it cannot lay, naming them")
{
	const Hills hills{"hills-biomes-refused"};
	const std::string source = ReadText(hills.Source());
	const auto says = [&](std::string_view biomes, std::string_view what)
	{
		WriteText(hills.Source(), std::format("{}biomes: {}\n", source, biomes));
		const Cook::CookReport report = hills.fixture.Run();
		REQUIRE(report.refusals.size() == 1);
		CHECK_MESSAGE(report.refusals.front().find(what) != std::string::npos, report.refusals.front());
	};
	says("[{biome: fen}]", "it has a biome 'fen', and there is no defs/biomes/fen.yaml");
	WriteBiome(hills, "fen", "sedge", 1);
	WriteBiome(hills, "moor", "ling", 1);
	says("[{biome: fen}, {biome: fen}]", "'fen' is among the biomes twice");
	says("[{biome: fen, slope: [1, 2]}]", "'fen', the first of the biomes");
	says(
	    "[{biome: fen}, {biome: moor, height: [2, 2]}]", "'moor' lies by a slope, a height or a shore");
	says("[{biome: fen}, {biome: moor, shore: [60, 2]}]", "'moor' lies by a shore that is not 0 to 50");
	says("[{biome: fen}, {biome: moor, water: [salt]}]", "'moor' lies by a kind of water");
	says("[{biome: fen}]\nborder: -1", "its border between biomes is 0 to 200");
	says("[{biome: fen}]\nplants: [lichen]", "defs/plants/lichen.yaml");

	// One over what a biome may have, which counts what grows in every one.
	WriteBiome(hills, "fen", "sedge", 10);
	WriteText(hills.Source(), source + "biomes: [{biome: fen}]\n");
	CHECK(hills.fixture.Run().refusals.empty());
	WritePlant(hills, "lichen", "");
	says("[{biome: fen}]\nplants: [lichen]", "defs/biomes/fen.yaml: a biome has 10 kinds at most");
	says(
	    "[{biome: fen}]\nplants: [lichen]",
	    "sedge9) and 1 that the terrain has grow in every one (lichen)");
	std::string many = "[{biome: fen}";
	for (int biome = 1; biome <= 16; ++biome)
		many += std::format(", {{biome: moor{}}}", biome);
	says(many + "]", "a terrain has 16 biomes at most, and 'moor16' is one more");

	hills.Paint("biomes/mire", 0, {0, 0}, {1, 1}, 1);
	says("[{biome: fen}]", "biomes/mire/r0-c0.png: it is paint of 'mire'");
	fs::remove_all(hills.fixture.source / "terrain/hills/biomes");
	for (const auto &[grows, what] : std::vector<std::pair<std::string_view, std::string_view>>{
	         {"[{plant: ling0}, {plant: ling0}]", "'ling0' grows there twice"},
	         {"[{plant: ling0, share: 0}]", "the share of 'ling0'"},
	         {"[{plant: ling0, share: 1.5}]", "the share of 'ling0'"},
	         {"[{tree: oak}]", "it is not a biome"}})
	{
		CAPTURE(grows);
		WriteText(
		    hills.fixture.source / "defs/biomes/fen.yaml",
		    std::format("version: 1\ngrows: {}\n", grows));
		says("[{biome: fen}]", "defs/biomes/fen.yaml: ");
		says("[{biome: fen}]", what);
	}
}


TEST_CASE("The cook refuses plants it cannot grow, naming the file")
{
	const Hills hills{"hills-plants-refused"};
	const std::string source = ReadText(hills.Source());
	const auto says = [&](std::string_view plants, std::string_view what)
	{
		WriteText(hills.Source(), std::format("{}plants: {}\n", source, plants));
		const Cook::CookReport report = hills.fixture.Run();
		REQUIRE(report.refusals.size() == 1);
		CHECK_MESSAGE(report.refusals.front().find(what) != std::string::npos, report.refusals.front());
	};
	says("[moss]", "defs/plants/moss.yaml");
	WritePlant(hills, "moss", "material: rock\n");
	says("[moss]", "defs/plants/moss.yaml: it grows on 'rock', which the terrain does not have");
	WritePlant(hills, "moss", "density: 0\n");
	says("[moss]", "defs/plants/moss.yaml");
	WritePlant(hills, "moss", "levels: [20, 5]\n");
	says("[moss]", "nearest first");
	WritePlant(hills, "moss", "material: grass\n");
	says("[moss, moss]", "terrain/hills.terrain.yaml");
	WriteText(hills.Source(), source + "plants: [moss]\n");
	CHECK(hills.fixture.Run().refusals.empty());
	hills.Paint("plants/heather", 0, {0, 0}, {1, 1});
	says("[moss]", "plants/heather/r0-c0.png");
	fs::remove_all(hills.fixture.source / "terrain/hills/plants");
	for (const auto &[rules, what] : std::vector<std::pair<std::string_view, std::string_view>>{
	         {"depth: [1, -1]\nshore: 2\n", "the lesser first"},
	         {"depth: [-1, 1]\n", "it has no shore"},
	         {"shore: 2\n", "no depth"},
	         {"water: [salt]\n", "no depth"},
	         {"depth: [0, 1]\nshore: 0\n", "its shore is above 0"},
	         {"depth: [0, 1]\nwater: [soda]\n", "soda"},
	         {"depth: [0, 1]\nwater: [fresh, barren]\n", "the kind that nothing grows in"}})
	{
		CAPTURE(rules);
		WritePlant(hills, "moss", rules);
		says("[moss]", "defs/plants/moss.yaml: ");
		says("[moss]", what);
	}
	const auto refuses = [&](std::string_view water, std::string_view what)
	{ says(std::format("[]\nwater: [{{middle: [0, 0], {}}}]", water), what); };
	refuses("size: [8, 0], height: 1", "water has a middle");
	refuses("size: [8, 8], height: 1, kind: soda", "soda");
	refuses("size: [8, 8], height: 1, kind: salt, dead: 4", "only barren water kills");
	refuses("size: [8, 8], height: 1, kind: barren, dead: -1", "is 0 to 50 across");
	refuses("size: [8, 8], height: 1, ground: grass", "only barren water kills");
	refuses("size: [8, 8], height: 1, kind: barren, ground: ash", "of 'ash', which is not among");
}


TEST_CASE("The cook refuses paint and materials the ground cannot be laid of, and warns of no relief")
{
	const Hills hills{"hills-paint-refused"};
	Paint(hills);
	const auto refusal = [&]
	{
		const Cook::CookReport report = hills.fixture.Run();
		REQUIRE(report.refusals.size() == 1);
		return report.refusals.front();
	};
	const auto says = [&](std::string_view what)
	{
		const std::string said = refusal();
		CHECK_MESSAGE(said.find(what) != std::string::npos, said);
	};

	// A ninth in a tile, there for no more than its neighbour's paint on their join.
	std::string many = "[{material: grass}";
	for (int index = 1; index < 9; ++index)
	{
		const std::string name = std::format("m{}", index);
		hills.AddMaterial(name);
		many += std::format(", {{material: {}}}", name);
		if (index < 8)
			hills.Paint(name, 0, {index, 2}, {index + 1, 3});
	}
	fs::remove_all(hills.fixture.source / "terrain" / "hills" / "tar");
	fs::remove_all(hills.fixture.source / "terrain" / "hills" / "gravel");
	hills.WriteSource(many + "]");
	CHECK(hills.fixture.Run().refusals.empty());
	hills.Paint("m8", -1, {12, -1}, {13, 0});
	says("8 materials at most, those that reach over its edges among them, and r0-c0 has 9: grass, m1");

	hills.Paint("m9", 0, {0, 0}, {1, 1});
	says("terrain/hills/m9/r0-c0.png: it is paint of 'm9'");
	fs::remove_all(hills.fixture.source / "terrain" / "hills" / "m9");
	WritePng16(hills.fixture.source / "terrain" / "hills" / "m8" / "r-1-c0.png", 0, 31);
	says("terrain/hills/m8/r-1-c0.png: a cluster's paint is a grey image, 32 by 32");
	fs::remove_all(hills.fixture.source / "terrain" / "hills" / "m8");

	hills.AddMaterial("m1", "[3, 0, 0, 0]");
	says("materials/ground/m1.material.yaml: ground cannot be laid of it: a repeat of 3 m does not");
	hills.AddMaterial("m1", "[0, 0, 0, 0]");
	says("its parameter 'ground' is not the metres");
	const fs::path file = hills.fixture.source / "materials" / "ground" / "m1.material.yaml";
	WriteText(file, "version: 1\nprogram: mesh_triplanar\n");
	says("its program is 'mesh_triplanar'");
	WriteText(
	    file, "version: 1\nprogram: mesh\nparameters:\n  - {name: clearcoat, value: [1, 0, 0, 0]}\n");
	says("the ground's program has no 'clearcoat'");

	// A depth with nothing in the alpha to be that deep.
	hills.AddMaterial("m1", "[4, 0.05, 0, 0]");
	const Test::LogCapture log{Cook::kCook.name, Core::Severity::Warning};
	CHECK(hills.fixture.Run().refusals.empty());
	const std::vector<Test::CapturedRecord> records = log.Records();
	REQUIRE(records.size() == 1);
	CHECK(records[0].message.find("textures/ground/m1-color.ktx2 has no relief") != std::string::npos);
}


namespace
{
// A road of tar over gravel across the two clusters' join, on the tiles of the first column alone.
const std::string kRoad =
    "version: 1\nmaterial: tar\nshoulder: gravel\nstrip: lines\nrepeat: 8\nsteepest: 20\nnodes:\n"
    "  - {place: [4, 10, -10], out: [0, 6], width: 4, shoulder: 1}\n"
    "  - {place: [7, 11, 9], in: [-3, -5], width: 4, bank: 6, shoulder: 1}\n";


struct Roaded : Hills
{
	explicit Roaded(const char *name) : Hills{name}
	{
		AddMaterial("gravel");
		AddMaterial("tar");
		WriteSource("[{material: grass}, {material: gravel}, {material: tar}]");
		WriteText(
		    fixture.source / "materials" / "ground" / "lines.material.yaml",
		    "version: 1\nprogram: mesh\nparameters:\n  - {name: metallicRoughness, value: [0, 1, 0, "
		    "0]}\n"
		    "  - {name: alphaTest, value: [0.25, 0, 0, 0]}\ntextures:\n"
		    "  - {slot: baseColor, path: textures/ground/lines-color.png}\n");
		WritePng(fixture.source / "textures" / "ground" / "lines-color.png", 0);
	}


	fs::path Road(const std::string &name = "main") const
	{
		return fixture.source / "defs" / "roads" / "hills" / (name + ".yaml");
	}


	// Every file cooked but the record, by its path.
	std::map<std::string, std::vector<std::byte>> Cooked() const
	{
		std::map<std::string, std::vector<std::byte>> files;
		for (const auto &entry : fs::recursive_directory_iterator{fixture.output})
			if (entry.is_regular_file() && entry.path().filename() != "cook-record.yaml")
				files.emplace(
				    entry.path().lexically_relative(fixture.output).generic_string(),
				    Core::ReadFile(entry.path()));
		return files;
	}
};
} // namespace


TEST_CASE("A road is the same to a millimetre in the cook and in the Blender add-on")
{
	const fs::path data = fs::path{JETTISON_COOK_TEST_DATA} / "road";
	const auto read = [&](const char *name)
	{ return Cook::ReadRoad(ReadText(data / name), (data / name).string()); };
	constexpr double kSpacing = 2.0;
	std::vector<Cook::RoadSource> sources;
	std::string table;
	glm::dvec2 corner{-40.0, -24.0};
	SUBCASE("two that meet")
	{
		sources = {read("bend.yaml"), read("cross.yaml")};
		table = "places.txt";
	}
	SUBCASE("a ring with a bridge")
	{
		sources = {read("ring.yaml")};
		table = "ring-places.txt";
		corner.y = -32.0;
	}
	SUBCASE("one with a tunnel")
	{
		sources = {read("tunnel.yaml")};
		table = "tunnel-places.txt";
		corner.y = -32.0;
	}
	const Cook::Roads roads{sources, kSpacing};
	const std::optional<Cook::StripImage> strip = roads.Strip(corner, 50);
	REQUIRE(strip);

	std::istringstream places{ReadText(data / table)};
	double apart = 0.0;
	std::size_t compared = 0;
	std::size_t onStrip = 0;
	for (std::string line; std::getline(places, line);)
	{
		if (line.starts_with('#'))
			continue;
		std::istringstream values{line};
		glm::dvec2 place;
		double own = 0.0;
		std::array<double, 3> laid{};
		glm::dvec3 lies;
		values >> place.x >> place.y >> own >> laid[0] >> laid[1] >> laid[2] >> lies.x >> lies.y >>
		    lies.z;
		REQUIRE(values);
		CAPTURE(place.x);
		CAPTURE(place.y);
		// In the tunnel's table alone.
		bool cut = false;
		values >> cut;
		CHECK(roads.IsCut(place) == cut);
		std::array<double, 3> ours{roads.Height(place, own).value_or(own), 0.0, 0.0};
		for (const Cook::RoadPlace &here : roads.At(place))
		{
			ours[1] = std::max(ours[1], Cook::RoadLaid(here, kSpacing / Cook::kPaintTexels));
			ours[2] = std::max(ours[2], Cook::ShoulderLaid(here));
		}
		for (std::size_t value = 0; value < laid.size(); ++value)
			apart = std::max(apart, std::abs(ours[value] - laid[value]));

		// A texel a metre.
		const glm::dvec2 texel = place - corner;
		const glm::vec4 image = strip->texels.at(
		    (static_cast<std::size_t>(texel.y) * strip->side) + static_cast<std::size_t>(texel.x));
		CHECK((image.w > 0.0f) == (lies.z > 0.0));
		if (lies.z > 0.0)
		{
			const double turn = lies.y * 2.0 * glm::pi<double>();
			apart = std::max(
			    {apart, std::abs(image.x - lies.x), std::abs(image.y - std::cos(turn)),
			     std::abs(image.z - std::sin(turn)), std::abs(image.w - lies.z)});
			++onStrip;
		}
		++compared;
	}
	CHECK(compared > 250);
	CHECK(onStrip > 80);
	CHECK(apart < 0.001);
}


TEST_CASE("A road raises, paints and marks the ground alike either side of a join, and leaves the rest")
{
	const Roaded hills{"hills-road"};
	REQUIRE(hills.fixture.Run().refusals.empty());
	const auto without = hills.Cooked();
	CHECK(
	    ReadText(hills.fixture.output / "materials/terrain/hills/r0-c0.material.yaml").find("road") ==
	    std::string::npos);

	WriteText(hills.Road(), kRoad);
	const Cook::CookReport report = hills.fixture.Run();
	REQUIRE(report.refusals.empty());
	const auto with = hills.Cooked();

	// Untouched tiles to the byte.
	for (const char *pTile : {"r-2-c1", "r-1-c1", "r0-c1", "r1-c1"})
		for (const std::string &file :
		     {std::format("models/terrain/hills/{}.glb", pTile),
		      std::format("models/terrain/hills/{}.meshlets", pTile),
		      std::format("materials/terrain/hills/{}.material.yaml", pTile)})
		{
			CAPTURE(file);
			CHECK(with.at(file) == without.at(file));
		}
	CHECK(with.at("models/terrain/hills/r0-c0.glb") != without.at("models/terrain/hills/r0-c0.glb"));

	// The heights: on its middle line at each end, and the samples both clusters have.
	std::map<int, Physics::ShapeDefinition> fields;
	std::map<int, std::vector<std::optional<float>>> heights;
	for (const int row : {-1, 0})
	{
		const std::string name = std::format("collision/terrain/hills/r{}-c0.collision", row);
		fields.emplace(row, Physics::ReadCollisionFile(with.at(name), name).parts.at(0));
		heights.emplace(row, Physics::SampleHeights(name, fields.at(row)));
	}
	const std::size_t side = kTerrainCluster + 1;
	const auto height = [&](int row, int x, int z)
	{
		return heights.at(row)
		    .at((static_cast<std::size_t>(z - (row * kTerrainCluster)) * side) +
		        static_cast<std::size_t>(x))
		    .value();
	};
	CHECK(height(-1, 2, -5) == doctest::Approx(10.0).epsilon(0.0005));
	int raised = 0;
	for (int x = 0; x <= kTerrainCluster; ++x)
	{

		// Each is within a millimetre of the one sample.
		CHECK(std::abs(height(-1, x, 0) - height(0, x, 0)) <= 0.002f);
		const float was = Physics::HeightOf(*fields.at(0).heightField, Hills::Height(x, 0));
		raised += std::abs(height(0, x, 0) - was) > 0.001f ? 1 : 0;
	}
	CHECK(raised >= 4);

	// The paint, and where the strip lies, on the join and at every level.
	const Laid north{hills, "r-1-c0"};
	const Laid south{hills, "r0-c0"};
	int most = 0;
	for (const std::string name : {"grass", "gravel", "tar"})
		for (std::size_t level = 0; level < 3; ++level)
			for (std::uint32_t along = 0; along < 16u >> level; ++along)
			{
				const int here = south.At(name, level, 0, along);
				CHECK(north.At(name, level, (16u >> level) - 1, along) == here);
				most = std::max(most, name == "tar" ? here : 0);
			}
	CHECK(most == 255);
	const auto halves = [&](const char *pTile)
	{
		const std::vector<std::byte> bytes =
		    with.at(std::format("textures/terrain/hills/{}-road-mask.ktx2", pTile));
		ktxTexture2 *pTexture = nullptr;
		REQUIRE(
		    ktxTexture2_CreateFromMemory(
		        reinterpret_cast<const ktx_uint8_t *>(bytes.data()), bytes.size(),
		        KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT, &pTexture) == KTX_SUCCESS);
		CHECK(pTexture->vkFormat == 97);
		CHECK(pTexture->baseWidth == 17);
		CHECK(pTexture->numLevels == 1);
		std::vector<std::uint64_t> texels(std::size_t{17} * 17);
		std::memcpy(
		    texels.data(), ktxTexture_GetData(ktxTexture(pTexture)),
		    texels.size() * sizeof(std::uint64_t));
		ktxTexture2_Destroy(pTexture);
		return texels;
	};
	const std::vector<std::uint64_t> above = halves("r-1-c0");
	const std::vector<std::uint64_t> below = halves("r0-c0");
	CHECK(std::equal(above.end() - 17, above.end(), below.begin()));
	CHECK(
	    std::ranges::any_of(
	        std::span{below}.first(17),
	        [](std::uint64_t texel) { return glm::unpackHalf4x16(texel).w > 0.0f; }));
	const auto road =
	    std::ranges::find(south.material.parameters, "road", &Geometry::MaterialParameter::name);
	REQUIRE(road != south.material.parameters.end());
	CHECK(road->value == glm::vec4{0.125f, 0.25f, 1.0f, 1.0f});

	// What a wheel meets there.
	CHECK(SurfaceAt(fields.at(0), 2, 0) == "tar");

	// Taken away, the ground is what it was.
	CHECK(hills.fixture.Run().cooked.empty());
	fs::remove(hills.Road());
	REQUIRE(hills.fixture.Run().refusals.empty());
	CHECK(hills.Cooked() == without);
}


namespace
{
TEST_CASE("No plant grows on a road or its shoulder, whatever is painted")
{
	const Roaded hills{"hills-road-plants"};
	WritePlant(hills, "fern", "");
	WriteText(hills.Source(), ReadText(hills.Source()) + "plants: [fern]\n");
	hills.Paint("plants/fern", 0, {0, 0}, {32, 32});
	WriteText(hills.Road(), kRoad);
	REQUIRE(hills.fixture.Run().refusals.empty());
	const Laid tile{hills, "r0-c0"};
	int laid = 0;
	int grown = 0;
	for (std::uint32_t row = 0; row < 16; ++row)
		for (std::uint32_t column = 0; column < 16; ++column)
		{
			const int road =
			    std::max(tile.At("tar", 0, row, column), tile.At("gravel", 0, row, column));
			if (road == 255)
			{
				++laid;
				CHECK(Grown(hills, "r0-c0", 0, row, column) == 0);
			}
			grown += road == 0 && Grown(hills, "r0-c0", 0, row, column) == 255 ? 1 : 0;
		}
	CHECK(laid > 0);
	CHECK(grown > 0);
}


// A straight road up the clusters' first tiles, on a bridge from its second node to its third and with
// things beside it after that.
const std::string kBridged =
    "version: 1\nmaterial: tar\nshoulder: gravel\nstrip: lines\nrepeat: 8\nnodes:\n"
    "  - {place: [8, 12, -28], out: [0, 4], width: 4, shoulder: 1}\n"
    "  - {place: [8, 12, -20], in: [0, -4], out: [0, 6], width: 4, shoulder: 1, bridge: slab}\n"
    "  - {place: [8, 12, 4], in: [0, -6], out: [0, 6], width: 4, shoulder: 1, right: [posts], "
    "left: [kerb]}\n"
    "  - {place: [8, 12, 28], in: [0, -6], width: 4, shoulder: 1}\n";

const std::string kSlab =
    "version: 1\nmaterial: concrete\noutline:\n  - {out: 0.5, up: 0}\n  - {out: 0.5, up: -1}\n";


struct Bridged : Roaded
{
	explicit Bridged(const char *name) : Roaded{name}
	{
		AddMaterial("concrete", "[2, 0, 0, 0]");
		Put("bridges/slab", kSlab);
		Put("roadside/posts", "version: 1\nmodel: models/terrain.gltf\nout: 1\nevery: 5\n");
		Put("roadside/kerb",
		    "version: 1\nmodel: models/terrain.gltf\nout: 0\nevery: 2\njoined: true\nsolid: "
		    "false\n");
	}


	void Put(const std::string &name, const std::string &text) const
	{
		WriteText(fixture.source / "defs" / (name + ".yaml"), text);
	}


	Physics::ShapeDefinition Solid(const std::string &cluster) const
	{
		const std::string name = "collision/terrain/hills/" + cluster + ".collision";
		return Physics::ReadCollisionFile(Core::ReadFile(fixture.output / name), name);
	}
};


// What the triangles of a closed mesh hold, above nought when all face outward.
double Volume(std::span<const Geometry::ModelPart> parts)
{
	double volume = 0.0;
	for (const Geometry::ModelPart &part : parts)
		for (std::size_t corner = 0; corner < part.triangles.size(); corner += 3)
		{
			const auto at = [&](std::size_t index)
			{ return glm::dvec3{part.positions.at(part.triangles.at(corner + index))}; };
			volume += glm::dot(at(0), glm::cross(at(1), at(2))) / 6.0;
		}
	return volume;
}
} // namespace


TEST_CASE("A bridge's deck is closed, faces outward and has its parapets on the road's own sides")
{
	const Cook::BridgeSource bridge{
	    "slab", "concrete", {{0.0, 0.5}, {0.4, 0.5}, {0.5, -1.0}, {-0.5, -1.5}}, {}};
	const auto deck = [&](const glm::dvec2 &heading, double bank)
	{
		std::vector<Cook::RoadStation> way;
		for (int step = 0; step <= 40; ++step)
			way.push_back(
			    {glm::dvec2{100.0, 50.0} + (heading * (step * 0.5)), heading, 7.0 + (step * 0.5), 3.0,
			     6.0, bank, 0.0});
		return Cook::DeckOf(way, bridge, {"lines", 8.0, true, "concrete", 2.0});
	};

	// Of its cross-section, in square metres.
	constexpr double kArea = 10.350;
	for (const glm::dvec2 heading :
	     {glm::dvec2{0.0, -1.0}, glm::dvec2{0.6, 0.8}, glm::dvec2{-1.0, 0.0}})
		for (const double bank : {0.0, 8.0})
		{
			const Cook::Deck made = deck(heading, bank);
			CHECK(made.origin == glm::dvec3{100.0, 3.0, 50.0});
			CHECK(Volume(made.parts) == doctest::Approx(kArea * 20.0).epsilon(0.001));

			// Each edge is gone along both ways as often.
			std::map<std::array<float, 6>, int> edges;
			for (const Geometry::ModelPart &part : made.parts)
				for (std::size_t corner = 0; corner < part.triangles.size(); ++corner)
				{
					const std::size_t next = corner % 3 == 2 ? corner - 2 : corner + 1;
					const glm::vec3 a = part.positions.at(part.triangles.at(corner));
					const glm::vec3 b = part.positions.at(part.triangles.at(next));
					++edges[{a.x, a.y, a.z, b.x, b.y, b.z}];
					--edges[{b.x, b.y, b.z, a.x, a.y, a.z}];
				}
			CHECK(std::ranges::all_of(edges, [](const auto &edge) { return edge.second == 0; }));

			// The strip once over the road, its left at nought, and up it less a repeat every 8 m.
			const Geometry::ModelPart &road = made.parts.front();
			const glm::dvec2 right{-heading.y, heading.x};
			for (std::size_t point = 0; point < road.positions.size(); ++point)
			{
				const glm::vec3 place = road.positions[point];
				CHECK(road.normals[point].y > 0.9f);
				CHECK(
				    glm::dot(right, glm::dvec2{place.x, place.z}) ==
				    doctest::Approx(road.uvs[point].x == 0.0f ? -3.0 : 3.0));
				CHECK(
				    road.uvs[point].y ==
				    doctest::Approx(-(7.0 + glm::dot(heading, glm::dvec2{place.x, place.z})) / 8.0));
			}
		}

	Cook::BridgeSource crossed = bridge;
	crossed.outline = {{0.5, -1.0}, {0.5, 1.0}, {0.0, -1.0}};
	const std::vector<Cook::RoadStation> way{
	    {{0.0, 0.0}, {1.0, 0.0}, 0.0, 0.0, 6.0, 0.0, 0.0},
	    {{9.0, 0.0}, {1.0, 0.0}, 9.0, 0.0, 6.0, 0.0, 0.0}};
	CHECK_THROWS_AS(Cook::DeckOf(way, crossed, {}), std::runtime_error);
}


TEST_CASE(
    "The wall at a tunnel's mouth follows a hill that leans across the road, and is closed all round")
{
	const Cook::TunnelSource tunnel{"bore", "concrete", {{0.5, 0.0}, {0.5, 3.0}, {-1.0, 4.0}}, 0.6};
	for (const glm::dvec2 heading : {glm::dvec2{0.0, -1.0}, glm::dvec2{0.6, 0.8}})
	{
		std::vector<Cook::RoadStation> way;
		for (int step = 0; step <= 40; ++step)
			way.push_back({heading * (step * 1.0), heading, step * 1.0, 0.0, 6.0, 0.0, 0.0});
		const glm::dvec2 right{-heading.y, heading.x};

		// Its lower side on the right, and higher the further in from either mouth.
		const auto leaning = [&](const glm::dvec2 &place)
		{
			const double along = glm::dot(place, heading);
			return 6.0 - (0.3 * glm::dot(place, right)) + (0.2 * std::min(along, 40.0 - along));
		};
		const auto wall = [&](const Cook::GroundHeight &ground)
		{
			return Cook::LiningOf(way, tunnel, {"lines", 8.0, true, "concrete", 2.0}, 1.0, ground)
			    .parts.back();
		};
		const Geometry::ModelPart made = wall(leaning);

		// The rows it looks along are a sixteenth of its 4.5 m apart, and its face has those of the
		// first third.
		std::map<std::pair<int, int>, float> tops;
		for (const glm::vec3 &at : made.positions)
		{
			const glm::dvec2 place{at.x, at.z};
			const double along = glm::dot(place, heading);
			const double across = glm::dot(place, right);
			CAPTURE(along);
			CAPTURE(across);
			if (std::abs(across) < 6.99)
				continue;
			CHECK(std::abs(across) == doctest::Approx(7.0));
			float &top = tops.try_emplace({std::lround(across), std::lround(along * 2.0)}, -100.0f)
			                 .first->second;
			top = std::max(top, at.y);
		}
		CHECK(tops.size() == 8);
		for (const auto &[where, top] : tops)
		{
			const double in = std::min(where.second, 80 - where.second) / 2.0;
			const double looked = in == 0.0 ? 4.5 * 5.0 / 16.0 : in;
			CHECK(
			    top ==
			    doctest::Approx(6.0 - (0.3 * where.first) + (0.2 * looked) + 0.6).epsilon(0.001));
		}

		// Open at its foot alone, which is in the ground, and to the room; and each side faces out.
		std::map<std::array<float, 6>, int> edges;
		for (std::size_t corner = 0; corner < made.triangles.size(); ++corner)
		{
			const std::size_t first = corner - (corner % 3);
			const auto at = [&](std::size_t of)
			{ return made.positions.at(made.triangles.at(first + of)); };
			const glm::vec3 a = at(corner % 3);
			const glm::vec3 b = at((corner + 1) % 3);
			++edges[{a.x, a.y, a.z, b.x, b.y, b.z}];
			--edges[{b.x, b.y, b.z, a.x, a.y, a.z}];
			CHECK(
			    glm::dot(
			        glm::cross(at(1) - at(0), at(2) - at(0)),
			        made.normals.at(made.triangles.at(corner))) > 0.0f);
		}
		const auto isOpen = [&](float x, float y, float z)
		{ return y == -1.0f || std::abs(glm::dot(glm::dvec2{x, z}, right)) < 3.61; };
		for (const auto &[edge, count] : edges)
			if (count != 0)
				CHECK((isOpen(edge[0], edge[1], edge[2]) && isOpen(edge[3], edge[4], edge[5])));

		// Over low ground it is as high as the room needs, and comes down to the ground on both sides.
		for (const glm::vec3 &at : wall([](const glm::dvec2 &) { return 1.0; }).positions)
		{
			const double across = std::abs(glm::dot(glm::dvec2{at.x, at.z}, right));
			CHECK(at.y < (across > 6.9 ? 1.61 : 4.61));
			if (across > 6.9)
				CHECK((at.y == -1.0f || at.y > 1.59f));
		}
	}
}


TEST_CASE("A row beside a road is of whole ones, faces away from it and is turned as a scene turns it")
{
	std::vector<Cook::RoadStation> way;
	for (int step = 0; step <= 60; ++step)
	{
		const double angle = step * 0.02;
		way.push_back(
		    {{50.0 * std::sin(angle), 50.0 * std::cos(angle)},
		     {std::cos(angle), -std::sin(angle)},
		     step * 1.0,
		     0.0,
		     6.0,
		     0.0,
		     0.0});
	}
	const auto slope = [](const glm::dvec2 &place) -> std::optional<double> { return place.x * 0.2; };
	for (const bool joined : {false, true})
		for (const bool right : {false, true})
		{
			CAPTURE(joined);
			CAPTURE(right);
			const Cook::RowSource row{"row", "post", 1.0, 7.0, joined, true};
			const std::vector<Cook::Standing> standings = Cook::RowOf(way, row, right, slope);

			// Round a circle to the left, of 54 m on the right and 46 m on the left.
			const double radius = right ? 54.0 : 46.0;
			CHECK(standings.size() == static_cast<std::size_t>(std::round(radius * 1.2 / 7.0)));
			for (const Cook::Standing &standing : standings)
			{
				const glm::dvec2 plan{standing.place.x, standing.place.z};
				CHECK(glm::length(plan) == doctest::Approx(radius).epsilon(joined ? 0.01 : 0.001));
				CHECK(standing.place.y == doctest::Approx(plan.x * 0.2));
				const glm::dvec3 away = standing.turn[0];
				CHECK(
				    glm::dot(glm::dvec2{away.x, away.z}, plan) * (right ? 1.0 : -1.0) > 0.99 * radius);
				CHECK(glm::determinant(standing.turn) == doctest::Approx(1.0));
				if (!joined)
					CHECK(standing.turn[1].y == doctest::Approx(1.0));
				else
					CHECK(std::abs(standing.turn[2].y) > 0.05);

				// As Scene::TransformComponent::rotation is taken.
				const glm::dvec3 angles = Cook::AnglesOf(standing.turn);
				glm::dmat4 turned{1.0};
				turned = glm::rotate(turned, angles.x, {1.0, 0.0, 0.0});
				turned = glm::rotate(turned, angles.y, {0.0, 1.0, 0.0});
				turned = glm::rotate(turned, angles.z, {0.0, 0.0, 1.0});
				for (int axis = 0; axis < 3; ++axis)
					CHECK(glm::distance(glm::dvec3{turned[axis]}, standing.turn[axis]) < 1.0e-9);
			}
		}
}


TEST_CASE("A bridge is built over ground left alone, and what stands beside a road is in its clusters")
{
	const Bridged hills{"hills-bridge"};
	REQUIRE(hills.fixture.Run().refusals.empty());
	const Physics::ShapeDefinition bare = hills.Solid("r-1-c0");
	CHECK(bare.parts.size() == 1);
	WriteText(hills.Road(), kBridged);
	const Cook::CookReport report = hills.fixture.Run();
	REQUIRE_MESSAGE(report.refusals.empty(), report.refusals.front());
	const auto cooked = hills.Cooked();

	// The bridge is its middle's cluster's, and drawn and solid there.
	const Geometry::TerrainIndex index = hills.Index();
	REQUIRE(index.clusters.size() == 2);
	CHECK(
	    index.clusters[0].groups == std::vector<std::string>{"groups/terrain/hills/roads-r-1-c0.yaml"});
	CHECK(
	    index.clusters[1].groups == std::vector<std::string>{"groups/terrain/hills/roads-r0-c0.yaml"});
	const std::string model = "models/terrain/hills/road-main-2.glb";
	CHECK(cooked.contains("models/terrain/hills/road-main-2.meshlets"));
	CHECK(
	    ReadText(hills.fixture.output / index.clusters[0].groups[0]).find(model) != std::string::npos);
	const Physics::ShapeDefinition solid = hills.Solid("r-1-c0");
	REQUIRE(solid.parts.size() == 3);
	CHECK(solid.parts[1].surface == "tar");
	CHECK(solid.parts[2].surface == "concrete");

	// The index has the box of both, the bridge past the cluster's edge and over its ground.
	glm::vec3 least{0.0f, index.clusters[0].lowest, 0.0f};
	glm::vec3 greatest{2.0f * kTerrainCluster, index.clusters[0].highest, 2.0f * kTerrainCluster};
	for (const Physics::ShapeDefinition &part : std::span{solid.parts}.subspan(1))
		for (const Physics::SurfaceTriangle &triangle : Physics::SurfaceTriangles("bridge", part))
			for (const glm::vec3 &corner : triangle.corners)
			{
				least = glm::min(least, corner);
				greatest = glm::max(greatest, corner);
			}
	CHECK(greatest.z > 2.0f * kTerrainCluster);
	CHECK(glm::distance(index.clusters[0].least, least) < 0.001f);
	CHECK(glm::distance(index.clusters[0].greatest, greatest) < 0.001f);

	// Its strip is whole, where the ground's is broken away.
	const std::string strip =
	    ReadText(hills.fixture.output / "materials/terrain/hills/deck-lines.material.yaml");
	CHECK(strip.find("alphaTest") == std::string::npos);
	CHECK(strip.find("lines-color.ktx2") != std::string::npos);

	// Half-way over it the ground is its own; the road has it to its end and a little further.
	const std::vector<std::optional<float>> field = Physics::SampleHeights("solid", solid.parts[0]);
	const std::vector<std::optional<float>> own = Physics::SampleHeights("bare", bare.parts[0]);
	const auto height = [](const std::vector<std::optional<float>> &of, int x, int z)
	{
		return of
		    .at((static_cast<std::size_t>(z + kTerrainCluster) * (kTerrainCluster + 1)) +
		        static_cast<std::size_t>(x))
		    .value();
	};
	for (const int x : {3, 4, 5})
	{
		CHECK(std::abs(height(field, x, -4) - height(own, x, -4)) <= 0.001f);
		CHECK(height(field, x, -11) == doctest::Approx(12.0).epsilon(0.001));
		CHECK(height(field, x, -9) == doctest::Approx(12.0).epsilon(0.001));
	}

	// Five posts on the right, twelve lengths of kerb on the left, and the posts alone are solid.
	const std::string beside = ReadText(hills.fixture.output / index.clusters[1].groups[0]);
	const auto count = [&](std::string_view word)
	{
		std::size_t found = 0;
		for (std::size_t at = beside.find(word); at != std::string::npos;
		     at = beside.find(word, at + 1))
			++found;
		return found;
	};
	CHECK(count("id: posts-") == 5);
	CHECK(count("id: kerb-") == 12);
	const Physics::ShapeDefinition row = hills.Solid("r0-c0");
	REQUIRE(row.parts.size() == 2);
	CHECK(row.parts[1].kind == Physics::ShapeKind::Mesh);
	const std::vector<Physics::SurfaceTriangle> posts = Physics::SurfaceTriangles("row", row.parts[1]);
	CHECK(posts.size() % 5 == 0);
	for (const Physics::SurfaceTriangle &triangle : posts)
		for (const glm::vec3 &corner : triangle.corners)
			CHECK(corner.x < 8.0f);

	// Again it is the same, and what has not changed is not made again.
	CHECK(hills.fixture.Run().cooked.empty());
	hills.Put("roadside/posts", "version: 1\nmodel: models/terrain.gltf\nout: 1\nevery: 8\n");
	CHECK(
	    Near(hills.fixture.Run().cooked) == std::vector<std::string>{
	                                            "collision/terrain/hills/r0-c0.collision",
	                                            "defs/roadside/posts.yaml",
	                                            "groups/terrain/hills/roads-r0-c0.yaml"});
	hills.Put("roadside/posts", "version: 1\nmodel: models/terrain.gltf\nout: 1\nevery: 5\n");
	fs::remove_all(hills.fixture.output);
	REQUIRE(hills.fixture.Run().refusals.empty());
	CHECK(hills.Cooked() == cooked);

	// A model of the game's own in its place.
	hills.Put("bridges/slab", "version: 1\nmodel: models/terrain.gltf\n");
	REQUIRE(hills.fixture.Run().refusals.empty());
	CHECK_FALSE(hills.Cooked().contains(model));
	CHECK(
	    ReadText(hills.fixture.output / index.clusters[0].groups[0]).find("models/terrain.glb") !=
	    std::string::npos);
	CHECK(hills.Solid("r-1-c0").parts.at(1).surface == "tar");
}


TEST_CASE("The cook refuses a bridge or a row it cannot make, and warns of ground in a bridge's way")
{
	const Bridged hills{"hills-bridge-refused"};
	const auto refusal = [&](std::string_view says)
	{
		const std::vector<std::string> refusals = hills.fixture.Run().refusals;
		REQUIRE(refusals.size() == 1);
		CHECK_MESSAGE(refusals[0].find(says) != std::string::npos, refusals[0]);
	};
	const auto with = [](std::string text, std::string_view from, std::string_view to)
	{
		REQUIRE(text.find(from) != std::string::npos);
		return text.replace(text.find(from), from.size(), to);
	};
	WriteText(hills.Road(), with(kBridged, "bridge: slab", "bridge: arch"));
	refusal("main.yaml: it has 'arch', and there is no defs/bridges/arch.yaml");
	WriteText(hills.Road(), with(kBridged, "[8, 12, 4]", "[90, 12, -10]"));
	refusal("the bridge from node 2 is past the edge of the ground");
	WriteText(hills.Road(), kBridged);
	hills.Put("bridges/slab", "version: 1\nmaterial: concrete\n");
	refusal("slab.yaml: a bridge needs a material and an outline");
	hills.Put("bridges/slab", with(kSlab, "{out: 0.5, up: -1}", "{out: 0.2, up: 1}"));
	refusal("slab.yaml: its outline crosses itself");
	hills.Put("bridges/slab", kSlab);
	hills.Put("roadside/posts", "version: 1\nmodel: models/none.glb\n");
	refusal("posts.yaml: there is no model models/none.glb");
	hills.Put("roadside/posts", "version: 1\nmodel: models/terrain.gltf\nevery: 0\n");
	refusal("posts.yaml: what stands beside a road needs a model");

	hills.Put("roadside/posts", "version: 1\nmodel: models/terrain.gltf\n");
	std::string low = kBridged;
	for (std::size_t at = low.find(", 12, "); at != std::string::npos; at = low.find(", 12, "))
		low.replace(at, 6, ", 5, ");
	WriteText(hills.Road(), low);
	const Test::LogCapture log{Cook::kCook.name, Core::Severity::Warning};
	CHECK(hills.fixture.Run().refusals.empty());
	CHECK(log.Contains("main.yaml: the bridge from node 2 has the ground"));
}


TEST_CASE(
    "A hole is cut from all that is made of the ground alike, over its joins, and nothing grows there")
{
	const Bridged hills{"hills-holes"};
	WritePlant(hills, "grass", "material: grass\n");
	WriteText(hills.Source(), ReadText(hills.Source()) + "plants: [grass]\n");
	REQUIRE(hills.fixture.Run().refusals.empty());
	const auto without = hills.Cooked();

	// Marks that open nothing change nothing, one a square wide among them.
	const auto mark = [&](glm::ivec2 from, glm::ivec2 to)
	{
		for (const int row : {-1, 0})
			hills.Paint("holes", row, from, to, 1);
	};
	mark({5, -4}, {6, 2});
	const Cook::CookReport same = hills.fixture.Run();
	REQUIRE_MESSAGE(same.refusals.empty(), same.refusals.front());
	CHECK(same.cooked.empty());

	// Over the corner where four tiles meet, and so over the clusters' join.
	mark({5, -4}, {11, 2});
	const auto isHole = [](int x, int z) { return x >= 6 && x <= 10 && z >= -3 && z <= 1; };
	const Test::LogCapture log{Cook::kCook.name, Core::Severity::Warning};
	const Cook::CookReport report = hills.fixture.Run();
	REQUIRE(report.refusals.empty());
	CHECK(log.Contains("holes/r-1-c0.png: the hole at x 12 and z -6"));
	CHECK(std::ranges::count(report.cooked, "models/terrain/hills/r0-c0.glb") == 1);
	CHECK(std::ranges::count(report.cooked, "models/terrain/hills/r-2-c0.glb") == 0);

	const Geometry::TerrainIndex index = hills.Index();
	double drawn = 0.0;
	for (const Geometry::TerrainCluster &cluster : index.clusters)
	{
		const auto shape = Physics::ReadCollisionFile(
		    Core::ReadFile(hills.fixture.output / cluster.collision), cluster.collision);
		std::vector<std::uint32_t> holes;
		for (int z = 0; z <= kTerrainCluster; ++z)
			for (int x = 0; x <= kTerrainCluster; ++x)
				if (isHole(x, z + (cluster.row * kTerrainCluster)))
					holes.push_back(static_cast<std::uint32_t>((z * (kTerrainCluster + 1)) + x));
		const std::vector<std::optional<float>> heights =
		    Physics::SampleHeights(cluster.collision, shape.parts.at(0));
		std::vector<std::uint32_t> open;
		for (std::uint32_t sample = 0; sample < heights.size(); ++sample)
			if (!heights[sample])
				open.push_back(sample);
		CHECK(open == holes);

		// Of what is drawn, near and far: no corner of a triangle on a hole, nor any triangle over one.
		std::vector<std::pair<std::string, glm::dvec3>> models{
		    {cluster.far, Geometry::PlaceOf(index, cluster)}};
		for (const Geometry::TerrainTile &tile : cluster.tiles)
			models.emplace_back(tile.model, Geometry::PlaceOf(index, tile));
		for (const auto &[name, place] : models)
		{
			CAPTURE(name);
			const auto model =
			    Geometry::GltfFile::Parse(Core::ReadFile(hills.fixture.output / name), name);
			const auto &asset = model->Asset();
			const auto &primitive = asset.meshes.at(0).primitives.at(0);
			std::vector<glm::dvec2> plan;
			fastgltf::iterateAccessor<glm::vec3>(
			    asset, asset.accessors[primitive.findAttribute("POSITION")->accessorIndex],
			    [&](const glm::vec3 &position)
			    { plan.emplace_back(place.x + position.x, place.z + position.z); });
			std::vector<std::uint32_t> corners;
			fastgltf::iterateAccessor<std::uint32_t>(
			    asset, asset.accessors[*primitive.indicesAccessor],
			    [&](std::uint32_t corner) { corners.push_back(corner); });
			int over = 0;
			for (std::size_t corner = 0; corner < corners.size(); corner += 3)
			{
				const glm::dvec2 a = plan[corners[corner]];
				const glm::dvec2 b = plan[corners[corner + 1]];
				const glm::dvec2 c = plan[corners[corner + 2]];
				const auto across =
				    [](const glm::dvec2 &from, const glm::dvec2 &to, const glm::dvec2 &at)
				{ return ((to.y - from.y) * (at.x - from.x)) - ((to.x - from.x) * (at.y - from.y)); };
				const double area = across(a, b, c);
				if (name != cluster.far)
					drawn += area / 2.0;
				for (int z = -3; z <= 1 && area > 0.0; ++z)
					for (int x = 6; x <= 10; ++x)
					{
						const glm::dvec2 at{x * 2.0, z * 2.0};
						over += across(a, b, at) >= 0.0 && across(b, c, at) >= 0.0 &&
						        across(c, a, at) >= 0.0;
					}
			}
			CHECK(over == 0);
		}
	}

	// The squares marked, of four square metres each, but half of two at the corners.
	CHECK(drawn == doctest::Approx((32.0 * 64.0) - ((36.0 - 1.0) * 4.0)));
	CHECK(Grown(hills, "r0-c0", 0, 1, 12) == 0);
	CHECK(Grown(hills, "r0-c0", 0, 4, 12) == 0);
	CHECK(Grown(hills, "r0-c0", 0, 6, 12) > 0);

	// A model set over it, solid in its cluster, and there is nothing left to warn of.
	const Geometry::ModelPart floor{
	    "grass",
	    {{-12.0f, 0.0f, -12.0f}, {0.0f, 0.0f, 12.0f}, {12.0f, 0.0f, -12.0f}, {0.0f, -3.0f, 0.0f}},
	    std::vector<glm::vec3>(4, {0.0f, 1.0f, 0.0f}),
	    {},
	    {0, 1, 2, 0, 3, 1, 1, 3, 2, 2, 3, 0}};
	Core::WriteFileDurably(
	    hills.fixture.source / "models/cave.glb", Geometry::WriteModel({&floor, 1}, "cave.glb"));
	hills.Put(
	    "landforms/hills/cave",
	    "version: 1\nmodel: models/cave.glb\nplace: [16, 11, -2]\nturn: 90\nsurface: rock\n");
	const Test::LogCapture quiet{Cook::kCook.name, Core::Severity::Warning};
	REQUIRE(hills.fixture.Run().refusals.empty());
	const Physics::ShapeDefinition solid = hills.Solid("r-1-c0");
	REQUIRE(solid.parts.size() == 2);
	CHECK(solid.parts[1].surface == "rock");
	CHECK(solid.parts[1].offset.x == doctest::Approx(16.0));
	CHECK(solid.parts[1].offset.z == doctest::Approx(30.0));
	const std::string group = ReadText(hills.fixture.output / "groups/terrain/hills/roads-r-1-c0.yaml");
	CHECK(group.find("translation: [16.0000, 11.0000, 30.0000]") != std::string::npos);
	CHECK(group.find("model: models/cave.glb") != std::string::npos);
	CHECK_FALSE(quiet.Contains("nothing solid"));

	// Taken away, it is all what it was.
	fs::remove(hills.fixture.source / "defs/landforms/hills/cave.yaml");
	fs::remove(hills.fixture.source / "models/cave.glb");
	fs::remove_all(hills.fixture.source / "terrain/hills/holes");
	REQUIRE(hills.fixture.Run().refusals.empty());
	CHECK(hills.Cooked() == without);

	const auto refusal = [&](std::string_view says)
	{
		const std::vector<std::string> refusals = hills.fixture.Run().refusals;
		REQUIRE(refusals.size() == 1);
		CHECK_MESSAGE(refusals[0].find(says) != std::string::npos, refusals[0]);
	};
	hills.Paint("holes", 3, {0, 0}, {1, 1}, 1);
	refusal("holes/r3-c0.png: it is holes in a cluster that has no heights");
	fs::remove_all(hills.fixture.source / "terrain/hills/holes");
	hills.Put("landforms/hills/cave", "version: 1\nmodel: models/terrain.gltf\nplace: [90, 0, 0]\n");
	refusal("cave.yaml: it is past the edge of the ground");
	hills.Put("landforms/hills/cave", "version: 1\nplace: [0, 0, 0]\n");
	refusal("cave.yaml: a landform needs a model");
}


TEST_CASE("A tunnel is built through ground left alone, and nothing is in its way from end to end")
{
	const Bridged hills{"hills-tunnel"};
	REQUIRE(hills.fixture.Run().refusals.empty());
	const Physics::ShapeDefinition bare = hills.Solid("r-1-c0");

	// The bridge's road, five metres under the ground, with a tunnel in its place.
	std::string road = kBridged;
	for (std::size_t at = road.find(", 12, "); at != std::string::npos; at = road.find(", 12, "))
		road.replace(at, 6, ", 1, ");
	const auto with = [](std::string text, std::string_view from, std::string_view to)
	{
		REQUIRE(text.find(from) != std::string::npos);
		return text.replace(text.find(from), from.size(), to);
	};
	const std::string bored = with(road, "bridge: slab", "tunnel: bore");
	const std::string bore = "version: 1\nmaterial: concrete\noutline:\n  - {out: 0.5, up: 0}\n"
	                         "  - {out: 0.5, up: 4}\n  - {out: -0.5, up: 4.05}\n";
	WriteText(hills.Road(), bored);
	hills.Put("tunnels/bore", bore);
	const Test::LogCapture log{Cook::kCook.name, Core::Severity::Warning};
	const Cook::CookReport report = hills.fixture.Run();
	REQUIRE_MESSAGE(report.refusals.empty(), report.refusals.front());
	CHECK_FALSE(log.Contains("tunnel"));
	const auto cooked = hills.Cooked();
	const Physics::ShapeDefinition solid = hills.Solid("r-1-c0");
	REQUIRE(solid.parts.size() == 4);
	CHECK(solid.parts[1].surface == "tar");
	CHECK(solid.parts[2].surface == "concrete");

	// The two clusters as a game has them, the tunnel in the first.
	Sim::RegisterTypes();
	Sim::SimWorld world{1.0, 0};
	world.RegisterComponent<Sim::Transform>();
	world.RegisterComponent<Sim::InFrame>();
	Physics::PhysicsWorld &physics = Physics::PhysicsWorld::Attach(world);
	physics.DefineShape("north", solid);
	physics.DefineShape("south", hills.Solid("r0-c0"));
	const auto cast = [&](const glm::dvec3 &from, const glm::dvec3 &towards)
	{
		const glm::dvec3 way = glm::normalize(towards - from);
		const double far = glm::distance(from, towards);
		const auto north = physics.CastRayOnShape("north", from + glm::dvec3{0.0, 0.0, 32.0}, way, far);
		const auto south = physics.CastRayOnShape("south", from, way, far);
		return std::min(north ? north->distance : far, south ? south->distance : far);
	};
	for (const double x : {5.7, 8.0, 10.3})
		for (const double up : {0.2, 2.0, 3.8})
		{
			CAPTURE(x);
			CAPTURE(up);
			CHECK(cast({x, 1.0 + up, -27.0}, {x, 1.0 + up, 12.0}) == 39.0);
			CHECK(cast({x, 1.0 + up, 12.0}, {x, 1.0 + up, -27.0}) == 39.0);
		}

	// Road under foot and roof overhead all the way, and over that the ground as it was.
	for (double z = -19.5; z <= 3.5; z += 0.5)
	{
		CAPTURE(z);
		CHECK(cast({8.0, 3.0, z}, {8.0, -5.0, z}) == doctest::Approx(2.0).epsilon(0.03));
		CHECK(cast({8.0, 3.0, z}, {8.0, 20.0, z}) == doctest::Approx(2.0).epsilon(0.03));
	}
	const std::vector<std::optional<float>> field = Physics::SampleHeights("solid", solid.parts[0]);
	const std::vector<std::optional<float>> own = Physics::SampleHeights("bare", bare.parts[0]);
	for (int z = 0; z <= kTerrainCluster; ++z)
		for (int x = 0; x <= kTerrainCluster; ++x)
		{
			const auto sample =
			    (static_cast<std::size_t>(z) * (kTerrainCluster + 1)) + static_cast<std::size_t>(x);
			const bool open = !field.at(sample);
			CAPTURE(x);
			CAPTURE(z);

			// Of each mouth's three squares, from z -20 and from z 4, the last and a half, over the
			// road and past its edges.
			CHECK(open == ((z == 8 || z == 16) && x >= 1 && x <= 7));
			if (z > 8 && z < 16)
				CHECK(std::abs(field.at(sample).value() - own.at(sample).value()) <= 0.001f);
		}

	// It is dark in its middle, and its materials say what its colours are.
	const std::string name = "models/terrain/hills/road-main-2.glb";
	const auto model = Geometry::GltfFile::Parse(Core::ReadFile(hills.fixture.output / name), name);
	float darkest = 1.0f;
	float lightest = 0.0f;
	for (const fastgltf::Primitive &primitive : model->Asset().meshes.at(0).primitives)
		if (const auto colour = primitive.findAttribute("COLOR_0");
		    colour != primitive.attributes.end())
			fastgltf::iterateAccessor<glm::vec3>(
			    model->Asset(), model->Asset().accessors[colour->accessorIndex],
			    [&](const glm::vec3 &seen)
			    {
				    darkest = std::min(darkest, seen.r);
				    lightest = std::max(lightest, seen.r);
			    });
	CHECK(darkest < 0.05f);
	CHECK(lightest > 0.3f);

	// Its light goes round the turn of its roof, and has an edge where that meets the wall.
	std::size_t round = 0;
	std::size_t edges = 0;
	for (const fastgltf::Primitive &primitive : model->Asset().meshes.at(0).primitives)
	{
		const auto accessor = [&](std::string_view of) -> const fastgltf::Accessor &
		{ return model->Asset().accessors[primitive.findAttribute(of)->accessorIndex]; };
		std::vector<glm::vec3> normals;
		fastgltf::iterateAccessor<glm::vec3>(
		    model->Asset(), accessor("NORMAL"),
		    [&](const glm::vec3 &normal) { normals.push_back(normal); });
		fastgltf::iterateAccessorWithIndex<glm::vec3>(
		    model->Asset(), accessor("POSITION"),
		    [&](const glm::vec3 &place, std::size_t index)
		    {
			    const glm::vec3 normal = glm::abs(normals[index]);
			    if (normal.z > 0.5f)
				    return;
			    if (std::abs(place.y - 4.05f) < 0.01f)
			    {
				    CHECK(normal.x == doctest::Approx(0.025f).epsilon(0.005));
				    ++round;
			    }
			    else if (std::abs(place.y - 4.0f) < 0.01f)
			    {
				    CHECK(std::max(normal.x, normal.y) > 0.99f);
				    ++edges;
			    }
		    });
	}
	CHECK(round > 0);
	CHECK(edges > 0);
	for (const std::string_view of : {"lines", "concrete"})
		CHECK(
		    ReadText(
		        hills.fixture.output /
		        std::format("materials/terrain/hills/tunnel-{}.material.yaml", of))
		        .find("skySeen") != std::string::npos);
	CHECK(hills.fixture.Run().cooked.empty());
	fs::remove_all(hills.fixture.output);
	REQUIRE(hills.fixture.Run().refusals.empty());
	CHECK(hills.Cooked() == cooked);

	const auto refusal = [&](std::string_view says)
	{
		const std::vector<std::string> refusals = hills.fixture.Run().refusals;
		REQUIRE(refusals.size() == 1);
		CHECK_MESSAGE(refusals[0].find(says) != std::string::npos, refusals[0]);
	};
	WriteText(hills.Road(), with(bored, "tunnel: bore", "bridge: slab, tunnel: bore"));
	refusal("has a bridge and a tunnel, and may have one");
	WriteText(hills.Road(), with(bored, "[8, 1, 4], in: [0, -6]", "[8, 1, -8], in: [0, -2]"));
	refusal("bore.yaml: a tunnel is longer than its two mouths, 18 m");
	WriteText(hills.Road(), bored);
	hills.Put("tunnels/bore", with(bore, "{out: 0.5, up: 4}", "{out: 1.5, up: 4}"));
	refusal("bore.yaml: a corner is under the road");
	hills.Put("tunnels/bore", with(bore, "up: 4", "up: 6"));
	CHECK(hills.fixture.Run().refusals.empty());
	CHECK(log.Contains("main.yaml: the tunnel from node 2 comes out of the ground"));
}


TEST_CASE(
    "A landform of the ground's materials is laid as its tile is, steep by its own faces, and shaded")
{
	const Bridged hills{"hills-laid"};
	hills.AddMaterial("ground");
	hills.AddMaterial("ground-rock");
	hills.AddMaterial("rock");
	hills.AddMaterial("sand");
	hills.WriteSource("[{material: grass}, {material: sand}, {material: rock, slope: [30, 40]}]");
	hills.Paint("sand", 0, {0, 0}, {8, 16});

	// Flat things that face up, the ground's one and the other to stand over it.
	const auto level = [](std::string material, float side)
	{
		return Geometry::ModelPart{
		    std::move(material),
		    {{-side, 0.0f, -side}, {0.0f, 0.0f, side}, {side, 0.0f, -side}, {0.0f, -0.5f, 0.0f}},
		    std::vector<glm::vec3>(4, {0.0f, 1.0f, 0.0f}),
		    {},
		    {0, 1, 2, 0, 3, 1, 1, 3, 2, 2, 3, 0}};
	};
	const std::array floor{level("ground", 2.0f), level("ground-rock", 1.0f)};
	const std::array roof{level("grass", 7.0f)};
	Core::WriteFileDurably(
	    hills.fixture.source / "models/floor.glb", Geometry::WriteModel(floor, "floor.glb"));
	Core::WriteFileDurably(
	    hills.fixture.source / "models/roof.glb", Geometry::WriteModel(roof, "roof.glb"));
	hills.Put(
	    "landforms/hills/floor", "version: 1\nmodel: models/floor.glb\nplace: [24, 14, 8]\nturn: 90\n");

	// The least light any of its corners has, all of which are on the second tile, in whose axes it is.
	const auto light = [&]
	{
		const std::vector<std::string> refusals = hills.fixture.Run().refusals;
		REQUIRE_MESSAGE(refusals.empty(), refusals.front());
		const auto model = Geometry::GltfFile::Parse(
		    Core::ReadFile(hills.fixture.output / "models/terrain/hills/landform-floor.glb"),
		    "floor.glb");
		const auto &asset = model->Asset();
		float least = 1.0f;
		for (const fastgltf::Primitive &primitive : asset.meshes.at(0).primitives)
		{
			fastgltf::iterateAccessor<glm::vec3>(
			    asset, asset.accessors[primitive.findAttribute("POSITION")->accessorIndex],
			    [&](const glm::vec3 &place)
			    { CHECK(glm::distance(place, glm::vec3{8.0f, 14.0f, 8.0f}) < 3.0f); });
			REQUIRE(primitive.findAttribute("COLOR_0") != primitive.attributes.end());
			fastgltf::iterateAccessor<glm::vec3>(
			    asset, asset.accessors[primitive.findAttribute("COLOR_0")->accessorIndex],
			    [&](const glm::vec3 &colour) { least = std::min(least, colour.r); });
		}
		return least;
	};
	CHECK(light() > 0.8f);
	hills.Put("landforms/hills/roof", "version: 1\nmodel: models/roof.glb\nplace: [24, 16, 8]\n");
	const float under = light();
	CHECK(under > 0.0f);
	CHECK(under < 0.6f);
	const std::string group = ReadText(hills.fixture.output / "groups/terrain/hills/roads-r0-c0.yaml");
	CHECK(group.find("translation: [16.0000, 0.0000, 0.0000]") != std::string::npos);
	CHECK(group.find("model: models/terrain/hills/landform-floor.glb") != std::string::npos);

	// Of its tile's paint with the rule over it, and of the rock alone.
	const auto material = [&](std::string_view name)
	{
		return ReadText(
		    hills.fixture.output / std::format("materials/terrain/hills/{}.material.yaml", name));
	};
	const std::string laid = material("landform-floor");
	CHECK(laid.find("program: ground") != std::string::npos);
	CHECK(laid.find("rule0") != std::string::npos);
	CHECK(laid.find("rule1") == std::string::npos);
	CHECK(material("landform-floor-rock").find("rule0") == std::string::npos);
	CHECK(material("r0-c1").find("landform") == std::string::npos);

	hills.WriteSource("[{material: grass}, {material: sand}]");
	const std::vector<std::string> none = hills.fixture.Run().refusals;
	REQUIRE(none.size() == 1);
	CHECK_MESSAGE(
	    none[0].find("floor: it is laid of 'rock', which the terrain does not have") !=
	        std::string::npos,
	    none[0]);
}


TEST_CASE("The cook refuses a road it cannot lay, and warns of one too steep, naming the node")
{
	const Roaded hills{"hills-road-refused"};
	const std::string &road = kRoad;
	const auto with = [&](std::string_view from, std::string_view to)
	{
		std::string text = road;
		REQUIRE(text.find(from) != std::string::npos);
		WriteText(hills.Road(), text.replace(text.find(from), from.size(), to));
		return hills.fixture.Run().refusals;
	};
	for (const auto &[from, to, says] :
	     {std::tuple{
	          "material: tar", "material: mud", "defs/roads/hills/main.yaml: it is laid of 'mud'"},
	      std::tuple{"strip: lines", "strip: none", "has no library material: no none.material.yaml"},
	      std::tuple{"repeat: 8", "repeat: 0", "a repeat above 0"},
	      std::tuple{
	          "width: 4, bank", "width: 0, bank", "node 2, at x 7 and z 9, needs a width above 0"},
	      std::tuple{"bank: 6", "bank: 60", "node 2, at x 7 and z 9, needs a width"},
	      std::tuple{"[4, 10, -10]", "[.nan, 10, -10]", "node 1 is nowhere"},
	      std::tuple{"nodes:", "stops:", "it is not a road"}})
	{
		CAPTURE(to);
		const std::vector<std::string> refusals = with(from, to);
		REQUIRE(refusals.size() == 1);
		CHECK_MESSAGE(refusals[0].find(says) != std::string::npos, refusals[0]);
	}

	// Two nodes at one place.
	WriteText(
	    hills.Road(),
	    "version: 1\nmaterial: tar\nnodes:\n  - {place: [4, 10, -10]}\n  - {place: [4, 11, -10]}\n");
	const std::vector<std::string> alike = hills.fixture.Run().refusals;
	REQUIRE(alike.size() == 1);
	CHECK_MESSAGE(
	    alike[0].find("node 2, at x 4 and z -10, is where the one before it is") != std::string::npos,
	    alike[0]);

	// Two strips on one tile.
	WriteText(hills.Road(), road);
	std::string other = road;
	for (const auto &[from, to] :
	     {std::pair{"repeat: 8", "repeat: 9"}, std::pair{"[4, 10, -10]", "[13, 10, -10]"},
	      std::pair{"[7, 11, 9]", "[13, 11, 9]"}})
		other.replace(other.find(from), std::string_view{from}.size(), to);
	WriteText(hills.Road("other"), other);
	const std::vector<std::string> refusals = hills.fixture.Run().refusals;
	REQUIRE(refusals.size() == 1);
	CHECK_MESSAGE(refusals[0].find("has room for one strip") != std::string::npos, refusals[0]);
	fs::remove(hills.Road("other"));

	// A bridge with no end.
	WriteText(
	    hills.Road(),
	    "version: 1\nmaterial: tar\nclosed: true\nnodes:\n  - {place: [4, 10, -10], bridge: slab}\n"
	    "  - {place: [8, 10, 8], bridge: slab}\n  - {place: [12, 10, -10], bridge: slab}\n");
	const std::vector<std::string> endless = hills.fixture.Run().refusals;
	REQUIRE(endless.size() == 1);
	CHECK_MESSAGE(
	    endless[0].find("a ring cannot be a bridge all the way round") != std::string::npos,
	    endless[0]);

	const Test::LogCapture log{Cook::kCook.name, Core::Severity::Warning};
	CHECK(with("steepest: 20", "steepest: 2\nmostBank: 5").empty());
	const std::vector<Test::CapturedRecord> records = log.Records();
	REQUIRE(records.size() == 2);
	CHECK(records[0].message.find("node 1, at x 4 and z -10, climbs or falls") != std::string::npos);
	CHECK(records[1].message.find("node 2, at x 7 and z 9, is banked 6 degrees") != std::string::npos);
}


TEST_CASE("Navigation meshes are baked of what is cooked, and again only where that has changed")
{
	const Hills hills{"navigation"};
	const fs::path defs = hills.fixture.source / "defs";
	const std::string walker = "version: 1\nheight: 1.7\nradius: 0.25\nslope: 45\n";
	WriteText(defs / "walkers" / "person.yaml", walker);

	// The terrain, with a hut on it in the one cluster, and the model's ground as a place of its own.
	const std::string ground =
	    "version: 1\nwalkers: [person]\nterrain: hills\nsolids:\n  - shape: {kind: Box, "
	    "halfExtents: [2, 4, 2], offset: [16, 6, 16]}\n";
	WriteText(defs / "navigation" / "hills.yaml", ground);
	WriteText(
	    defs / "navigation" / "yard.yaml",
	    "version: 1\nwalkers: [person]\nsolids:\n  - collision: collision/terrain.collision\n");
	const std::vector<std::string> all{
	    "navigation/hills/person/r-1-c0.navigation", "navigation/hills/person/r0-c0.navigation",
	    "navigation/yard/person/all.navigation"};
	const auto meshes = [](std::vector<std::string> names)
	{
		std::erase_if(names, [](const std::string &name) { return !name.starts_with("navigation/"); });
		return Sorted(std::move(names));
	};
	Cook::CookReport report = hills.fixture.Run();
	CHECK(report.refusals.empty());
	CHECK(meshes(report.cooked) == all);
	CHECK(meshes(hills.fixture.Run().skipped) == all);

	const auto load = [&]
	{
		Vfs::FileSystem files;
		files.AddMount({"base", hills.fixture.output, false});
		Sim::DefinitionRegistry definitions{files};
		return Ai::LoadNavigation(files, definitions);
	};
	const std::shared_ptr<const Ai::NavigationMesh> pMesh = load().at("hills/person");
	const auto from = pMesh->Nearest({16.0, 6.7, -20.0}, 3.0);
	const auto to = pMesh->Nearest({16.0, 6.7, 24.0}, 3.0);
	REQUIRE(from);
	REQUIRE(to);
	const Ai::Way way = pMesh->FindWay(*from, *to);
	CHECK(way.whole);
	CHECK(way.cost > 44.1);
	CHECK(way.cost < 46.0);
	CHECK_FALSE(pMesh->Nearest({16.0, 6.7, 16.0}, 1.0));

	// A part a cluster, by the name of its collision file, and of the parts the same mesh.
	{
		Vfs::FileSystem files;
		files.AddMount({"base", hills.fixture.output, false});
		Sim::DefinitionRegistry definitions{files};
		Ai::PiecedMeshes pieced;
		CHECK(Ai::LoadNavigation(files, definitions, &pieced).size() == 1);
		REQUIRE(pieced.size() == 1);
		const Ai::PiecedMesh &mesh = pieced.at("hills/person");
		CHECK(mesh.read("collision/terrain/moon/r0-c0.collision") == nullptr);
		CHECK(mesh.file("collision/terrain/moon/r0-c0.collision").empty());
		CHECK(
		    mesh.file("collision/terrain/hills/r0-c0.collision") ==
		    "navigation/hills/person/r0-c0.navigation");
		CHECK_THROWS_AS(mesh.read("collision/terrain/hills/r5-c0.collision"), std::runtime_error);
		const Ai::NavigationMesh parts{
		    "hills/person",
		    mesh.walker,
		    {mesh.read("collision/terrain/hills/r-1-c0.collision"),
		     mesh.read("collision/terrain/hills/r0-c0.collision")}};
		CHECK(parts.PolygonCount() == pMesh->PolygonCount());
		CHECK(parts.FindWay(*from, *to).cost == way.cost);
	}

	// A bump far from the join is one cluster's; one by it is both's, though the collision file of one
	// alone may have changed.
	hills.Write(8, 12);
	CHECK(meshes(hills.fixture.Run().cooked).size() == 2);
	WriteText(defs / "walkers" / "person.yaml", walker + "step: 0.3\n");
	CHECK(meshes(hills.fixture.Run().cooked) == all);
	WriteText(defs / "walkers" / "person.yaml", walker + "step: 0.3\ncosts: {gravel: 2}\n");
	CHECK(meshes(hills.fixture.Run().cooked) == all);
	WriteText(defs / "walkers" / "person.yaml", walker + "step: 0.3\ncosts: {gravel: 3}\n");
	CHECK(meshes(hills.fixture.Run().cooked).empty());

	// One that is wrong is refused, and what was last baked is kept.
	const auto kept = Core::ReadFile(hills.fixture.output / all.front());
	for (const auto &[right, wrong] :
	     {std::pair{"[person]", "[giant]"}, std::pair{"terrain: hills", "terrain: moon"},
	      std::pair{"[person]", "[]"}})
	{
		CAPTURE(wrong);
		std::string changed = ground;
		changed.replace(changed.find(right), std::string{right}.size(), wrong);
		WriteText(defs / "navigation" / "hills.yaml", changed);
		report = hills.fixture.Run();
		REQUIRE(report.refusals.size() == 1);
		CHECK(report.refusals.front().find("hills") != std::string::npos);
		CHECK(Core::ReadFile(hills.fixture.output / all.front()) == kept);
	}

	// One taken away takes its meshes with it.
	fs::remove(defs / "navigation" / "hills.yaml");
	report = hills.fixture.Run();
	CHECK(report.refusals.empty());
	CHECK(meshes(report.deleted) == std::vector{all[0], all[1]});
	CHECK(load().size() == 1);
}


TEST_CASE("The cook refuses a terrain it cannot make, and keeps what it last made of it")
{
	const Hills hills{"hills-refused"};
	REQUIRE(hills.fixture.Run().refusals.empty());
	const auto kept = Core::ReadFile(hills.fixture.output / "models/terrain/hills/r0-c0.glb");
	const auto refusal = [&]
	{
		const Cook::CookReport report = hills.fixture.Run();
		CHECK(report.cooked.empty());
		CHECK(report.deleted.empty());
		CHECK(Core::ReadFile(hills.fixture.output / "models/terrain/hills/r0-c0.glb") == kept);
		REQUIRE(report.refusals.size() == 1);
		return report.refusals.front();
	};

	// Clusters that differ on the edge they share, both named.
	hills.WriteCluster(0, 3, 0);
	const std::string differ = refusal();
	CHECK_MESSAGE(
	    differ.find("terrain/hills/r-1-c0.png and terrain/hills/r0-c0.png meet and differ") !=
	        std::string::npos,
	    differ);

	WritePng16(hills.Image(0), 30000, kTerrainCluster);
	CHECK(refusal().find("terrain/hills/r0-c0.png: a cluster's heights are") != std::string::npos);
	WritePng(hills.Image(0), 0, kTerrainCluster + 1);
	CHECK(refusal().find("terrain/hills/r0-c0.png: a cluster's heights are") != std::string::npos);
	hills.Write();
	CHECK(hills.fixture.Run().refusals.empty());

	const fs::path source = hills.Source();
	const std::string text = ReadText(source);
	for (const auto &[from, to] :
	     {std::pair{"lowest: -8", "lowest: 24"}, std::pair{"spacing: 2", "spacing: 0"},
	      std::pair{"squares: 8", "squares: 1"}, std::pair{"tiles: 2", "tiles: 0"},
	      std::pair{"error: 0.01", "error: -1"}, std::pair{"material: grass", "material: ''"},
	      std::pair{"[{material: grass}]", "[]"},
	      std::pair{"{material: grass}", "{material: grass}, {material: grass}"},
	      std::pair{"{material: grass}", "{material: grass, slope: [10, 20]}"},
	      std::pair{"{material: grass}", "{material: grass}, {material: rock, height: [4, 4]}"}})
	{
		CAPTURE(to);
		std::string changed = text;
		changed.replace(changed.find(from), std::string{from}.size(), to);
		WriteText(source, changed);
		CHECK(refusal().find("terrain/hills.terrain.yaml") != std::string::npos);
	}
	std::string unknown = text;
	unknown.replace(unknown.find("grass"), 5, "slate");
	WriteText(source, unknown);
	CHECK(refusal().find("slate") != std::string::npos);
}

TEST_CASE(
    "A tree's pictures are the same bytes whatever the threads, and cover from a side what its parts "
    "do")
{
	const auto source = Geometry::GltfFile::Parse(Test::MakeTree("far-branch"), "tree.glb");
	const auto tree = Geometry::GltfFile::Parse(Geometry::WriteTree(*source), "tree.glb");
	constexpr std::uint32_t kAcross = 4;
	constexpr std::uint32_t kSide = 128;
	const std::vector<Cook::PictureMaterial> materials{
	    {{{1, 1, {255, 255, 255, 255}}}, glm::vec3{1.0f}, true}};
	Cook::ThreadBudget alone{0};
	Cook::ThreadBudget threads{7};
	const Cook::Pictures pictures = Cook::DrawPictures(
	    *tree, materials, kAcross, kSide, std::bind_front(&Cook::ThreadBudget::ParallelFor, &alone));
	const Cook::Pictures again = Cook::DrawPictures(
	    *tree, materials, kAcross, kSide, std::bind_front(&Cook::ThreadBudget::ParallelFor, &threads));
	REQUIRE(pictures.colour.size() == again.colour.size());
	for (std::size_t level = 0; level < pictures.colour.size(); ++level)
	{
		CHECK(pictures.colour[level].pixels == again.colour[level].pixels);
		CHECK(pictures.surface[level].pixels == again.surface[level].pixels);
	}
	CHECK(
	    Cook::EncodeLevels(pictures.surface, "surface", Cook::ColourSpace::Linear, 1) ==
	    Cook::EncodeLevels(again.surface, "surface", Cook::ColourSpace::Linear, 7));

	// Its mesh's colour shows in them only where its material reads it.
	std::vector<Cook::PictureMaterial> plain = materials;
	plain.front().coloured = false;
	const Cook::Pictures white = Cook::DrawPictures(
	    *tree, plain, kAcross, kSide, std::bind_front(&Cook::ThreadBudget::ParallelFor, &threads));
	const std::vector<std::uint8_t> &tinted = pictures.colour.front().pixels;
	const std::vector<std::uint8_t> &untinted = white.colour.front().pixels;
	for (std::size_t texel = 0; texel < tinted.size(); texel += 4)
		if (tinted[texel + 3] != 0)
		{
			REQUIRE(
			    glm::u8vec3{tinted[texel], tinted[texel + 1], tinted[texel + 2]} ==
			    glm::u8vec3{0, 255, 0});
			REQUIRE(
			    glm::u8vec3{untinted[texel], untinted[texel + 1], untinted[texel + 2]} ==
			    glm::u8vec3{255, 255, 255});
		}

	// From along +z, where the trunk's triangle, the low branch's two and the high one's, twice as
	// large, stand apart from each other and face who looks.
	constexpr glm::uvec2 kCell{kAcross - 1, 0};
	REQUIRE(glm::distance(Frames::PictureWay(kCell, kAcross), glm::vec3{0.0f, 0.0f, 1.0f}) < 1e-5f);
	constexpr double kSeen = 0.5 + 0.5 + 2.0;
	std::uint32_t side = kSide;
	for (const Cook::TextureLevel &level : pictures.colour)
	{
		std::size_t covered = 0;
		for (std::uint32_t y = 0; y < side; ++y)
			for (std::uint32_t x = 0; x < side; ++x)
				if (level.pixels
				        [(4 * ((((kCell.y * side) + y) * level.width) + (kCell.x * side) + x)) + 3] !=
				    0)
					++covered;
		const double texel = 2.0 * pictures.radius / side;
		CAPTURE(side);
		CHECK(
		    static_cast<double>(covered) * texel * texel == doctest::Approx(kSeen).epsilon(4.0 / side));
		side /= 2;
	}
}

TEST_CASE("A far tree is seen by the three pictures round the way it is seen from, by how near each is")
{
	constexpr float kAcross = 16.0f;
	for (float row = 0.0f; row < kAcross; ++row)
		for (float column = 0.0f; column < kAcross; ++column)
		{
			// A picture's own way has it alone.
			const glm::vec2 cell{column, row};
			const glm::vec2 place = Frames::PicturePlace(Frames::PictureWay(cell, kAcross), kAcross);
			CHECK(glm::distance(place, cell) < 1e-4f);
			const Frames::PictureCells cells = Frames::PictureCellsAt(cell, kAcross);
			const float own = (cells.first == cell ? cells.shares.x : 0.0f) +
			                  (cells.second == cell ? cells.shares.y : 0.0f) +
			                  (cells.third == cell ? cells.shares.z : 0.0f);
			CHECK(own == doctest::Approx(1.0f));
		}
	for (const glm::vec3 way :
	     {glm::vec3{0.3f, 0.5f, 0.7f}, glm::vec3{-0.9f, 0.1f, 0.2f}, glm::vec3{0.1f, 0.9f, -0.3f}})
	{
		const glm::vec2 place = Frames::PicturePlace(glm::normalize(way), kAcross);
		const Frames::PictureCells cells = Frames::PictureCellsAt(place, kAcross);
		CHECK(cells.shares.x + cells.shares.y + cells.shares.z == doctest::Approx(1.0f));
		CHECK(glm::all(glm::greaterThanEqual(cells.shares, glm::vec3{0.0f})));
		CHECK(
		    glm::distance(
		        (cells.first * cells.shares.x) + (cells.second * cells.shares.y) +
		            (cells.third * cells.shares.z),
		        place) < 1e-4f);
	}

	// From under the horizon it is the horizon's.
	CHECK(
	    glm::distance(
	        Frames::PicturePlace(glm::normalize(glm::vec3{1.0f, -0.5f, 0.0f}), kAcross),
	        Frames::PicturePlace(glm::vec3{1.0f, 0.0f, 0.0f}, kAcross)) < 1e-4f);
}


TEST_CASE(
    "Cook: a garment that would burst is refused with what to do, and one that looks wrong told of")
{
	const std::vector<std::byte> coat = Core::ReadFile(
	    std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / "models" / "person-in-coat.glb");
	const auto check = [](const std::vector<std::byte> &bytes)
	{ return Cook::CheckGarments(*Geometry::GltfFile::Parse(bytes, "coat.glb")); };

	// The coat's vertices moved where they are in the file, its own buffer view.
	const auto moved = [&](const std::function<void(glm::vec3 &)> &move)
	{
		std::vector<std::byte> bytes = coat;
		const auto file = Geometry::GltfFile::Parse(bytes, "coat.glb");
		const fastgltf::Asset &asset = file->Asset();
		const fastgltf::Accessor &positions =
		    asset.accessors[asset.meshes[0].primitives[0].findAttribute("POSITION")->accessorIndex];
		std::uint32_t json = 0;
		std::memcpy(&json, bytes.data() + 12, sizeof json);
		const std::size_t first = 28 + json + asset.bufferViews[*positions.bufferViewIndex].byteOffset;
		for (std::size_t vertex = 0; vertex < positions.count; ++vertex)
		{
			glm::vec3 position{};
			std::byte *pAt = bytes.data() + first + vertex * sizeof position;
			std::memcpy(&position, pAt, sizeof position);
			move(position);
			std::memcpy(pAt, &position, sizeof position);
		}
		return bytes;
	};
	const std::vector<std::string> plain = check(coat);
	CHECK_MESSAGE(plain.empty(), plain.front());

	const auto refused = [&](const std::vector<std::byte> &bytes, const char *says)
	{ CHECK_THROWS_WITH_AS(check(bytes), doctest::Contains(says), std::runtime_error); };
	refused(
	    moved([](glm::vec3 &position) { position *= 100.0f; }),
	    "coat.glb: the garment 'Coat' is 100 m at its longest, and a garment is from 0.05 to 10 m");
	refused(
	    moved(
	        [](glm::vec3 &position)
	        {
		        if (position.y > 0.85f && position.y < 0.95f)
			        position = {0.1f * position.x, position.y, 0.1f * position.z};
	        }),
	    "cm inside the rod on");
	refused(
	    Test::GlbWith(
	        coat, R"("name":"Person","primitives")",
	        R"("extras":{"garment":{"follows":"Coat"}},"name":"Person","primitives")"),
	    "is followed by 'Person', which is 0.3");

	const auto told = [&](const std::vector<std::byte> &bytes, const char *says)
	{
		const std::vector<std::string> warnings = check(bytes);
		CAPTURE(warnings.size());
		CHECK(Test::Contains(warnings, says));
	};
	told(
	    Test::GlbWith(
	        Test::GlbWith(coat, "capsule-thigh.L", "empty-thigh.L"), "capsule-shin.L", "empty-shin.L"),
	    "cm out past its rods at");
	std::vector<std::byte> bare = coat;
	for (const char *pBone : {"hips", "thigh.L", "shin.L", "foot.L", "thigh.R", "shin.R", "foot.R"})
		bare = Test::GlbWith(bare, std::format("capsule-{}", pBone), std::format("empty-{}", pBone));
	told(bare, "has no body to lie on");

	// The front's two edges brought together, all but a millimetre.
	told(
	    moved(
	        [](glm::vec3 &position)
	        {
		        if (std::abs(position.x) < 0.012f && position.z > 0.0f)
			        position.x = position.x < 0.0f ? -0.0005f : 0.0005f;
	        }),
	    "has a seam left open at");
}
