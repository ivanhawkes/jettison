// Rays against the scene (docs/rendering.md, "Ray tracing"): descriptor set 2 of a program that traces,
// which Render's RayScene writes each frame it has the structures built; what a hit's surface is fetched by,
// and which of what a ray meets is cut out of its way; the nearest hit; and a light's shadow by a ray, which
// the lit programs' RAY_QUERY variants take, the sun's in place of the cascades (lighting.glsl). The C++ side
// is Render::GpuRayInstance and Render::GpuRayGeometry (render/vulkan/RayScene.h). A program that includes
// this includes frame.glsl first, and draw.glsl or defines HITS_ALONE (material_block.glsl), and enables
// GL_EXT_ray_query, GL_EXT_buffer_reference, GL_EXT_buffer_reference_uvec2 and GL_EXT_nonuniform_qualifier.
//
// Kept out of the GLSL that also compiles as C++, which has no rays.

#ifndef JETTISON_RAYS_GLSL
#define JETTISON_RAYS_GLSL

#include "alpha_test.glsl"
#include "fits.glsl"
#include "material.glsl"
#include "panes.glsl"
#include "vertex_streams.glsl"

layout(set = 2, binding = 0) uniform accelerationStructureEXT rayScene;

// A ray's end where nothing nearer ends it, past anything the structure holds.
const float kFarthestRay = 1.0e9;

// An instance's mask is one of the first two bits, by whether it is cut out, or neither for one no ray is to meet, and so is the lowest bit of its record's
// offset; the rest of the offset, past the next bit, a pane's, is where its geometries start among its draw's
// (AccelerationStructures.cpp). Every instance is every one that is not a pane's.
const uint kEveryInstance = 7u;
const uint kWholeInstances = 5u;
// A third bit in the first's place is for a whole one that every other ray of ambient occlusion's passes by, an everyday
// plant's.
const uint kButPlants = 3u;
// What tints a light on its way and stops nothing (PaneLets), which a light's ray alone asks for; none where the
// pipeline knows of none, and in a program that defines NO_PANES, which has no use for a colour.
const uint kPaneInstance = 8u;
#ifdef NO_PANES
const bool kPanes = false;
#else
const bool kPanes = (kFitsLights & kFitsPanes) != 0u;
#endif
const bool kPanePictures = (kFitsLights & kFitsPanePictures) != 0u;
const uint kLightInstances = kEveryInstance | (kPanes ? kPaneInstance : 0u);
const uint kCutOutRecord = 1u;
const uint kPaneRecord = 2u;
const uint kRecordGeometryShift = 2u;

// The end of a ray towards the sun, past every body.
const float kNoEnd = 3.0e38;

// The bodies that may stand between a light and what is within the ray-tracing range, which are not in
// the structure: each one's centre in render space, and its radius in w. Never empty: a radius of 0
// shadows nothing.
layout(std430, set = 2, binding = 5) readonly buffer RayBodies
{
	vec4 rayBodies[];
};

// A draw, by its index, which a hit's instance carries; or, after the draws', the still things of one model that the
// GPU chooses (still_things.comp), all alike. Its flags are 0 for one not in the structure.
struct RayInstance
{
	// The device addresses of its model's vertices (Render::Vertex), indices and stream table, and of
	// its own deformed vertices (Render::GpuDeformedVertex), zero for a draw at rest.
	uvec2 vertices;
	uvec2 indices;
	uvec2 streams;
	uvec2 deformed;
	// Where its structure's geometries start in rayGeometries.
	uint firstGeometry;
	uint flags;
	// How far off what the view draws of it a ray starts to clear what is traced of it: x in metres, y
	// more for each metre it is from the camera. The most of any draw's where the structure has none of
	// it. Set in a frame whose ambient occlusion is traced.
	vec2 lift;
	// The draw's scale on its material's glow (Instance's emissiveScale).
	vec4 emissiveScale;
};

layout(std430, set = 2, binding = 1) readonly buffer RayInstances
{
	RayInstance rayInstances[];
};

