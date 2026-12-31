#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/math/Wave.h>

namespace Jettison::Geometry
{
// Materials are data (docs/rendering.md, "Materials and programs"): a file names a shader
// program, sets its parameters, fills its texture slots, and may drive parameters from time. The
// program says what it takes in a descriptor beside its SPIR-V, shaders/<program>.program.yaml, so
// a material is checked against the program it names when it loads, not when it draws. They are
// geometry's, not the renderer's, so the cook reads a material file as the renderer does.
//
// The program format's limits. On the device a material is a block in the frame's material buffer:
// an index into the texture table for each of its kMaterialTextureSlots slots, in the program's slot
// order, then the mesh's sets it reads (MaterialSets), then its parameters as vec4s, in the program's
// parameter order (assets/shaders/include/material_block.glsl, which repeats the slot count). The
// table is one descriptor array, so the slot count is not the descriptor layout's.
constexpr std::size_t kMaterialTextureSlots = 48;
constexpr std::size_t kMaxMaterialParameters = 32;
constexpr std::uint32_t kMaxParameterComponents = 4;
// A program's variants are bits of one 32-bit mask (ProgramVariant).
constexpr std::size_t kMaxProgramVariants = 32;
constexpr std::uint32_t kMaterialFormatVersion = 1;
constexpr std::uint32_t kProgramFormatVersion = 1;

// What an empty texture slot samples: white for a colour multiplied in, black for one added, a
// flat tangent-space normal for a normal map.
enum class TextureFallback : std::uint8_t
{
	White,
	Black,
	FlatNormal,
};

// A parameter is a vec4 of which a program may use only the first `components`. The `range`, when it
// has one, is the least and greatest value of each of those components (a material's value, and an
// animated one's from and to, outside it is refused); with none, they may be any finite number. A
// component equal to the default is always taken, so an infinite default (a volume's attenuation
// distance) can be restated.
struct ProgramParameter
{
	std::string name;
	glm::vec4 defaultValue{0.0f};
	std::uint32_t components{kMaxParameterComponents};
	std::optional<glm::vec2> range;
};

struct ProgramTexture
{
	std::string name;
	TextureFallback fallback{TextureFallback::White};

	// For a texture the program lays by the metre along the model's axes, and not by the mesh's
	// coordinates, the parameter whose first value is its repeats a metre: what its levels are streamed
	// by.
	std::string repeats;
};

// How a program's surfaces meet what is behind them (docs/rendering-effects.md, "Transparency"). An
// opaque one covers it and lays down depth, in the opaque pass's batches, front to back. A
// transparent one is drawn after the sky, sorted back to front with the frame's other transparent
// draws, tested against the depth and not writing it, and casts no shadow: its fragment stage writes
// the light it adds and, as a second output, what it lets through of what is behind it, by colour.
// A refractive one is drawn among the transparent draws, in their order and on their terms but for its
// back faces, which it culls whatever its material says: it reads what it lets through from a copy of
// the opaque surfaces taken before them, refracted, and covers what is behind it with its one output.
// A masked one (glTF's MASK) is opaque where its alpha passes a test and absent elsewhere: drawn with
// the opaque surfaces, and in the depth prepass and the cascades by programs of their own that test it
// (docs/rendering.md, "Alpha-tested materials"). Those compute mesh.frag's coverage from mesh's
// layout, so only mesh can be masked (kMaskedProgram), and it lays out its base colour and alphaTest
// as they read them, or ReadProgram refuses it.
enum class ProgramBlend : std::uint8_t
{
	Opaque,
	Transparent,
	Refractive,
	Masked,
};

// A part of a program a material pays for only when it uses it, as mesh's principled lobes are
// (docs/rendering.md, "Program variants"). Each is a bit of the mask the program's stages read as
// specialisation constant 0, in the order the program lists them, and a material uses one when it
// gives any of its parameters a value other than the default, animates one, or fills any of its
// texture slots. The parameters' defaults must therefore leave the part with nothing to do. A variant
// whose blend is not Opaque gives a material that uses it its blend in place of the program's, as
// mesh's transmission makes it refractive; one that is double-sided makes the material so
// (DoubleSided).
struct ProgramVariant
{
	std::string name;
	std::vector<std::string> parameters;
	std::vector<std::string> textures;
	ProgramBlend blend{ProgramBlend::Opaque};
	bool doubleSided{false};
};

// How a ray that hits a surface of a program's reads its material, since it is shaded there by the
// reflecting surface's program and not its own (assets/shaders/include/reflections.glsl; kHit* in
// material_block.glsl). By its layout: Surface has mesh's first five parameters and first four slots,
// Triplanar mesh_triplanar's, Glow unlit's, Ground ground's. Any other's is Plain, a matt surface of
// its first parameter's and first slot's colour. Leaf is no program's, but a material's of a Surface
// one that uses its `through`. Pane is glass's, which no ray is mirrored by but a light's is tinted by,
// its first parameter and slot the share of the light it lets by, by colour.
enum class ProgramHit : std::uint8_t
{
	Plain,
	Surface,
	Triplanar,
	Glow,
	Ground,
	Leaf,
	Pane,
};

// shaders/<program>.program.yaml.
struct ProgramDefinition
{
	ProgramBlend blend{ProgramBlend::Opaque};

