#include <jettison/physics/SnapshotPicker.h>

#include <jettison/physics/Components.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/Snapshot.h>

#include <Jolt/Jolt.h>
// Jolt.h has to come first.
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Renderer/DebugRendererSimple.h>

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <map>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include "Convert.h"
#include "FrameWorld.h"
#include "JoltRuntime.h"
#include "Shapes.h"

namespace Jettison::Physics
{
namespace
{
// Jolt's drawing of a shape, each line handed on as a segment of the body being drawn. Jolt's
// colours and text are dropped: the caller colours a body as it chooses.
class LineRenderer final : public JPH::DebugRendererSimple
{
  public:
	void Begin(entt::entity entity, const Body &body, const BodyLine &line)
	{
		m_entity = entity;
		m_pBody = &body;
		m_pLine = &line;
	}


	void DrawLine(JPH::RVec3Arg from, JPH::RVec3Arg to, JPH::ColorArg /*color*/) override
	{
		(*m_pLine)(m_entity, *m_pBody, Detail::ToGlm(from), Detail::ToGlm(to));
	}


	void DrawText3D(
	    JPH::RVec3Arg /*position*/, const std::string_view & /*text*/, JPH::ColorArg /*color*/,
	    float /*height*/) override
	{
	}

  private:
	entt::entity m_entity{entt::null};
	const Body *m_pBody{nullptr};
	const BodyLine *m_pLine{nullptr};
};
} // namespace


struct SnapshotPicker::Impl
{
	struct Shape
	{
		JPH::RefConst<JPH::Shape> built;

		// What each part's surfaces are, by CastHit's part and surface: a height field's own, or the
		// one its part or its compound is of; one part for a shape of none.
		std::vector<std::vector<std::string>> surfaces;
	};

	const PhysicsWorld *pWorld{nullptr};

	// The picker's own, for one with no world.
	LayerDefinitions layers;

	// Built here from a definition given here, or the world's own; mutable, as a cache.
	mutable std::map<std::string, Shape, std::less<>> shapes;

	// Made by the first draw, since Jolt builds its round shapes' geometry as it is made.
	mutable std::unique_ptr<LineRenderer> pRenderer;


	static Shape Describe(JPH::RefConst<JPH::Shape> built, const ShapeDefinition &shape)
	{
		const std::size_t parts = shape.kind == ShapeKind::Compound ? shape.parts.size() : 1;
		std::vector<std::vector<std::string>> surfaces(parts);
		for (std::uint32_t part = 0; part < parts; ++part)
		{
			const ShapeDefinition &met = shape.kind == ShapeKind::Compound ? shape.parts[part] : shape;
			const std::size_t fields = met.heightField ? met.heightField->surfaces.size() : 0;
			for (std::uint32_t surface = 0; surface < std::max<std::size_t>(fields, 1); ++surface)
				surfaces[part].emplace_back(Physics::SurfaceOf(shape, part, surface));
		}
		return {std::move(built), std::move(surfaces)};
	}


	const Shape *Find(std::string_view name) const
	{
		// A piece comes and goes as the world steps, so its shape is asked for each time.
		const auto found = shapes.find(name);
		if (found != shapes.end() && !(pWorld && pWorld->IsPiece(name)))
			return &found->second;
		const std::shared_ptr<const Detail::ShapeEntry> pEntry = pWorld ? pWorld->Built(name) : nullptr;
		if (pEntry == nullptr)
		{
			if (found != shapes.end())
				shapes.erase(found);
			return nullptr;
		}
		if (found != shapes.end() && found->second.built == pEntry->shape)
			return &found->second;
		return &shapes.insert_or_assign(std::string{name}, Describe(pEntry->shape, pEntry->definition))
		            .first->second;
	}


	// The shape as Jolt has it, or null.
	const JPH::Shape *Built(std::string_view name) const
	{
		const Shape *pShape = Find(name);
		return pShape != nullptr ? pShape->built.GetPtr() : nullptr;
	}