// A geometry: its first index in its model's, its material's block (material_block.glsl) or its tint (panes.glsl), how many
// triangles it has, and how many of its base colour's texture coordinates a unit of its model spans.
struct RayGeometry
{
	uint firstIndex;
	uint materialOffset;
	uint triangles;
	float density;
};

layout(std430, set = 2, binding = 2) readonly buffer RayGeometries
{
	RayGeometry rayGeometries[];
};

// RayInstance's flags: it is in the structure; the view draws the very triangles it has there; and every other ray of
// ambient occlusion's passes it by, whose own pixels trace none.
const uint kRayTraced = 1u;
const uint kRayExact = 2u;
const uint kRayPassedBy = 4u;

// The low bits of an object ID, as the depth prepass writes it (Render::ObjectId): one more than the
// draw's index, 0 for the sky and for a draw past the last that has one.
const uint kDrawBits = 0xffffu;

struct RayHit
{
	// In lengths of the ray's direction.
	float distance;
	uint draw;
	uint geometry;
	uint triangle;
	vec2 barycentrics;
	// Its outside was hit, as its winding has it.
	bool front;
	mat4x3 toRender;
};

// Render::Vertex in words, which render/Mesh.h asserts the offsets of, where the normal is in it and in
// a deformed vertex alike, whose position each starts with, and where each has its tangent.
const uint kRayVertexWords = 26u;
const uint kRayNormalWord = 3u;
const uint kRayTangentWord = 22u;
const uint kRayDeformedTangentWord = 6u;

// The hit triangle's vertices, by their places in its model's. Held to the geometry's own triangles, as an
// address has no bounds: past a loop over candidates lavapipe (Mesa 26.2.5) fetches for a lane that is out of
// it too, with one hit's triangle and another's draw, and what it reads is dropped.
uvec3 HitVertices(RayInstance instance, RayHit hit)
{
	RayGeometry geometry = rayGeometries[instance.firstGeometry + hit.geometry];
	uint first = geometry.firstIndex + min(hit.triangle, max(geometry.triangles, 1u) - 1u) * 3u;
	VertexWords indices = VertexWords(instance.indices);
	return uvec3(indices.words[first], indices.words[first + 1u], indices.words[first + 2u]);
}

// What each of the triangle's vertices adds to the hit.
vec3 HitShares(RayHit hit)
{
	return vec3(1.0 - hit.barycentrics.x - hit.barycentrics.y, hit.barycentrics);
}

// Whether the hit's vertices are its draw's own, deformed, and not its model's.
bool HitDeformed(RayInstance instance)
{
	return any(notEqual(instance.deformed, uvec2(0u)));
}

vec3 HitVertexVector(RayInstance instance, uint vertex, uint word)
{
	bool deformed = HitDeformed(instance);
	VertexWords from = VertexWords(deformed ? instance.deformed : instance.vertices);
	uint at = vertex * (deformed ? kDeformedVertexFloats : kRayVertexWords) + word;
	return uintBitsToFloat(uvec3(from.words[at], from.words[at + 1u], from.words[at + 2u]));
}

vec3 HitVertexNormal(RayInstance instance, uint vertex)
{
	return HitVertexVector(instance, vertex, kRayNormalWord);
}

// xyz, and the bitangent's sign in w; zero for a vertex with none.
vec4 HitVertexTangent(RayInstance instance, uint vertex)
{
	uint word = HitDeformed(instance) ? kRayDeformedTangentWord : kRayTangentWord;
	return vec4(
	    HitVertexVector(instance, vertex, word), HitVertexVector(instance, vertex, word + 1u).z);
}