	// Its fragment stage leaves out a draw's faded pixels as the depth prepass does (fade_in.glsl's
	// FadedOut, docs/rendering.md, "Fading in what loads late"). A draw with a material whose program
	// does not is whole from its first frame, so the two passes draw the same pixels.
	bool fades{false};

	// Its fragment stage lays the air of the body it draws over that body's surface, which nothing
	// after it then does (docs/rendering.md, "Haze").
	bool ownAir{false};

	// Its surface looks different from frame to frame with nothing of it moving, as water's does by its
	// waves, so temporal anti-aliasing keeps only a few frames of its history
	// (Render::kRestlessHistory).
	bool restless{false};

	// Its fragment stage reads each texture through the mesh's texture coordinate set its slot names,
	// or by the metre (ProgramTexture::repeats), as they are, so a draw's size says which of a
	// texture's levels it samples, and a texture's finer levels are read only once a draw is near
	// enough to show them (docs/rendering.md, "Streaming textures"). A program that does not, one that
	// projects its textures or moves the coordinates further than a level, has its textures' every
	// level read for any draw.
	bool streams{false};

	// Its surfaces' back faces are drawn, as glass's are, so a canopy is seen from inside; otherwise a
	// material's are culled unless a variant it uses is double-sided (DoubleSided).
	bool doubleSided{false};

	// Its geometry stands before what is seen of it, whose depth a prepass of its own lays
	// (<program>_prepass); it is then lit where its object is the one the prepass left, and marks no
	// stencil.
	bool laysDepth{false};

	// It is a particle's picture and no mesh's: a sheet of frames (particle_sheet.glsl), which the
	// renderer draws an emitter's particles by with programs of its own.
	bool particles{false};
	ProgramHit hit{ProgramHit::Plain};
	std::vector<ProgramParameter> parameters;
	std::vector<ProgramTexture> textures;
	std::vector<ProgramVariant> variants;
};

struct MaterialParameter
{
	std::string name;
	glm::vec4 value{0.0f};
};

// The one slot a screen can be named in, and the parameter of the same name (rgb: colour, a: intensity)
// its brightness scales: a screen gives its own light.
inline constexpr std::string_view kScreenSlot = "emissive";

struct MaterialTexture
{
	std::string slot;

	// A virtual path (assets/, through the VFS), or empty for a slot that names a screen.
	std::string path;

	// In place of a path, in the slot kScreenSlot alone: the place a screen is shown at, by which an
	// entity says which screen it shows there (Scene::ScreensComponent; docs/rendering.md, "A screen
	// in the world").
	std::string screen;

	// The role of the mesh's texture coordinate set it is read through (docs/rendering.md, "Texture
	// coordinate sets"); kDefaultTexCoordRole when empty.
	std::string uv;
};

// A parameter that moves between two values with presentation time. It replaces any static value
// the material gives the same parameter.
struct AnimatedParameter
{
	std::string name;
	Math::Wave wave{Math::Wave::Sine};

	// Seconds per cycle, above zero.
	double period{1.0};

	// Where in its cycle the wave starts, in cycles.
	double phase{0.0};
	glm::vec4 from{0.0f};
	glm::vec4 to{1.0f};
};

// The light of one heat in a particle's sheet (docs/rendering-effects.md, "The colour of fire"): its
// colour, linear, or a black body's of so many kelvin, and its brightness.
struct HeatStop
{
	// The heat, from 0, none, to 1, the most in the sheet.
	float at{1.0f};
	std::optional<glm::vec3> color;
	std::optional<float> kelvin;
	float nits{0.0f};
};

// The even heats a ramp of stops is worked out at for the shader, and the most stops one has.
inline constexpr std::size_t kHeatSteps = 16;
inline constexpr std::size_t kMostHeatStops = 8;

// materials/<class>/<name>.material.yaml.
struct MaterialDefinition
{
	std::string program;
	std::vector<MaterialParameter> parameters;
	std::vector<MaterialTexture> textures;
	std::vector<AnimatedParameter> animated;

