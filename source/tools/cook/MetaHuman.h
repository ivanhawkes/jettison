#pragma once

#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Geometry
{
class GltfFile;
}

namespace Jettison::Cook
{
// A MetaHuman's source file in the cook's tree, <name>.metahuman.yaml (docs/characters.md, "A
// MetaHuman from its DNA"), cooked as a model is, to <name>.glb.
inline constexpr std::string_view kMetaHumanExtension = ".metahuman.yaml";

// The folder beside it, <name>.clips, whose .yaml files hold more of its clips
// (MetaHumanClipFiles).
inline constexpr std::string_view kMetaHumanClipsExtension = ".clips";

// A control a MetaHuman's clip keys, by its raw control's name (CTRL_expressions.jawOpen): its times in
// seconds and its value at each, between which it moves linearly.
struct MetaHumanTrack
{
	std::string control;
	std::vector<float> times;
	std::vector<float> values;
};

struct MetaHumanClip
{
	std::string name;
	std::vector<MetaHumanTrack> tracks;
};

// What a MetaHuman's source file names: its body's and its head's DNA, by paths relative to it, and the
// material each of its meshes binds, by the mesh's name in the DNA less its level (head for
// head_lod0_mesh, eyeLeft, teeth, body), a mesh it does not name binding none; the wrinkle regions of
// each mesh it names, by the same name, each a DNA's animated map or empty, a mask's channel no region
// uses, in the order the mesh's material reads its masks (docs/characters.md, "Wrinkle maps"); and its
// clips of controls, keyed by hand until the controls are keyed in Blender (docs/characters.md,
// "RigLogic in the engine"); and optionally a model, a glTF or glb by a path relative to it, edited in
// Blender, which the cook takes in place of MetaHumanGlb's, its materials, wrinkle regions and clips
// being its own, so none of the three beside it (CheckMetaHumanModel).
struct MetaHumanSource
{
	std::string body;
	std::string head;
	std::map<std::string, std::string, std::less<>> materials;
	std::map<std::string, std::vector<std::string>, std::less<>> wrinkleRegions;
	std::vector<MetaHumanClip> clips;
	std::string model;
};

// Throws std::runtime_error naming path for text that is not YAML, a key other than body, head, model,
// materials, wrinkleRegions and clips, a body or head that is missing or not a string, a model that is
// not a non-empty string or that has materials, wrinkleRegions or clips beside it, materials that
// are not a map of strings to strings, wrinkleRegions that are not a map of strings to lists of
// strings, and clips that are not a list of clips each named once, whose tracks each name a
// control once in the clip and give a value for each of its times, finite, the times not negative and
// rising.
MetaHumanSource ReadMetaHumanSource(std::string_view text, const std::string &path);

// The clip files of the MetaHuman's source at file, each beside it as <name>.clips/<clip>.yaml, by
// paths relative to its directory, in name order; none for no folder. One dropped there
// (source/tools/unreal/export-face-clip.py) is cooked with the MetaHuman, its source left as it is.
std::vector<std::string> MetaHumanClipFiles(const std::filesystem::path &file);

// Adds the clips of the source's clip files to its own: each file a map of clips alone, as the source's
// clips are. Throws std::runtime_error naming the file for one that is not, as ReadMetaHumanSource
// refuses clips, and naming path for a clip two of them name, or for any beside a model of its own.
void AddClipFiles(
    MetaHumanSource &source, const std::filesystem::path &directory, const std::string &path);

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
// extras' targetNames by their DNA channels, and its source's wrinkle regions as its extras'
// wrinkleRegions, with no drivers; a material a name its source binds, in name order, carrying nothing
// but the name; and its clips, each control they key a channel on the head's first
// mesh, ctrl.<control> (Geometry::kControlShapePrefix), a target with no view after its shapes, in
// name order, and each clip a weights channel on that mesh's node keying every target at every time
// one of its tracks keys, linearly, its shapes at 0 and a control it does not key where the rig starts
// it (0, a quaternion's w 1). The DNA's axes are converted to glTF's by the DNA library and its
// centimetres to metres. The same files give the same bytes.
//
// Throws std::runtime_error naming path and the DNA for a DNA the library does not read (a version it
// does not know among them), and for what the cook would read past or guess at: a joint named twice,
// one whose parent comes after it, an index that names what its DNA lacks (a level's mesh or joint, a
// joint a level lists twice, a level of meshes with no joint, a layout's position, texture
// coordinate or normal, a face's layout, an influence's joint, a blend shape's channel or vertex), a
// face of fewer than three corners, a vertex with no influence or whose influences weigh nothing,
// arrays of one vertex that differ in length, a shape that names a vertex twice, a value that is not
// finite, a normal of no length, a material or wrinkle regions its source names for a mesh neither DNA
// has, a wrinkle region named for an animated map neither DNA has, and a control a clip keys that
// neither DNA has.
std::vector<std::byte> MetaHumanGlb(
    const MetaHumanSource &source, const std::filesystem::path &directory, const std::string &path);

// A model edited in Blender checked against the two DNAs it came from, so the rigs cooked beside it
// find their joints, shapes and wrinkle regions by name (Animation::BindControlRig). Names are read as
// the engine reads them: a joint is a skin's node, a mesh a node that draws one, its shapes the mesh's
// TargetNames and its regions its WrinkleRegions. Allowed: a mesh a DNA names that the model leaves
// out (an edited model may drop levels, and with the meshes a level's joints are not asked for),
// shapes named ctrl.<control>, of a control either DNA has, and wrinkle.<region>, a region that is
// empty, and any mesh whose name is no level's (an added prop).
//
// Throws std::runtime_error naming path, the model and each name (to a limit, then counting the
// rest) that is wrong: a joint either DNA lists, for a level whose meshes the model keeps, that no
// skin of the model has; a skin joint neither DNA names; on a mesh node named as a DNA's mesh, a
// channel of the DNA's mesh that its targets lack and a target that is none of the DNA's channels, a
// control's or a wrinkle region's; a wrinkle region of such a mesh that is no animated map of either
// DNA; and a mesh named as a level of a mesh (head_lod0_mesh) that neither DNA has. Also throws for a
// DNA as MetaHumanGlb does.
void CheckMetaHumanModel(
    const MetaHumanSource &source, const std::filesystem::path &directory, const std::string &path,
    const Geometry::GltfFile &model);

// A MetaHuman DNA's rig, written beside its model as <name>.head.rig or <name>.body.rig
// (Animation::kHeadRigExtension), as the engine evaluates it with RigLogic (Animation::ControlRig):
// the DNA's definition, behaviour, RBF solvers, twists and swings and joints' representations, in
// Epic's binary DNA format, its axes converted to glTF's by the DNA library as MetaHumanGlb's are, and
// its translations (the joints' neutral pose and its joint groups' translation rows) from centimetres
// to metres; its rotations stay in the DNA's unit, which RigLogic reads. Its joints and shape channels
// are named as MetaHumanGlb names the model's. The same file gives the same bytes.
//
// Throws std::runtime_error naming path and the DNA (name) for a DNA the library does not read, one
// with machine-learned behaviour, which the engine does not evaluate, and one whose rig
// Animation::ControlRig::Read refuses.
std::vector<std::byte> MetaHumanRig(
    const std::filesystem::path &file, const std::string &name, const std::string &path);
} // namespace Jettison::Cook
