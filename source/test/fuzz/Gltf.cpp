#include <jettison/animation/RigLoader.h>
#include <jettison/geometry/GltfFile.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>

#include "Fuzz.h"
#include "vulkan/Model.h"

using namespace Jettison;

namespace
{
constexpr std::size_t kMagicBytes = 4;
} // namespace


extern "C" int LLVMFuzzerInitialize(int * /*argc*/, char *** /*argv*/)
{
	Fuzz::Quiet();
	return 0;
}


// A model file as a resource's bytes, read by GltfFile, then by the two readers of what it accepts:
// the rig's and the renderer's geometry. Its images are left undecoded: stb_image and libktx are
// imported, and fuzzing covers the engine's own code (docs/build-and-gates.md, "Fuzzing").
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t *pData, std::size_t size)
{
	const bool binary = size >= kMagicBytes && std::memcmp(pData, "glTF", kMagicBytes) == 0;
	std::unique_ptr<Geometry::GltfFile> pFile;
	if (Fuzz::Refuses<std::runtime_error>(
	        [&]
	        {
		        pFile = Geometry::GltfFile::Parse(
		            Fuzz::Bytes(pData, size), binary ? "fuzz.glb" : "fuzz.gltf");
	        }))
		return 0;
	Fuzz::Refuses<std::runtime_error>([&] { Animation::ReadGltfRig(*pFile); });
	Fuzz::Refuses<std::runtime_error>([&] { Render::ModelSet::FromGltf(*pFile); });
	return 0;
}
