#include "Ground.h"
#include "Rover.h"
#include "Vehicles.h"

#include <doctest/doctest.h>
#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/tools.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <jettison/audio/Echoes.h>
#include <jettison/core/File.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/geometry/Terrain.h>
#include <jettison/host/Session.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/Keepers.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/Wheels.h>
#include <jettison/sample/GroundGame.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/vfs/FileSystem.h>

#include "Vehicles.h"
#include "Wood.h"

using namespace Jettison;

namespace
{
constexpr double kStep = 1.0 / 60.0;
constexpr glm::dvec3 kUp{0.0, 1.0, 0.0};


Geometry::TerrainIndex Index()
{
	Vfs::FileSystem files;
	files.AddMount({"base", JETTISON_GROUND_COOKED, false});
	Sim::DefinitionRegistry definitions{files};
	return Sample::ReadHillsIndex(definitions);
}


// The hills as they are drawn at their finest: each triangle under the square of a metre it touches.
class Drawn
{
  public:
	Drawn()
	{
		const Geometry::TerrainIndex index = Index();
		for (const Geometry::TerrainCluster &cluster : index.clusters)
			for (const Geometry::TerrainTile &tile : cluster.tiles)
				Add(tile.model, glm::vec3{Geometry::PlaceOf(index, tile)});
	}


	double At(double x, double z) const
	{
		for (const std::size_t triangle : m_squares.at(Square(x, z)))
		{
			const auto &[a, b, c] = m_triangles[triangle];
			const auto across = [&](const glm::dvec3 &from, const glm::dvec3 &to)
			{ return ((z - to.z) * (from.x - to.x)) - ((x - to.x) * (from.z - to.z)); };
			const double toC = across(a, b);
			const double toA = across(b, c);
			const double toB = across(c, a);
			constexpr double kOnEdge = -1e-6;
			if (toA >= kOnEdge && toB >= kOnEdge && toC >= kOnEdge)
				return ((a.y * toA) + (b.y * toB) + (c.y * toC)) / (toA + toB + toC);
		}
		return std::numeric_limits<double>::quiet_NaN();
	}

  private:
	static constexpr int kHalf = 256;


	static std::size_t Square(double x, double z)
	{
		constexpr double kLast = 2.0 * kHalf - 1.0;
		const auto along = [&](double at)
		{ return static_cast<std::size_t>(std::clamp(std::floor(at) + kHalf, 0.0, kLast)); };
		return along(z) * 2 * kHalf + along(x);
	}


	void Add(const std::string &model, const glm::vec3 &place)
	{
		const auto file = Geometry::GltfFile::Parse(
		    Core::ReadFile(std::filesystem::path{JETTISON_GROUND_COOKED} / model), model);
		const fastgltf::Asset &asset = file->Asset();
		const fastgltf::Primitive &finest = asset.meshes.at(0).primitives.at(0);
		std::vector<glm::vec3> positions;
		fastgltf::iterateAccessor<glm::vec3>(
		    asset, asset.accessors[finest.findAttribute("POSITION")->accessorIndex],
		    [&](const glm::vec3 &position) { positions.push_back(place + position); });
		std::vector<std::uint32_t> indices;
		fastgltf::iterateAccessor<std::uint32_t>(
		    asset, asset.accessors[*finest.indicesAccessor],
		    [&](std::uint32_t index) { indices.push_back(index); });
		for (std::size_t corner = 0; corner < indices.size(); corner += 3)
		{
			const glm::vec3 a = positions[indices[corner]];
			const glm::vec3 b = positions[indices[corner + 1]];
			const glm::vec3 c = positions[indices[corner + 2]];

			// One upright covers no ground.
			if ((b.z - a.z) * (c.x - a.x) == (b.x - a.x) * (c.z - a.z))
				continue;
			const glm::vec3 low = glm::min(a, glm::min(b, c));
			const glm::vec3 high = glm::max(a, glm::max(b, c));
			for (float z = low.z; z < high.z; ++z)
				for (float x = low.x; x < high.x; ++x)
					m_squares[Square(x, z)].push_back(m_triangles.size());
			m_triangles.push_back({a, b, c});
		}
	}