	const LayerDefinitions &Layers() const
	{
		return pWorld ? pWorld->Layers() : layers;
	}
};


SnapshotPicker::SnapshotPicker() : m_pImpl{std::make_unique<Impl>()}
{
	Detail::EnsureJolt();
}


SnapshotPicker::SnapshotPicker(const PhysicsWorld &shapes) : SnapshotPicker()
{
	m_pImpl->pWorld = &shapes;
}


SnapshotPicker::~SnapshotPicker() = default;


void SnapshotPicker::DefineShape(std::string name, const ShapeDefinition &shape)
{
	Detail::CheckNewShape(name, m_pImpl->shapes.contains(name));
	Impl::Shape built = Impl::Describe(Detail::BuildShape(name, shape), shape);
	m_pImpl->shapes.emplace(std::move(name), std::move(built));
}


void SnapshotPicker::DefineShapes(const Sim::DefinitionRegistry &definitions)
{
	for (const std::string &name : definitions.Names<ShapeDefinition>())
		DefineShape(name, *definitions.Find<ShapeDefinition>(name));
}


void SnapshotPicker::DefineLayers(const LayerDefinitions &layers)
{
	if (m_pImpl->pWorld != nullptr)
		throw std::logic_error{"Physics: a picker with a physics world has the world's layers"};
	if (!m_pImpl->layers.empty())
		throw std::logic_error{"Physics: the picker's layers are already defined"};
	Detail::CheckLayers(layers);
	m_pImpl->layers = layers;
}


void SnapshotPicker::DefineLayers(const Sim::DefinitionRegistry &definitions)
{
	DefineLayers(Detail::LayersIn(definitions));
}


std::optional<CastHit> SnapshotPicker::CastRay(
    const Sim::Snapshot &previous, const Sim::Snapshot &current, double alpha, std::uint64_t frame,
    const glm::dvec3 &origin, const glm::dvec3 &direction, double maxDistance,
    const PickOptions &options) const
{
	const double length = glm::length(direction);
	if (!std::isfinite(length) || length <= 0.0 || !std::isfinite(maxDistance) || maxDistance <= 0.0)
		return std::nullopt;
	const glm::dvec3 along = direction / length;
	const LayerDefinitions &layers = m_pImpl->Layers();
	if (options.layer && !layers.contains(*options.layer))
		throw std::invalid_argument{
		    std::format("Physics: a pick as layer '{}', which is not defined", *options.layer)};

	std::optional<CastHit> nearest;
	for (const auto &[entity, body] : current.Components<Body>())
	{
		if (entity == options.ignore || (body.sensor && !options.sensors) ||
		    (body.kind == BodyKind::Static && !options.statics) ||
		    !LayersMeet(layers, options.layer, body.layer))
			continue;
		const Sim::TransformSample *pSample = current.FindSample(entity);
		if (pSample == nullptr || pSample->frame != frame)
			continue;
		const JPH::Shape *pShape = m_pImpl->Built(body.shape);
		const std::optional<Sim::Transform> place = Sim::Interpolate(previous, current, entity, alpha);
		if (pShape == nullptr || !place)
			continue;

		const glm::dquat inverse = glm::inverse(place->orientation);
		const std::optional<Detail::ShapeHit> hit = Detail::CastRayOnShape(
		    *pShape, inverse * (origin - place->position), inverse * along, maxDistance);

		// The bodies come in entity order, so a tie is the lower entity's.
		if (!hit || (nearest && nearest->distance <= hit->distance + Detail::kLevelDistance))
			continue;
		const glm::vec3 normal = glm::vec3{place->orientation * glm::dvec3{hit->normal}};
		nearest =
		    CastHit{entity,    hit->distance, origin + along * hit->distance, glm::normalize(normal),
		            hit->part, hit->surface};
	}
	return nearest;
}


std::string_view SnapshotPicker::SurfaceOf(
    const Body &body, std::uint32_t part, std::uint32_t surface) const
{
	const Impl::Shape *pShape = m_pImpl->Find(body.shape);
	if (pShape == nullptr || part >= pShape->surfaces.size() ||
	    surface >= pShape->surfaces[part].size())
		return {};
	return pShape->surfaces[part][surface];
}


void SnapshotPicker::DrawBodies(
    const Sim::Snapshot &previous, const Sim::Snapshot &current, double alpha, std::uint64_t frame,
    const glm::dvec3 &camera, const BodyLine &line) const
{
	if (!m_pImpl->pRenderer)
		m_pImpl->pRenderer = std::make_unique<LineRenderer>();
	LineRenderer &renderer = *m_pImpl->pRenderer;
	renderer.SetCameraPos(Detail::ToJolt(camera));
	for (const auto &[entity, body] : current.Components<Body>())
	{
		const Sim::TransformSample *pSample = current.FindSample(entity);
		if (pSample == nullptr || pSample->frame != frame)
			continue;
		const JPH::Shape *pShape = m_pImpl->Built(body.shape);
		const std::optional<Sim::Transform> place = Sim::Interpolate(previous, current, entity, alpha);
		if (pShape == nullptr || !place)
			continue;

		// Jolt draws a shape from its centre of mass, as it casts against one.
		const JPH::Quat rotation = Detail::ToJolt(place->orientation);
		const JPH::RMat44 centre = JPH::RMat44::sRotationTranslation(
		    rotation, Detail::ToJolt(place->position) + rotation * pShape->GetCenterOfMass());
		renderer.Begin(entity, body, line);
		pShape->Draw(&renderer, centre, JPH::Vec3::sOne(), JPH::Color::sWhite, false, true);
	}
}
} // namespace Jettison::Physics