// A normal of the hit's draw in render space, unit length: a normal goes by the inverse transpose, whose
// columns are the transform's cofactors but for a scale, and a mirrored transform turns those about.
vec3 HitNormalToRender(RayHit hit, vec3 normal)
{
	mat3 cofactors = mat3(
	    cross(hit.toRender[1], hit.toRender[2]), cross(hit.toRender[2], hit.toRender[0]),
	    cross(hit.toRender[0], hit.toRender[1]));
	float side = dot(hit.toRender[0], cofactors[0]) < 0.0 ? -1.0 : 1.0;
	return normalize(cofactors * normal * side);
}

// The surface's shading normal in render space.
vec3 HitNormal(RayInstance instance, RayHit hit, uvec3 vertices)
{
	vec3 shares = HitShares(hit);
	return HitNormalToRender(
	    hit, shares.x * HitVertexNormal(instance, vertices.x) +
	             shares.y * HitVertexNormal(instance, vertices.y) +
	             shares.z * HitVertexNormal(instance, vertices.z));
}

vec2 HitTexCoord(RayInstance instance, RayHit hit, uvec3 vertices, uint set)
{
	vec3 shares = HitShares(hit);
	return shares.x * FetchTexCoord(instance.streams, set, vertices.x) +
	       shares.y * FetchTexCoord(instance.streams, set, vertices.y) +
	       shares.z * FetchTexCoord(instance.streams, set, vertices.z);
}

vec4 HitColor(RayInstance instance, RayHit hit, uvec3 vertices, uint set)
{
	vec3 shares = HitShares(hit);
	return shares.x * FetchColor(instance.streams, set, vertices.x) +
	       shares.y * FetchColor(instance.streams, set, vertices.y) +
	       shares.z * FetchColor(instance.streams, set, vertices.z);
}

// The least twice a triangle's area is, in square metres, so a sliver's texture has a level.
const float kLeastHitArea = 1.0e-12;

// What a hit's textures are read by: its triangle, and twice that triangle's area; and the breadth of what
// the pixel sees there, in metres.
struct HitPoint
{
	RayInstance instance;
	RayHit hit;
	uvec3 vertices;
	uint material;
	float area;
	float breadth;
};

// A texture at a place, at the level whose texels are as broad as the breadth given in its coordinates: a
// ray has no neighbours to take derivatives with (Akenine-Moller et al., "Texture Level of Detail
// Strategies for Real-Time Ray Tracing", Ray Tracing Gems, 2019).
float HitLevel(uint word, float breadth)
{
	uint index = word & kMaterialIndexMask;
	vec2 texels =
	    vec2(textureSize(sampler2D(materialTextures[nonuniformEXT(index)], materialSampler), 0)) * breadth;
	float level = 0.5 * log2(max(texels.x * texels.y, 1.0));
	return max(level, MaterialWordMinLod(word));
}

vec4 HitTexel(uint word, vec2 uv, float breadth)
{
	uint index = word & kMaterialIndexMask;
	return textureLod(
	    sampler2D(materialTextures[nonuniformEXT(index)], materialSampler), uv, HitLevel(word, breadth));
}

vec4 HitTexture(HitPoint point, uint slot)
{
	uint word = MaterialTextureWordOf(point.material, slot);
	uint set = MaterialSlotSetOf(point.material, slot);
	if (set == kMaterialNoSet)
		return HitTexel(word, vec2(0.0), 0.0);
	vec2 first = FetchTexCoord(point.instance.streams, set, point.vertices.x);
	vec2 along = FetchTexCoord(point.instance.streams, set, point.vertices.y) - first;
	vec2 across = FetchTexCoord(point.instance.streams, set, point.vertices.z) - first;
	vec2 uv = first + along * point.hit.barycentrics.x + across * point.hit.barycentrics.y;
	float perMetre = sqrt(abs(along.x * across.y - along.y * across.x) / point.area);
	return HitTexel(word, uv, perMetre * point.breadth);
}

// The most cut-out triangles a ray looks into: the next it meets stops it, cut out there or not. Hair's cards
// lie dozens deep, so one that has come through so many has nearly always been stopped, and what light is
// left is taken as dark.
const uint kMostCutOutsCrossed = 64u;