	std::vector<std::array<glm::dvec3, 3>> m_triangles;
	std::vector<std::vector<std::size_t>> m_squares{std::size_t{4} * kHalf * kHalf};
};


struct Drive
{
	Drive(double x, double z, double heading)
	{
		// A cast meets the bodies there were at the last step.
		world.Step();
		const auto ground = Ground(x, z);
		REQUIRE(ground);
		world.Registry().get<Sim::Transform>(rover) = {
		    {x, *ground + Sample::kRoverStands + 0.1, z}, glm::angleAxis(glm::radians(heading), kUp)};
	}


	void Step(float ahead, float left = 0.0f)
	{
		Physics::FlightControls controls;
		controls.linear.z = -ahead;
		controls.angular.y = left;
		world.Commands().Push(
		    Physics::SetFlightControls{{Sim::ControllerKind::Player, 0}, rover, controls});
		world.Step();
	}


	// Towards a place by x and z, at up to a speed.
	void StepTowards(const glm::dvec2 &place, float speed)
	{
		const Sim::Transform &at = At();
		const glm::dvec2 to = place - glm::dvec2{at.position.x, at.position.z};
		const glm::dvec3 ahead = at.orientation * glm::dvec3{0.0, 0.0, -1.0};
		const double off =
		    std::atan2((ahead.z * to.x) - (ahead.x * to.y), (ahead.x * to.x) + (ahead.z * to.y));
		const glm::vec3 moving = world.Registry().get<Physics::Velocity>(rover).linear;
		Step(
		    glm::length(moving) < speed ? 0.6f : 0.0f,
		    static_cast<float>(std::clamp(2.0 * off, -1.0, 1.0)));
	}


	const Sim::Transform &At() const
	{
		return world.Registry().get<Sim::Transform>(rover);
	}


	// The hills' height, by a ray at them alone.
	std::optional<double> Ground(double x, double z) const
	{
		constexpr double kFrom = 60.0;
		Physics::CastOptions options;
		options.ignore = rover;
		const auto hit =
		    physics.CastRay(Sample::GroundFrame(), {x, kFrom, z}, -kUp, 2.0 * kFrom, options);
		return hit ? std::optional{kFrom - hit->distance} : std::nullopt;
	}


	// What the hills are of there, by a ray at them alone.
	std::string_view Surface(double x, double z, double from = 60.0) const
	{
		const auto hit =
		    physics.CastRay(Sample::GroundFrame(), {x, from, z}, -kUp, 120.0, {.ignore = rover});
		REQUIRE(hit);
		const auto &body = world.Registry().get<Physics::Body>(hit->entity);
		const Physics::ShapeDefinition *pShape = physics.FindShapeDefinition(body.shape);
		REQUIRE(pShape != nullptr);
		return Physics::SurfaceOf(*pShape, hit->part, hit->surface);
	}


	// Where each wheel that is on the ground meets it.
	std::vector<glm::dvec3> Contacts() const
	{
		const Sim::Transform &at = At();
		const Physics::ChassisMotion still{1.0, glm::dvec3{1.0}, at.orientation, {}, {}};
		const glm::dvec3 ahead = at.orientation * glm::dvec3{0.0, 0.0, -1.0};
		const auto &kind = *session->Definitions().Find<Physics::WheelsDefinition>("rover");
		std::vector<glm::dvec3> places;
		for (const Physics::WheelDefinition &wheel : kind.wheels)
			if (const auto contact = Physics::MeetGround(
			        world.Registry(), physics, rover, at.orientation, wheel, {}, 1.0, ahead, still,
			        kStep))
				places.push_back(at.position + contact->arm);
		return places;
	}


	std::unique_ptr<Host::Session> session{std::make_unique<Host::Session>(
	    Host::Options{{{"base", JETTISON_GROUND_COOKED}}, kStep, 1},
	    std::make_unique<Sample::GroundWorld>())};
	Sim::SimWorld &world{session->World()};
	entt::entity rover{Sample::FindRover(world.Registry())};
	const Physics::PhysicsWorld &physics{dynamic_cast<const Physics::PhysicsWorld &>(
	    *world.FindService(Physics::PhysicsWorld::kServiceName))};
};
} // namespace


