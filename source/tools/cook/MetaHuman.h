#pragma once

#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Cook
{
// A MetaHuman's source file in the cook's tree, <name>.metahuman.yaml (docs/characters.md, "A
// MetaHuman from its DNA"), cooked as a model is, to <name>.glb.
inline constexpr std::string_view kMetaHumanExtension = ".metahuman.yaml";

// Its head's and its body's rigs (MetaHumanRig), written beside its model, <name>.head.rig and
// <name>.body.rig, which the engine finds by the model's name.
inline constexpr std::string_view kHeadRigExtension = ".head.rig";

inline constexpr std::string_view kBodyRigExtension = ".body.rig";

// What a MetaHuman's source file names: its body's and its head's DNA, by paths relative to it, and the
// material each of its meshes binds, by the mesh's name in the DNA less its level (head for
// head_lod0_mesh, eyeLeft, teeth, body), a mesh it does not name binding none.
struct MetaHumanSource
{
	std::string body;
	std::string head;
	std::map<std::string, std::string, std::less<>> materials;
};

// Throws std::runtime_error naming path for text that is not YAML, a key other than body, head and
// materials, a body or head that is missing or not a string, or materials that are not a map of
// strings to strings.
MetaHumanSource ReadMetaHumanSource(std::string_view text, const std::string &path);

// The MetaHuman as a glTF binary, which the cook then takes as it takes any model: every level of
// each DNA's meshes, one node and mesh apiece, named as the DNA names them (head_lod0_mesh, so the
// levels of one mesh are a group, Geometry::FindLevelGroups), a mesh the DNA lists for several levels
// written once, under the finest; its polygons as triangles, its vertices its vertex layouts, its
// normals unit length and its texture coordinates with V flipped to glTF's top-left origin; one node a
// joint, the body's joints and then the head's that the body lacks, by name, each in its neutral pose,
// and one skin a DNA and level, holding the joints the DNA lists for that level and then any its
// meshes weigh that the list lacks, bound where that DNA's own neutral pose puts them, so the head
// follows the body's joints it shares as Unreal's face follows the body; each vertex's eight heaviest
// influences, renormalised, a warning naming the mesh counting the vertices that had more (the cooked
// vertex holds eight); its blend shapes, the mesh's own, as sparse morph targets, named in the mesh's
// extras' targetNames by their DNA channels; a material a name its source binds, in name order,
// carrying nothing but the name. The DNA's axes are converted to glTF's by the DNA library and its
// centimetres to metres. The same files give the same bytes.
//
// Throws std::runtime_error naming path and the DNA for a DNA the library does not read (a version it
// does not know among them), and for what the cook would read past or guess at: a joint named twice,
// one whose parent comes after it, an index that names what its DNA lacks (a level's mesh or joint, a
// joint a level lists twice, a level of meshes with no joint, a layout's position, texture
// coordinate or normal, a face's layout, an influence's joint, a blend shape's channel or vertex), a
// face of fewer than three corners, a vertex with no influence or whose influences weigh nothing,
// arrays of one vertex that differ in length, a shape that names a vertex twice, a value that is not
// finite, a normal of no length, and a material its source names for a mesh neither DNA has.
std::vector<std::byte> MetaHumanGlb(
    const MetaHumanSource &source, const std::filesystem::path &directory, const std::string &path);

// A MetaHuman DNA's rig, as the engine evaluates it with RigLogic (Animation::ControlRig): the DNA's
// definition, behaviour, RBF solvers, twists and swings and joints' representations, in Epic's binary
// DNA format, its axes converted to glTF's by the DNA library as MetaHumanGlb's are, and its
// translations (the joints' neutral pose and its joint groups' translation rows) from centimetres to
// metres; its rotations stay in the DNA's unit, which RigLogic reads. Its joints and shape channels
// are named as MetaHumanGlb names the model's. The same file gives the same bytes.
//
// Throws std::runtime_error naming path and the DNA (name) for a DNA the library does not read, one
// with machine-learned behaviour, which the engine does not evaluate, and one whose rig
// Animation::ControlRig::Read refuses.
std::vector<std::byte> MetaHumanRig(
    const std::filesystem::path &file, const std::string &name, const std::string &path);
} // namespace Jettison::Cook