// The share of a ray a cut-out triangle it meets stops: how much of it is there, by the cutoff and the
// texture's levels as the raster has them (alpha_test.glsl), the level's texels as broad as the ray is, in
// metres. The level is by the geometry's density and not the triangle's own, whose three positions would be
// most of what a crossing reads. A level not loaded yet, or fading in, is not read (HitTexel).
float CutOutStops(RayHit hit, float breadth)
{
	RayInstance instance = rayInstances[hit.draw];
	RayGeometry geometry = rayGeometries[instance.firstGeometry + hit.geometry];
	uint material = geometry.materialOffset;
	uvec3 vertices = HitVertices(instance, hit);
	uint set = MaterialSlotSetOf(material, kAlphaTestBaseColorTexture);
	vec2 uv = set == kMaterialNoSet ? vec2(0.0) : HitTexCoord(instance, hit, vertices, set);
	float spanned = geometry.density / length(hit.toRender[0]) * breadth;
	float alpha = HitTexel(MaterialTextureWordOf(material, kAlphaTestBaseColorTexture), uv, spanned).a *
	              MaterialParameterOf(material, kAlphaTestBaseColor).a;
	uint colorSet = MaterialSetsOf(material).y;
	if (colorSet != 0u)
		alpha *= HitColor(instance, hit, vertices, colorSet - 1u).a;
	return StoppedShare(alpha, MaterialParameterOf(material, kAlphaTestCutoff).xy);
}

// The most panes a light's ray takes the colour of: the light goes on past the next as it is, as a lamp past those that
// cast does, so that a stack of them leaks and does not go black.
const uint kMostPanes = 8u;

// The share of a light, of its strongest colour, under which what panes leave of it is none.
const float kLeastTinted = 0.004;

// A material's texture where a pane is hit, at a level as CutOutStops has it.
vec4 PaneTexel(RayInstance instance, RayHit hit, uvec3 vertices, uint material, uint slot, float spanned)
{
	uint set = MaterialSlotSetOf(material, slot);
	return HitTexel(
	    MaterialTextureWordOf(material, slot),
	    set == kMaterialNoSet ? vec2(0.0) : HitTexCoord(instance, hit, vertices, set), spanned);
}

// The share of a light, by colour, that a pane lets by whose geometry's record has it, met from its front or not.
vec3 PlainPaneLets(uint material, bool front)
{
	return front || (material & kPlainPaneBothFaces) != 0u ? UnpackPane(material) : vec3(1.0);
}

// The same of any other, by its material and what the ray met: what a camera where the ray starts would have the
// lamp through, so a face it would not see drawn, the back of a single-sided one, lets all of it by. Not what it mirrors
// away, a twentieth but where the light grazes it.
vec3 PaneLets(RayHit hit, float breadth)
{
	RayInstance instance = rayInstances[hit.draw];
	RayGeometry geometry = rayGeometries[instance.firstGeometry + hit.geometry];
	uint material = geometry.materialOffset;
	uvec4 sets = MaterialSetsOf(material);
	bool glass = sets.w == kHitPane;
	float transmission = glass ? 1.0 : MaterialParameterOf(material, kPaneTransmission).x;
	if (!glass && !hit.front &&
	    (transmission > 0.0 || MaterialParameterOf(material, kPaneDoubleSided).x == 0.0))
		return vec3(1.0);
	uvec3 vertices = HitVertices(instance, hit);
	float spanned = geometry.density / length(hit.toRender[0]) * breadth;
	vec4 colour = MaterialParameterOf(material, kPaneColour) *
	              PaneTexel(instance, hit, vertices, material, kPaneColourTexture, spanned);
	if (glass)
		return colour.rgb;
	if (sets.y != 0u)
		colour *= HitColor(instance, hit, vertices, sets.y - 1u);
	if (transmission > 0.0)
		transmission *= PaneTexel(instance, hit, vertices, material, kPaneTransmissionTexture, spanned).r;
	vec2 cutoff = MaterialParameterOf(material, kPaneAlphaTest).xy;
	float covers = MaterialParameterOf(material, kPaneAlphaBlend).x > 0.0 ? clamp(colour.a, 0.0, 1.0)
	               : cutoff.x > 0.0                                       ? StoppedShare(colour.a, cutoff)
	                                                                      : 1.0;
	return PaneThrough(
	    colour.rgb, covers, transmission, MaterialParameterOf(material, kPaneVolume),
	    max(MaterialParameterOf(material, kPaneThickness).x, 0.0));
}