TEST_CASE("Hills: the rover drives over them and across their joins, its wheels on the drawn ground")
{
	const Drawn drawn;
	struct Way
	{
		std::string over;
		double x;
		double z;

		// In degrees about up, 0 along -Z, and where along it the drive ends.
		double heading;
		double length;
	};
	// Two clusters meet along x = 0 and along z = 0.
	for (const Way &way :
	     {Way{"the hill, up its run-up and down its back", -72.0, 12.0, 90.0, 100.0},
	      Way{"the rolling ground and its join", -62.0, 128.0, -90.0, 90.0},
	      Way{"the dip", 52.0, 142.0, 0.0, 90.0},
	      Way{"the rough stretch and its join", 150.0, 60.0, 0.0, 100.0},
	      Way{"the bank and the hill's side", -60.0, -108.0, 0.0, 45.0}})
	{
		CAPTURE(way.over);
		Drive drive{way.x, way.z, way.heading};
		const glm::dvec3 from = drive.At().position;
		double gap = 0.0;
		double climbed = 0.0;
		double lean = 0.0;
		std::size_t down = 0;
		std::size_t steps = 0;
		for (; steps < 1800 && glm::distance(from, drive.At().position) < way.length; ++steps)
		{
			drive.Step(0.5f);
			const std::vector<glm::dvec3> contacts = drive.Contacts();
			down += contacts.size();
			for (const glm::dvec3 &contact : contacts)
			{
				const double height = drawn.At(contact.x, contact.z);
				REQUIRE(std::isfinite(height));
				gap = std::max(gap, std::abs(height - contact.y));
			}
			climbed = std::max(climbed, std::abs(drive.At().position.y - from.y));
			lean = std::max(lean, glm::degrees(std::acos(glm::dot(drive.At().orientation * kUp, kUp))));
		}
		const double held = static_cast<double>(down) / static_cast<double>(4 * steps);
		MESSAGE(
		    way.over, ": ", steps, " steps, wheels down ", held * 100.0, "%, climbed ", climbed,
		    " m, leant ", lean, " degrees, a wheel ", gap * 1000.0, " mm from what is drawn at most");
		CHECK(steps < 1800);
		CHECK(held > 0.8);
		CHECK(lean < 40.0);
		CHECK(gap < 0.0211);
	}
}


TEST_CASE("Hills: what is drawn is what is stood on all over them, and the proving ground is level")
{
	const Drawn drawn;
	const Drive drive{0.0, 0.0, 0.0};
	double gap = 0.0;
	double level = 0.0;
	for (double z = -255.65; z < 256.0; z += 1.7)
		for (double x = -255.65; x < 256.0; x += 1.7)
		{
			const auto hit = drive.physics.CastRay(Sample::GroundFrame(), {x, 60.0, z}, -kUp, 120.0);
			REQUIRE(hit);
			// Nor what is built on them, whose own parts come after their heights.
			if (drive.world.Registry().get<Physics::Body>(hit->entity).layer != "ground" ||
			    hit->part != 0)
				continue;
			const double stood = 60.0 - hit->distance;
			const double height = drawn.At(x, z);
			REQUIRE(std::isfinite(height));
			gap = std::max(gap, std::abs(height - stood));
			if (x > -78.0 && x < 110.0 && z > -106.0 && z < 40.0)
				level = std::max(level, std::abs(stood));
		}
	MESSAGE("drawn and stood on are ", gap * 1000.0, " mm apart at most");
	CHECK(gap < 0.0211);
	CHECK(level < 1e-5);
}


TEST_CASE("Hills: a wheel's cast names what the ground under it is of")
{
	struct Place
	{
		double x;
		double z;
		std::string_view surface;
	};
	for (const Place &place :
	     {Place{0.0, 0.0, "earth"}, Place{-10.0, 24.3, "gravel"}, Place{-100.0, 12.5, "gravel"},
	      Place{-130.0, 60.0, "grass"}, Place{-250.0, 0.0, "rock"}, Place{77.3, 100.4, "tarmac"},
	      Place{86.0, 98.0, "gravel"}})
	{
		CAPTURE(place.x);
		CAPTURE(place.z);
		const Drive drive{place.x, place.z, 0.0};
		for (const glm::dvec3 &mount : Sample::kWheelMounts)
		{
			CHECK(drive.Surface(place.x + mount.x, place.z + mount.z) == place.surface);
		}
	}
}


