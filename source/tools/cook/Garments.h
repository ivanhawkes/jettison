#pragma once

#include <string>
#include <vector>

namespace Jettison::Geometry
{
class GltfFile;
}

namespace Jettison::Cook
{
// Looks over a model's garments (docs/clothes.md, "What can be wrong") for what the reader does not
// refuse. Throws std::runtime_error naming the model, the garment and the place, in Blender's axes, and
// saying what to do there, for one that would burst or cannot be meant: a size no garment has, a
// finished mesh that leaves the one it follows, or cloth that starts deep inside the body. Returns what
// else will not look right: a seam left open, cloth a little inside the body, a body with no rods, and
// one that stands out past them.
std::vector<std::string> CheckGarments(const Geometry::GltfFile &file);
} // namespace Jettison::Cook
