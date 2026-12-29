#include <jettison/audio/MusicPieces.h>

#include <format>
#include <stdexcept>
#include <string>

#include <jettison/reflect/Reflect.h>
#include <jettison/sim/DefinitionRegistry.h>

namespace Jettison::Audio
{
void RegisterMusicPieces()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<MusicPiece>("Audio.MusicPiece")
		    .Field<&MusicPiece::sound>("sound", Attribute::Saved)
		    .Field<&MusicPiece::tempo>("tempo", Attribute::Saved, kNotNegative)
		    .Field<&MusicPiece::firstBeat>("firstBeat", Attribute::Saved, kNotNegative);
		return true;
	}();
	(void)registered;
}


MusicPieces MusicPiecesOf(const Sim::DefinitionRegistry &definitions)
{
	MusicPieces pieces;
	const auto refuse = [](std::string_view name, std::string_view problem)
	{ throw std::runtime_error(std::format("{}/{}: {}", kMusicPieceDirectory, name, problem)); };
	for (const std::string &name : definitions.Names<MusicPiece>())
	{
		const MusicPiece &piece = *definitions.Find<MusicPiece>(name);
		if (piece.sound.empty())
			refuse(name, "names no sound");
		if (piece.tempo == 0.0)
			refuse(name, "says no tempo");
		if (!pieces.emplace(piece.sound, piece).second)
			refuse(name, std::format("another is of '{}' too", piece.sound));
	}
	return pieces;
}
} // namespace Jettison::Audio