TEST_CASE("Hills: the rover drives the road from end to end, and its wheels are on tarmac")
{
	// Its middle, every 16 m from the proving ground's south edge to its east one
	// (defs/roads/hills/ring.yaml).
	const std::vector<glm::dvec2> way{
	    {84.0, 37.0},   {81.7, 52.8},   {79.3, 68.7},   {76.8, 84.5},   {77.3, 100.4},  {79.3, 116.3},
	    {84.9, 131.2},  {95.4, 143.2},  {109.4, 150.5}, {125.3, 151.8}, {140.1, 146.2}, {153.9, 138.2},
	    {169.4, 134.5}, {185.4, 134.6}, {201.1, 131.8}, {215.1, 124.3}, {226.5, 113.2}, {234.1, 99.2},
	    {237.4, 83.6},  {236.6, 67.6},  {234.1, 51.8},  {228.4, 36.9},  {222.6, 22.0},  {219.1, 6.4},
	    {215.8, -9.3},  {208.8, -23.6}, {199.2, -36.3}, {186.3, -45.8}, {171.3, -51.0}, {155.4, -52.4},
	    {139.5, -54.2}, {123.5, -55.2}};
	const Drawn drawn;
	Drive drive{way[0].x, way[0].y + 3.0, 172.0};

	// The dip is bridged: its own ground is 3 m down there.
	CHECK(*drive.Ground(77.0, 98.0) == doctest::Approx(0.3).epsilon(0.01));

	std::size_t next = 1;
	std::size_t steps = 0;
	std::size_t down = 0;
	std::size_t onTarmac = 0;
	double gap = 0.0;
	double highest = 0.0;
	double fastest = 0.0;
	for (; steps < 6000 && next < way.size(); ++steps)
	{
		const Sim::Transform &at = drive.At();
		const glm::dvec2 to = way[next] - glm::dvec2{at.position.x, at.position.z};
		if (glm::length(to) < 9.0)
		{
			++next;
			continue;
		}
		const glm::dvec3 ahead = at.orientation * glm::dvec3{0.0, 0.0, -1.0};
		const double off =
		    std::atan2((ahead.z * to.x) - (ahead.x * to.y), (ahead.x * to.x) + (ahead.z * to.y));
		const glm::vec3 moving = drive.world.Registry().get<Physics::Velocity>(drive.rover).linear;
		fastest = std::max(fastest, double{glm::length(moving)});
		drive.Step(
		    glm::length(moving) < 10.0f ? 0.8f : 0.0f,
		    static_cast<float>(std::clamp(2.0 * off, -1.0, 1.0)));
		for (const glm::dvec3 &contact : drive.Contacts())
		{
			++down;
			onTarmac += drive.Surface(contact.x, contact.z) == "tarmac" ? 1 : 0;
			gap = std::max(gap, std::abs(drawn.At(contact.x, contact.z) - contact.y));
		}
		highest = std::max(highest, drive.At().position.y);
	}
	MESSAGE(
	    steps, " steps, wheels down ", 25.0 * static_cast<double>(down) / static_cast<double>(steps),
	    "%, on tarmac ", 100.0 * static_cast<double>(onTarmac) / static_cast<double>(down),
	    "% of that, up to ", highest, " m and ", fastest, " m/s, a wheel ", gap * 1000.0,
	    " mm from what is drawn at most");
	CHECK(next == way.size());
	CHECK(static_cast<double>(down) > 0.95 * 4.0 * static_cast<double>(steps));
	CHECK(static_cast<double>(onTarmac) > 0.99 * static_cast<double>(down));
	CHECK(highest > 7.0);
	CHECK(gap < 0.0211);
}


