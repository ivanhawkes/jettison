#include <jettison/ui/Amount.h>

#include <algorithm>
#include <array>

#include <jettison/reflect/Reflect.h>

namespace Jettison::Ui
{
namespace
{
double ShareOfAmount(const void *pValue, double /*gameSeconds*/)
{
	const Amount &amount = *static_cast<const Amount *>(pValue);
	const double room = amount.most - amount.least;
	return room > 0.0 ? std::clamp((amount.now - amount.least) / room, 0.0, 1.0) : 0.0;
}


double LeftOfWait(const void *pValue, double gameSeconds)
{
	return std::max(static_cast<const Wait *>(pValue)->ends - gameSeconds, 0.0);
}


double ShareOfWait(const void *pValue, double gameSeconds)
{
	const Wait &wait = *static_cast<const Wait *>(pValue);
	const double length = wait.ends - wait.began;
	return length > 0.0 ? std::clamp((wait.ends - gameSeconds) / length, 0.0, 1.0) : 0.0;
}


constexpr std::array kOfAmount{WorkedOut{"share", ShareOfAmount}};
constexpr std::array kOfWait{WorkedOut{"left", LeftOfWait}, WorkedOut{"share", ShareOfWait}};
} // namespace


std::span<const WorkedOut> WorkedOutOf(const entt::meta_type &type)
{
	if (type == entt::resolve<Amount>())
		return kOfAmount;
	if (type == entt::resolve<Wait>())
		return kOfWait;
	return {};
}


void RegisterAmountTypes()
{
	static const bool registered = []
	{
		Reflect::RegisterType<Amount>("Ui.Amount")
		    .Field<&Amount::now>("now")
		    .Field<&Amount::least>("least")
		    .Field<&Amount::most>("most");
		Reflect::RegisterType<Wait>("Ui.Wait").Field<&Wait::began>("began").Field<&Wait::ends>("ends");
		return true;
	}();
	(void)registered;
}
} // namespace Jettison::Ui
