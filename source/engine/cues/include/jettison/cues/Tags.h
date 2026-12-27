#pragma once

#include <entt/entt.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/core/StringId.h>

namespace Jettison::Cues
{
class CueQueue;

// Whether the text names a tag or a cue: dotted names, none of them empty (face.mood.angry).
bool IsName(std::string_view text);

// Whether a name is another or beneath it: face.mood.angry is under face.mood, and face.moody is not.
bool IsUnder(std::string_view name, std::string_view above);

// The tags an entity holds, or the world (docs/cues.md): dotted names that say what is so
// (face.mood.angry, body.seated), each held as many times as it was held and not let go, so the game
// and a sequence may hold one tag apart. Kept as counts, the same whatever order the tags were held in:
// each tag by its text, and each tag and each of its parents (face.mood and face for face.mood.angry)
// by its Core::StringId's hash, with the holds under it, so a query for a parent is one lookup.
// Presentation's, held each run: no scene file holds it.
struct TagsComponent
{
	std::map<std::string, std::uint32_t, std::less<>> tags;
	std::map<std::uint64_t, std::uint32_t> held;
};

// Holds a tag once more on the entity, or on the world for a null one, a tag by IsName. Its first hold
// there is the cue kTagHeldCue followed by the tag, with the entity, to the registry's queue
// (SendTagsTo).
void HoldTag(entt::registry &registry, entt::entity entity, std::string_view tag);

// Lets one hold on the tag go; false, and nothing changed, for a tag not held there (one only a child
// of it holds included) or an entity that is gone. Its last hold there is the cue kTagReleasedCue
// followed by the tag. Tags that go with their entity or their component are not let go: nothing is
// sent.
bool ReleaseTag(entt::registry &registry, entt::entity entity, std::string_view tag);

// Whether the tag, or a child of it, is held.
bool HasTag(const TagsComponent &tags, Core::StringId query);

// The world's tags, or null while it has held none.
const TagsComponent *WorldTags(const entt::registry &registry);

// The tag cues' names: the tag body.seated is taken as tag.held.body.seated and let go as
// tag.released.body.seated, so what listens for tag.held.body hears every tag beneath body.
inline constexpr std::string_view kTagHeldCue = "tag.held.";
inline constexpr std::string_view kTagReleasedCue = "tag.released.";

// Where the registry's tag cues are sent, until it is told otherwise; null, as it starts, for nowhere.
// The queue outlives the registry's use of it.
void SendTagsTo(entt::registry &registry, CueQueue *pQueue);

// Tags that must be held: every one of all, one of any if it names some, and none of none.
struct TagCondition
{
	std::vector<Core::StringId> all{};
	std::vector<Core::StringId> any{};
	std::vector<Core::StringId> none{};
};

// Whether the condition holds by the tags of an entity and of the world together, either null for no
// tags. A condition of nothing holds.
bool Holds(
    const TagCondition &condition, const TagsComponent *pEntity, const TagsComponent *pWorld = nullptr);
} // namespace Jettison::Cues