TEST_CASE(
    "Hills: the rover turns off the road onto another, over the dip on a bridge, and drives it out")
{
	// From the first road south to where the second leaves it, and along that to its end
	// (defs/roads/hills/bridge.yaml).
	const std::vector<glm::dvec2> way{{80.6, 60.0}, {79.3, 68.7}, {77.6, 82.0}, {76.0, 92.0},
	                                  {68.0, 97.8}, {58.0, 96.9}, {47.0, 95.0}, {34.0, 91.8},
	                                  {22.0, 87.0}, {14.5, 77.5}, {10.0, 64.0}, {10.0, 48.0},
	                                  {10.0, 37.0}};
	constexpr std::size_t kFirstOnBridge = 4;
	constexpr std::size_t kLastOnBridge = 8;
	Drive drive{way[0].x, way[0].y - 6.0, 170.0};

	// The dip is as deep under it as it was, with room to drive through.
	const std::optional<Physics::CastHit> under =
	    drive.physics.CastRay(Sample::GroundFrame(), {47.0, -1.0, 95.0}, -kUp, 20.0);
	REQUIRE(under);
	CHECK(under->distance > 6.0);
	CHECK(under->part == 0);
	CHECK(*drive.Ground(47.0, 95.0) == doctest::Approx(1.23).epsilon(0.01));
	CHECK(drive.Surface(47.0, 95.0) == "tarmac");

	// Its parapet, and the barrier beyond it, are met from the road.
	for (const auto &[from, towards] :
	     {std::pair{glm::dvec3{47.0, 1.8, 95.0}, glm::dvec3{0.21, 0.0, -0.98}},
	      std::pair{glm::dvec3{16.5, 0.7, 81.0}, glm::dvec3{-0.75, 0.0, 0.66}}})
	{
		const auto side = drive.physics.CastRay(
		    Sample::GroundFrame(), from, glm::normalize(towards), 8.0, {.ignore = drive.rover});
		REQUIRE(side);
		CHECK(side->distance > 4.0);
		CHECK(side->distance < 5.5);
	}

	std::size_t next = 1;
	std::size_t steps = 0;
	std::size_t down = 0;
	std::size_t onTarmac = 0;
	double lowestOver = std::numeric_limits<double>::infinity();
	for (; steps < 6000 && next < way.size(); ++steps)
	{
		const Sim::Transform &at = drive.At();
		const glm::dvec2 to = way[next] - glm::dvec2{at.position.x, at.position.z};
		if (glm::length(to) < 4.0)
		{
			++next;
			continue;
		}
		const glm::dvec3 ahead = at.orientation * glm::dvec3{0.0, 0.0, -1.0};
		const double off =
		    std::atan2((ahead.z * to.x) - (ahead.x * to.y), (ahead.x * to.x) + (ahead.z * to.y));
		const glm::vec3 moving = drive.world.Registry().get<Physics::Velocity>(drive.rover).linear;
		drive.Step(
		    glm::length(moving) < 6.0f ? 0.6f : 0.0f,
		    static_cast<float>(std::clamp(2.0 * off, -1.0, 1.0)));
		for (const glm::dvec3 &contact : drive.Contacts())
		{
			++down;
			onTarmac += drive.Surface(contact.x, contact.z) == "tarmac" ? 1 : 0;
			if (next > kFirstOnBridge && next <= kLastOnBridge)
				lowestOver = std::min(lowestOver, contact.y);
		}
	}
	MESSAGE(
	    steps, " steps, wheels down ", 25.0 * static_cast<double>(down) / static_cast<double>(steps),
	    "%, on tarmac ", 100.0 * static_cast<double>(onTarmac) / static_cast<double>(down),
	    "% of that, never under ", lowestOver, " m on the bridge");
	CHECK(next == way.size());
	CHECK(static_cast<double>(down) > 0.95 * 4.0 * static_cast<double>(steps));
	CHECK(static_cast<double>(onTarmac) > 0.98 * static_cast<double>(down));
	CHECK(lowestOver > 0.25);
}


TEST_CASE(
    "Hills: the rover drives into the cave through the hole in the hillside, turns round and drives "
    "out")
{
	// In by its mouth and round its bend, about its chamber, and back (scripts/make-landforms.py).
	const std::vector<glm::dvec2> way{{-165.0, 25.0}, {-152.0, 24.7}, {-146.0, 22.3}, {-140.0, 16.5},
	                                  {-134.4, 11.4}, {-136.0, 6.4},  {-140.6, 7.4},  {-141.2, 12.6},
	                                  {-142.4, 18.2}, {-146.6, 22.6}, {-153.0, 24.7}, {-166.0, 25.0},
	                                  {-184.0, 25.0}};
	constexpr std::size_t kInside = 2;
	constexpr std::size_t kOutside = 11;
	Drive drive{-184.0, 25.0, -90.0};
	const Drawn drawn;
	CHECK(std::isnan(drawn.At(-160.0, 25.0)));

	std::size_t next = 0;
	std::size_t steps = 0;
	std::size_t down = 0;
	std::size_t onRock = 0;
	std::size_t inside = 0;
	std::size_t covered = 0;
	double highest = -1.0;
	for (; steps < 6000 && next < way.size(); ++steps)
	{
		const Sim::Transform &at = drive.At();
		if (glm::distance(way[next], glm::dvec2{at.position.x, at.position.z}) < 2.0)
		{
			++next;
			continue;
		}
		drive.StepTowards(way[next], 3.0f);
		const std::vector<glm::dvec3> contacts = drive.Contacts();
		down += contacts.size();
		if (next < kInside || next >= kOutside)
			continue;
		++inside;
		for (const glm::dvec3 &contact : contacts)
			highest = std::max(highest, contact.y);
		onRock += drive.Surface(at.position.x, at.position.z, at.position.y) == "rock" ? 1 : 0;
		const auto roof = drive.physics.CastRay(
		    Sample::GroundFrame(), at.position, kUp, 20.0, {.ignore = drive.rover});
		covered += roof && roof->distance > 1.5 ? 1 : 0;
	}
	MESSAGE(
	    steps, " steps, ", inside, " of them inside, wheels down ",
	    25.0 * static_cast<double>(down) / static_cast<double>(steps), "%, up to ", highest,
	    " m there");
	CHECK(next == way.size());
	CHECK(static_cast<double>(down) > 0.95 * 4.0 * static_cast<double>(steps));
	CHECK(covered == inside);
	CHECK(onRock == inside);

	// On its floor, under the hill that stands 8 m and more over it.
	CHECK(highest < 0.7);
	CHECK(drive.Surface(-141.0, 17.0) != "rock");
	CHECK(*drive.Ground(-141.0, 17.0) > 8.0);

	// The same in every build, as below.
	CHECK(drive.world.StateHash() == 0xd7ef5bf5c82320c1ull);
}


