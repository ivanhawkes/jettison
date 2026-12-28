#include <jettison/net/Records.h>

#include <cmath>

namespace Jettison::Net
{
std::chrono::milliseconds UnseenFor(double distance, double agility, double angle)
{
	const std::chrono::duration<double, std::milli> unseen =
	    std::chrono::duration<double>{std::sqrt(2.0 * angle * distance / agility)};

	// A thing that cannot turn is never out of place; asked so, a NaN is no time to convert either.
	if (!(unseen < std::chrono::duration<double, std::milli>{kWhenChanged}))
		return kWhenChanged;
	return std::chrono::duration_cast<std::chrono::milliseconds>(unseen);
}
} // namespace Jettison::Net
