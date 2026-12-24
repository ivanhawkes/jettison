// The depth pyramid (docs/rendering.md, "Occlusion culling"): the farthest depth the depth prepass left
// in each tile of the view, in levels of ever larger tiles, and the test of a sphere against it. The
// task stage runs the test (meshlet.task) and depth_pyramid.comp builds the levels; the render suite
// checks both rules on the CPU, as render/DepthPyramid.h compiles this as C++, so it is written in the
// subset of GLSL that meshlet_cull.glsl is.

#ifndef JETTISON_DEPTH_PYRAMID_GLSL
#define JETTISON_DEPTH_PYRAMID_GLSL

// The most levels: a texel of the last covers 16,384 pixels, so up to that size one texel holds the
// whole view, and past it a sphere that wants a coarser level is drawn.
const uint kPyramidLevels = 14u;

// A texel of the finest level covers two pixels along each axis, and one of each level after it two of
// the level before: a texel of level n covers 2^(n + kPyramidFinestShift) pixels.
const uint kPyramidFinestShift = 1u;

// How much larger than it is a sphere is taken to be, as a share of its distance and radius: past a
// float's rounding in the transforms and the rasteriser's depth, which would hide a surface level with
// what hides it.
const float kPyramidSlack = 1.0e-4f;

// The pixels a sphere's extent on the screen is widened by at each side: past the rasteriser's
// snapping of vertices to its subpixel grid.
const float kPyramidMargin = 1.0f;

// The meshlets a pass draws of those the view keeps (Render::MeshletOcclusion): all of them; the ones
// the last frame's pyramid does not hide, before this frame's is built; the rest that this frame's
// does not hide, after it; or every one this frame's does not hide.
const uint kOcclusionOff = 0u;
const uint kOcclusionEarly = 1u;
const uint kOcclusionLate = 2u;
const uint kOcclusionShown = 3u;

// frame.glsl's pyramids: this frame's and the last's.
const uint kPyramidNow = 0u;
const uint kPyramidLast = 1u;

// A pyramid and the camera that drew it: the frame's render space to that camera's view space; the
// projection's scales along x and y (x, y), its near plane (z) and 1 where there is a pyramid, 0 where
// there is none and nothing is hidden (w); and its buffer's address, low word first (x, y).
struct PyramidView
{
	mat4 view;
	vec4 lens;
	uvec4 address;
};

// Where a sphere is in a pyramid: the finest level at most two of whose texels along each axis hold its
// extent; the first and last of them (x and y, z and w); and the depth of its nearest
// point. A sphere the pyramid cannot hide, as it reaches the near plane, is off the screen or there is
// no pyramid, has a depth nearer than any.
struct PyramidFootprint
{
	uint level;
	uvec4 texels;
	float nearest;
};

// Reversed depth is 1 at the near plane.
const float kPyramidNeverHidden = 2.0f;

PyramidFootprint PyramidFootprintOf(vec4 sphere, PyramidView view, vec2 viewport)
{
	PyramidFootprint footprint;
	footprint.level = 0u;
	footprint.texels = uvec4(0u);
	footprint.nearest = kPyramidNeverHidden;

	vec4 centre = view.view * vec4(sphere.x, sphere.y, sphere.z, 1.0f);
	float radius = sphere.w + kPyramidSlack * (length(vec3(centre)) + sphere.w);
	float front = -centre.z - radius;
	float back = -centre.z + radius;
	if (view.lens.w == 0.0f || front <= view.lens.z)
		return footprint;

	// The sides of the box about the sphere, each over the depth that takes it furthest out: no smaller
	// than the sphere's own outline.
	float left = (centre.x - radius) / (centre.x < radius ? front : back) * view.lens.x;
	float right = (centre.x + radius) / (centre.x > -radius ? front : back) * view.lens.x;
	float below = (centre.y - radius) / (centre.y < radius ? front : back) * view.lens.y;
	float above = (centre.y + radius) / (centre.y > -radius ? front : back) * view.lens.y;
	float firstX = (min(left, right) * 0.5f + 0.5f) * viewport.x - kPyramidMargin;
	float lastX = (max(left, right) * 0.5f + 0.5f) * viewport.x + kPyramidMargin;
	float firstY = (min(below, above) * 0.5f + 0.5f) * viewport.y - kPyramidMargin;
	float lastY = (max(below, above) * 0.5f + 0.5f) * viewport.y + kPyramidMargin;
	if (lastX < 0.0f || lastY < 0.0f || firstX >= viewport.x || firstY >= viewport.y)
		return footprint;
	uint x0 = uint(max(firstX, 0.0f));
	uint y0 = uint(max(firstY, 0.0f));
	uint x1 = uint(min(lastX, viewport.x - 1.0f));
	uint y1 = uint(min(lastY, viewport.y - 1.0f));

	uint size = max(x1 - x0, y1 - y0);
	uint shift = kPyramidFinestShift;
	if (size > (1u << kPyramidFinestShift))
		shift = uint(findMSB(size - 1u)) + 1u;

	// A level finer still where the extent lies in two of its texels, which hides more.
	uint finer = max(shift, kPyramidFinestShift + 1u) - 1u;
	if ((x1 >> finer) - (x0 >> finer) <= 1u && (y1 >> finer) - (y0 >> finer) <= 1u)
		shift = finer;
	if (shift - kPyramidFinestShift >= kPyramidLevels)
		return footprint;
	footprint.level = shift - kPyramidFinestShift;
	footprint.texels = uvec4(x0 >> shift, y0 >> shift, x1 >> shift, y1 >> shift);
	footprint.nearest = view.lens.z / front;
	return footprint;
}

// A texel's place in the pyramid's buffer. A level is its first texel's place (x) and its width and
// height (y, z), rows one after another.
uint PyramidTexel(uvec4 level, uint x, uint y)
{
	return level.x + y * level.y + x;
}

// Whether what the pyramid holds hides the sphere, given the farthest depth of its texels: strictly, so
// a surface level with the one in front of it is drawn, as it is with no culling.
bool PyramidHides(PyramidFootprint footprint, float farthest)
{
	return footprint.nearest < farthest;
}

#endif