// What the last light's ray came through panes with, by colour, and how many they were.
vec3 paneTint = vec3(1.0);
uint panesCrossed = 0u;

// Whether a pane that lets such a share by leaves nothing of the light.
bool PaneStops(vec3 lets)
{
	if (panesCrossed < kMostPanes)
		paneTint *= lets;
	++panesCrossed;
	return max(max(paneTint.r, paneTint.g), paneTint.b) < kLeastTinted;
}

// Whether what stopped the last ray traced was cut out; and, for one that ends at the first thing it meets, a
// light's, the share of it that came through the cut-outs that stopped a part.
bool stoppedByCutOut = false;
float cameThrough = 1.0;

// The least share of a light's ray that is followed on, everyday and with hair at its best.
const float kLeastThrough = 0.1;
const float kLeastThroughAtBest = 0.02;

// Whether this shades a blended strand of everyday hair, which lie in layers: one ray a light, followed
// no further than shows (by the timings on J59c's card).
bool blendedStrand = false;

// The least share of such a ray that is followed on; and the most cut-out triangles it looks into, four
// down to none as a pixel broadens from as fine as this, in metres, to twice that, about a micromap's
// triangle: the next stops it, unseen.
const float kLeastThroughToStrand = 0.3;
const float kStrandLooks = 4.0;
const float kStrandLooksFrom = 0.0005;

// Whether hair is drawn at its best, and not everyday (frame.glsl).
bool HairAtBest()
{
	return frame.environment.w != 0.0;
}

