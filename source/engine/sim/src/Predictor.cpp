#include <jettison/sim/Predictor.h>

#include <cstddef>
#include <iterator>
#include <utility>
#include <vector>

#include <jettison/core/Assert.h>
#include <jettison/sim/SimWorld.h>

namespace Jettison::Sim
{
Predictor::Predictor(SimWorld &world) : m_world{world}
{
}


void Predictor::Step()
{
	m_kept.push_back({m_world.Clock().Step(), m_world.Save(), m_world.Commands().Pending()});
	try
	{
		m_world.Step();
	}
	catch (...)
	{
		m_kept.pop_back();
		throw;
	}
	if (m_kept.size() > kWindow)
		m_kept.pop_front();
}


std::size_t Predictor::Correct(std::uint64_t step, const Truth &truth)
{
	const std::uint64_t present = m_world.Clock().Step();
	if (m_kept.empty() || step < m_kept.front().step || step >= present)
	{
		(void)m_world.Events().Take();
		truth(m_world);
		return 0;
	}

	// A step run, or a load, past the predictor would have the save found by its offset be another
	// step's.
	JETTISON_VERIFY(m_kept.back().step + 1 == present);
	const auto from = m_kept.begin() + static_cast<std::ptrdiff_t>(step - m_kept.front().step);
	std::vector<entt::meta_any> waiting = m_world.Commands().Pending();
	std::deque<Kept> again{std::make_move_iterator(from), std::make_move_iterator(m_kept.end())};
	m_kept.erase(from, m_kept.end());
	m_world.Load(again.front().save);

	// The load queued the step's commands, which the replay below pushes with every other step's.
	m_world.Commands().Drain();
	truth(m_world);
	for (Kept &kept : again)
	{
		for (entt::meta_any &command : kept.commands)
			m_world.Commands().Push(std::move(command));
		Step();
	}
	for (entt::meta_any &command : waiting)
		m_world.Commands().Push(std::move(command));
	return again.size();
}
} // namespace Jettison::Sim
