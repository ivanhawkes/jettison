// The overlay's push constants (render/Overlay.h, vulkan/OverlayRenderer.cpp's OverlayPushConstants),
// shared by its two stages.
layout(push_constant) uniform OverlayDraw
{
	// From the frame's pixels to clip space: the frame's projection times the draw's own transform.
	mat4 transform;
	// The draw's offset, in pixels, before the transform.
	vec2 translation;
	// Non-zero when the attachment encodes sRGB itself, so the colours, which are sRGB, are decoded.
	uint decodeSrgb;
	// A gradient's draw (Render::OverlayGradient): its shape, 0 linear, 1 radial, 2 conic; its point
	// and vector; its stops, a run of the gradient stops' buffer; and non-zero when it repeats.
	uint gradientShape;
	vec2 gradientPoint;
	vec2 gradientVector;
	uint firstStop;
	uint stopCount;
	uint repeating;
	// 1 when the texture is a layer saved, in the attachment's own format; 2 when it is a screen's image, which is sRGB
	// whatever that is.
	uint savedLayer;
} overlayDraw;
