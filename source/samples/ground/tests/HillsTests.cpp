#include "Ground.h"
#include "Rover.h"
#include "Wheels.h"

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
#include <string>
#include <vector>

#include <jettison/core/File.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/geometry/Terrain.h>
#include <jettison/host/Session.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/sample/GroundGame.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/vfs/FileSystem.h>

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


	void Step(float ahead)
	{
		Physics::FlightControls controls;
		controls.linear.z = -ahead;
		world.Commands().Push(
		    Physics::SetFlightControls{{Sim::ControllerKind::Player, 0}, rover, controls});
		world.Step();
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


	// Where each wheel that is on the ground meets it.
	std::vector<glm::dvec3> Contacts() const
	{
		const Sim::Transform &at = At();
		std::vector<Sample::Wheel> wheels;
		for (const glm::dvec3 &mount : Sample::kWheelMounts)
			wheels.push_back({mount, at.orientation * glm::dvec3{0.0, 0.0, -1.0}});
		const Sample::Motion still{1.0, glm::dvec3{1.0}, at.orientation, {}, {}};
		std::vector<glm::dvec3> places;
		for (const Sample::Contact &contact : Sample::MeetGround(
		         physics, Sample::GroundFrame(), rover, at.position, at.orientation, wheels, 1.0, still,
		         kStep))
			places.push_back(at.position + contact.arm);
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
			if (drive.world.Registry().get<Physics::Body>(hit->entity).layer != "ground")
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
	      Place{-130.0, 60.0, "grass"}, Place{-250.0, 0.0, "rock"}})
	{
		CAPTURE(place.x);
		CAPTURE(place.z);
		const Drive drive{place.x, place.z, 0.0};
		for (const glm::dvec3 &mount : Sample::kWheelMounts)
		{
			const auto hit = drive.physics.CastRay(
			    Sample::GroundFrame(), {place.x + mount.x, 60.0, place.z + mount.z}, -kUp, 120.0,
			    {.ignore = drive.rover});
			REQUIRE(hit);
			const auto &body = drive.world.Registry().get<Physics::Body>(hit->entity);
			const Physics::ShapeDefinition *pShape = drive.physics.FindShapeDefinition(body.shape);
			REQUIRE(pShape != nullptr);
			CHECK(Physics::SurfaceOf(*pShape, hit->part, hit->surface) == place.surface);
		}
	}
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
	CHECK(unbroken.world.StateHash() == 0x4f5707ea8ad6b2e8ull);
}
