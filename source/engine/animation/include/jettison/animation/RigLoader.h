#pragma once

#include <jettison/animation/Rig.h>
#include <jettison/geometry/GltfFile.h>

namespace Jettison::Resource
{
class ResourceManager;
}

namespace Jettison::Animation
{
// The rig in a parsed glTF file: its node hierarchy, its mesh nodes, each with its skin if it has one,
// its cameras and its clips. Throws for a file with no nodes, or no mesh node or camera in its scene,
// naming it. Read on the CPU, so
// the rig, which the scene's clip players sample, does not wait on the device or depend on the module
// that has one.
Rig ReadGltfRig(const Geometry::GltfFile &file);

// Registers the loaders of a model file's parse (Geometry::GltfFile) and of Animation::Rig, made from
// it, by the model file's virtual path, with the resource manager. Once per manager, and before a
// renderer loads a model, since its geometry is made from the same parse. The parse's loader is here
// because the rig's reader is here and render depends on this module, never the other way. Its
// resource is not kept (Loader::keep): it is dropped once the rig and the geometry asked for with it
// are made, so the file is not held in memory beside them.
void RegisterRigLoader(Resource::ResourceManager &resources);
} // namespace Jettison::Animation