	// The role of the mesh's colour set the program multiplies by; kDefaultColorRole when
	// empty.
	std::string vertexColor;

	// Of a particle's picture alone: what each heat in its sheet looks like as a particle begins, and
	// as it ends, which is the same for none.
	std::vector<HeatStop> heat;
	std::vector<HeatStop> heatEnd;
};

// The colour of the light a flame's material throws: the mean of its ramps' light over the even heats,
// the low ones counting for more, linear, its brightest channel 1. Throws Serialise::FormatError naming
// the material for one with no heat, or none that gives light, or a ramp that is no ramp.
glm::vec3 FlameColor(const MaterialDefinition &material, std::string_view name);

// Registers what a material or program file holds, as reading or writing one does. Safe to call again.
void RegisterMaterialTypes();

// Registers Math::Wave for the files that name one, a material's and a scene's, under "Math.Wave", once
// however often it is called.
void RegisterWave();

// The colour a black body of so many kelvin glows with, linear, its brightest channel 1; what lies
// outside the display's colours is brought to their edge.
glm::vec3 BlackBodyColor(float kelvin);

// Read and written through Serialise::YamlArchive; reading also checks what the format alone does
// not: a program is named, names are not repeated, periods are positive, a program is within the
// format's limits, its parameters' ranges are finite, ordered and hold their defaults, and its
// variants name its own parameters and slots. Throws
// Serialise::FormatError naming the file.
ProgramDefinition ReadProgram(std::string_view text, std::string_view name);

std::string WriteProgram(const ProgramDefinition &program);

MaterialDefinition ReadMaterial(std::string_view text, std::string_view name);

std::string WriteMaterial(const MaterialDefinition &material);

// A material's blend: its program's, or that of a variant it uses whose blend is not Opaque,
// Transparent over Refractive, since a blended surface covers what is behind it with whatever light it
// sends, refracted or not, and either over Masked, which picks the pass: a masked material that lets
// light through is drawn refracting, but still cut out, as glTF has MASK and
// transmission together (mesh.frag).
ProgramBlend BlendOf(const ProgramDefinition &program, std::uint32_t variants);

// The one program a material can be masked by: the masked depth programs compute its fragment stage's
// coverage (alpha_test.glsl's MaskedCoverage, of the texel they read), which no other's is held to, so
// another's material could be cut out by one alpha in its colour and by another in its depth. The
// material cache refuses a masked program of another name, and draws mesh's masked materials opaque
// where its files are not one build's (MaterialCache::UnpairedCoverage).
inline constexpr std::string_view kMaskedProgram = "mesh";

// Whether a material of the program can be masked: its blend, or a variant's, is Masked.
bool CanBeMasked(const ProgramDefinition &program);

// Whether a material's back faces are drawn, lit from their own side (glTF's doubleSided): its program
// is double-sided, or a variant it uses is. A refractive material's never are (ProgramBlend).
bool DoubleSided(const ProgramDefinition &program, std::uint32_t variants);

// Whether a material reads the copy of the opaque surfaces: its program's blend, or a variant's it
// uses, is Refractive, whatever blend BlendOf gives it, so a blended surface that lets light through is
// drawn in a frame that takes the copy.
bool ReadsOpaqueCopy(const ProgramDefinition &program, std::uint32_t variants);

// A material bound to its program: everything a draw needs, by binding and by parameter index.
struct ResolvedMaterial
{
	struct Animation
	{
		std::size_t parameter{0};
		Math::Wave wave{Math::Wave::Sine};
		double period{1.0};
		double phase{0.0};
		glm::vec4 from{0.0f};
		glm::vec4 to{1.0f};

		// Whether it is of the material's own light, which is eased where flashing is held down.
		bool glows{false};

		// Whether it is emissiveStrength, which multiplies emissive's luminance.
		bool strength{false};
	};

	// The place it shows a screen at (MaterialTexture::screen), the binding the screen's image takes
	// and the parameter its brightness scales.
	struct Screen
	{
		std::string place;
		std::size_t binding{0};
		std::size_t parameter{0};
	};

	// The program's parameters, in its order: the material's value, or the program's default.
	std::vector<glm::vec4> parameters;
	std::vector<Animation> animations;

	// Per binding, the texture's virtual path, or empty for the slot's fallback, and the role of the
	// set it reads, empty for the default.
	std::array<std::string, kMaterialTextureSlots> textures;
	std::array<TextureFallback, kMaterialTextureSlots> fallbacks{};
	std::array<std::string, kMaterialTextureSlots> uvRoles;

