#include <jettison/animation/BlendSpace.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <map>
#include <memory>
#include <span>

#include <jettison/reflect/Reflect.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/serialise/Archive.h>

namespace Jettison::Animation
{
namespace
{
// How far, relative to the samples' extent, a triangle's area or a circle's test is from zero before
// it counts: rounding in a double is some 1e-16 of the values, so a millionth of a millionth of the
// extent is flat, and a sample on another triangle's circle (a square's four corners) is on it.
constexpr double kFlat = 1e-9;

// How far outside a triangle a point's barycentric weight may be and the point still be in it: a
// point on the edge two triangles share is in both, and rounding puts it a little outside one.
constexpr double kInside = 1e-6;

constexpr std::array<std::pair<std::string_view, BlendAxis>, 4> kAxisNames{
    {{"speed", BlendAxis::Speed}, {"x", BlendAxis::X}, {"y", BlendAxis::Y}, {"z", BlendAxis::Z}}};

struct SampleRecord
{
	std::string clip;
	std::vector<float> at;
};

struct BlendSpaceRecord
{
	std::vector<std::string> axes;
	std::vector<SampleRecord> samples;
};


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<SampleRecord>("Animation.BlendSample")
		    .Field<&SampleRecord::clip>("clip", Attribute::Saved)
		    .Field<&SampleRecord::at>("at", Attribute::Saved);
		RegisterType<BlendSpaceRecord>("Animation.BlendSpace", Attribute::Moddable)
		    .Field<&BlendSpaceRecord::axes>("axes", Attribute::Saved)
		    .Field<&BlendSpaceRecord::samples>("samples", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


[[noreturn]] void Refuse(std::string_view file, const std::string &what)
{
	throw Serialise::FormatError(std::format("Blend space '{}': {}", file, what));
}


glm::dvec2 Point(const BlendSpace &space, std::size_t sample)
{
	return glm::dvec2{space.samples[sample].at};
}


// Twice the signed area of the triangle a, b, c: positive when its corners turn anticlockwise.
double Cross(glm::dvec2 a, glm::dvec2 b, glm::dvec2 c)
{
	return ((b.x - a.x) * (c.y - a.y)) - ((b.y - a.y) * (c.x - a.x));
}


// Positive when d is inside the circle through a, b and c, which turn anticlockwise.
double InCircle(glm::dvec2 a, glm::dvec2 b, glm::dvec2 c, glm::dvec2 d)
{
	const glm::dvec2 ad = a - d;
	const glm::dvec2 bd = b - d;
	const glm::dvec2 cd = c - d;
	return (glm::dot(ad, ad) * ((bd.x * cd.y) - (cd.x * bd.y))) -
	       (glm::dot(bd, bd) * ((ad.x * cd.y) - (cd.x * ad.y))) +
	       (glm::dot(cd, cd) * ((ad.x * bd.y) - (bd.x * ad.y)));
}


// The triangle's corners, turning anticlockwise.
std::array<glm::dvec2, 3> Corners(const BlendSpace &space, const std::array<std::size_t, 3> &triangle)
{
	std::array<glm::dvec2, 3> corners{
	    Point(space, triangle[0]), Point(space, triangle[1]), Point(space, triangle[2])};
	if (Cross(corners[0], corners[1], corners[2]) < 0.0)
		std::swap(corners[1], corners[2]);
	return corners;
}


// Whether the two triangles' insides meet: no edge of either has the other wholly on its far side.
bool Overlap(const std::array<glm::dvec2, 3> &a, const std::array<glm::dvec2, 3> &b, double tolerance)
{
	const auto separates =
	    [&](const std::array<glm::dvec2, 3> &edges, const std::array<glm::dvec2, 3> &other)
	{
		for (std::size_t edge = 0; edge < edges.size(); ++edge)
		{
			const glm::dvec2 from = edges[edge];
			const glm::dvec2 to = edges[(edge + 1) % edges.size()];
			if (std::ranges::all_of(
			        other, [&](glm::dvec2 corner) { return Cross(from, to, corner) <= tolerance; }))
				return true;
		}
		return false;
	};
	return !separates(a, b) && !separates(b, a);
}


// The Delaunay triangles of two axes' samples, and their boundary. Every triangle whose circle has no
// sample inside it is a candidate; where several samples lie on one circle, the candidates overlap,
// and they are taken in order of their corners, each kept unless it overlaps one kept before, so the
// result is fixed.
void Triangulate(BlendSpace &space, std::string_view name)
{
	const std::size_t count = space.samples.size();
	glm::dvec2 low{std::numeric_limits<double>::max()};
	glm::dvec2 high{std::numeric_limits<double>::lowest()};
	for (std::size_t sample = 0; sample < count; ++sample)
	{
		low = glm::min(low, Point(space, sample));
		high = glm::max(high, Point(space, sample));
	}
	const double extent = std::max(high.x - low.x, high.y - low.y);
	const double areaTolerance = kFlat * extent * extent;
	const double circleTolerance = areaTolerance * extent * extent;
	std::vector<std::array<glm::dvec2, 3>> kept;
	for (std::size_t a = 0; a < count; ++a)
		for (std::size_t b = a + 1; b < count; ++b)
			for (std::size_t c = b + 1; c < count; ++c)
			{
				const std::array<std::size_t, 3> triangle{a, b, c};
				const std::array<glm::dvec2, 3> corners = Corners(space, triangle);
				if (Cross(corners[0], corners[1], corners[2]) <= areaTolerance)
					continue;
				bool empty = true;
				for (std::size_t other = 0; other < count && empty; ++other)
					empty = other == a || other == b || other == c ||
					        InCircle(corners[0], corners[1], corners[2], Point(space, other)) <=
					            circleTolerance;
				if (!empty ||
				    std::ranges::any_of(
				        kept, [&](const auto &done) { return Overlap(done, corners, areaTolerance); }))
					continue;
				kept.push_back(corners);
				space.triangles.push_back(triangle);
			}
	if (space.triangles.empty())
		Refuse(name, "its samples lie on one line, which two axes cannot blend across");
	std::map<std::pair<std::size_t, std::size_t>, int> edges;
	for (const auto &triangle : space.triangles)
		for (const auto &edge :
		     {std::pair{triangle[0], triangle[1]}, std::pair{triangle[1], triangle[2]},
		      std::pair{triangle[0], triangle[2]}})
			++edges[edge];
	for (const auto &[edge, uses] : edges)
		if (uses == 1)
			space.boundary.push_back(edge);
}


void Weights1D(const BlendSpace &space, float point, std::vector<float> &weights)
{
	constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();
	std::size_t below = kNone;
	std::size_t above = kNone;
	for (std::size_t sample = 0; sample < space.samples.size(); ++sample)
	{
		const float at = space.samples[sample].at.x;
		if (at <= point && (below == kNone || at > space.samples[below].at.x))
			below = sample;
		else if (at > point && (above == kNone || at < space.samples[above].at.x))
			above = sample;
	}
	if (below == kNone || above == kNone)
	{
		weights[below == kNone ? above : below] = 1.0f;
		return;
	}
	const float share =
	    (point - space.samples[below].at.x) / (space.samples[above].at.x - space.samples[below].at.x);
	weights[below] = 1.0f - share;
	weights[above] = share;
}


void Weights2D(const BlendSpace &space, glm::dvec2 point, std::vector<float> &weights)
{
	for (const auto &triangle : space.triangles)
	{
		const glm::dvec2 a = Point(space, triangle[0]);
		const glm::dvec2 b = Point(space, triangle[1]);
		const glm::dvec2 c = Point(space, triangle[2]);
		const double area = Cross(a, b, c);
		const std::array<double, 3> share{
		    Cross(point, b, c) / area, Cross(a, point, c) / area, Cross(a, b, point) / area};
		if (std::ranges::any_of(share, [](double value) { return value < -kInside; }))
			continue;
		double sum = 0.0;
		for (const double value : share)
			sum += std::max(value, 0.0);
		for (std::size_t corner = 0; corner < triangle.size(); ++corner)
			weights[triangle[corner]] = static_cast<float>(std::max(share[corner], 0.0) / sum);
		return;
	}

	// Outside the boundary: the nearest point on it, between its edge's two samples.
	double nearest = std::numeric_limits<double>::max();
	std::pair<std::size_t, std::size_t> edge;
	double along = 0.0;
	for (const auto &[from, to] : space.boundary)
	{
		const glm::dvec2 start = Point(space, from);
		const glm::dvec2 line = Point(space, to) - start;
		const double share = std::clamp(glm::dot(point - start, line) / glm::dot(line, line), 0.0, 1.0);
		const glm::dvec2 off = start + (share * line) - point;
		if (const double distance = glm::dot(off, off); distance < nearest)
		{
			nearest = distance;
			edge = {from, to};
			along = share;
		}
	}
	weights[edge.first] = static_cast<float>(1.0 - along);
	weights[edge.second] = static_cast<float>(along);
}
} // namespace


glm::vec2 BlendPoint(const BlendSpace &space, const glm::vec3 &velocity)
{
	glm::vec2 point{0.0f};
	for (std::size_t axis = 0; axis < space.axes.size(); ++axis)
	{
		switch (space.axes[axis])
		{
			case BlendAxis::Speed: point[static_cast<int>(axis)] = glm::length(velocity); break;
			case BlendAxis::X: point[static_cast<int>(axis)] = velocity.x; break;
			case BlendAxis::Y: point[static_cast<int>(axis)] = velocity.y; break;
			case BlendAxis::Z: point[static_cast<int>(axis)] = velocity.z; break;
		}
	}
	return point;
}


void BlendWeights(const BlendSpace &space, glm::vec2 point, std::vector<float> &weights)
{
	weights.assign(space.samples.size(), 0.0f);
	if (space.samples.empty())
		return;

	// A velocity that is not one is taken as none, rather than weighing nothing.
	if (!std::isfinite(point.x) || !std::isfinite(point.y))
		point = glm::vec2{0.0f};
	if (space.axes.size() == 1)
		Weights1D(space, point.x, weights);
	else
		Weights2D(space, glm::dvec2{point}, weights);
}


BlendSpace ReadBlendSpace(std::string_view text, std::string_view name)
{
	RegisterTypes();
	BlendSpaceRecord record;
	try
	{
		record = Serialise::YamlArchive::Read<BlendSpaceRecord>(
		    text, Serialise::FormatVersion{kBlendSpaceVersion});
	}
	catch (const Serialise::FormatVersionError &error)
	{
		Refuse(name, error.what());
	}
	catch (const Serialise::FormatError &error)
	{
		Refuse(name, error.what());
	}
	BlendSpace space;
	if (record.axes.empty() || record.axes.size() > 2)
		Refuse(name, "it has other than one or two axes");
	for (const std::string &axis : record.axes)
	{
		const auto found =
		    std::ranges::find(kAxisNames, axis, &std::pair<std::string_view, BlendAxis>::first);
		if (found == kAxisNames.end())
			Refuse(name, std::format("axis '{}' is none of speed, x, y and z", axis));
		if (std::ranges::find(space.axes, found->second) != space.axes.end())
			Refuse(name, std::format("axis '{}' is named twice", axis));
		space.axes.push_back(found->second);
	}
	const std::size_t least = space.axes.size() + 1;
	if (record.samples.size() < least || record.samples.size() > kMostBlendSamples)
		Refuse(
		    name, std::format(
		              "it has {} samples, where {} axes take from {} to {}", record.samples.size(),
		              space.axes.size(), least, kMostBlendSamples));
	for (std::size_t index = 0; index < record.samples.size(); ++index)
	{
		const SampleRecord &sample = record.samples[index];
		if (sample.clip.empty())
			Refuse(name, std::format("sample {} names no clip", index + 1));
		if (sample.at.size() != space.axes.size() ||
		    !std::ranges::all_of(sample.at, [](float value) { return std::isfinite(value); }))
			Refuse(name, std::format("sample {} is not at a finite number for each axis", index + 1));
		glm::vec2 at{0.0f};
		for (std::size_t axis = 0; axis < sample.at.size(); ++axis)
			at[static_cast<int>(axis)] = sample.at[axis];
		if (std::ranges::find(space.samples, at, &BlendSample::at) != space.samples.end())
			Refuse(name, std::format("sample {} is at another's point", index + 1));
		space.samples.push_back({sample.clip, at});
	}
	if (space.axes.size() == 2)
		Triangulate(space, name);
	return space;
}


void RegisterBlendSpaceLoader(Resource::ResourceManager &resources)
{
	// As a control file's: the decode keeps the bytes, in the one sample's clip of a file not yet
	// parsed, since the archive reads the reflection tables the main thread may be registering into.
	resources.RegisterLoader(
	    Resource::Loader<BlendSpace>{
	        [](std::span<const std::byte> bytes, std::string_view)
	        {
		        auto space = std::make_unique<BlendSpace>();
		        space->samples.push_back(
		            {std::string(reinterpret_cast<const char *>(bytes.data()), bytes.size()), {}});
		        return space;
	        },
	        [](BlendSpace &space, std::string_view path)
	        {
		        const std::string text = std::move(space.samples.front().clip);
		        space = ReadBlendSpace(text, path);
	        },
	        {}});
}
} // namespace Jettison::Animation