TEST_CASE("Hills: the rover drives through the hill by the road's tunnel, under ground as it was")
{
	// Along defs/roads/hills/tunnel.yaml, whose tunnel is from z -14 to 38.
	const std::vector<glm::dvec2> way{{-106.0, -42.0}, {-109.4, -26.0}, {-110.2, -12.0}, {-112.2, 0.0},
	                                  {-114.0, 12.0},  {-112.2, 25.0},  {-110.2, 36.0},  {-109.0, 50.0},
	                                  {-105.0, 62.0},  {-101.5, 71.0}};
	Drive drive{-104.4, -50.0, 172.0};
	std::size_t next = 0;
	std::size_t steps = 0;
	std::size_t down = 0;
	std::size_t onTarmac = 0;
	std::size_t inside = 0;
	std::size_t covered = 0;
	for (; steps < 6000 && next < way.size(); ++steps)
	{
		const Sim::Transform &at = drive.At();
		if (glm::distance(way[next], glm::dvec2{at.position.x, at.position.z}) < 3.0)
		{
			++next;
			continue;
		}
		drive.StepTowards(way[next], 6.0f);
		for (const glm::dvec3 &contact : drive.Contacts())
		{
			++down;
			onTarmac += drive.Surface(contact.x, contact.z, contact.y + 0.5) == "tarmac" ? 1 : 0;
		}
		if (at.position.z < -13.0 || at.position.z > 37.0)
			continue;
		++inside;
		const auto roof = drive.physics.CastRay(
		    Sample::GroundFrame(), at.position, kUp, 20.0, {.ignore = drive.rover});
		covered += roof && roof->distance > 2.5 && roof->distance < 5.0 ? 1 : 0;
	}
	MESSAGE(
	    steps, " steps, ", inside, " of them inside, wheels down ",
	    25.0 * static_cast<double>(down) / static_cast<double>(steps), "%, on tarmac ",
	    100.0 * static_cast<double>(onTarmac) / static_cast<double>(down), "% of that");
	CHECK(next == way.size());
	CHECK(static_cast<double>(down) > 0.95 * 4.0 * static_cast<double>(steps));
	CHECK(static_cast<double>(onTarmac) > 0.98 * static_cast<double>(down));
	CHECK(inside > 300);
	CHECK(covered == inside);

	// The hill over it, which is driven over too.
	CHECK(*drive.Ground(-114.0, 12.0) > 6.5);

	// The same in every build, as below.
	CHECK(drive.world.StateHash() == 0xce8af11fd40ea683ull);
}


