#include "Shapes.h"

#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/PhysicsMaterial.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <limits>
#include <stdexcept>
#include <string>

#include "BuiltShapes.h"
#include "Convert.h"
#include "JoltRuntime.h"

#include <jettison/math/Vector.h>

namespace Jettison::Physics
{
namespace
{
// How many triangles Jolt is asked for at once, no fewer than it takes.
constexpr std::size_t kTrianglesAtOnce = 256;
static_assert(kTrianglesAtOnce >= JPH::Shape::cGetTrianglesMinTrianglesRequested);
} // namespace


float HeightOf(const HeightField &field, std::uint16_t height)
{
	const double lowest = field.lowest;
	const double share = static_cast<double>(height) / std::numeric_limits<std::uint16_t>::max();
	return static_cast<float>(lowest + (double{field.highest} - lowest) * share);
}


std::string_view SurfaceOf(const ShapeDefinition &shape, std::uint32_t part, std::uint32_t surface)
{
	const bool compound = shape.kind == ShapeKind::Compound;
	if (part >= (compound ? shape.parts.size() : 1))
		return {};
	const ShapeDefinition &met = compound ? shape.parts[part] : shape;
	if (met.kind == ShapeKind::HeightField && met.heightField &&
	    surface < met.heightField->surfaces.size())
		return met.heightField->surfaces[surface];
	const std::optional<std::string> &whole = met.surface ? met.surface : shape.surface;
	return whole ? std::string_view{*whole} : std::string_view{};
}


std::vector<SurfaceTriangle> SurfaceTriangles(std::string_view name, const ShapeDefinition &shape)
{
	Detail::EnsureJolt();
	std::vector<SurfaceTriangle> triangles;

	// Refused as a body of it would be.
	const JPH::RefConst<JPH::Shape> pShape = Detail::BuildShape(name, shape);
	if (shape.kind == ShapeKind::Compound)
	{
		const JPH::Quat turn = Detail::ToJolt(glm::normalize(glm::dquat{shape.turn}));
		std::uint32_t solids = 0;
		for (const ShapeDefinition &part : shape.parts)
		{
			std::vector<SurfaceTriangle> its = SurfaceTriangles(name, part);
			for (SurfaceTriangle &triangle : its)
			{
				for (glm::vec3 &corner : triangle.corners)
					corner = Detail::ToGlmFloat(
					    (turn * Detail::ToJolt(corner)) + Detail::ToJolt(shape.offset));
				if (triangle.surface.empty() && shape.surface)
					triangle.surface = *shape.surface;
				if (triangle.solid != 0)
					triangle.solid += solids;
				triangles.push_back(triangle);
			}
			for (const SurfaceTriangle &triangle : its)
				solids = std::max(solids, triangle.solid);
		}
		return triangles;
	}

	// Jolt gives the triangles of the shape within one that places it, and not of that itself.
	const JPH::Shape *pInner = pShape;
	JPH::Quat turn = JPH::Quat::sIdentity();
	if (pInner->GetSubType() == JPH::EShapeSubType::RotatedTranslated)
	{
		const auto *pPlaced = JPH::StaticCast<JPH::RotatedTranslatedShape>(pInner);
		turn = pPlaced->GetRotation();
		pInner = pPlaced->GetInnerShape();
	}
	const JPH::PhysicsMaterialList *pMaterials =
	    pInner->GetSubType() == JPH::EShapeSubType::HeightField
	        ? &JPH::StaticCast<JPH::HeightFieldShape>(pInner)->GetMaterialList()
	        : nullptr;
	const bool hollow = shape.kind == ShapeKind::Mesh || shape.kind == ShapeKind::HeightField;
	JPH::Shape::GetTrianglesContext context;
	pInner->GetTrianglesStart(
	    context, JPH::AABox::sBiggest(), pShape->GetCenterOfMass(), turn, JPH::Vec3::sReplicate(1.0f));
	std::array<JPH::Float3, 3 * kTrianglesAtOnce> corners;
	std::array<const JPH::PhysicsMaterial *, kTrianglesAtOnce> materials{};
	while (const int count = pInner->GetTrianglesNext(
	           context, static_cast<int>(kTrianglesAtOnce), corners.data(), materials.data()))
		for (std::size_t index = 0; index < static_cast<std::size_t>(count); ++index)
		{
			SurfaceTriangle &triangle = triangles.emplace_back();
			triangle.solid = hollow ? 0 : 1;
			for (std::size_t corner = 0; corner < 3; ++corner)
				triangle.corners[corner] = Detail::ToGlmFloat(JPH::Vec3{corners[(index * 3) + corner]});
			std::uint32_t surface = 0;
			if (pMaterials != nullptr)
			{
				const auto found = std::ranges::find_if(
				    *pMaterials, [&](const JPH::PhysicsMaterialRefC &material)
				    { return material == materials[index]; });
				if (found != pMaterials->end())
					surface = static_cast<std::uint32_t>(found - pMaterials->begin());
			}
			triangle.surface = SurfaceOf(shape, 0, surface);
		}
	return triangles;
}


std::vector<std::optional<float>> SampleHeights(std::string_view name, const ShapeDefinition &ground)
{
	Detail::EnsureJolt();
	const JPH::RefConst<JPH::Shape> pShape = Detail::BuildCentred(name, ground);
	if (pShape->GetSubType() != JPH::EShapeSubType::HeightField)
		throw std::invalid_argument{std::format("Physics: shape '{}' is not a height field", name)};
	const auto *pField = JPH::StaticCast<JPH::HeightFieldShape>(pShape);
	const std::uint32_t samples = ground.heightField.value().samples;
	std::vector<std::optional<float>> heights;
	heights.reserve(std::size_t{samples} * samples);

	// Past the ring round them.
	for (std::uint32_t row = 1; row <= samples; ++row)
		for (std::uint32_t column = 1; column <= samples; ++column)
			heights.push_back(
			    pField->IsNoCollision(column, row)
			        ? std::nullopt
			        : std::optional{pField->GetPosition(column, row).GetY()});
	return heights;
}
} // namespace Jettison::Physics

