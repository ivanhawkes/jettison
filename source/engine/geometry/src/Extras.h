#pragma once

#include <string_view>

namespace Jettison::Geometry
{
// The cooked GLB's own extras, written by the cook (Cook.cpp) and read by GltfFile, so both spell them
// from here. A mesh's: {"jettison": {"levels": [{"primitives": 2, "error": 0}, ...],
// "rayTracingLevel": 1, "uvSets": [{"role": "unique", "offset": [0, 0], "scale": [1, 1]}, ...],
// "colorSets": ["base", ...]}}, its levels finest first, each the next run of that many primitives,
// the one of them rays are traced against (the first where it is left out), and its sets in their
// order, each texture coordinate set with the offset and scale that take its 16 bits back to its
// range. The default scene's:
// {"jettison": {"cookKey": "...", "levelGroups": [{"name": "head_mesh", "nodes": [3, 9], "errors": [0,
// 0.0004]}, ...]}}, its authored levels' groups (GltfFile::LevelGroups), left out when there are none:
// each group's nodes finest first, each drawing a mesh of one level, and the error of each, the
// furthest its mesh strays from the finest's. A material's, the library material it binds:
// {"jettison": {"material": "materials/hull.material.yaml"}}. fastgltf 1.0.1 writes no asset or
// primitive extras, which is why they sit on the mesh, the scene and the material.
inline constexpr std::string_view kExtrasObject = "jettison";

inline constexpr std::string_view kLevelsName = "levels";

inline constexpr std::string_view kPrimitivesName = "primitives";

inline constexpr std::string_view kErrorName = "error";

inline constexpr std::string_view kStrayName = "stray";

inline constexpr std::string_view kRayTracingLevelName = "rayTracingLevel";

inline constexpr std::string_view kCookKeyName = "cookKey";

inline constexpr std::string_view kLevelGroupsName = "levelGroups";

inline constexpr std::string_view kGroupNameName = "name";

inline constexpr std::string_view kGroupNodesName = "nodes";

inline constexpr std::string_view kGroupErrorsName = "errors";

inline constexpr std::string_view kTexCoordSetsName = "uvSets";

inline constexpr std::string_view kColorSetsName = "colorSets";

inline constexpr std::string_view kRoleName = "role";

inline constexpr std::string_view kOffsetName = "offset";

inline constexpr std::string_view kScaleName = "scale";

inline constexpr std::string_view kMaterialName = "material";

// A mesh's morph targets' names, at its extras' top level beside the object above: {"targetNames":
// ["jawOpen", ...]}, one a target. The glTF specification names no field; this is the convention its
// implementation note gives, which Blender's exporter writes, and the cook writes it so.
inline constexpr std::string_view kTargetNamesName = "targetNames";

// A mesh's wrinkle regions (GltfFile::WrinkleRegions), beside its target names, where Blender writes a
// mesh's custom properties: {"wrinkleRegions": [{"name": "forehead", "drivers": {"browInnerUp": 1,
// "browOuterUpLeft": 0.5}}, ...]}, in the order of the masks' channels, each driver a target's name and
// its gain. The cook writes them back so.
inline constexpr std::string_view kWrinkleRegionsName = "wrinkleRegions";

inline constexpr std::string_view kRegionName = "name";

inline constexpr std::string_view kDriversName = "drivers";

// A mesh's pose drivers (GltfFile::PoseDrivers), beside its wrinkle regions and written as they are:
// {"poseDrivers": [{"joint": "forearm.L", "measure": "swing", "poses": [{"rotation": [0, 0, 0, 1],
// "shapes": {}}, {"rotation": [0.7071, 0, 0, 0.7071], "shapes": {"elbow.L": 1}}]}, ...]}, the measure
// swing where it is left out, each rotation the joint's from its rest, x, y, z, w. The cook writes them
// back so.
inline constexpr std::string_view kPoseDriversName = "poseDrivers";

inline constexpr std::string_view kJointName = "joint";

inline constexpr std::string_view kMeasureName = "measure";

inline constexpr std::string_view kSwingMeasure = "swing";

inline constexpr std::string_view kTwistMeasure = "twist";

inline constexpr std::string_view kPosesName = "poses";

inline constexpr std::string_view kRotationName = "rotation";

inline constexpr std::string_view kShapesName = "shapes";

// A mesh that is a garment (GltfFile::GarmentOf), beside its pose drivers and written as they are:
// {"garment": {"cloth": "wool", "reach": 0.6}}, the cloth by the name of its file and how far a vertex
// that hangs free may go from its place on the skin, in metres; its vertices say how free they are and
// where they are on the flat pattern (Garment.h). The finished mesh of a garment has
// {"garment": {"follows": "Coat-cloth"}} alone, the name of the mesh that is simulated for it, which is
// then not drawn. The cook writes both back so. One more is kept for what is to come, and refused until
// it is built (J204): "layer", which of an outfit's it is, from the skin outwards.
inline constexpr std::string_view kGarmentName = "garment";

inline constexpr std::string_view kClothName = "cloth";

inline constexpr std::string_view kReachName = "reach";

inline constexpr std::string_view kFollowsName = "follows";

inline constexpr std::string_view kLayerName = "layer";

// A node that is a rod for a garment to lie on (kCapsuleNodePrefix), where it is more than a round limb
// (RodMark), each left out as its default: {"rod": {"round": 0.2, "taper": -0.1, "over": true}}. The
// cook writes it back so.
inline constexpr std::string_view kRodName = "rod";

inline constexpr std::string_view kRoundName = "round";

inline constexpr std::string_view kTaperName = "taper";

inline constexpr std::string_view kOverName = "over";

// A material's subsurface as Blender's Principled BSDF has it, at its extras' top level, where Blender
// writes a material's custom properties when Custom Properties is on: its glTF exporter (5.4.23, read
// 2026-12-01) writes none of the subsurface itself, in no extension. {"subsurfaceWeight": 1,
// "subsurfaceRadius": [1, 0.2, 0.1], "subsurfaceScale": 0.002}, by the sockets' names; one left out is
// Blender's default (GltfFile::Subsurface).
inline constexpr std::string_view kSubsurfaceWeightName = "subsurfaceWeight";

inline constexpr std::string_view kSubsurfaceRadiusName = "subsurfaceRadius";

inline constexpr std::string_view kSubsurfaceScaleName = "subsurfaceScale";

// A clip's events and its ground velocity (GltfFile::Marks), at its extras' top level, where Blender
// writes an action's custom properties when Custom Properties is on (5.2.3's exporter, read
// 2026-12-01; it writes no marker of any kind): {"events": {"cycle": 0, "foot.left": [0.12, 1.12]},
// "velocity": [0, 0, 1.2]}, each event's name to its time in seconds, or a list of its times, and the
// velocity in metres a second on the model's axes. The cook writes them back so, each time a list.
inline constexpr std::string_view kEventsName = "events";

inline constexpr std::string_view kVelocityName = "velocity";
} // namespace Jettison::Geometry