TEST_CASE("Hills: the rover drives along under the cliff that hangs over their foot")
{
	// Between its foot and its lip (scripts/make-landforms.py).
	constexpr double kUnder = -219.0;
	Drive drive{-50.0, kUnder, 90.0};
	std::size_t steps = 0;
	std::size_t down = 0;
	std::size_t covered = 0;
	for (; steps < 3000 && drive.At().position.x > -94.0; ++steps)
	{
		const Sim::Transform &at = drive.At();
		const glm::dvec3 ahead = at.orientation * glm::dvec3{0.0, 0.0, -1.0};
		const double off = ahead.z + (0.1 * (at.position.z - kUnder));
		const glm::vec3 moving = drive.world.Registry().get<Physics::Velocity>(drive.rover).linear;
		drive.Step(
		    glm::length(moving) < 4.0f ? 0.6f : 0.0f,
		    static_cast<float>(std::clamp(-2.0 * off, -1.0, 1.0)));
		down += drive.Contacts().size();
		const auto roof = drive.physics.CastRay(
		    Sample::GroundFrame(), at.position, kUp, 20.0, {.ignore = drive.rover});
		covered += roof && roof->distance > 1.5 ? 1 : 0;
	}
	MESSAGE(
	    steps, " steps, ", covered, " of them under it, wheels down ",
	    25.0 * static_cast<double>(down) / static_cast<double>(steps), "%");
	CHECK(drive.At().position.x <= -94.0);
	CHECK(std::abs(drive.At().position.z - kUnder) < 1.5);
	CHECK(static_cast<double>(down) > 0.95 * 4.0 * static_cast<double>(steps));
	CHECK(covered > steps / 3);

	// The same in every build, as below.
	CHECK(drive.world.StateHash() == 0x005be83b6b0cb3c7ull);
}


TEST_CASE("Hills: a wood of some thousand trees stands on the ground, with room between any two")
{
	Vfs::FileSystem files;
	files.AddMount({"base", JETTISON_GROUND_COOKED, false});
	Sim::DefinitionRegistry definitions{files};
	const std::vector<Sample::WoodTree> trees =
	    Sample::Wood(files, Sample::ReadHillsIndex(definitions));
	CHECK(trees.size() > 1000);
	const Drawn drawn;
	double nearest = std::numeric_limits<double>::max();
	for (std::size_t tree = 0; tree < trees.size(); ++tree)
	{
		const glm::dvec3 &foot = trees[tree].foot;
		CAPTURE(foot.x);
		CAPTURE(foot.z);
		CHECK(std::abs(foot.y - drawn.At(foot.x, foot.z)) < 0.05);
		for (std::size_t other = 0; other < tree; ++other)
			nearest = std::min(nearest, glm::distance(foot, trees[other].foot));
	}
	CHECK(nearest >= 3.0);
}


TEST_CASE(
    "Hills: the rover is stopped by a tree's trunk while the wood stands, and by none when it is gone")
{
	Vfs::FileSystem files;
	files.AddMount({"base", JETTISON_GROUND_COOKED, false});
	Sim::DefinitionRegistry definitions{files};
	const std::vector<Sample::WoodTree> trees =
	    Sample::Wood(files, Sample::ReadHillsIndex(definitions));

	// The one furthest east, with nothing before it to its east, driven at from there.
	const glm::dvec3 foot =
	    std::ranges::max_element(trees, {}, [](const Sample::WoodTree &tree) { return tree.foot.x; })
	        ->foot;
	const auto stopsAt = [&](bool stands, bool taken, bool loaded = false)
	{
		constexpr double kFrom = 10.0;
		Drive drive{foot.x + kFrom, foot.z, 90.0};
		if (stands)
			drive.world.Commands().Push(Sample::GrowWood{true});
		if (taken)
			drive.world.Commands().Push(Sample::GrowWood{false});
		for (int step = 0; step < 240; ++step)
		{
			drive.Step(0.4f);
			if (loaded && step == 0)
				drive.world.Load(drive.world.Save());
		}
		return drive.At().position.x - foot.x;
	};
	CHECK(stopsAt(true, false) > 0.5);
	CHECK(stopsAt(true, false, true) == stopsAt(true, false));
	CHECK(stopsAt(false, false) < -5.0);
	CHECK(stopsAt(true, true) < -5.0);
}