// What a ray in render space meets first, false for nothing, with gl_RayFlags' flags. Only a cut-out triangle
// comes to the loop, and of one with a micromap only where that has it undecided: the structure has the rest
// opaque, which the device takes itself. A light's ray goes on through what stops a part of it (cameThrough), and
// through panes (paneTint); any
// other is stopped or not. A draw's cut-out geometries are its first. The ray meets the instances asked for by
// their masks, starts as broad as
// given, in metres, and broadens as a pixel's view does over a share of the way it goes.
bool TraceRay(
    vec3 origin, vec3 direction, float least, float most, uint flags, uint asked, float starts, float spread,
    out RayHit hit)
{
	rayQueryEXT query;
	uint mostCrossed = kMostCutOutsCrossed;
	if (blendedStrand)
	{
		float finer = 2.0 - length(origin) * frame.environment.y / kStrandLooksFrom;
		mostCrossed = uint(ceil(kStrandLooks * clamp(finer, 0.0, 1.0)));
		if (mostCrossed == 0u)
		{
			// Which would have a pane stop it.
			flags |= gl_RayFlagsOpaqueEXT;
			asked &= kEveryInstance;
		}
	}

	// By the mask too, as a micromap has the most of a cut-out opaque.
	uint seen = (flags & gl_RayFlagsCullNoOpaqueEXT) != 0u ? kWholeInstances : asked;
	rayQueryInitializeEXT(
	    query, rayScene, flags, seen, origin + frame.toShared.xyz, least, direction, most);
	uint crossed = 0u;
	bool light = (flags & gl_RayFlagsTerminateOnFirstHitEXT) != 0u;
	cameThrough = 1.0;
	paneTint = vec3(1.0);
	panesCrossed = 0u;
	float leastThrough = blendedStrand ? kLeastThroughToStrand
	                     : HairAtBest() ? kLeastThroughAtBest
	                                    : kLeastThrough;
	while (rayQueryProceedEXT(query))
	{
		// A plain pane is told first, by its geometry's record alone: the rest of what was met costs time to fetch.
		uint record = kPanes ? rayQueryGetIntersectionInstanceShaderBindingTableRecordOffsetEXT(query, false) : 0u;
		bool pane = (record & kPaneRecord) != 0u;
		if (pane)
		{
			uint draw = rayQueryGetIntersectionInstanceCustomIndexEXT(query, false);
			uint material = rayGeometries
			                    [rayInstances[draw].firstGeometry + (record >> kRecordGeometryShift) +
			                     uint(rayQueryGetIntersectionGeometryIndexEXT(query, false))]
			                        .materialOffset;
			if ((material & kPlainPane) != 0u)
			{
				if (PaneStops(PlainPaneLets(material, rayQueryGetIntersectionFrontFaceEXT(query, false))))
					rayQueryConfirmIntersectionEXT(query);
				continue;
			}
			if (!kPanePictures)
				continue;
		}
		RayHit met;
		met.distance = rayQueryGetIntersectionTEXT(query, false);
		met.draw = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(query, false));
		met.geometry = uint(rayQueryGetIntersectionGeometryIndexEXT(query, false));
		met.triangle = uint(rayQueryGetIntersectionPrimitiveIndexEXT(query, false));
		met.barycentrics = rayQueryGetIntersectionBarycentricsEXT(query, false);
		met.front = rayQueryGetIntersectionFrontFaceEXT(query, false);
		met.toRender = rayQueryGetIntersectionObjectToWorldEXT(query, false);
		met.toRender[3] -= frame.toShared.xyz;
		float breadth = starts + spread * met.distance * frame.environment.y;
		if (kPanePictures && pane)
		{
			met.geometry += record >> kRecordGeometryShift;
			if (PaneStops(PaneLets(met, breadth)))
				rayQueryConfirmIntersectionEXT(query);
			continue;
		}
		float stopped = CutOutStops(met, breadth);
		cameThrough *= 1.0 - stopped;
		if (++crossed > mostCrossed ||
		    (light ? cameThrough < leastThrough : stopped >= kSoftCovered))
			rayQueryConfirmIntersectionEXT(query);
	}
	if (rayQueryGetIntersectionTypeEXT(query, true) != gl_RayQueryCommittedIntersectionTriangleEXT)
		return false;
	hit.distance = rayQueryGetIntersectionTEXT(query, true);
	hit.draw = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(query, true));
	uint record = rayQueryGetIntersectionInstanceShaderBindingTableRecordOffsetEXT(query, true);
	stoppedByCutOut = (record & kCutOutRecord) != 0u;
	hit.geometry = (record >> kRecordGeometryShift) + uint(rayQueryGetIntersectionGeometryIndexEXT(query, true));
	hit.triangle = uint(rayQueryGetIntersectionPrimitiveIndexEXT(query, true));
	hit.barycentrics = rayQueryGetIntersectionBarycentricsEXT(query, true);
	hit.front = rayQueryGetIntersectionFrontFaceEXT(query, true);
	hit.toRender = rayQueryGetIntersectionObjectToWorldEXT(query, true);
	hit.toRender[3] -= frame.toShared.xyz;
	return true;
}

// The share of a cut-out triangle that is there, as far as ambient occlusion goes: two of the sixteen, as dark as
// looking into every one of Betty's cards is.
// shortcut: one share for every material, fitted to hair; a grille is denser, so give RayGeometry its own if one looks light.
const float kCutOutShare = 0.125;

// The same everyday (HairAtBest), when one ray in two passes by all that is cut out: as dark as the
// other, for half the time, which is spent on the way through the cards and not in looking.
const float kCutOutShareOfHalf = 0.3125;

// How much what a ray meets of an everyday plant counts, when every other one passes it by.
const float kPlantCounts = 2.0;

