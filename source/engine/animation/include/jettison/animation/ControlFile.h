#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/animation/Components.h>
#include <jettison/core/StringId.h>

namespace Jettison::Resource
{
class ResourceManager;
}

namespace Jettison::Animation
{
// What a character plays, chosen by its tags (docs/characters.md, "Tag-based control"): layers, and
// rules that say what each plays and what shapes are set while the rule holds. A file at
// animations/<name>.control.yaml:
//
//   version: 1
//   layers:                      # laid in order over the entity's own player, each a player
//     - name: expression
//     - name: speech
//       joints: [jaw]            # the joints it moves with their children; none for every joint
//       shapes: [jaw*, mouth*]   # the shapes it moves, * every one starting so; none for every shape
//   rules:                       # in order: on each layer, and for each shape, the first that holds
//     - all: [face.mood.angry]   # holds while every one of these tags is held (or a child of one:
//       any: []                  # face.mood for face.mood.angry), at least one of these when it
//       none: [speech]           # names any, and none of these
//       layer: expression        # what it plays, and on which layer: a clip, or a blend space
//       clip: Squint             # (blend: animations/walk.blendspace.yaml, BlendSpace.h)
//       fade: 0.3                # seconds it fades in over as it wins, and out over as it stops
//       weight: 1                # the layer's weight, 0 to 1
//       speed: 1
//       loop: true
//       shapes: {mouthFrownLeft: 0.6, wrinkle.frown: 1}   # shapes and wrinkle regions set by name
//     - layer: speech            # holds only while the entity says a line its model has a clip for
//       voice: true              # (SpeechComponent), and plays that clip, at the voice's time
//   limbs:                       # chains the game sends to targets (PoseTargetsComponent)
//     - name: foot.left
//       joints: [thigh, shin, foot]   # the joint it turns about, the one it bends at, and its end
//       bend: [0, 0, 1]          # the way the middle one points, on the model's axes at rest: a knee
//                                # ahead, an elbow back; a limb already bent keeps its own way
//       flex: [0, 150]           # degrees it bends from straight, least and most
//       swing: 120               # the most degrees it turns from rest, whole; 180 for any
//       fade: 0.2                # seconds a target fades in and out over
//       sole: {width: 0.1, heel: 0.08, toe: 0.17, tilt: 30}   # a foot, which stands on the ground:
//                                # its sole about its end, at the model's y of 0 at rest, in metres,
//                                # and the most degrees it tilts to a slope
//   look:                        # what turns to what the game has it look at
//     joints: [neck, head]       # from the body out, each taking an even share of the turn
//     eyes: [eye.L, eye.R]       # which look on from the head, exactly
//     turn: [70, 40]             # the most degrees the joints turn, to a side, and up or down
//     eyeTurn: [35, 25]          # and each eye, from the head
//     speed: 240                 # the most degrees a second the joints turn
//     fade: 0.3
//
// The model faces +Z at rest, as glTF has it, which is what the look turns.
// A rule with no condition always holds. A layer no rule holds fades its clip out over the fade of
// the rule that last held it, and a shape no rule sets is given back to the layers likewise.
inline constexpr std::uint32_t kControlFileVersion = 1;

// A rule's layer when it plays on none, and only sets shapes.
inline constexpr std::size_t kNoLayer = std::numeric_limits<std::size_t>::max();

struct ControlFileLayer
{
	std::string name;
	std::vector<std::string> joints;
	std::vector<std::string> shapes;
};

// A rule: its condition, as tags' string ids; the layer it plays on, an index into the file's
// layers, or kNoLayer for a rule that only sets shapes, and its clip or its blend space's virtual path
// there, neither for a layer it holds at rest; and the shapes it sets, by index into the file's shapes,
// rising.
struct ControlRule
{
	std::vector<Core::StringId> all;
	std::vector<Core::StringId> any;
	std::vector<Core::StringId> none;
	std::size_t layer{kNoLayer};
	std::string clip;
	std::string blend;
	float fade{kDefaultFadeTime};
	float weight{1.0f};
	float speed{1.0f};
	bool loop{true};

	// Holds only while a line with a lip-sync clip is said, and plays that clip on its layer.
	bool voice{false};
	std::vector<std::pair<std::size_t, float>> shapes;
};

// A foot's sole about its limb's end, at rest: how wide, in metres, and how far behind and ahead, and
// the most it tilts to a slope, in radians.
struct ControlSole
{
	float width{0.0f};
	float heel{0.0f};
	float toe{0.0f};
	float tilt{0.0f};
};

// A limb of two bones, by its joints' names: the one it turns about, the one it bends at and its end;
// the way it bends; its limits, in radians, the least and the most it bends from straight and the most
// it swings from rest; the seconds its targets fade over; and its sole, if it is a foot's.
struct ControlLimb
{
	std::string name;
	std::array<std::string, 3> joints;
	glm::vec3 bend{0.0f, 0.0f, 1.0f};
	glm::vec2 flex{0.0f};
	float swing{0.0f};
	float fade{0.0f};
	std::optional<ControlSole> sole;
};

// What turns to look at a target: joints, from the body out, and eyes, by name; the most the joints
// together and each eye turn, to a side and up or down, in radians, the joints' speed, in radians a
// second, and the seconds a target fades over.
struct ControlLook
{
	std::vector<std::string> joints;
	std::vector<std::string> eyes;
	glm::vec2 turn{0.0f};
	glm::vec2 eyeTurn{0.0f};
	float speed{0.0f};
	float fade{0.0f};
};

struct ControlFile
{
	std::vector<ControlFileLayer> layers;
	std::vector<ControlRule> rules;
	std::vector<ControlLimb> limbs;
	std::optional<ControlLook> look;

	// Every shape a rule sets, in the order first named.
	std::vector<std::string> shapes;
};

// Whether the text is a tag: dotted names, none of them empty (face.mood.angry).
bool IsTag(std::string_view text);

// The file's layers and rules, checked: each layer named once, each rule's tags tags, its layer one
// the file names, one at most of a clip, a blend space (a virtual path) and the voice, and only with a
// layer, a layer or a shape at least, a fade and a speed finite and
// not negative, a weight from 0 to 1, and each shape named and its weight finite; each limb named once,
// of three named joints, its bend a direction, its flex rising within 0 to 180 degrees and its swing
// within 0 to 180, its sole's sizes not negative and its tilt under 90; and a look of a joint or an
// eye, its turns within 180 degrees to a side and 90 up and its speed over 0. Throws
// Serialise::FormatError naming the file and the rule, the limb or the look.
ControlFile ReadControlFile(std::string_view text, std::string_view name);

// Registers the loader of Animation::ControlFile, from its virtual path, with the resource manager:
// as a clip file's is (RegisterClipFileLoader). Once per manager.
void RegisterControlFileLoader(Resource::ResourceManager &resources);
} // namespace Jettison::Animation
