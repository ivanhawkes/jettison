#include <jettison/sim/Authored.h>

#include <format>
#include <memory>
#include <set>
#include <stdexcept>
#include <utility>

#include <jettison/core/Assert.h>
#include <jettison/core/Log.h>
#include <jettison/serialise/Binary.h>
#include <jettison/sim/Snapshot.h>

namespace Jettison::Sim
{
namespace
{
constexpr Core::Category kAuthored{"authored"};

// The names destroyed, in order, by piece, as a save holds them; a piece with none is left out.
using Gone = std::map<std::string, std::vector<std::string>>;
} // namespace


AuthoredThings::AuthoredThings(SimWorld &world) : m_world{world}
{
}


AuthoredThings &AuthoredThings::Attach(SimWorld &world)
{
	world.RegisterComponent<Authored>();
	std::unique_ptr<AuthoredThings> owned{new AuthoredThings{world}};
	AuthoredThings &things = *owned;
	world.AddService(std::string{kServiceName}, std::move(owned));
	return things;
}


entt::entity AuthoredThings::Held(std::string_view piece, const Names::value_type &entry) const
{
	const entt::registry &registry = m_world.Registry();
	const auto &[name, entity] = entry;
	const auto *authored = registry.valid(entity) ? registry.try_get<Authored>(entity) : nullptr;
	const bool held = authored != nullptr && authored->piece == piece && authored->name == name;
	return held ? entity : entt::null;
}


void AuthoredThings::Reconcile(
    std::string_view piece, std::span<const AuthoredThing> content, const Keep &keep)
{
	std::set<std::string_view> has;
	for (const AuthoredThing &thing : content)
		if (!has.insert(thing.name).second)
			throw std::invalid_argument{
			    std::format("the content '{}' has two things named '{}'", piece, thing.name)};

	entt::registry &registry = m_world.Registry();
	Names &names = m_pieces.try_emplace(std::string{piece}).first->second;
	for (auto found = names.begin(); found != names.end();)
	{
		const entt::entity entity = Held(piece, *found);
		if (entity == entt::null || has.contains(found->first) || (keep && keep(found->first, entity)))
		{
			++found;
			continue;
		}
		Core::Log(
		    Core::Severity::Info, kAuthored, "'{}' is gone from the content '{}', so {} goes",
		    found->first, piece, Describe(entity));
		registry.destroy(entity);

		// Forgotten, not destroyed in play: the content may have it again.
		found = names.erase(found);
	}

	for (const AuthoredThing &thing : content)
	{
		const auto found = names.find(thing.name);
		entt::entity entity = found != names.end() ? Held(piece, *found) : entt::null;
		if (found != names.end() && (entity == entt::null || !thing.still))
			continue;
		entt::registry apart;
		const entt::entity made = apart.create();
		apart.emplace<Authored>(made, std::string{piece}, thing.name);
		thing.make(apart, made);
		if (std::as_const(apart).storage<entt::entity>()->free_list() != 1)
			throw std::logic_error{
			    std::format("'{}' of the content '{}' makes more than its entity", thing.name, piece)};
		if (entity == entt::null)
			entity = registry.create();
		m_world.TakeComponents(entity, apart, made);
		names.insert_or_assign(thing.name, entity);
	}
}


entt::entity AuthoredThings::Find(std::string_view piece, std::string_view name) const
{
	const auto names = m_pieces.find(piece);
	if (names == m_pieces.end())
		return entt::null;
	const auto found = names->second.find(name);
	return found == names->second.end() ? entt::null : Held(piece, *found);
}


std::vector<std::string> AuthoredThings::Destroyed(std::string_view piece) const
{
	std::vector<std::string> destroyed;
	if (const auto names = m_pieces.find(piece); names != m_pieces.end())
		for (const Names::value_type &entry : names->second)
			if (Held(piece, entry) == entt::null)
				destroyed.push_back(entry.first);
	return destroyed;
}


void AuthoredThings::Save(Serialise::BinaryWriter &writer) const
{
	Gone gone;
	std::size_t held = 0;
	for (const auto &[piece, names] : m_pieces)
	{
		std::vector<std::string> destroyed = Destroyed(piece);
		held += names.size() - destroyed.size();
		if (!destroyed.empty())
			gone.emplace(piece, std::move(destroyed));
	}

	// One given an Authored by hand is in no lookup, and could be a second of its name, which no load
	// takes.
	JETTISON_ASSERT(std::as_const(m_world).Registry().view<const Authored>().size() == held);
	writer.Write(gone);
}


std::any AuthoredThings::Prepare(
    Serialise::BinaryReader &reader, const entt::registry &loaded,
    std::span<const entt::meta_any> /*queued*/, double /*simSeconds*/) const
{
	Pieces pieces;
	for (const auto [entity, authored] : loaded.view<const Authored>().each())
		if (!pieces[authored.piece].try_emplace(authored.name, entity).second)
			reader.Fail(
			    std::format(
			        "the save has two things named '{}' of the content '{}'", authored.name,
			        authored.piece));
	Gone gone;
	reader.Read(gone);
	for (const auto &[piece, destroyed] : gone)
		for (const std::string &name : destroyed)
			if (!pieces[piece].try_emplace(name, entt::null).second)
				reader.Fail(
				    std::format(
				        "the save has '{}' of the content '{}' destroyed, and also there or destroyed "
				        "again",
				        name, piece));
	return pieces;
}


void AuthoredThings::Commit(std::any &prepared) noexcept
{
	m_pieces = std::move(*std::any_cast<Pieces>(&prepared));
}
} // namespace Jettison::Sim