// How far off the nearest thing within so many metres either way along a ray is, for ambient occlusion, or -1 for
// nothing. What is cut out is not looked into: where no micromap answers for it, a triangle of it stops its share of the 4 x 4 of pixels, by the
// pixel's place in it, of 16, which the blur over the same 4 x 4 adds up. Within nearEnough a cut-out's hit ends it.
float TraceOccluder(
    vec3 origin, vec3 direction, float most, float nearEnough, uint place, uint ray, out float counts)
{
	counts = 1.0;
	uint seen = kEveryInstance;
	if (((place + ray) & 1u) != 0u)
		seen = kButPlants & (HairAtBest() ? kEveryInstance : kWholeInstances);
	rayQueryEXT query;
	rayQueryInitializeEXT(
	    query, rayScene, gl_RayFlagsNoneEXT,
	    seen, origin + frame.toShared.xyz, 0.0, direction, most);
	float share = HairAtBest() ? kCutOutShare : kCutOutShareOfHalf;
	while (rayQueryProceedEXT(query))
	{
		// Each triangle's sixteenths start at a place of its own, so that cards in line do not leave the same gaps.
		uint own = uint(rayQueryGetIntersectionPrimitiveIndexEXT(query, false)) * 2654435769u;
		if (fract(float(own >> 16u) / 65536.0 + float(place) / 16.0) >= share)
			continue;
		rayQueryConfirmIntersectionEXT(query);
		if (rayQueryGetIntersectionTEXT(query, false) < nearEnough)
			rayQueryTerminateEXT(query);
	}
	if (rayQueryGetIntersectionTypeEXT(query, true) != gl_RayQueryCommittedIntersectionTriangleEXT)
		return -1.0;
	uint met = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(query, true));
	if ((rayInstances[met].flags & kRayPassedBy) != 0u)
		counts = kPlantCounts;
	return rayQueryGetIntersectionTEXT(query, true);
}

// The nearest surface along a ray in render space, false for none: as it is drawn, back faces passed
// through but for a double-sided draw's, with gl_RayFlagsCullBackFacingTrianglesEXT, or from either side
// with gl_RayFlagsNoneEXT. It broadens as a pixel's view does with distance.
bool TraceNearest(vec3 origin, vec3 direction, float least, float most, uint faces, out RayHit hit)
{
	return TraceRay(
	    origin, direction, least, most, faces, kEveryInstance, length(origin) * frame.environment.y, 1.0,
	    hit);
}

// The least a light's ray is broad, in metres, which hair raises (lighting.glsl).
float leastShadowBreadth = 0.0;

// How broad a light's ray to a point in render space is: as a pixel is there, or that.
float ShadowBreadth(vec3 origin)
{
	return max(length(origin) * frame.environment.y, leastShadowBreadth);
}

// Whether a body stands within so many metres of a point in render space towards a light, whose direction
// is unit length. The point and the light are both outside every body, so one stands between them only
// where the way passes its middle.
bool BodyBlocks(vec3 origin, vec3 toLight, float end)
{
	for (uint body = 0u; body < uint(rayBodies.length()); ++body)
	{
		vec3 toBody = rayBodies[body].xyz - frame.toShared.xyz - origin;
		float along = dot(toBody, toLight);
		if (along > 0.0 && along < end && length(toBody - toLight * along) < rayBodies[body].w)
			return true;
	}
	return false;
}

// The share of a light that reaches a point in render space from within so many metres towards it, whose
// direction is unit length: none past a body, or an instance hit from either side, as the cascades draw
// both, by one ray that ends at the first it meets, no broader further on. Of the instances asked for, with panes'
// or without; what those leave of it is in paneTint.
float LightReaching(vec3 origin, vec3 toLight, float end, uint asked)
{
	RayHit hit;
	if (BodyBlocks(origin, toLight, end) ||
	    TraceRay(
	        origin, toLight, 0.0, min(end, kFarthestRay), gl_RayFlagsTerminateOnFirstHitEXT, asked,
	        ShadowBreadth(origin), 0.0, hit))
		return 0.0;
	return cameThrough;
}

#endif
