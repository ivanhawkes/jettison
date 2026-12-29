#pragma once

#include <cstdint>
#include <string_view>

#include <jettison/audio/AudioSystem.h>

namespace Jettison::Sim
{
class DefinitionRegistry;
}

namespace Jettison::Audio
{
// A MusicPiece is a definition (Sim::DefinitionRegistry) under "defs/music", so a mod changes one as it
// does any.
//
//   version: 1
//   sound: audio/music/drift.flac
//   tempo: 120
//   firstBeat: 0.25
inline constexpr std::string_view kMusicPieceDirectory = "defs/music";
inline constexpr std::uint32_t kMusicPieceVersion = 1;

// Registers MusicPiece with Reflect. Safe to call again.
void RegisterMusicPieces();

// Every one loaded in the registry, by its sound, for AudioOptions::pieces. Throws std::runtime_error
// naming the definition for one with no sound or no tempo, or of a sound another is of.
MusicPieces MusicPiecesOf(const Sim::DefinitionRegistry &definitions);
} // namespace Jettison::Audio
