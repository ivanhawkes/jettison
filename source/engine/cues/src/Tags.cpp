#include <jettison/cues/Tags.h>

#include <algorithm>

#include <jettison/core/Assert.h>
#include <jettison/cues/CueQueue.h>

namespace Jettison::Cues
{
namespace
{
// Calls visit with the tag's parents, shortest first, then the tag.
template <typename Visit> void ForEachLevel(std::string_view tag, Visit &&visit)
{
	for (std::size_t dot = tag.find('.'); dot != std::string_view::npos; dot = tag.find('.', dot + 1))
		visit(tag.substr(0, dot));
	visit(tag);
}


void Send(
    const entt::registry &registry, std::string_view prefix, std::string_view tag, entt::entity entity)
{
	CueQueue *const *ppQueue = registry.ctx().find<CueQueue *>();
	if (ppQueue != nullptr && *ppQueue != nullptr)
		(*ppQueue)->Send({.name = tag, .entity = entity}, prefix);
}
} // namespace


bool IsName(std::string_view text)
{
	return !text.empty() && !text.starts_with('.') && !text.ends_with('.') &&
	       text.find("..") == std::string_view::npos;
}


bool IsUnder(std::string_view name, std::string_view above)
{
	return name.starts_with(above) && (name.size() == above.size() || name[above.size()] == '.');
}


void HoldTag(entt::registry &registry, entt::entity entity, std::string_view tag)
{
	JETTISON_ASSERT(IsName(tag));
	auto &tags = entity == entt::null ? registry.ctx().emplace<TagsComponent>()
	                                  : registry.get_or_emplace<TagsComponent>(entity);
	const auto [held, first] = tags.tags.try_emplace(std::string{tag}, 0);
	++held->second;
	ForEachLevel(tag, [&](std::string_view level) { ++tags.held[Core::StringId{level}.Hash()]; });
	if (first)
		Send(registry, kTagHeldCue, tag, entity);
}


bool ReleaseTag(entt::registry &registry, entt::entity entity, std::string_view tag)
{
	TagsComponent *pTags = entity == entt::null     ? registry.ctx().find<TagsComponent>()
	                       : registry.valid(entity) ? registry.try_get<TagsComponent>(entity)
	                                                : nullptr;
	if (pTags == nullptr)
		return false;
	const auto held = pTags->tags.find(tag);
	if (held == pTags->tags.end())
		return false;
	const bool last = --held->second == 0;
	if (last)
		pTags->tags.erase(held);
	ForEachLevel(
	    tag,
	    [&](std::string_view level)
	    {
		    const auto count = pTags->held.find(Core::StringId{level}.Hash());
		    if (--count->second == 0)
			    pTags->held.erase(count);
	    });
	if (last)
		Send(registry, kTagReleasedCue, tag, entity);
	return true;
}


bool HasTag(const TagsComponent &tags, Core::StringId query)
{
	return tags.held.contains(query.Hash());
}


const TagsComponent *WorldTags(const entt::registry &registry)
{
	return registry.ctx().find<TagsComponent>();
}


void SendTagsTo(entt::registry &registry, CueQueue *pQueue)
{
	registry.ctx().insert_or_assign(pQueue);
}


bool Holds(const TagCondition &condition, const TagsComponent *pEntity, const TagsComponent *pWorld)
{
	const auto has = [&](Core::StringId tag)
	{
		return (pEntity != nullptr && HasTag(*pEntity, tag)) ||
		       (pWorld != nullptr && HasTag(*pWorld, tag));
	};
	return std::ranges::all_of(condition.all, has) &&
	       (condition.any.empty() || std::ranges::any_of(condition.any, has)) &&
	       std::ranges::none_of(condition.none, has);
}
} // namespace Jettison::Cues