namespace Jettison::Physics::Detail
{
namespace
{
// How much wider than its bounds the sphere a ray is cast within is (SpanNear), so that a cast from its
// edge, rounded to floats, starts outside the shape.
constexpr double kSpanMargin = 1.01;

// How far a height field's surface may be from its samples, in metres, which gives how many bits Jolt
// keeps of each: a millimetre, the step of 16 bits over hills 65 m high. Jolt's own default, 8 bits,
// is off by 4 mm where a square rises a metre, and not alike either side of a join.
constexpr float kHeightError = 0.001f;

// The fewest samples along a side: a square's.
constexpr std::uint32_t kFewestHeightSamples = 2;

// The edges between its triangles that push a body their own way rather than their triangles', by the
// cosine of the angle they turn: none, however sharp the ridge, since only such an angle takes in the
// edges round its samples (see the ring below).
constexpr float kPushingEdgeCosine = 0.0f;


[[noreturn]] void Refuse(std::string_view name, std::string_view problem)
{
	throw std::invalid_argument{std::format("Physics: shape '{}' {}", name, problem)};
}


void RequireSize(std::string_view name, std::string_view what, float value)
{
	if (!std::isfinite(value) || value <= 0.0f || value > kMaxCoordinate)
		Refuse(name, std::format("has a {} of {}, which is not a size", what, value));
}


void RequirePoint(std::string_view name, const glm::vec3 &point)
{
	if (!Math::IsFinite(point))
		Refuse(name, "has a point that is not finite");
	if (std::max({std::abs(point.x), std::abs(point.y), std::abs(point.z)}) > kMaxCoordinate)
		Refuse(name, std::format("has a point farther than {} m from its centre", kMaxCoordinate));
}


void RequireMeasures(std::string_view name, const HeightField &field)
{
	RequireSize(name, "spacing", field.spacing);
	RequireSize(name, "side", field.spacing * static_cast<float>(field.samples));
	RequirePoint(name, {0.0f, field.lowest, 0.0f});
	RequirePoint(name, {0.0f, field.highest, 0.0f});
	RequireSize(name, "range of heights", field.highest - field.lowest);
}


JPH::RefConst<JPH::Shape> Create(std::string_view name, const JPH::ShapeSettings &settings)
{
	const JPH::ShapeSettings::ShapeResult result = settings.Create();
	if (result.HasError())
		Refuse(name, std::format("is refused by Jolt: {}", result.GetError().c_str()));
	return result.Get();
}


// The shape's turn as Jolt takes one, of unit length.
JPH::Quat Turn(std::string_view name, const ShapeDefinition &shape)
{
	const glm::quat &turn = shape.turn;
	const float length = glm::length(turn);
	if (!std::isfinite(length) || length <= 0.0f)
		Refuse(name, "has a turn that is not a rotation");
	return JPH::Quat{turn.x, turn.y, turn.z, turn.w}.Normalized();
}


// Which of the field's surfaces each square of the settings' samples, the ring round its own among
// them, is of: a material each to Jolt, told apart by its place in the list alone (SurfaceIndexOf).
void SetSurfaces(
    std::string_view name, const HeightField &field, JPH::HeightFieldShapeSettings &settings)
{
	if (field.surfaces.empty() && field.squares.empty())
		return;
	const std::size_t across = field.samples - 1;
	const bool named = std::ranges::all_of(
	    field.squares, [&](std::uint8_t square) { return square < field.surfaces.size(); });
	if (field.squares.size() != across * across || field.surfaces.size() > kMostSurfaces || !named)
		Refuse(
		    name, std::format(
		              "is a height field whose {} squares do not each name one of its {} surfaces, at "
		              "most {}",
		              across * across, field.surfaces.size(), kMostSurfaces));
	for (std::size_t surface = 0; surface < field.surfaces.size(); ++surface)
		settings.mMaterials.push_back(new JPH::PhysicsMaterial);
	const std::size_t ringed = across + 2;
	settings.mMaterialIndices.resize(ringed * ringed, 0);
	for (std::size_t square = 0; square < field.squares.size(); ++square)
		settings.mMaterialIndices[((square / across + 1) * ringed) + (square % across) + 1] =
		    field.squares[square];
}


} // namespace


JPH::RefConst<JPH::Shape> BuildCentred(std::string_view name, const ShapeDefinition &shape)
{
	if (shape.built)
	{
		if (shape.heightField)
			RequireMeasures(name, *shape.heightField);
		return Restore(name, shape);
	}
	switch (shape.kind)
	{
		case ShapeKind::Box:
		{
			RequireSize(name, "half extent", shape.halfExtents.x);
			RequireSize(name, "half extent", shape.halfExtents.y);
			RequireSize(name, "half extent", shape.halfExtents.z);
			const float smallest =
			    std::min({shape.halfExtents.x, shape.halfExtents.y, shape.halfExtents.z});
			return Create(
			    name, JPH::BoxShapeSettings{
			              ToJolt(shape.halfExtents), std::min(JPH::cDefaultConvexRadius, smallest)});
		}
		case ShapeKind::Sphere:
			RequireSize(name, "radius", shape.radius);
			return Create(name, JPH::SphereShapeSettings{shape.radius});
		case ShapeKind::Capsule:
			RequireSize(name, "radius", shape.radius);
			RequireSize(name, "half height", shape.halfHeight);
			return Create(name, JPH::CapsuleShapeSettings{shape.halfHeight, shape.radius});
		case ShapeKind::Cylinder:
			RequireSize(name, "radius", shape.radius);
			RequireSize(name, "half height", shape.halfHeight);
			return Create(
			    name, JPH::CylinderShapeSettings{
			              shape.halfHeight, shape.radius,
			              std::min({JPH::cDefaultConvexRadius, shape.halfHeight, shape.radius})});
		case ShapeKind::ConvexHull:
		{
			if (shape.points.size() < 4)
				Refuse(
				    name,
				    std::format(
				        "is a convex hull of {} points, and needs at least 4", shape.points.size()));
			JPH::Array<JPH::Vec3> points;
			points.reserve(shape.points.size());
			for (const glm::vec3 &point : shape.points)
			{
				RequirePoint(name, point);
				points.push_back(ToJolt(point));
			}
			return Create(name, JPH::ConvexHullShapeSettings{points});
		}
		case ShapeKind::Mesh:
		{
			if (shape.indices.empty() || shape.indices.size() % 3 != 0)
				Refuse(
				    name,
				    std::format("has {} indices, which is not whole triangles", shape.indices.size()));
			JPH::VertexList vertices;
			vertices.reserve(shape.vertices.size());
			for (const glm::vec3 &vertex : shape.vertices)
			{
				RequirePoint(name, vertex);
				vertices.push_back({vertex.x, vertex.y, vertex.z});
			}
			JPH::IndexedTriangleList triangles;
			triangles.reserve(shape.indices.size() / 3);
			for (std::size_t index = 0; index < shape.indices.size(); index += 3)
			{
				const std::uint32_t a = shape.indices[index];
				const std::uint32_t b = shape.indices[index + 1];
				const std::uint32_t c = shape.indices[index + 2];
				if (std::max({a, b, c}) >= vertices.size())
					Refuse(name, std::format("has an index past its {} vertices", vertices.size()));
				triangles.push_back({a, b, c});
			}
			return Create(name, JPH::MeshShapeSettings{std::move(vertices), std::move(triangles)});
		}
		case ShapeKind::Compound:
		{
			if (shape.parts.empty())
				Refuse(name, "is a compound of no parts");

			// Static: a shape is a definition, never changed once built, and Jolt's static compound
			// is the one with a tree over its parts.
			JPH::StaticCompoundShapeSettings compound;
			for (std::size_t index = 0; index < shape.parts.size(); ++index)
			{
				const ShapeDefinition &part = shape.parts[index];
				const std::string partName = std::format("{}, part {}", name, index);
				RequirePoint(partName, part.offset);
				compound.AddShape(
				    ToJolt(part.offset), Turn(partName, part), BuildCentred(partName, part));
			}
			return Create(name, compound);
		}
		case ShapeKind::HeightField:
		{
			if (!shape.heightField)
				Refuse(name, "is a height field with no heights");
			const HeightField &field = *shape.heightField;
			if (field.samples < kFewestHeightSamples ||
			    field.heights.size() != std::uint64_t{field.samples} * field.samples)
				Refuse(
				    name, std::format(
				              "has {} heights, which is not a square of {} a side",
				              field.heights.size(), field.samples));
			RequireMeasures(name, field);
			JPH::HeightFieldShapeSettings settings;
			settings.mScale = {field.spacing, 1.0f, field.spacing};

			// The whole range, so that two fields that meet are rounded to the same steps.
			settings.mMinHeightValue = field.lowest;
			settings.mMaxHeightValue = field.highest;

			// A ring of samples with no ground round its own: Jolt has a field's outermost edges push
			// whatever crosses them, so a crate sliding from one field to the next would be thrown up
			// at the join.
			const std::uint32_t side = field.samples + 2;
			settings.mSampleCount = side;
			settings.mOffset = {-field.spacing, 0.0f, -field.spacing};
			settings.mActiveEdgeCosThresholdAngle = kPushingEdgeCosine;
			settings.mHeightSamples.resize(
			    std::size_t{side} * side, JPH::HeightFieldShapeConstants::cNoCollisionValue);
			for (std::size_t index = 0; index < field.heights.size(); ++index)
			{
				const std::size_t row = index / field.samples + 1;
				const std::size_t column = index % field.samples + 1;
				settings.mHeightSamples[(row * side) + column] = HeightOf(field, field.heights[index]);
			}
			for (const std::uint32_t hole : field.holes.value_or(std::vector<std::uint32_t>{}))
			{
				if (hole >= field.heights.size())
					Refuse(
					    name,
					    std::format("has a hole at sample {} of its {}", hole, field.heights.size()));
				settings.mHeightSamples
				    [((hole / field.samples + 1) * std::size_t{side}) + (hole % field.samples) + 1] =
				    JPH::HeightFieldShapeConstants::cNoCollisionValue;
			}
			settings.mBitsPerSample = settings.CalculateBitsPerSampleForError(kHeightError);
			SetSurfaces(name, field, settings);
			return Create(name, settings);
		}
	}
	Refuse(name, "is of no kind physics knows");
}


JPH::RefConst<JPH::Shape> BuildShape(std::string_view name, const ShapeDefinition &shape)
{
	RequirePoint(name, shape.offset);
	const JPH::Quat turn = Turn(name, shape);
	JPH::RefConst<JPH::Shape> centred = BuildCentred(name, shape);

	// Left as it is when it is not moved, so a shape with no offset is built as it always was.
	if (shape.offset == glm::vec3{0.0f} && shape.turn == glm::quat{1.0f, 0.0f, 0.0f, 0.0f})
		return centred;
	return Create(name, JPH::RotatedTranslatedShapeSettings{ToJolt(shape.offset), turn, centred});
}


bool HasMesh(const ShapeDefinition &shape)
{
	return shape.kind == ShapeKind::Mesh || shape.kind == ShapeKind::HeightField ||
	       std::ranges::any_of(shape.parts, HasMesh);
}


double BoundingRadius(const ShapeDefinition &shape)
{
	const auto farthest = [](const std::vector<glm::vec3> &points)
	{
		double radius = 0.0;
		for (const glm::vec3 &point : points)
			radius = std::max(radius, glm::length(glm::dvec3{point}));
		return radius;
	};
	const auto centred = [&]
	{
		const double radius = shape.radius;
		const double halfHeight = shape.halfHeight;
		switch (shape.kind)
		{
			case ShapeKind::Box: return glm::length(glm::dvec3{shape.halfExtents});
			case ShapeKind::Sphere: return radius;
			case ShapeKind::Capsule: return halfHeight + radius;
			case ShapeKind::Cylinder: return std::sqrt(halfHeight * halfHeight + radius * radius);
			case ShapeKind::ConvexHull: return farthest(shape.points);
			case ShapeKind::Mesh:
				return shape.built ? KeptReach(*shape.built) : farthest(shape.vertices);
			case ShapeKind::Compound:
			{
				double largest = 0.0;
				for (const ShapeDefinition &part : shape.parts)
					largest = std::max(largest, BoundingRadius(part));
				return largest;
			}
			case ShapeKind::HeightField:
			{
				const HeightField &field = shape.heightField.value();
				const double side = double{field.spacing} * (field.samples - 1);
				const double height =
				    std::max(std::abs(double{field.lowest}), std::abs(double{field.highest}));
				return glm::length(glm::dvec3{side, height, side});
			}
		}
		return 0.0;
	};
	return centred() + glm::length(glm::dvec3{shape.offset});
}


std::uint32_t PartOf(const JPH::Shape &shape, const JPH::SubShapeID &id)
{
	// An offset is Jolt's decoration, which passes a sub-shape's identifier through as it is.
	const JPH::Shape *pShape = &shape;
	if (pShape->GetSubType() == JPH::EShapeSubType::RotatedTranslated)
		pShape = JPH::StaticCast<JPH::DecoratedShape>(pShape)->GetInnerShape();
	if (pShape->GetSubType() != JPH::EShapeSubType::StaticCompound)
		return 0;
	JPH::SubShapeID remainder;
	return JPH::StaticCast<JPH::CompoundShape>(pShape)->GetSubShapeIndexFromID(id, remainder);
}


std::uint32_t SurfaceIndexOf(const JPH::Shape &shape, const JPH::SubShapeID &id)
{
	JPH::SubShapeID remainder;
	const JPH::Shape *pLeaf = shape.GetLeafShape(id, remainder);
	if (pLeaf == nullptr || pLeaf->GetSubType() != JPH::EShapeSubType::HeightField)
		return 0;
	const auto *pField = JPH::StaticCast<JPH::HeightFieldShape>(pLeaf);
	const JPH::PhysicsMaterialList &materials = pField->GetMaterialList();
	const JPH::PhysicsMaterial *pMaterial = pField->GetMaterial(remainder);
	const auto found = std::ranges::find_if(
	    materials, [&](const JPH::PhysicsMaterialRefC &material) { return material == pMaterial; });
	return found == materials.end() ? 0 : static_cast<std::uint32_t>(found - materials.begin());
}


std::optional<RaySpan> SpanNear(
    const JPH::Shape &shape, const glm::dvec3 &origin, const glm::dvec3 &along, double maxDistance)
{
	const JPH::AABox bounds = shape.GetLocalBounds();
	const double radius =
	    kSpanMargin * double{JPH::Vec3::sMax(bounds.mMin.Abs(), bounds.mMax.Abs()).Length()};

	// From the point nearest the centre, rather than by the quadratic, whose terms are the distance
	// squared.
	const double nearest = -glm::dot(origin, along);
	const glm::dvec3 aside = origin + along * nearest;
	const double halfSquared = radius * radius - glm::dot(aside, aside);
	if (!(halfSquared > 0.0))
		return std::nullopt;
	const double half = std::sqrt(halfSquared);
	const double from = std::max(nearest - half, 0.0);
	const double to = std::min(nearest + half, maxDistance);
	if (from >= to)
		return std::nullopt;
	return RaySpan{from, to - from};
}


std::optional<ShapeHit> CastRayOnShape(
    const JPH::Shape &shape, const glm::dvec3 &origin, const glm::dvec3 &along, double maxDistance)
{
	const glm::dvec3 fromCentre = origin - glm::dvec3{ToGlmFloat(shape.GetCenterOfMass())};
	const std::optional<RaySpan> span = SpanNear(shape, fromCentre, along, maxDistance);
	if (!span)
		return std::nullopt;
	const JPH::RayCast ray{
	    ToJolt(glm::vec3{fromCentre + along * span->from}), ToJolt(glm::vec3{along * span->length})};

	// As a world's rays are cast, which pass a mesh's back: the overload for one hit meets it.
	JPH::ClosestHitCollisionCollector<JPH::CastRayCollector> nearest;
	shape.CastRay(ray, JPH::RayCastSettings{}, JPH::SubShapeIDCreator{}, nearest);
	if (!nearest.HadHit())
		return std::nullopt;
	const JPH::RayCastResult &hit = nearest.mHit;
	return ShapeHit{
	    span->from + static_cast<double>(hit.mFraction) * span->length,
	    ToGlmFloat(shape.GetSurfaceNormal(hit.mSubShapeID2, ray.GetPointOnRay(hit.mFraction))),
	    PartOf(shape, hit.mSubShapeID2), SurfaceIndexOf(shape, hit.mSubShapeID2)};
}
} // namespace Jettison::Physics::Detail
