#version 450

// A fixture of the render suite (MaterialCacheTests), no program of the test content's: the debug
// lines' fragment stage as a masked program's, which declares the bit of its masked variant as
// mesh.frag does (Render::kAlphaTestVariantConstant), at bit 0, so the material cache pairs it with
// the masked depth programs of its mount. It draws no coverage: the suite builds its pipelines and
// draws nothing.
layout(constant_id = 2) const uint kAlphaTestVariant = 0u;

layout(location = 0) in vec4 fragColor;

layout(location = 0) out vec4 outColor;

void main()
{
	// Read, so the module declares it.
	outColor = kAlphaTestVariant == 0u ? fragColor : vec4(0.0);
}
