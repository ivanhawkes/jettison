#version 450

// A table of 4,096 in the program, looked up by the pixel and three beside it: what hung an RTX 5070 Ti
// (docs/faults-of-others.md). ConstantTableTests.cpp says what each pixel is to hold.
const uint kSide = 64u;

#define ENTRY(i) vec4(float(i), float(i) * 0.5, 1.0, 1.0 / (float(i) + 1.0))
#define FOUR(i) ENTRY(i), ENTRY(i + 1), ENTRY(i + 2), ENTRY(i + 3)
#define SIXTEEN(i) FOUR(i), FOUR(i + 4), FOUR(i + 8), FOUR(i + 12)
#define SIXTY_FOUR(i) SIXTEEN(i), SIXTEEN(i + 16), SIXTEEN(i + 32), SIXTEEN(i + 48)
#define TWO_FIFTY_SIX(i) SIXTY_FOUR(i), SIXTY_FOUR(i + 64), SIXTY_FOUR(i + 128), SIXTY_FOUR(i + 192)
#define THOUSAND(i) TWO_FIFTY_SIX(i), TWO_FIFTY_SIX(i + 256), TWO_FIFTY_SIX(i + 512), TWO_FIFTY_SIX(i + 768)
const vec4 kTable[kSide * kSide] =
    vec4[](THOUSAND(0), THOUSAND(1024), THOUSAND(2048), THOUSAND(3072));

layout(location = 0) out vec4 outColor;

void main()
{
	uvec2 low = uvec2(gl_FragCoord.xy);
	uvec2 high = min(low + 1u, kSide - 1u);
	outColor = kTable[low.y * kSide + low.x] + kTable[low.y * kSide + high.x] +
	           kTable[high.y * kSide + low.x] + kTable[high.y * kSide + high.x];
}
