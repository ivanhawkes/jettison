#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Cook
{
// The game's settings, at the source root (Settings.h).
inline constexpr std::string_view kGameSettingsName = "cook.yaml";

// The cook record, at the output root: the cook that wrote it, by its build ID, and its code that makes
// a picture's KTX 2, by a hash of its own, and each source by its path, with its cook key, its outputs
// and their bytes' hash, the files it references and a model's material names, whose library files are
// in its key.
inline constexpr std::string_view kRecordName = "cook-record.yaml";

// What a run did, by paths relative to the trees' roots.
struct CookReport
{
	std::vector<std::string> cooked;
	std::vector<std::string> skipped;
	std::vector<std::string> deleted;

	// Each names the file it refuses and why; the run failed when there is any.
	std::vector<std::string> refusals;
};

// Throws std::runtime_error naming both trees when the output is the source, lies inside it or holds
// it, by their weakly canonical paths: the cook would read its own outputs as sources, and a watch
// would see each record it writes as a change and cook forever. CookTree and WatchTree call it first.
void CheckTrees(const std::filesystem::path &source, const std::filesystem::path &output);

// Whether a path relative to the source has a hidden part, a name with a leading dot: no source, so
// neither cooked, referenced by a model nor watched. The source itself, ".", is not: a watch reports it
// for a change it lost, which may be any.
bool IsHidden(const std::filesystem::path &relative);

// Cooks the source tree into the output tree once (docs/dense-geometry-and-ray-tracing.md, "The
// cook"). A source's output is at its relative path: a model (.gltf, .glb) as the engine's GLB
// (Geometry::CookModel), or a MetaHuman's source (<name>.metahuman.yaml, MetaHuman.h) as <name>.glb
// made from the DNA it names, which are its references, its images KTX 2 inside it, with its collision
// file (docs/physics.md, "A model's collision shape") and its meshlet page file beside it
// (Geometry::CookMeshlets, <name>.meshlets), each of its materials binding the library material of
// its name, <name>.material.yaml under materials/ (copied as any file is), whose path its GLB carries
// (Geometry::LibraryMaterial), or, where its glTF material has a normal map or a material extension
// the file leaves unset (MaterialValues), a copy of the file with them,
// <model>--<name>.material.yaml beside the GLB, whose path it carries, the images it names cooked loose
// as .ktx2; an image (.png, .jpg, .jpeg, .tga) that no model references as .ktx2; anything else
// copied, a glTF under cinematics/, which is a sequence's camera, and an image under ui/, which RmlUi
// reads, among it.
// Last, for a model that a library material cuts out, <name>.opacity beside it (Geometry::BakeOpacity),
// a source of its own in the record, made of what the model, the material and its texture were cooked
// to. A settings file (cook.yaml at the root, or a source's name with .yaml after it) is no output, nor
// is a file a model references. Hidden files and directories (a leading dot) are not sources.
//
// A source whose cook key, the hash of its bytes, of each file it references, of the library files
// its materials' names find and of its settings layers, matches the record's, and whose outputs are
// the bytes the record says were written, is skipped. A record another cook wrote, by the build ID of
// the program cooking (the linker's hash of the whole binary, so any change to its code or a library
// it links), skips only loose images, and those while the code that makes them is the same: the rest is
// cooked again. An output the record names whose source has gone is deleted; no other file in the
// output is touched. Each output is written durably, to a partial file renamed into place
// (Core::WriteFileDurably), and the record last.
//
// A source the cook cannot take is refused, naming it, and the rest are cooked: a name that breaks
// the content-file rule (docs/coding-standards.md, "Content files"), a model that does not read, a
// reference out of the model's directory or with a hidden part, a model's image whose sides are not
// multiples of 4 (KHR_texture_basisu requires them), a material with no name or whose name the
// library has no file for or more than one, naming the model and the name, a library material that
// does not read or reads a set role the primitive it is on lacks (Geometry::CookModel), bad settings,
// two sources with one output (a file a model references has none, and a model keeps its outputs
// against a source that is not one). A refused source's outputs from an earlier run are kept. Throws
// std::runtime_error, before anything is cooked, for trees CheckTrees refuses, a source that is not a
// directory or a record that does not read.
//
// Symbolic links: either root may be one, and is resolved. In the source, a link to a file within the
// tree is a source like any other, a link to a directory within it is not walked (its files are
// sources at their own paths), and a link that leads out of the tree, file or directory, is refused,
// naming it: the watch cannot see what it leads to change, so the record would go stale. A model's
// reference that leads out of its directory through a link is refused as one by its path is
// (Core::FileWithin). In the output nothing is written or deleted through a link: a source whose
// output path has a link at or above it is refused, naming the link, and an output whose directories
// hold one is not deleted but reported as a refusal, its record entry kept to try again.
CookReport CookTree(const std::filesystem::path &source, const std::filesystem::path &output);
} // namespace Jettison::Cook
