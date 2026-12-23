#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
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
//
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

struct ControlFile
{
	std::vector<ControlFileLayer> layers;
	std::vector<ControlRule> rules;

	// Every shape a rule sets, in the order first named.
	std::vector<std::string> shapes;
};

// Whether the text is a tag: dotted names, none of them empty (face.mood.angry).
bool IsTag(std::string_view text);

// The file's layers and rules, checked: each layer named once, each rule's tags tags, its layer one
// the file names, one at most of a clip, a blend space (a virtual path) and the voice, and only with a
// layer, a layer or a shape at least, a fade and a speed finite and
// not negative, a weight from 0 to 1, and each shape named and its weight finite. Throws
// Serialise::FormatError naming the file and the rule.
ControlFile ReadControlFile(std::string_view text, std::string_view name);

// Registers the loader of Animation::ControlFile, from its virtual path, with the resource manager:
// as a clip file's is (RegisterClipFileLoader). Once per manager.
void RegisterControlFileLoader(Resource::ResourceManager &resources);
} // namespace Jettison::Animation