TEST_CASE(
    "Hills: the corner farthest from the player is let go, what stands there waits, and a save too")
{
	const auto held = [](const Drive &drive)
	{
		int count = 0;
		for (const auto [entity, piece] : drive.world.Registry().view<const Physics::Piece>().each())
			count += piece.held ? 1 : 0;
		return count;
	};
	const auto put = [](Drive &drive, entt::entity entity, double x, double z, double over)
	{
		const auto ground = drive.Ground(x, z);
		REQUIRE(ground);
		drive.world.Registry().get<Sim::Transform>(entity).position = {x, *ground + over, z};
	};
	const auto run = [](Drive &drive, int steps)
	{
		for (int step = 0; step < steps; ++step)
			drive.Step(0.0f);
	};
	Drive drive{0.0, 0.0, 0.0};
	const entt::entity truck = Sample::FindShaped(drive.world.Registry(), "truck");
	put(drive, truck, -20.0, -20.0, 1.3);
	run(drive, 240);
	CHECK(held(drive) == 4);
	const auto &registry = drive.world.Registry();
	const Sim::Transform stood = registry.get<Sim::Transform>(truck);

	// Some 330 m off, past where it is let go, which is 320.
	put(drive, drive.rover, 234.0, 234.0, 0.7);
	run(drive, 60);
	CHECK(held(drive) == 3);
	CHECK(registry.all_of<Physics::Stopped>(truck));
	CHECK(glm::distance(registry.get<Sim::Transform>(truck).position, stood.position) < 0.001);

	// Back over the edge of what is held, in the world that left it and in one loaded there.
	Drive loaded{0.0, 0.0, 0.0};
	loaded.world.Load(drive.world.Save());
	CHECK(held(loaded) == 3);
	for (Drive *each : {&drive, &loaded})
		put(*each, each->rover, 60.0, 60.0, 0.7);
	for (int step = 0; step < 120; ++step)
	{
		drive.Step(0.4f);
		loaded.Step(0.4f);
		REQUIRE(loaded.At().position == drive.At().position);
		REQUIRE(
		    loaded.world.Registry().get<Sim::Transform>(truck).position ==
		    registry.get<Sim::Transform>(truck).position);
	}
	CHECK(held(drive) == 4);
	CHECK(held(loaded) == 4);
	CHECK_FALSE(registry.all_of<Physics::Stopped>(truck));
	CHECK(glm::distance(registry.get<Sim::Transform>(truck).position, stood.position) < 0.01);
}


TEST_CASE("Hills: a world saved on them goes on to the same bits, and as every build has it")
{
	Drive unbroken{-62.0, 128.0, -90.0};
	Drive loaded{0.0, 0.0, 0.0};
	for (int step = 0; step < 600; ++step)
	{
		CAPTURE(step);
		if (step % 97 == 0)
			loaded.world.Load(unbroken.world.Save());
		unbroken.Step(0.6f);
		loaded.Step(0.6f);
		REQUIRE(loaded.At().position == unbroken.At().position);
		REQUIRE(loaded.At().orientation == unbroken.At().orientation);
	}

	// The same in every build: a change of it is a change of the hills, of the rover's wheels, of what
	// a world saves, or of Jolt.
	CHECK(unbroken.world.StateHash() == 0x05bf7f349401a4cdull);
}


TEST_CASE("Hills: the cliff and the wood's edge answer whoever stands before them")
{
	// The strongest answer from nearer than the valley's far side.
	const auto answer = [](const Drive &drive)
	{
		const glm::dvec3 ear = drive.At().position + 1.7 * kUp;
		const Audio::EchoRay ray = [&](const glm::dvec3 &from, const glm::dvec3 &way,
		                               double metres) -> std::optional<Audio::EchoHit>
		{
			const auto hit = drive.physics.CastRay(
			    Sample::GroundFrame(), from, way, metres, {.ignore = drive.rover});
			if (!hit)
				return std::nullopt;
			return Audio::EchoHit{hit->distance, glm::dvec3{hit->normal}};
		};
		constexpr double kNear = 50.0;
		Audio::Echoes echoes;
		Audio::EchoFace strongest;
		for (int look = 0; look < 160; ++look)
			strongest = std::ranges::max(
			    echoes.Look(ear, ray), {}, [&](const Audio::EchoFace &face)
			    { return glm::distance(face.point, ear) < kNear ? face.strength : 0.0f; });
		strongest.point -= ear;
		if (glm::length(strongest.point) > kNear)
			strongest.strength = 0.0f;
		return strongest;
	};
	const Audio::EchoFace cliff = answer(Drive{-72.0, -184.0, 0.0});
	CHECK(cliff.strength > 0.4f);
	CHECK(cliff.point.z < -30.0);
	CHECK(std::abs(cliff.point.x) < 10.0);

	Drive edge{-45.0, -100.0, 0.0};
	CHECK(answer(edge).strength == 0.0f);
	edge.world.Commands().Push(Sample::GrowWood{true});
	edge.world.Step();
	const Audio::EchoFace wood = answer(edge);
	CHECK(wood.strength > 0.3f);
	CHECK(wood.point.x < -15.0);
}