	// Its repeats a metre where the program lays it so (ProgramTexture::repeats), or 0.
	std::array<float, kMaterialTextureSlots> repeats{};
	std::string vertexColorRole;

	// The program's variants it uses, one bit each in the program's order (ProgramVariant).
	std::uint32_t variants{0};
	ProgramHit hit{ProgramHit::Plain};

	// Its heats' light in nits, linear, at kHeatSteps even heats from none to the most: as a particle
	// begins, then as it ends. Empty for a material that names none.
	std::vector<glm::vec4> heat;

	// Its binding's path is empty and its fallback Black, whatever the slot's is, so whatever reads the
	// material without a draw's own screen reads it off.
	std::optional<Screen> screen;
};

// Which of a mesh's sets a material reads, as its block holds them (material_block.glsl): the texture
// coordinate set each slot samples through, the sets the vertex stage fetches, one bit a set, the
// colour set it multiplies by, none for white, and the colour set that holds the skin's thickness
// behind each vertex (kThicknessRole, J105), none where the cook baked none.
struct MaterialSets
{
	// What a slot that reads no set holds, which the shader reads as zeros.
	static constexpr std::uint8_t kNoSet = 0xF;

	std::array<std::uint8_t, kMaterialTextureSlots> slotSets = []
	{
		std::array<std::uint8_t, kMaterialTextureSlots> none{};
		none.fill(kNoSet);
		return none;
	}();
	std::uint32_t texCoordMask{0};
	std::optional<std::uint32_t> color;
	std::optional<std::uint32_t> thickness;
};

// A material bound to a mesh: its roles found among the mesh's, given in set order (an empty one
// names none). Only a slot that holds a texture reads a set. A role the material names that the mesh
// lacks throws std::runtime_error naming the material and the role; the default role the mesh lacks
// is read as nothing, zeros for a texture coordinate and white for a colour, as a mesh without the
// attribute always was.
MaterialSets ResolveSets(
    const ResolvedMaterial &material, std::span<const std::string> texCoordRoles,
    std::span<const std::string> colorRoles, std::string_view name);

// The program's defaults, for a draw that names no material.
ResolvedMaterial ResolveDefaults(const ProgramDefinition &program);

// Throws Serialise::FormatError for a parameter or texture slot the program does not have, and for a
// parameter's value, or an animated one's from or to, that is not finite or is outside its range.
ResolvedMaterial ResolveMaterial(
    const ProgramDefinition &program, const MaterialDefinition &material, std::string_view name);

// The material's parameters at a presentation time in seconds, appended to `out`. The time is a
// double, and the wave is reduced to its cycle in double before anything is a float, so a session
// hours long moves as smoothly as its first minute. Calm, what glows is eased as the lights are where
// flashing is held down (Math::Calmed).
void EvaluateParameters(
    const ResolvedMaterial &material, double time, std::vector<glm::vec4> &out, bool calm = false);

// Whether a material's surface may mirror the scene by a ray (docs/rendering.md, "Reflections by
// rays"), for the ray programs to leave out what traces and lights it. Hair never does, nor skin but an
// eye's, whose cornea is a mirror; a clear coat may; and else a surface laid out as mesh's (ProgramHit)
// does not where its roughness, by no map and never animated, is at or over its reflectionRoughness, or
// `reach` times that where glossy reflections reach further, which shows the same. Smooth hair on a
// mesh with no tangents, which the cook makes for any that has texture coordinates, draws as a plain
// surface and mirrors the environment alone.
bool MayMirror(const ProgramDefinition &program, const ResolvedMaterial &material, float reach = 1.0f);

// Whether a light's ray that meets the material's surface goes on with the colour the surface gives it
// (docs/rendering.md, "Coloured shadows"): a transparent one's whose program says how a ray reads it,
// as glass's or as mesh's, but one that only darkens what is behind it, black and reflecting nothing,
// which is a shadow painted on.
bool TintsLight(const ProgramDefinition &program, const ResolvedMaterial &material);

// What the material, on a mesh whose sets it reads so, reads of what the mesh's vertices hand on, as
// vertex_reads.glsl's bits: a colour the mesh has, sets past the first, the scale on a glow it may
// have, and the tangents a normal map or a lobe wants. All of them for a surface not laid out as mesh's
// (ProgramHit).
std::uint32_t VertexReads(
    const ProgramDefinition &program, const ResolvedMaterial &material, const MaterialSets &sets);
} // namespace Jettison::Geometry
