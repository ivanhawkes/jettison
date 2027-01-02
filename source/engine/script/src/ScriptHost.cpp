#include <jettison/script/ScriptHost.h>

#include <jettison/core/Bytes.h>
#include <jettison/core/Config.h>
#include <jettison/core/Log.h>
#include <jettison/core/Text.h>
#include <jettison/math/Integer.h>
#include <jettison/platform/Cores.h>
#include <jettison/platform/Crash.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/script/Files.h>
#include <jettison/script/Midi.h>
#include <jettison/script/Screens.h>
#include <jettison/script/ScriptEvents.h>
#include <jettison/serialise/Binary.h>
#include <jettison/sim/CommandQueue.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/Events.h>
#include <jettison/sim/Reason.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/vfs/FileSystem.h>

#include <jettison_wamr_print.h>
#include <wasm_export.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <format>
#include <map>
#include <mutex>
#include <ranges>
#include <set>
#include <thread>

#include "Bindings.h"
#include "Severities.h"

namespace Jettison::Script
{
namespace
{
constexpr Core::Category kScript{"script"};
constexpr const char *kHostModule = "jettison";

// The interpreter's operand stack and call frames, a call's.
constexpr std::uint32_t kStackBytes = 64 * 1024;

// The host's heap in a handler's memory, where an event is copied for it.
constexpr std::uint32_t kHeapBytes = 64 * 1024;

// A Wasm page.
constexpr std::uint64_t kPageBytes = 64 * Core::kKibibyte;

// The traps a script logs one by one before the rest are counted.
constexpr std::uint64_t kTrapsLogged = 10;

// How often the watchdog looks at the call running.
constexpr std::chrono::milliseconds kWatchPeriod{5};


// What the host writes over a command a script sends, wherever the command holds it: its fields,
// the classes they nest and the elements of its arrays, at any depth.
//   - Each Sim::Controller becomes the sender the game gives for the call, since a game may read a
//     sender anywhere in a command.
//   - Each Sim::Reason's key, which the script gives as the name of one of its own reasons,
//     becomes reason.script.<script>.<name>, so a script words only its own reasons and cannot
//     give an engine module's or another script's (docs/decisions.md, "Simulation"). An empty key
//     is no reason, and stays empty.
struct Stamping
{
	const std::optional<Sim::Controller> &sender;
	std::string_view script;
	std::string_view command;
};

constexpr std::string_view kScriptReasons = "reason.script.";


// A reason's name as a key's last part, in snake case as a module's enumerators are named.
bool IsReasonName(std::string_view name)
{
	return !name.empty() &&
	       std::ranges::all_of(
	           name,
	           [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}


// Whether a value of the type may hold what Stamp writes.
bool MayHoldStamped(const entt::meta_type &type)
{
	return type == entt::resolve<Sim::Controller>() || type == entt::resolve<Sim::Reason>() ||
	       type.is_sequence_container() ||
	       (type.is_class() && type.data().begin() != type.data().end());
}


void Stamp(entt::meta_any &object, const Stamping &stamping);


// Throws BindingError, naming the command, for a controller met with no sender to set, or a reason
// whose name is not a key's last part.
void StampValue(entt::meta_any &value, const Stamping &stamping)
{
	if (value.type() == entt::resolve<Sim::Controller>())
	{
		if (!stamping.sender)
			throw BindingError{std::format(
			    "Script: a '{}' names its sender, and the host gives scripts none to send as",
			    stamping.command)};
		if (!value.assign(*stamping.sender))
			throw BindingError{
			    std::format("Script: the sender of a '{}' could not be set", stamping.command)};
	}
	else if (auto *pReason = value.try_cast<Sim::Reason>())
	{
		if (pReason->key.empty())
			return;
		if (!IsReasonName(pReason->key))
			throw BindingError{std::format(
			    "Script: a '{}' gives the reason '{}', which is not a reason's name: lower-case "
			    "letters, digits and underscores",
			    stamping.command, pReason->key)};
		pReason->key = std::format("{}{}.{}", kScriptReasons, stamping.script, pReason->key);
	}
	else if (value.type().is_sequence_container())
		for (entt::meta_any element : value.as_sequence_container())
			StampValue(element, stamping);
	else
		Stamp(value, stamping);
}


void Stamp(entt::meta_any &object, const Stamping &stamping)
{
	// An enumeration's enumerators are its data too, so only a class's fields are walked.
	if (!object.type().is_class())
		return;
	for (const auto &[id, field] : object.type().data())
	{
		if (!MayHoldStamped(field.type()))
			continue;
		entt::meta_any value = field.get(object);
		StampValue(value, stamping);
		if (!field.set(object, value))
			throw BindingError{std::format(
			    "Script: what the host writes over a '{}' could not be set", stamping.command)};
	}
}


// WAMR's messages, a line at a time: os_printf is called with pieces of a line.
int PrintToLog(const char *format, va_list arguments)
{
	thread_local std::string line;
	std::array<char, 512> buffer{};
	va_list copy;
	va_copy(copy, arguments);
	const int written = std::vsnprintf(buffer.data(), buffer.size(), format, copy);
	va_end(copy);
	if (written <= 0)
		return written;
	line.append(
	    buffer.data(), std::min<std::size_t>(static_cast<std::size_t>(written), buffer.size() - 1));
	for (std::size_t end = line.find('\n'); end != std::string::npos; end = line.find('\n'))
	{
		if (end > 0)
			Core::Log(
			    Core::Severity::Warning, kScript, "WAMR: {}", std::string_view{line}.substr(0, end));
		line.erase(0, end + 1);
	}
	return written;
}


void LogNative(
    wasm_exec_env_t environment, std::int32_t severity, const char *pText, std::uint32_t size);


double InputNative(wasm_exec_env_t environment, const char *pName, std::uint32_t size);


void SendNative(wasm_exec_env_t environment, std::uint32_t offset);


std::uint32_t ReadNative(wasm_exec_env_t environment, std::uint32_t entity);


std::uint32_t FindNative(
    wasm_exec_env_t environment, std::uint32_t after, std::uint32_t offset, std::uint32_t capacity);


std::uint32_t CallNative(wasm_exec_env_t environment, std::uint32_t offset);


void StoreNative(
    wasm_exec_env_t environment, const char *pKey, std::uint32_t keySize, const std::byte *pData,
    std::uint32_t size);


std::int32_t LoadNative(
    wasm_exec_env_t environment, const char *pKey, std::uint32_t keySize, std::byte *pBuffer,
    std::uint32_t capacity);


void SettingStoreNative(
    wasm_exec_env_t environment, const char *pKey, std::uint32_t keySize, const std::byte *pData,
    std::uint32_t size);


std::int32_t SettingLoadNative(
    wasm_exec_env_t environment, const char *pKey, std::uint32_t keySize, std::byte *pBuffer,
    std::uint32_t capacity);


double TimeSecondsNative(wasm_exec_env_t environment);


std::uint64_t TimeStepNative(wasm_exec_env_t environment);


void TimerStartNative(
    wasm_exec_env_t environment, const char *pName, std::uint32_t size, double seconds,
    std::int32_t repeats);


void TimerStopNative(wasm_exec_env_t environment, const char *pName, std::uint32_t size);


std::int32_t ScreenOpenNative(
    wasm_exec_env_t environment, const char *pDocument, std::uint32_t documentSize, const char *pPlace,
    std::uint32_t placeSize);


void ScreenCloseNative(wasm_exec_env_t environment, const char *pDocument, std::uint32_t documentSize);


void ScreenTextNative(
    wasm_exec_env_t environment, const char *pName, std::uint32_t nameSize, std::uint32_t row,
    const char *pText, std::uint32_t textSize);


void ScreenNumberNative(
    wasm_exec_env_t environment, const char *pName, std::uint32_t nameSize, std::uint32_t row,
    double number);


void ScreenFlagNative(
    wasm_exec_env_t environment, const char *pName, std::uint32_t nameSize, std::uint32_t row,
    std::int32_t flag);


void ScreenRowsNative(
    wasm_exec_env_t environment, const char *pList, std::uint32_t listSize, std::uint32_t count);


std::int32_t MidiPortNative(
    wasm_exec_env_t environment, std::uint32_t index, std::byte *pBuffer, std::uint32_t capacity);


std::int32_t MidiOpenNative(wasm_exec_env_t environment, const char *pName, std::uint32_t size);


void MidiPaceNative(
    wasm_exec_env_t environment, std::uint32_t port, std::uint32_t piece, double every, double between);


std::uint32_t MidiSendNative(
    wasm_exec_env_t environment, std::uint32_t port, const std::uint8_t *pMessage, std::uint32_t size);


std::uint32_t MidiAskNative(
    wasm_exec_env_t environment, std::uint32_t port, const std::uint8_t *pMessage, std::uint32_t size,
    const std::uint8_t *pLast, std::uint32_t lastSize, const std::uint8_t *pMore,
    std::uint32_t moreSize, double seconds, std::uint32_t tries);


void MidiStopNative(wasm_exec_env_t environment, std::uint32_t number);


std::uint32_t MidiReadNative(
    wasm_exec_env_t environment, std::uint32_t from, std::byte *pBuffer, std::uint32_t capacity);


std::uint32_t MidiGoneNative(wasm_exec_env_t environment, std::uint32_t number);


std::uint32_t MidiComingNative(wasm_exec_env_t environment, std::uint32_t port);


std::int32_t FileWriteNative(
    wasm_exec_env_t environment, const char *pName, std::uint32_t nameSize, const std::byte *pData,
    std::uint32_t size);


std::int32_t FileReadNative(
    wasm_exec_env_t environment, const char *pName, std::uint32_t nameSize, std::uint32_t from,
    std::byte *pBuffer, std::uint32_t capacity);


std::int32_t FileNameNative(
    wasm_exec_env_t environment, std::uint32_t index, std::byte *pBuffer, std::uint32_t capacity);


void TellNative(
    wasm_exec_env_t environment, const char *pName, std::uint32_t size, std::uint32_t offset);


void PublishNative(
    wasm_exec_env_t environment, const char *pName, std::uint32_t size, std::uint32_t offset);

// The process's runtime, started by the first host and destroyed with the last. WAMR's natives are
// the process's too, registered by name under the module "jettison": the fixed ones as the runtime
// starts, and a send for each command as the first script granted it loads, its attachment the
// command's type. Which a module may import is each host's to check, as the module loads.
class Runtime
{
  public:
	static Runtime &Get()
	{
		static Runtime runtime;
		return runtime;
	}


	void Acquire()
	{
		if (m_users++ > 0)
			return;
		jettison_wamr_set_print(&PrintToLog);
		RuntimeInitArgs init{};
		init.mem_alloc_type = Alloc_With_System_Allocator;
		if (!wasm_runtime_full_init(&init))
		{
			m_users = 0;
			throw std::runtime_error{"Script: the WebAssembly runtime did not start"};
		}
		wasm_runtime_set_log_level(WASM_LOG_LEVEL_WARNING);
		if (!wasm_runtime_register_natives(
		        kHostModule, m_fixed.data(), static_cast<std::uint32_t>(m_fixed.size())))
			throw std::runtime_error{"Script: the host's functions could not be registered"};
	}


	void Release()
	{
		if (--m_users > 0)
			return;
		wasm_runtime_destroy();

		// WAMR's lists of natives went with it; the next start registers its own.
		m_typed.clear();
	}


	// The send native for a command type, registered the first time it is asked for.
	void EnsureSend(const entt::meta_type &type)
	{
		EnsureTyped(SendImport(type), type, reinterpret_cast<void *>(&SendNative), "(i)");
	}


	// The read native for a component, likewise: an entity in, the copy's offset out.
	void EnsureRead(const entt::meta_type &type)
	{
		EnsureTyped(ReadImport(type), type, reinterpret_cast<void *>(&ReadNative), "(i)i");
	}


	// The find native for a component: the entity to go on after, and the offset and the count of an
	// array of entities in, how many were put there out.
	void EnsureFind(const entt::meta_type &type)
	{
		EnsureTyped(FindImport(type), type, reinterpret_cast<void *>(&FindNative), "(iii)i");
	}


	// The call native for a function of another mod's, by its import: the value's offset in, the
	// answer's out. The shapes are the host's to know, as another host's mod of that name may have
	// others.
	void EnsureCall(const std::string &import)
	{
		EnsureTyped(import, {}, reinterpret_cast<void *>(&CallNative), "(i)i");
	}

  private:
	// A native for one type, or for an import of no one type, which it is given as its attachment.
	struct Typed
	{
		entt::meta_type type;
		std::string name;
		NativeSymbol symbol{};
	};


	void EnsureTyped(
	    std::string name, const entt::meta_type &type, void *pFunction, const char *pSignature)
	{
		if (m_typed.contains(name))
			return;
		auto pTyped = std::make_unique<Typed>();
		pTyped->type = type;
		pTyped->name = std::move(name);
		void *pAttachment = type ? static_cast<void *>(&pTyped->type) : &pTyped->name;
		pTyped->symbol = NativeSymbol{pTyped->name.c_str(), pFunction, pSignature, pAttachment};
		if (!wasm_runtime_register_natives(kHostModule, &pTyped->symbol, 1))
			throw std::runtime_error{std::format("Script: '{}' could not be registered", pTyped->name)};
		const std::string_view key = pTyped->name;
		m_typed.emplace(key, std::move(pTyped));
	}


	Runtime()
	    : m_fixed{{
	          {kLogCapability, reinterpret_cast<void *>(&LogNative), "(i*~)", nullptr},
	          {kInputImport, reinterpret_cast<void *>(&InputNative), "(*~)F", nullptr},
	          {kStoreImport, reinterpret_cast<void *>(&StoreNative), "(*~*~)", nullptr},
	          {kLoadImport, reinterpret_cast<void *>(&LoadNative), "(*~*~)i", nullptr},
	          {kSettingStoreImport, reinterpret_cast<void *>(&SettingStoreNative), "(*~*~)", nullptr},
	          {kSettingLoadImport, reinterpret_cast<void *>(&SettingLoadNative), "(*~*~)i", nullptr},
	          {kTimeSecondsImport, reinterpret_cast<void *>(&TimeSecondsNative), "()F", nullptr},
	          {kTimeStepImport, reinterpret_cast<void *>(&TimeStepNative), "()I", nullptr},
	          {kTimerStartImport, reinterpret_cast<void *>(&TimerStartNative), "(*~Fi)", nullptr},
	          {kTimerStopImport, reinterpret_cast<void *>(&TimerStopNative), "(*~)", nullptr},
	          {kScreenOpenImport, reinterpret_cast<void *>(&ScreenOpenNative), "(*~*~)i", nullptr},
	          {kScreenCloseImport, reinterpret_cast<void *>(&ScreenCloseNative), "(*~)", nullptr},
	          {kScreenTextImport, reinterpret_cast<void *>(&ScreenTextNative), "(*~i*~)", nullptr},
	          {kScreenNumberImport, reinterpret_cast<void *>(&ScreenNumberNative), "(*~iF)", nullptr},
	          {kScreenFlagImport, reinterpret_cast<void *>(&ScreenFlagNative), "(*~ii)", nullptr},
	          {kScreenRowsImport, reinterpret_cast<void *>(&ScreenRowsNative), "(*~i)", nullptr},
	          {kMidiPortImport, reinterpret_cast<void *>(&MidiPortNative), "(i*~)i", nullptr},
	          {kMidiOpenImport, reinterpret_cast<void *>(&MidiOpenNative), "(*~)i", nullptr},
	          {kMidiPaceImport, reinterpret_cast<void *>(&MidiPaceNative), "(iiFF)", nullptr},
	          {kMidiSendImport, reinterpret_cast<void *>(&MidiSendNative), "(i*~)i", nullptr},
	          {kMidiAskImport, reinterpret_cast<void *>(&MidiAskNative), "(i*~*~*~Fi)i", nullptr},
	          {kMidiStopImport, reinterpret_cast<void *>(&MidiStopNative), "(i)", nullptr},
	          {kMidiReadImport, reinterpret_cast<void *>(&MidiReadNative), "(i*~)i", nullptr},
	          {kMidiGoneImport, reinterpret_cast<void *>(&MidiGoneNative), "(i)i", nullptr},
	          {kMidiComingImport, reinterpret_cast<void *>(&MidiComingNative), "(i)i", nullptr},
	          {kFileWriteImport, reinterpret_cast<void *>(&FileWriteNative), "(*~*~)i", nullptr},
	          {kFileReadImport, reinterpret_cast<void *>(&FileReadNative), "(*~i*~)i", nullptr},
	          {kFileNameImport, reinterpret_cast<void *>(&FileNameNative), "(i*~)i", nullptr},
	          {kTellImport, reinterpret_cast<void *>(&TellNative), "(*~i)", nullptr},
	          {kPublishImport, reinterpret_cast<void *>(&PublishNative), "(*~i)", nullptr},
	      }}
	{
	}

	int m_users{0};

	// WAMR keeps these pointers: the arrays live as long as the process.
	std::array<NativeSymbol, 30> m_fixed;
	std::map<std::string_view, std::unique_ptr<Typed>, std::less<>> m_typed;
};

// Stops a call past its time limit. It looks every few milliseconds rather than being woken for
// each call, so a call costs a lock and a clock read, not a context switch; a call it stops has
// overrun by a period at most. The lock is held while it terminates, so the call it stops is the
// one it looked at.
class Watchdog
{
  public:
	Watchdog() : m_thread{[this] { Watch(); }}
	{
	}


	~Watchdog()
	{
		{
			const std::scoped_lock lock{m_mutex};
			m_stop = true;
		}
		m_wake.notify_one();
		m_thread.join();
	}


	Watchdog(const Watchdog &) = delete;


	Watchdog &operator=(const Watchdog &) = delete;


	// How a call ended: within its time, past its own deadline, or cut short because a call it was
	// made from ran past its deadline as this one ran.
	enum class Ending
	{
		Returned,
		Stopped,
		Cut,
	};


	// A call made from inside another, through an import (an input asking the game for another
	// input a script answers), keeps a deadline of its own beside the outer call's: whichever passes
	// stops the call running then, the innermost, which is cut short rather than blamed.
	void Arm(wasm_module_inst_t instance, std::chrono::milliseconds limit)
	{
		const std::scoped_lock lock{m_mutex};
		m_calls.push_back({instance, std::chrono::steady_clock::now() + limit, false, false});
	}


	// A call that returned past its deadline is stopped all the same. The call it was made from, if
	// its own deadline has passed or that of any call around it, is stopped or cut short before it
	// resumes, so it cannot go on with what this one answered.
	Ending Disarm()
	{
		const std::scoped_lock lock{m_mutex};
		const auto now = std::chrono::steady_clock::now();
		const Watched call = m_calls.back();
		m_calls.pop_back();
		for (Watched &around : m_calls)
			if (around.fired || now >= around.deadline)
			{
				around.fired = true;
				m_calls.back().cut = &around != &m_calls.back();
				wasm_runtime_terminate(m_calls.back().instance);
			}
		if (call.fired || now >= call.deadline)
			return Ending::Stopped;
		return call.cut ? Ending::Cut : Ending::Returned;
	}

  private:
	struct Watched
	{
		wasm_module_inst_t instance{nullptr};
		std::chrono::steady_clock::time_point deadline;
		bool fired{false};
		bool cut{false};
	};


	void Watch()
	{
		const Platform::ThreadCrashStack crashStack;
		Platform::NameThread("script watchdog");
		std::unique_lock lock{m_mutex};
		while (!m_stop)
		{
			m_wake.wait_for(lock, kWatchPeriod);
			const auto now = std::chrono::steady_clock::now();
			for (Watched &call : m_calls)
				if (!call.fired && now >= call.deadline)
				{
					call.fired = true;
					m_calls.back().cut = &call != &m_calls.back();
					wasm_runtime_terminate(m_calls.back().instance);
				}
		}
	}

	std::mutex m_mutex;
	std::condition_variable m_wake;
	bool m_stop{false};

	// The calls running, the innermost last.
	std::vector<Watched> m_calls;
	std::thread m_thread;
};


std::string_view Text(const char *pText, std::uint32_t size)
{
	return pText != nullptr ? std::string_view{pText, size} : std::string_view{};
}


bool HasSignature(
    wasm_function_inst_t function, wasm_module_inst_t instance,
    std::span<const wasm_valkind_t> parameters, std::span<const wasm_valkind_t> results)
{
	if (wasm_func_get_param_count(function, instance) != parameters.size() ||
	    wasm_func_get_result_count(function, instance) != results.size())
		return false;
	std::array<wasm_valkind_t, 8> kinds{};
	if (parameters.size() > kinds.size() || results.size() > kinds.size())
		return false;
	wasm_func_get_param_types(function, instance, kinds.data());
	if (!std::equal(parameters.begin(), parameters.end(), kinds.begin()))
		return false;
	wasm_func_get_result_types(function, instance, kinds.data());
	return std::equal(results.begin(), results.end(), kinds.begin());
}


constexpr std::array<wasm_valkind_t, 1> kOneI32{WASM_I32};
constexpr std::array<wasm_valkind_t, 2> kTwoI32{WASM_I32, WASM_I32};
constexpr std::array<wasm_valkind_t, 1> kOneF64{WASM_F64};


// A module's linear memory as bytes, every page it has.
std::span<std::byte> MemoryOf(wasm_memory_inst_t memory)
{
	const std::uint64_t bytes =
	    wasm_memory_get_cur_page_count(memory) * wasm_memory_get_bytes_per_page(memory);
	return {
	    static_cast<std::byte *>(wasm_memory_get_base_address(memory)),
	    static_cast<std::size_t>(bytes)};
}
} // namespace

// One instance of a module and the environment its calls run in.
struct Instance
{
	wasm_module_inst_t instance{nullptr};
	wasm_exec_env_t environment{nullptr};


	Instance() = default;


	Instance(const Instance &) = delete;


	Instance &operator=(const Instance &) = delete;


	~Instance()
	{
		if (environment != nullptr)
			wasm_runtime_destroy_exec_env(environment);
		if (instance != nullptr)
			wasm_runtime_deinstantiate(instance);
	}


	std::span<std::byte> Memory() const
	{
		wasm_memory_inst_t memory = wasm_runtime_get_default_memory(instance);
		return memory != nullptr ? MemoryOf(memory) : std::span<std::byte>{};
	}
};

// What a script offers other mods, with the export that does it.
struct Offered
{
	OfferLayout layout;
	std::string function;
};

// A function of another mod's, by its import, or an event of its own, by the same with what hears it;
// and what meets it now (ScriptHost::Impl::Wire).
struct Need
{
	std::string import;
	std::string handler;
	ScriptHost::Script *pLibrary{nullptr};
	const Offered *pOffer{nullptr};

	// The instance the script was last told of (ModReady), by the number of its making.
	std::uint64_t told{0};


	std::string_view Mod() const
	{
		const std::size_t from = import.find(':') + 1;
		return std::string_view{import}.substr(from, import.find('/') - from);
	}
};


// Whether it can be what a mod offers by: a segment of a name, and a version after it from the second
// on.
bool IsOfferName(std::string_view name)
{
	const std::size_t at = name.find('@');
	const std::string_view version = at != std::string_view::npos ? name.substr(at + 1) : "2";
	return name.size() <= kMaxKeyBytes && Core::Config::IsKeySegment(name.substr(0, at)) &&
	       std::ranges::all_of(version, [](char c) { return c >= '0' && c <= '9'; }) &&
	       !version.empty() && version.front() != '0' && version != "1";
}

struct ScriptHost::Impl
{
	ScriptHost &host;
	std::map<std::string, std::unique_ptr<Script>, std::less<>> scripts;
	std::map<std::string, Script *, std::less<>> answers;

	// By the mods' mounts, types by their names' hashes: what the player does not let it send, or see.
	struct Withheld
	{
		std::set<entt::id_type> sent;
		std::set<entt::id_type> seen;
	};
	std::map<std::string, Withheld, std::less<>> withheld;


	// Whether the player keeps the type from the mod the script is of.
	bool Withholds(
	    const Script &script, const entt::meta_type &type,
	    std::set<entt::id_type> Withheld::*way) const;


	// What LoadAll left out.
	std::map<std::pair<std::string, Reach>, ScriptRefusal> left;

	// ReloadChanged is loading, and says so itself.
	bool reloading{false};

	// LoadAll is, and looks at what each calls on once all are loaded.
	bool gathering{false};

	// The scripts whose calls are running, the innermost last, and the first of them that the innermost
	// acts for: one the host calls by itself meanwhile acts for none.
	std::vector<Script *> working;
	std::size_t actingFrom{0};


	// Whether the player keeps the type from the mod of any script the call running is for.
	bool WithholdsNow(const entt::meta_type &type, std::set<entt::id_type> Withheld::*way) const;


	// The instruments, to hear or to send to.
	bool WithholdsMidi(bool sends) const
	{
		return WithholdsNow(entt::resolve<MidiHeard>(), sends ? &Withheld::sent : &Withheld::seen);
	}

	// Every script's keys, loaded or not.
	ScriptStore store;

	// The player's, by the mods' mounts, mounted or not.
	ScriptStore settings;
	std::uint64_t settingsRevision{0};
	Bindings bindings;


	const HostLimits &Limits() const
	{
		return host.m_limits;
	}
	std::unique_ptr<Watchdog> pWatchdog;


	explicit Impl(ScriptHost &owner) : host{owner}
	{
		Runtime::Get().Acquire();
	}


	// A command a script sends: read from its memory as the command's layout says, and queued.
	void Send(const entt::meta_type &type, std::uint32_t offset, wasm_exec_env_t environment);


	// The entity's copy of a component in the snapshot the host reads, written into the calling
	// script's heap as the component's layout says: its offset there, or 0 for an entity with none.
	std::uint32_t Read(const entt::meta_type &type, entt::entity entity, wasm_exec_env_t environment);


	// The entities with the component in the snapshot the host reads, those after the one given, into
	// the calling script's array at the offset, of so many entities at the most: how many.
	std::uint32_t Find(
	    const entt::meta_type &type, entt::entity after, std::uint32_t offset, std::uint32_t capacity,
	    wasm_exec_env_t environment) const;


	// Calls a function of another mod's for the script that is calling, as its import names it: the
	// answer's offset in that script's heap, or 1 for none to give; 0 where it could not be.
	std::uint32_t CallOffer(
	    const std::string &import, std::uint32_t offset, wasm_exec_env_t environment);


	// An event of the calling script's own, by its name, which waits for DeliverTold.
	void TellOthers(std::string_view name, std::uint32_t offset, wasm_exec_env_t environment);


	// What the documents of every mod show from now on by the calling script's mod and the name.
	void Publish(std::string_view name, std::uint32_t offset, wasm_exec_env_t environment);


	// What the calling script lists of the kind by that name. Throws std::invalid_argument for none.
	static const OfferLayout &OwnOffer(const Script &script, OfferKind kind, std::string_view name);


	// The events the scripts told of their own, to those that hear them. What is told meanwhile waits
	// for the next time, so two that answer each other take a frame for each.
	void DeliverTold();

	// Each mod the scripts lean on that has begun since they were last told of it.
	void TellReady();

	// Counts the instances made, for Script::made.
	std::uint64_t making{0};

	struct Told
	{
		const Script *pBy{nullptr};
		std::string import;
		const TypeLayout *pLayout{nullptr};
		entt::meta_any value;
	};
	std::vector<Told> waiting;


	// What meets the script's need among those loaded that it may reach, null for nothing.
	void Meet(const Script &script, Need &need) const;

	// Whether the script's module carries the shapes of what meets the need. One with no layouts does,
	// as for the types.
	static bool BuiltAgainst(const Script &script, const Need &need);


	// Every script's needs met anew, as scripts come and go.
	void Wire();


	// Why the script cannot go on with the mods it calls on as they are loaded now, if it cannot.
	std::optional<ScriptError> Misfit(const Script &script) const;


	// The value at the offset in the instance's memory. Throws BindingError, naming what it is, for
	// none, one that does not read and one larger than a script may hand another.
	entt::meta_any Take(
	    const TypeLayout &layout, wasm_module_inst_t instance, std::uint32_t offset,
	    std::string_view what) const;


	// Calls a handler with the object in the script's heap, and makes its instance again after a trap.
	void Hand(
	    Script &script, const std::string &function, const TypeLayout &layout, const void *pObject);


	void Remove(decltype(scripts)::iterator script);


	// Gives the event to the script's handlers of its type. The game is asked who it is from before the
	// first handler called, by whichever script's, and asked says it has been.
	void Give(Script &script, const Sim::SimEvent &event, bool &asked);


	// The handlers' instance made again from the module, or the script stopped where it cannot be.
	void Remake(Script &script);


	// What its instance had under way, as the instance is lost: what the script shows is closed and
	// forgotten, and its timers are gone.
	void Lose(Script &script);
	void LoseMidi(const Script &script) const;


	~Impl()
	{
		answers.clear();
		scripts.clear();
		pWatchdog.reset();
		Runtime::Get().Release();
	}


	Impl(const Impl &) = delete;


	Impl &operator=(const Impl &) = delete;
};

struct ScriptHost::Script
{
	ScriptHost::Impl *pHost{nullptr};
	std::string name;
	ScriptDefinition definition;
	Reach reach{Reach::World};

	// The module's bytes, which WAMR may refer to for as long as the module is loaded.
	std::vector<std::uint8_t> bytes;
	wasm_module_t module{nullptr};

	// The module's file as it was read, and as it was when a reload of it was refused: what
	// ReloadChanged compares.
	std::optional<Vfs::FileInfo> moduleInfo;
	bool refused{false};
	std::optional<Vfs::FileInfo> refusedInfo;

	// The pages its memory may grow to: its definition's, or fewer where the module says so (WAMR
	// holds a module that never grows its memory to the pages it starts with).
	std::uint32_t memoryPages{0};

	// The handlers' instance, kept from call to call, so a handler may count what it has seen.
	std::unique_ptr<Instance> pHandlers;

	struct Handler
	{
		entt::id_type event{0};
		std::string function;
		const TypeLayout *pLayout{nullptr};
	};
	std::vector<Handler> handlers;

	std::vector<Offered> offers;
	std::vector<Need> needs;

	// Its module's layouts' section, and what it has been told once that it goes without.
	std::optional<std::string> layouts;
	std::set<std::string> told;

	// While it answers an input: the game's inputs for the option, which its input import reads.
	const Inputs *pGame{nullptr};

	// What its reads copied into its heap during the call, freed as the call ends.
	std::vector<std::uint64_t> reads;

	// What a host function refused, in full; WAMR keeps 128 bytes of a trap's message.
	std::string refusal;
	ScriptStatus status;

	struct Timer
	{
		double due{0.0};
		double seconds{0.0};
		bool repeats{false};
	};
	std::map<std::string, Timer, std::less<>> timers;

	// Whether it has heard ScriptReady since its instance was made, and the number of that making,
	// which a trap's is not.
	bool begun{false};
	std::uint64_t made{0};

	// Granted "ui"; whether it has heard ScreenReady since its instance was made, and whether it has
	// been told that there is nothing to show a screen on.
	bool shows{false};
	bool ready{false};
	bool toldNone{false};

	// Granted "midi"; the message its handler is told of, and whether it has been told that there is no
	// MIDI, or none for it.
	bool plays{false};
	std::span<const std::uint8_t> message;
	bool toldNoMidi{false};


	Script() = default;


	Script(const Script &) = delete;


	Script &operator=(const Script &) = delete;


	~Script()
	{
		pHandlers.reset();
		if (module != nullptr)
			wasm_runtime_unload(module);
	}
};

namespace
{
using HostScript = ScriptHost::Script;


HostScript *CallingScript(wasm_exec_env_t environment)
{
	return static_cast<HostScript *>(
	    wasm_runtime_get_custom_data(wasm_runtime_get_module_inst(environment)));
}


// A trap or a rejected answer: the last reason, counted, and logged for a script's first kTrapsLogged
// alone, so a script that fails on every call costs a count and not the log.
void RecordTrap(HostScript &script, std::string lastTrap, std::string_view message)
{
	script.status.lastTrap = std::move(lastTrap);
	if (++script.status.traps <= kTrapsLogged)
		Core::Log(Core::Severity::Error, kScript, "Script '{}': {}", script.name, message);
	if (script.status.traps == kTrapsLogged)
		Core::Log(
		    Core::Severity::Error, kScript, "Script '{}': its further traps are counted and not logged",
		    script.name);
}


// Traps the call with a host function's refusal, keeping the whole message for the log.
void Refuse(wasm_exec_env_t environment, HostScript &script, std::string message)
{
	script.refusal = std::move(message);
	wasm_runtime_set_exception(wasm_runtime_get_module_inst(environment), script.refusal.c_str());
}


void LogNative(
    wasm_exec_env_t environment, std::int32_t severity, const char *pText, std::uint32_t size)
{
	const HostScript *pScript = CallingScript(environment);
	const Core::Severity level =
	    kScriptSeverities[static_cast<std::size_t>(std::clamp(
	                          severity, 0, static_cast<std::int32_t>(kScriptSeverities.size()) - 1))]
	        .severity;
	Core::Log(level, kScript, "{}: {}", pScript ? pScript->name : "?", Text(pText, size));
}


double InputNative(wasm_exec_env_t environment, const char *pName, std::uint32_t size)
{
	HostScript *pScript = CallingScript(environment);
	if (pScript == nullptr)
		return 0.0;
	const std::string_view name = Text(pName, size);
	if (pScript->pGame == nullptr)
	{
		Refuse(
		    environment, *pScript,
		    std::format("asked for input '{}' outside an input of its own", name));
		return 0.0;
	}
	if (!*pScript->pGame)
	{
		Refuse(
		    environment, *pScript,
		    std::format("asked for input '{}', which the game gives none of", name));
		return 0.0;
	}

	// The game's inputs throw for a name they do not know; nothing may unwind through the
	// interpreter's frames, so it is a trap instead.
	try
	{
		return (*pScript->pGame)(name);
	}
	catch (const std::exception &error)
	{
		Refuse(environment, *pScript, std::format("input '{}': {}", name, error.what()));
		return 0.0;
	}
}


std::size_t StoredBytes(const ScriptKeys &keys)
{
	std::size_t bytes = 0;
	for (const auto &[key, value] : keys)
		bytes += key.size() + value.size();
	return bytes;
}


// What a key may be, or why not.
std::optional<std::string> BadKey(std::string_view key)
{
	if (key.empty())
		return "an empty key";
	if (key.size() > kMaxKeyBytes)
		return std::format("a key of {} bytes, past the {} a key may be", key.size(), kMaxKeyBytes);
	return std::nullopt;
}


// What came of keeping a value: why not, empty where it was kept, and whether what is kept changed.
struct Kept
{
	std::string refused;
	bool changed{false};
};


// Keeps the bytes under the key among the owner's, or takes the key away for none, within what the host
// lets a script keep.
Kept Keep(
    ScriptStore &store, std::string_view owner, std::string_view key, std::span<const std::byte> value,
    const HostLimits &limits)
{
	if (const auto bad = BadKey(key))
		return {*bad};
	const auto owned = store.find(owner);
	const ScriptKeys none;
	const ScriptKeys &keys = owned != store.end() ? owned->second : none;
	const auto found = keys.find(key);
	if (value.empty())
	{
		if (found == keys.end())
			return {};
		owned->second.erase(found);
		return {.refused = {}, .changed = true};
	}
	if (found == keys.end() && keys.size() >= limits.storeKeys)
		return {std::format("'{}' would be a key past its {}", key, limits.storeKeys)};
	const std::size_t kept =
	    StoredBytes(keys) - (found == keys.end() ? 0 : key.size() + found->second.size());
	if (kept + key.size() + value.size() > limits.storeBytes)
		return {std::format(
		    "{} bytes under '{}' would keep {} bytes, past its {}", value.size(), key,
		    kept + key.size() + value.size(), limits.storeBytes)};
	if (found != keys.end() && std::ranges::equal(found->second, value))
		return {};
	store[std::string{owner}].insert_or_assign(
	    std::string{key}, std::vector<std::byte>{value.begin(), value.end()});
	return {.refused = {}, .changed = true};
}


// Copies what the owner keeps under the key into the buffer, as much as fits: how many bytes are kept,
// or -1 for none.
std::int32_t CopyKept(
    const ScriptStore &store, std::string_view owner, std::string_view key, std::span<std::byte> buffer)
{
	const auto keys = store.find(owner);
	if (keys == store.end())
		return -1;
	const auto found = keys->second.find(key);
	if (found == keys->second.end())
		return -1;
	const std::vector<std::byte> &value = found->second;
	if (const std::size_t count = std::min(value.size(), buffer.size()); count > 0)
		std::memcpy(buffer.data(), value.data(), count);
	return static_cast<std::int32_t>(value.size());
}


void StoreNative(
    wasm_exec_env_t environment, const char *pKey, std::uint32_t keySize, const std::byte *pData,
    std::uint32_t size)
{
	HostScript *pScript = CallingScript(environment);
	if (pScript == nullptr)
		return;
	const std::string_view key = Text(pKey, keySize);

	// An input reads only its option's inputs, so its answer is theirs alone.
	if (pScript->pGame != nullptr)
		return Refuse(environment, *pScript, std::format("stored '{}' while answering an input", key));
	const Kept kept =
	    Keep(pScript->pHost->store, pScript->name, key, {pData, size}, pScript->pHost->Limits());
	if (!kept.refused.empty())
		Refuse(environment, *pScript, std::format("{}: {}", kStoreImport, kept.refused));
}


std::int32_t LoadNative(
    wasm_exec_env_t environment, const char *pKey, std::uint32_t keySize, std::byte *pBuffer,
    std::uint32_t capacity)
{
	HostScript *pScript = CallingScript(environment);
	if (pScript == nullptr)
		return -1;
	const std::string_view key = Text(pKey, keySize);
	if (pScript->pGame != nullptr)
	{
		Refuse(environment, *pScript, std::format("loaded '{}' while answering an input", key));
		return -1;
	}
	return CopyKept(pScript->pHost->store, pScript->name, key, {pBuffer, capacity});
}


void SendNative(wasm_exec_env_t environment, std::uint32_t offset)
{
	HostScript *pScript = CallingScript(environment);
	if (pScript == nullptr)
		return;
	const auto *pType =
	    static_cast<const entt::meta_type *>(wasm_runtime_get_function_attachment(environment));

	// An input's answer is all it gives.
	if (pScript->pGame != nullptr)
	{
		Refuse(
		    environment, *pScript, std::format("sent a '{}' while answering an input", pType->name()));
		return;
	}
	try
	{
		pScript->pHost->Send(*pType, offset, environment);
	}
	catch (const std::exception &error)
	{
		Refuse(environment, *pScript, error.what());
	}
}


std::uint32_t ReadNative(wasm_exec_env_t environment, std::uint32_t entity)
{
	HostScript *pScript = CallingScript(environment);
	if (pScript == nullptr)
		return 0;
	const auto *pType =
	    static_cast<const entt::meta_type *>(wasm_runtime_get_function_attachment(environment));

	// A call inside the step reads nothing of what presentation sees: an input's answer is the
	// option's inputs'.
	if (pScript->pGame != nullptr)
	{
		Refuse(
		    environment, *pScript, std::format("read a '{}' while answering an input", pType->name()));
		return 0;
	}
	try
	{
		return pScript->pHost->Read(*pType, entt::entity{entity}, environment);
	}
	catch (const std::exception &error)
	{
		Refuse(environment, *pScript, error.what());
		return 0;
	}
}


// The script that calls, where its call is a handler's. Null, and the call trapped, for one that
// answers an input: that call is inside the step, where a clock or what the player has set would make
// the world another on another machine.
HostScript *HandlerCalling(wasm_exec_env_t environment, std::string_view import)
{
	HostScript *pScript = CallingScript(environment);
	if (pScript == nullptr || pScript->pGame == nullptr)
		return pScript;
	Refuse(environment, *pScript, std::format("{} while answering an input", import));
	return nullptr;
}


std::uint32_t FindNative(
    wasm_exec_env_t environment, std::uint32_t after, std::uint32_t offset, std::uint32_t capacity)
{
	const auto *pType =
	    static_cast<const entt::meta_type *>(wasm_runtime_get_function_attachment(environment));
	HostScript *pScript = HandlerCalling(environment, FindImport(*pType));
	if (pScript == nullptr)
		return 0;
	try
	{
		return pScript->pHost->Find(*pType, entt::entity{after}, offset, capacity, environment);
	}
	catch (const std::exception &error)
	{
		Refuse(environment, *pScript, error.what());
		return 0;
	}
}


std::uint32_t CallNative(wasm_exec_env_t environment, std::uint32_t offset)
{
	const auto &import =
	    *static_cast<const std::string *>(wasm_runtime_get_function_attachment(environment));
	HostScript *pScript = HandlerCalling(environment, import);
	if (pScript == nullptr)
		return 0;
	try
	{
		return pScript->pHost->CallOffer(import, offset, environment);
	}
	catch (const std::exception &error)
	{
		Refuse(environment, *pScript, error.what());
		return 0;
	}
}


void TellNative(
    wasm_exec_env_t environment, const char *pName, std::uint32_t size, std::uint32_t offset)
{
	HostScript *pScript = HandlerCalling(environment, kTellImport);
	if (pScript == nullptr)
		return;
	try
	{
		pScript->pHost->TellOthers(Text(pName, size), offset, environment);
	}
	catch (const std::exception &error)
	{
		Refuse(environment, *pScript, error.what());
	}
}


void PublishNative(
    wasm_exec_env_t environment, const char *pName, std::uint32_t size, std::uint32_t offset)
{
	HostScript *pScript = HandlerCalling(environment, kPublishImport);
	if (pScript == nullptr)
		return;
	try
	{
		pScript->pHost->Publish(Text(pName, size), offset, environment);
	}
	catch (const std::exception &error)
	{
		Refuse(environment, *pScript, error.what());
	}
}


// The mod a script speaks for: the mount its module was read from, by its name.
std::string_view MountOf(const HostScript &script)
{
	return script.pHost->host.MountOf(script.moduleInfo->mount);
}


void SettingStoreNative(
    wasm_exec_env_t environment, const char *pKey, std::uint32_t keySize, const std::byte *pData,
    std::uint32_t size)
{
	HostScript *pScript = HandlerCalling(environment, kSettingStoreImport);
	if (pScript == nullptr)
		return;
	auto &host = *pScript->pHost;
	const Kept kept =
	    Keep(host.settings, MountOf(*pScript), Text(pKey, keySize), {pData, size}, host.Limits());
	if (!kept.refused.empty())
		return Refuse(environment, *pScript, std::format("{}: {}", kSettingStoreImport, kept.refused));
	host.settingsRevision += kept.changed ? 1 : 0;
}


std::int32_t SettingLoadNative(
    wasm_exec_env_t environment, const char *pKey, std::uint32_t keySize, std::byte *pBuffer,
    std::uint32_t capacity)
{
	const HostScript *pScript = HandlerCalling(environment, kSettingLoadImport);
	if (pScript == nullptr)
		return -1;
	return CopyKept(
	    pScript->pHost->settings, MountOf(*pScript), Text(pKey, keySize), {pBuffer, capacity});
}


double TimeSecondsNative(wasm_exec_env_t environment)
{
	const HostScript *pScript = HandlerCalling(environment, kTimeSecondsImport);
	return pScript != nullptr ? pScript->pHost->host.Seconds() : 0.0;
}


std::uint64_t TimeStepNative(wasm_exec_env_t environment)
{
	const HostScript *pScript = HandlerCalling(environment, kTimeStepImport);
	return pScript != nullptr ? pScript->pHost->host.Step() : 0;
}


void TimerStartNative(
    wasm_exec_env_t environment, const char *pName, std::uint32_t size, double seconds,
    std::int32_t repeats)
{
	HostScript *pScript = HandlerCalling(environment, kTimerStartImport);
	if (pScript == nullptr)
		return;
	const std::string_view name = Text(pName, size);
	if (const auto bad = BadKey(name))
		return Refuse(environment, *pScript, std::format("{}: {}", kTimerStartImport, *bad));

	// Written so that a seconds that is no number is refused too.
	if (!(seconds >= kLeastTimerSeconds && seconds <= kMostTimerSeconds))
		return Refuse(
		    environment, *pScript,
		    std::format(
		        "{}: '{}' is of {} s, and a timer is of {} to {}", kTimerStartImport, name, seconds,
		        kLeastTimerSeconds, kMostTimerSeconds));
	const std::uint32_t most = pScript->pHost->Limits().timers;
	if (!pScript->timers.contains(name) && pScript->timers.size() >= most)
		return Refuse(
		    environment, *pScript,
		    std::format("{}: '{}' would be a timer past its {}", kTimerStartImport, name, most));
	pScript->timers.insert_or_assign(
	    std::string{name},
	    HostScript::Timer{pScript->pHost->host.Seconds() + seconds, seconds, repeats != 0});
}


void TimerStopNative(wasm_exec_env_t environment, const char *pName, std::uint32_t size)
{
	HostScript *pScript = HandlerCalling(environment, kTimerStopImport);
	if (pScript == nullptr)
		return;
	if (const auto found = pScript->timers.find(Text(pName, size)); found != pScript->timers.end())
		pScript->timers.erase(found);
}


// Whether every text a script passed to a ui import is UTF-8, which RmlUi takes for granted.
template <typename... Texts> bool AllUtf8(Texts... texts)
{
	return (Core::IsUtf8(texts) && ...);
}


// Calls act with what shows the host's screens and the script that asks, and gives what it answers, or
// none where there is nothing to show them on, which the script is told once and goes on. What act
// throws is the call's trap, as nothing may unwind through the interpreter's frames.
template <typename Act>
void OnScreens(wasm_exec_env_t environment, std::string_view import, bool utf8, Act &&act)
{
	HostScript *pScript = HandlerCalling(environment, import);
	if (pScript == nullptr)
		return;
	if (!utf8)
		return Refuse(environment, *pScript, std::format("{}: a text that is not UTF-8", import));
	Screens *pScreens = pScript->pHost->host.ShownOn();
	if (pScreens == nullptr)
	{
		if (!std::exchange(pScript->toldNone, true))
			Core::Log(
			    Core::Severity::Info, kScript,
			    "Script '{}' asks for a screen, and there is none here, as on a server", pScript->name);
		return;
	}
	try
	{
		std::forward<Act>(act)(*pScreens, ScreenOwner{pScript->name, MountOf(*pScript)});
	}
	catch (const std::exception &error)
	{
		Refuse(environment, *pScript, std::format("{}: {}", import, error.what()));
	}
}


std::int32_t ScreenOpenNative(
    wasm_exec_env_t environment, const char *pDocument, std::uint32_t documentSize, const char *pPlace,
    std::uint32_t placeSize)
{
	const std::string_view document = Text(pDocument, documentSize);
	const std::string_view place = Text(pPlace, placeSize);
	bool opened = false;
	OnScreens(
	    environment, kScreenOpenImport, AllUtf8(document, place),
	    [&](Screens &screens, const ScreenOwner &owner)
	    { opened = screens.Open(owner, document, place); });
	return opened ? 1 : 0;
}


void ScreenCloseNative(wasm_exec_env_t environment, const char *pDocument, std::uint32_t documentSize)
{
	const std::string_view document = Text(pDocument, documentSize);
	OnScreens(
	    environment, kScreenCloseImport, AllUtf8(document),
	    [&](Screens &screens, const ScreenOwner &owner) { screens.Close(owner, document); });
}


void ScreenTextNative(
    wasm_exec_env_t environment, const char *pName, std::uint32_t nameSize, std::uint32_t row,
    const char *pText, std::uint32_t textSize)
{
	const std::string_view name = Text(pName, nameSize);
	const std::string_view text = Text(pText, textSize);
	OnScreens(
	    environment, kScreenTextImport, AllUtf8(name, text),
	    [&](Screens &screens, const ScreenOwner &owner) { screens.SetText(owner, name, row, text); });
}


void ScreenNumberNative(
    wasm_exec_env_t environment, const char *pName, std::uint32_t nameSize, std::uint32_t row,
    double number)
{
	const std::string_view name = Text(pName, nameSize);
	OnScreens(
	    environment, kScreenNumberImport, AllUtf8(name), [&](Screens &screens, const ScreenOwner &owner)
	    { screens.SetNumber(owner, name, row, number); });
}


void ScreenFlagNative(
    wasm_exec_env_t environment, const char *pName, std::uint32_t nameSize, std::uint32_t row,
    std::int32_t flag)
{
	const std::string_view name = Text(pName, nameSize);
	OnScreens(
	    environment, kScreenFlagImport, AllUtf8(name), [&](Screens &screens, const ScreenOwner &owner)
	    { screens.SetFlag(owner, name, row, flag != 0); });
}


void ScreenRowsNative(
    wasm_exec_env_t environment, const char *pList, std::uint32_t listSize, std::uint32_t count)
{
	const std::string_view list = Text(pList, listSize);
	OnScreens(
	    environment, kScreenRowsImport, AllUtf8(list),
	    [&](Screens &screens, const ScreenOwner &owner) { screens.SetRows(owner, list, count); });
}


// Calls act with the machine's MIDI and the script that asks, and gives what it answers, or what is for
// none where there is none for it: no MIDI here, or the player keeps it from the mod, or lets it only
// listen and it would send. What act throws is the call's trap.
template <typename Act>
auto OnMidi(
    wasm_exec_env_t environment, std::string_view import, bool sends,
    std::invoke_result_t<Act, Midi &, HostScript &> none, Act &&act)
{
	HostScript *pScript = HandlerCalling(environment, import);
	if (pScript == nullptr)
		return none;
	Midi *pMidi = pScript->pHost->host.PlayedOn();
	const bool withheld = pScript->pHost->WithholdsMidi(sends);
	if (pMidi == nullptr || withheld)
	{
		if (!std::exchange(pScript->toldNoMidi, true))
			Core::Log(
			    Core::Severity::Info, kScript, "Script '{}' asks for MIDI, and {}", pScript->name,
			    withheld ? "the player keeps it from that mod" : "there is none here");
		return none;
	}
	try
	{
		return std::forward<Act>(act)(*pMidi, *pScript);
	}
	catch (const std::exception &error)
	{
		Refuse(environment, *pScript, std::format("{}: {}", import, error.what()));
		return none;
	}
}


// Copies as much of a text as fits: its size.
std::int32_t CopyText(std::string_view text, std::byte *pBuffer, std::uint32_t capacity)
{
	if (const std::size_t count = std::min<std::size_t>(text.size(), capacity); count > 0)
		std::memcpy(pBuffer, text.data(), count);
	return static_cast<std::int32_t>(text.size());
}


std::int32_t MidiPortNative(
    wasm_exec_env_t environment, std::uint32_t index, std::byte *pBuffer, std::uint32_t capacity)
{
	return OnMidi(
	    environment, kMidiPortImport, false, -1,
	    [&](Midi &midi, const HostScript &)
	    {
		    const std::vector<std::string> ports = midi.Ports();
		    return index < ports.size() ? CopyText(ports[index], pBuffer, capacity) : -1;
	    });
}


std::int32_t MidiOpenNative(wasm_exec_env_t environment, const char *pName, std::uint32_t size)
{
	return OnMidi(
	    environment, kMidiOpenImport, false, -1,
	    [&](Midi &midi, const HostScript &script)
	    {
		    const std::optional<std::uint32_t> port = midi.Open(script.name, Text(pName, size));
		    return port ? static_cast<std::int32_t>(*port) : -1;
	    });
}


void MidiPaceNative(
    wasm_exec_env_t environment, std::uint32_t port, std::uint32_t piece, double every, double between)
{
	OnMidi(
	    environment, kMidiPaceImport, true, false,
	    [&](Midi &midi, const HostScript &script)
	    {
		    midi.SetPace(script.name, port, piece, every, between);
		    return true;
	    });
}


std::uint32_t MidiSendNative(
    wasm_exec_env_t environment, std::uint32_t port, const std::uint8_t *pMessage, std::uint32_t size)
{
	return OnMidi(
	    environment, kMidiSendImport, true, std::uint32_t{0}, [&](Midi &midi, const HostScript &script)
	    { return midi.Send(script.name, port, {pMessage, size}); });
}


std::uint32_t MidiAskNative(
    wasm_exec_env_t environment, std::uint32_t port, const std::uint8_t *pMessage, std::uint32_t size,
    const std::uint8_t *pLast, std::uint32_t lastSize, const std::uint8_t *pMore,
    std::uint32_t moreSize, double seconds, std::uint32_t tries)
{
	return OnMidi(
	    environment, kMidiAskImport, true, std::uint32_t{0},
	    [&](Midi &midi, const HostScript &script)
	    {
		    return midi.Ask(
		        script.name, {.port = port,
		                      .message = {pMessage, size},
		                      .last = {pLast, lastSize},
		                      .more = {pMore, moreSize},
		                      .seconds = seconds,
		                      .tries = tries});
	    });
}


void MidiStopNative(wasm_exec_env_t environment, std::uint32_t number)
{
	OnMidi(
	    environment, kMidiStopImport, false, false,
	    [&](Midi &midi, const HostScript &script)
	    {
		    midi.Stop(script.name, number);
		    return true;
	    });
}


std::uint32_t MidiReadNative(
    wasm_exec_env_t environment, std::uint32_t from, std::byte *pBuffer, std::uint32_t capacity)
{
	const HostScript *pScript = HandlerCalling(environment, kMidiReadImport);
	if (pScript == nullptr || from >= pScript->message.size())
		return 0;
	const std::size_t count = std::min<std::size_t>(pScript->message.size() - from, capacity);
	if (count > 0)
		std::memcpy(pBuffer, pScript->message.data() + from, count);
	return static_cast<std::uint32_t>(count);
}


std::uint32_t MidiGoneNative(wasm_exec_env_t environment, std::uint32_t number)
{
	return OnMidi(
	    environment, kMidiGoneImport, false, std::uint32_t{0},
	    [&](Midi &midi, const HostScript &script) { return midi.Gone(script.name, number); });
}


std::uint32_t MidiComingNative(wasm_exec_env_t environment, std::uint32_t port)
{
	return OnMidi(
	    environment, kMidiComingImport, false, std::uint32_t{0},
	    [&](Midi &midi, const HostScript &script) { return midi.Coming(script.name, port); });
}


// Calls act with what keeps the mods' files and the mod, or gives what is for none.
template <typename Act>
std::int32_t OnFiles(wasm_exec_env_t environment, std::string_view import, std::int32_t none, Act &&act)
{
	HostScript *pScript = HandlerCalling(environment, import);
	if (pScript == nullptr)
		return none;
	Files *pFiles = pScript->pHost->host.KeptBy();
	if (pFiles == nullptr)
		return none;
	try
	{
		return std::forward<Act>(act)(*pFiles, MountOf(*pScript));
	}
	catch (const std::exception &error)
	{
		Refuse(environment, *pScript, std::format("{}: {}", import, error.what()));
		return none;
	}
}


void CheckFileName(std::string_view name)
{
	if (!IsFileName(name))
		throw std::invalid_argument{
		    "a file's name is of letters, digits, spaces and -_.() and has no directory"};
}


std::int32_t FileWriteNative(
    wasm_exec_env_t environment, const char *pName, std::uint32_t nameSize, const std::byte *pData,
    std::uint32_t size)
{
	return OnFiles(
	    environment, kFileWriteImport, 0,
	    [&](Files &files, std::string_view mount)
	    {
		    const std::string_view name = Text(pName, nameSize);
		    CheckFileName(name);
		    return files.Write(mount, name, {pData, size}) ? 1 : 0;
	    });
}


std::int32_t FileReadNative(
    wasm_exec_env_t environment, const char *pName, std::uint32_t nameSize, std::uint32_t from,
    std::byte *pBuffer, std::uint32_t capacity)
{
	return OnFiles(
	    environment, kFileReadImport, -1,
	    [&](const Files &files, std::string_view mount)
	    {
		    const std::string_view name = Text(pName, nameSize);
		    CheckFileName(name);
		    const std::optional<std::vector<std::byte>> bytes = files.Read(mount, name);
		    if (!bytes)
			    return -1;
		    if (from < bytes->size() && capacity > 0)
			    std::memcpy(
			        pBuffer, bytes->data() + from,
			        std::min<std::size_t>(bytes->size() - from, capacity));
		    return static_cast<std::int32_t>(bytes->size());
	    });
}


std::int32_t FileNameNative(
    wasm_exec_env_t environment, std::uint32_t index, std::byte *pBuffer, std::uint32_t capacity)
{
	return OnFiles(
	    environment, kFileNameImport, -1,
	    [&](const Files &files, std::string_view mount)
	    {
		    const std::vector<std::string> names = files.Names(mount);
		    return index < names.size() ? CopyText(names[index], pBuffer, capacity) : -1;
	    });
}
} // namespace


bool IsFileName(std::string_view name)
{
	constexpr std::string_view kMarks = " -_.";
	const auto isLetter = [](char c)
	{ return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); };
	const auto isMark = [&](char c) { return kMarks.find(c) != std::string_view::npos; };
	const auto allowed = [&](char c) { return isLetter(c) || c == '(' || c == ')' || isMark(c); };
	if (name.empty() || name.size() > kMaxKeyBytes || isMark(name.front()) || isMark(name.back()) ||
	    !std::ranges::all_of(name, allowed))
		return false;

	// What Windows has for devices, with any ending.
	std::string stem{name.substr(0, name.find('.'))};
	std::ranges::transform(
	    stem, stem.begin(),
	    [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c; });
	constexpr std::array<std::string_view, 4> kDevices{"CON", "PRN", "AUX", "NUL"};
	const bool numbered = stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) &&
	                      stem[3] >= '0' && stem[3] <= '9';
	return !numbered && std::ranges::find(kDevices, stem) == kDevices.end();
}


ScriptHost::ScriptHost(const Vfs::FileSystem &fileSystem, HostLimits limits)
    : m_fileSystem{fileSystem}, m_limits{limits}, m_pImpl{std::make_unique<Impl>(*this)}
{
	RegisterTypes();
}


ScriptHost::~ScriptHost() = default;


void ScriptHost::SendCommandsTo(Sim::SimWorld &world, Sender sender)
{
	m_pWorld = &world;
	m_sender = std::move(sender);
}


void ScriptHost::SendCommandsTo(Sim::SimWorld &world, std::optional<Sim::Controller> sender)
{
	SendCommandsTo(
	    world, sender ? Sender{[sender](const Sim::SimEvent &) { return sender; }} : Sender{});
}

namespace
{
// The exports WAMR calls as it instantiates a module (wasm_runtime.c,
// execute_post_instantiate_functions), as it does the start function.
constexpr std::array<std::string_view, 3> kInstantiationCalls{
    "_initialize", "__post_instantiate", "__wasm_call_ctors"};

// The id of a custom section (WebAssembly core specification, 5.5.3).
constexpr std::uint8_t kCustomSection = 0;

// The id of a module's start section (WebAssembly core specification, 5.5.10).
constexpr std::uint8_t kStartSection = 8;

// The last id a section has, the data count's (5.5.2): the ones after it are no section of the format.
constexpr std::uint8_t kLastSection = 12;

// A module's magic number, "\0asm", and the version of the binary format, 1 (5.5.16).
constexpr std::array<std::uint8_t, 8> kModuleHeader{0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00};

// The longest a section's size is encoded, a u32 as unsigned LEB128 (5.2.2), and what each byte holds.
constexpr std::size_t kMaxSizeBytes = 5;
constexpr unsigned kSizeBits = 7;
constexpr std::uint8_t kSizeMore = 0x80;
constexpr std::uint8_t kSizeValue = 0x7f;

// The sections that are a count of entries, then the entries (5.5.2): every one but the custom (0),
// start (8) and data count (12) sections.
constexpr std::array<std::uint8_t, 10> kEntrySections{1, 2, 3, 4, 5, 6, 7, 9, 10, 11};

// The largest module a script may be. The suites' modules are 0.4 to 5 KiB, and Manifest's under
// 1 KiB (2026-11-28): this is room for a script that carries tables of its own, and keeps a mod from
// handing WAMR whatever it likes to load.
constexpr std::size_t kMaxModuleBytes = 4 * Core::kMebibyte;


// A module's sections as the host reads them before WAMR does: their ids, in order, and the layouts'
// section's text (kLayoutsSection), which a module built before modules carried one has none of.
struct ModuleSections
{
	std::vector<std::uint8_t> ids;
	std::optional<std::string> layouts;
};


// A module's sections. Throws ScriptError naming the script and the module for one larger than
// kMaxModuleBytes, whose header is not the binary format's, with a section that is none of the
// format's or runs past the end, or a custom section whose name does, or with a section of entries
// that claims more of them than it has bytes, since every entry takes one at least: WAMR allocates for
// the count before it reads the entries, and a 29-byte module found by the script fuzz target claimed
// 250 million types (2026-11-28). All before WAMR follows anything the module declares.
ModuleSections ReadSections(
    std::span<const std::uint8_t> module, std::string_view script, std::string_view path)
{
	const auto fail = [&](std::string_view problem) -> ScriptError
	{ return ScriptError{std::format("Script '{}': its module '{}' {}", script, path, problem)}; };

	// An unsigned LEB128 u32 at the cursor, which it moves past it, within the end.
	const auto readNumber = [&](std::size_t &at, std::size_t end)
	{
		std::uint64_t value = 0;
		for (std::size_t length = 0;; ++length)
		{
			if (length == kMaxSizeBytes || at == end)
				throw fail("has a section whose size or count is not a 32-bit number");
			const std::uint8_t byte = module[at++];
			value |= std::uint64_t{static_cast<std::uint8_t>(byte & kSizeValue)}
			         << (kSizeBits * length);
			if ((byte & kSizeMore) == 0)
				return value;
		}
	};

	if (module.size() > kMaxModuleBytes)
		throw fail(
		    std::format(
		        "is {} bytes, more than the {} a module may be", module.size(), kMaxModuleBytes));
	if (module.size() < kModuleHeader.size() ||
	    !std::ranges::equal(module.first(kModuleHeader.size()), kModuleHeader))
		throw fail("is not a WebAssembly module of version 1");
	ModuleSections sections;
	std::size_t at = kModuleHeader.size();
	while (at < module.size())
	{
		const std::uint8_t id = module[at++];
		if (id > kLastSection)
			throw fail(std::format("has a section of id {}, which the format has none of", id));
		const std::uint64_t size = readNumber(at, module.size());
		if (size > module.size() - at)
			throw fail(std::format("has a section of {} bytes, past its end", size));
		const std::size_t end = at + static_cast<std::size_t>(size);
		if (std::ranges::find(kEntrySections, id) != kEntrySections.end())
		{
			std::size_t entries = at;
			const std::uint64_t count = readNumber(entries, end);
			if (count > end - entries)
				throw fail(
				    std::format("has a section of {} entries in {} bytes", count, end - entries));
		}
		else if (id == kCustomSection)
		{
			std::size_t name = at;
			const std::uint64_t length = readNumber(name, end);
			if (length > end - name)
				throw fail(
				    std::format("has a custom section whose name of {} bytes runs past it", length));
			const auto *pName = reinterpret_cast<const char *>(module.data() + name);
			if (std::string_view{pName, static_cast<std::size_t>(length)} == kLayoutsSection)
				sections.layouts =
				    sections.layouts.value_or("") +
				    std::string{pName + length, reinterpret_cast<const char *>(module.data() + end)};
		}
		at = end;
		sections.ids.push_back(id);
	}
	return sections;
}


std::unique_ptr<Instance> InstantiateCapped(
    HostScript &script, wasm_module_t module, std::uint32_t heapBytes, std::uint32_t maxPages)
{
	std::array<char, 256> error{};
	InstantiationArgs arguments{};
	arguments.default_stack_size = kStackBytes;
	arguments.host_managed_heap_size = heapBytes;
	arguments.max_memory_pages = maxPages;
	auto pInstance = std::make_unique<Instance>();
	pInstance->instance = wasm_runtime_instantiate_ex(
	    module, &arguments, error.data(), static_cast<std::uint32_t>(error.size()));
	if (pInstance->instance == nullptr)
		throw ScriptError{
		    std::format("Script '{}': it could not be instantiated: {}", script.name, error.data())};
	wasm_runtime_set_custom_data(pInstance->instance, &script);
	pInstance->environment = wasm_runtime_create_exec_env(pInstance->instance, kStackBytes);
	if (pInstance->environment == nullptr)
		throw ScriptError{
		    std::format("Script '{}': no environment could be made to call it in", script.name)};
	return pInstance;
}


// The most bytes the instance's memory may grow to, its host heap's included.
std::uint64_t MostBytes(const Instance &instance)
{
	wasm_memory_inst_t memory = wasm_runtime_get_default_memory(instance.instance);
	return memory != nullptr ? wasm_memory_get_max_page_count(memory) *
	                               std::uint64_t{wasm_memory_get_bytes_per_page(memory)}
	                         : 0;
}


// An instance whose memory, its host heap's included, never grows past the definition's pages. WAMR
// places the heap after it applies the cap, adding pages for it (or, to a module of one page that
// cannot grow, enlarging that page), so the cap is lowered by what the heap took. Throws ScriptError
// naming the script when its pages leave the heap no room.
std::unique_ptr<Instance> Instantiate(
    HostScript &script, wasm_module_t module, std::uint32_t heapBytes = kHeapBytes)
{
	const std::uint64_t allowed = std::uint64_t{script.definition.memoryPages} * kPageBytes;
	std::uint32_t cap = script.memoryPages;
	for (;;)
	{
		std::unique_ptr<Instance> pInstance = InstantiateCapped(script, module, heapBytes, cap);
		const std::uint64_t most = MostBytes(*pInstance);
		if (most <= allowed)
			return pInstance;
		const std::uint64_t over = Math::DivideUp(most - allowed, kPageBytes);
		if (over >= cap)
			throw ScriptError{std::format(
			    "Script '{}': its {} pages of memory leave no room for the host's heap of {} bytes",
			    script.name, script.definition.memoryPages, heapBytes)};
		cap -= static_cast<std::uint32_t>(over);
	}
}


// Frees what the script's reads copied into its heap, those from the index on.
void FreeReads(HostScript &script, const Instance &instance, std::size_t from = 0)
{
	for (std::size_t index = from; index < script.reads.size(); ++index)
		wasm_runtime_module_free(instance.instance, script.reads[index]);
	script.reads.resize(from);
}


// Runs a call under the script's fuel and the host's time limit. The arguments are WAMR's cells, and
// hold the results after. What a call that returned read is the caller's to free, as its answer may be
// among it; one that did not has its own freed here, and an outer call's left.
bool Run(
    HostScript &script, Instance &instance, Watchdog &watchdog, std::chrono::milliseconds limit,
    std::string_view function, std::span<std::uint32_t> cells, std::uint32_t argumentCells)
{
	wasm_function_inst_t pFunction =
	    wasm_runtime_lookup_function(instance.instance, std::string{function}.c_str());
	if (pFunction == nullptr)
		throw std::logic_error{std::format("Script '{}' has no export '{}'", script.name, function)};
	script.refusal.clear();
	const std::size_t reads = script.reads.size();
	const std::uint32_t fuel = std::min<std::uint32_t>(script.definition.fuel, INT32_MAX);
	wasm_runtime_set_instruction_count_limit(instance.environment, static_cast<int>(fuel));
	watchdog.Arm(instance.instance, limit);
	std::vector<HostScript *> &working = script.pHost->working;
	working.push_back(&script);
	const bool returned =
	    wasm_runtime_call_wasm(instance.environment, pFunction, argumentCells, cells.data());
	working.pop_back();
	const Watchdog::Ending ending = watchdog.Disarm();
	++script.status.calls;
	const int left = wasm_runtime_get_instruction_count_left(instance.environment);
	script.status.lastFuel = fuel - static_cast<std::uint32_t>(std::max(left, 0));
	script.status.mostFuel = std::max(script.status.mostFuel, script.status.lastFuel);
	if (returned && ending == Watchdog::Ending::Returned)
		return true;
	FreeReads(script, instance, reads);

	// A call stopped or cut short as it returned is not answered; what the watchdog set would otherwise
	// end the next call.
	const char *pException = wasm_runtime_get_exception(instance.instance);
	const std::string why =
	    !script.refusal.empty() ? script.refusal : (pException ? pException : "it trapped");
	wasm_runtime_clear_exception(instance.instance);
	if (ending == Watchdog::Ending::Cut)
		return false;
	if (ending == Watchdog::Ending::Stopped)
	{
		script.status.stopped = true;
		script.status.lastTrap = std::format("{}: {}", function, why);
		Core::Log(
		    Core::Severity::Error, kScript,
		    "Script '{}': {} ran past the time limit of {} ms, and the script is not called again this "
		    "run",
		    script.name, function, limit.count());
		return false;
	}
	RecordTrap(
	    script, std::format("{}: {}", function, why), std::format("{} trapped: {}", function, why));
	return false;
}
} // namespace


void ScriptHost::Load(std::string_view name, const ScriptDefinition &definition, Reach reach)
{
	const auto fail = [&](std::string_view what) -> ScriptError
	{ return ScriptError{std::format("Script '{}': {}", name, what)}; };
	const auto lacks = [&](Lack lack, std::string_view type, std::string_view what) -> ScriptError
	{ return ScriptError{std::format("Script '{}': {}", name, what), lack, std::string{type}}; };

	if (const auto same = m_pImpl->scripts.find(name);
	    same != m_pImpl->scripts.end() && same->second->reach != reach)
		throw fail(
		    std::format(
		        "a script of that name is loaded from {}",
		        reach == Reach::Screen ? kScriptDirectory : kScreenScriptDirectory));
	if (reach == Reach::Screen && !definition.inputs.empty())
		throw fail(
		    std::format(
		        "it answers the input '{}', which the world's step asks for: a script of the client's "
		        "alone, under {}, may not",
		        definition.inputs.front().input, kScreenScriptDirectory));

	if (definition.module.empty())
		throw fail("it names no module");
	if (definition.fuel == 0 || definition.fuel > m_limits.fuel)
		throw fail(
		    std::format(
		        "its fuel of {} is not between 1 and the host's {}", definition.fuel, m_limits.fuel));
	if (definition.memoryPages == 0 || definition.memoryPages > m_limits.memoryPages)
		throw fail(
		    std::format(
		        "its {} pages of memory are not between 1 and the host's {}", definition.memoryPages,
		        m_limits.memoryPages));

	// The imports it may make: "log", "input" for a script that answers inputs, and a send for each
	// command it is granted.
	std::set<std::string, std::less<>> allowed;
	std::vector<const TypeLayout *> used;
	std::vector<Need> needs;
	bool shows = false;
	bool presses = false;
	bool plays = false;
	for (const std::string &capability : definition.capabilities)
	{
		if (capability == kLogCapability)
		{
			allowed.insert(capability);
			continue;
		}
		if (capability == kStoreCapability)
		{
			allowed.emplace(kStoreImport);
			allowed.emplace(kLoadImport);
			continue;
		}
		if (capability == kSettingsCapability)
		{
			allowed.emplace(kSettingStoreImport);
			allowed.emplace(kSettingLoadImport);
			continue;
		}
		if (capability == kTimeCapability)
		{
			for (const char *pImport :
			     {kTimeSecondsImport, kTimeStepImport, kTimerStartImport, kTimerStopImport})
				allowed.emplace(pImport);
			continue;
		}
		if (capability == kMidiCapability || capability == kFilesCapability)
		{
			// The world is to come out the same on a machine that has neither.
			if (reach == Reach::World)
				throw fail(
				    std::format(
				        "it is granted '{}', which is the player's own machine's: a script under {} "
				        "may "
				        "have it, and none of the world's",
				        capability, kScreenScriptDirectory));
			if (capability == kFilesCapability)
			{
				for (const char *pImport : {kFileWriteImport, kFileReadImport, kFileNameImport})
					allowed.emplace(pImport);
				continue;
			}
			plays = true;
			for (const char *pImport :
			     {kMidiPortImport, kMidiOpenImport, kMidiPaceImport, kMidiSendImport, kMidiAskImport,
			      kMidiStopImport, kMidiReadImport, kMidiGoneImport, kMidiComingImport})
				allowed.emplace(pImport);
			continue;
		}
		if (capability == kActionsCapability)
		{
			presses = true;
			continue;
		}
		if (capability == kScreenCapability)
		{
			shows = true;
			for (const char *pImport :
			     {kScreenOpenImport, kScreenCloseImport, kScreenTextImport, kScreenNumberImport,
			      kScreenFlagImport, kScreenRowsImport})
				allowed.emplace(pImport);
			continue;
		}
		if (capability.starts_with(kCallPrefix))
		{
			const std::string_view wanted = std::string_view{capability}.substr(kCallPrefix.size());
			const std::size_t slash = wanted.find('/');
			if (slash == 0 || slash == std::string_view::npos || slash + 1 == wanted.size())
				throw fail(
				    std::format(
				        "'{}' is not the name of a function of another mod's: call:<mod>/<function>",
				        capability));
			if (!allowed.insert(capability).second)
				throw fail(std::format("it is granted '{}' twice", capability));
			Runtime::Get().EnsureCall(capability);
			needs.push_back({.import = capability, .handler = {}});
			continue;
		}
		const bool finds = capability.starts_with(kFindPrefix);
		if (finds || capability.starts_with(kReadPrefix))
		{
			const std::string_view component =
			    std::string_view{capability}.substr(finds ? kFindPrefix.size() : kReadPrefix.size());
			const entt::meta_type type = Reflect::Resolve(component);
			if (!type || !Reflect::HasAll(Reflect::AttributesOf(type), Reflect::Attribute::Script))
				throw lacks(
				    Lack::Component, component,
				    std::format("it needs '{}', a type this game does not give scripts", capability));
			if (m_pWorld == nullptr || !m_pWorld->Shows(type.info().hash()))
				throw lacks(
				    Lack::Component, component,
				    std::format(
				        "it needs '{}', a component this game's world does not show", capability));
			allowed.insert(capability);
			if (finds)
			{
				Runtime::Get().EnsureFind(type);
				continue;
			}
			used.push_back(&m_pImpl->bindings.Layout(type));
			Runtime::Get().EnsureRead(type);
			continue;
		}
		if (!capability.starts_with(kSendPrefix))
			throw fail(
			    std::format(
			        "'{}' is not a capability: log, store, settings, time, actions, ui, midi, "
			        "files, send:<command>, read:<component>, find:<component> or "
			        "call:<mod>/<function>",
			        capability));
		const std::string_view command = std::string_view{capability}.substr(kSendPrefix.size());
		const entt::meta_type type = Reflect::Resolve(command);
		if (!type || !Reflect::HasAll(Reflect::AttributesOf(type), Reflect::Attribute::Script))
			throw lacks(
			    Lack::Command, command,
			    std::format("it needs '{}', a type this game does not give scripts", capability));
		if (m_pWorld == nullptr || !m_pWorld->Accepts(type))
			throw lacks(
			    Lack::Command, command,
			    std::format("it needs '{}', a command nothing in this game applies", capability));
		used.push_back(&m_pImpl->bindings.Layout(type));
		Runtime::Get().EnsureSend(type);
		allowed.insert(capability);
	}
	if (!definition.inputs.empty())
		allowed.emplace(kInputImport);

	auto pScript = std::make_unique<Script>();
	pScript->pHost = m_pImpl.get();
	pScript->name = std::string{name};
	pScript->definition = definition;
	pScript->reach = reach;
	pScript->status.name = pScript->name;
	pScript->shows = shows;
	pScript->plays = plays;
	pScript->needs = std::move(needs);

	for (const EventHandler &handler : definition.events)
	{
		if (const std::size_t slash = handler.event.find('/'); slash != std::string::npos)
		{
			if (slash == 0 || slash + 1 == handler.event.size() || handler.function.empty())
				throw fail(
				    std::format(
				        "its handler '{}' of '{}' is not one of another mod's event: <mod>/<event>",
				        handler.function, handler.event));
			pScript->needs.push_back(
			    {.import = std::format("{}{}", kHearPrefix, handler.event),
			     .handler = handler.function});
			continue;
		}
		const entt::meta_type type = Reflect::Resolve(handler.event);
		if (!type || !Reflect::HasAll(Reflect::AttributesOf(type), Reflect::Attribute::Script))
			throw lacks(
			    Lack::Event, handler.event,
			    std::format(
			        "it needs the event '{}', which this game does not give scripts", handler.event));
		if (handler.function.empty())
			throw fail(std::format("its handler of '{}' names no function", handler.event));
		pScript->handlers.push_back(
		    {type.info().hash(), handler.function, &m_pImpl->bindings.Layout(type)});
		used.push_back(pScript->handlers.back().pLayout);
	}
	std::set<std::string_view> inputs;
	for (const InputFunction &input : definition.inputs)
	{
		if (input.input.empty() || input.function.empty())
			throw fail("an input needs a name and a function");
		if (!inputs.insert(input.input).second)
			throw fail(std::format("it answers input '{}' twice", input.input));
		if (const auto other = m_pImpl->answers.find(input.input);
		    other != m_pImpl->answers.end() && other->second->name != name)
			throw fail(
			    std::format(
			        "input '{}' is answered by script '{}' already", input.input, other->second->name));
	}
	if (!definition.actions.empty() && !presses)
		throw fail("it declares actions, and is not granted 'actions'");
	if (definition.actions.size() > m_limits.actions)
		throw fail(
		    std::format(
		        "it declares {} actions, more than the {} a script may", definition.actions.size(),
		        m_limits.actions));
	std::set<std::string_view> actions;
	for (const std::string &action : definition.actions)
	{
		// A segment of the key the player's binding is kept under.
		if (!Core::Config::IsKeySegment(action) || action.size() > kMaxKeyBytes)
			throw fail(
			    std::format(
			        "its action '{}' is not a name of 1 to {} letters, digits and underscores", action,
			        kMaxKeyBytes));
		if (!actions.insert(action).second)
			throw fail(std::format("it declares the action '{}' twice", action));
	}
	const auto shaped = [&](const std::string &offer, const std::string &name) -> const TypeLayout *
	{
		const entt::meta_type type = Reflect::Resolve(name);
		if (!type || !Reflect::HasAll(Reflect::AttributesOf(type), Reflect::Attribute::Script))
			throw fail(
			    std::format(
			        "it offers '{}' with a '{}', a type this game does not give scripts", offer, name));
		used.push_back(&m_pImpl->bindings.Layout(type));
		return used.back();
	};
	for (const FunctionOffer &offer : definition.offers)
		pScript->offers.push_back(
		    {{offer.name, offer.takes.empty() ? nullptr : shaped(offer.name, offer.takes),
		      offer.answers.empty() ? nullptr : shaped(offer.name, offer.answers)},
		     offer.function});
	for (const auto &[kind, shapes] :
	     {std::pair{OfferKind::Event, &definition.tells},
	      std::pair{OfferKind::Value, &definition.publishes}})
		for (const NamedShape &shape : *shapes)
			pScript->offers.push_back(
			    {{shape.name, shaped(shape.name, shape.type), nullptr, kind}, {}});
	for (const Offered &offer : pScript->offers)
		if (!IsOfferName(offer.layout.name))
			throw fail(
			    std::format(
			        "what it offers as '{}' is not a name of 1 to {} letters, digits and underscores, "
			        "with "
			        "'@2' and on after it for a version",
			        offer.layout.name, kMaxKeyBytes));
	if (!definition.tells.empty())
		allowed.emplace(kTellImport);
	if (!definition.publishes.empty())
		allowed.emplace(kPublishImport);
	if (definition.publishes.size() > m_limits.values)
		throw fail(
		    std::format(
		        "it publishes {} values, more than the {} a script may", definition.publishes.size(),
		        m_limits.values));
	pScript->moduleInfo = m_fileSystem.Find(definition.module);
	const std::optional<std::vector<std::byte>> bytes = m_fileSystem.Read(definition.module);
	if (!bytes || !pScript->moduleInfo)
		throw fail(std::format("there is no module at '{}'", definition.module));
	pScript->status.mod = MountOf(pScript->moduleInfo->mount);
	for (auto offer = pScript->offers.begin(); offer != pScript->offers.end(); ++offer)
	{
		// As the bindings write them, where a version's mark is an underscore.
		const auto written = [](std::string offered)
		{
			std::ranges::replace(offered, '@', '_');
			return offered;
		};
		const auto same = [&](const Offered &other)
		{
			return written(other.layout.name) == written(offer->layout.name) &&
			       other.layout.kind == offer->layout.kind;
		};
		if (std::any_of(pScript->offers.begin(), offer, same))
			throw fail(std::format("it offers '{}' twice", offer->layout.name));
		for (const auto &[other, pOther] : m_pImpl->scripts)
			if (other != name && ModName(pOther->status.mod) == ModName(pScript->status.mod) &&
			    std::ranges::any_of(pOther->offers, same))
				throw fail(
				    std::format(
				        "its mod's script '{}' offers '{}' already", other, offer->layout.name));
	}
	pScript->bytes.resize(bytes->size());
	std::ranges::transform(
	    *bytes, pScript->bytes.begin(),
	    [](std::byte byte) { return std::to_integer<std::uint8_t>(byte); });
	ModuleSections sections = ReadSections(pScript->bytes, name, definition.module);
	std::array<char, 256> error{};
	pScript->module = wasm_runtime_load(
	    pScript->bytes.data(), static_cast<std::uint32_t>(pScript->bytes.size()), error.data(),
	    static_cast<std::uint32_t>(error.size()));
	if (pScript->module == nullptr)
		throw fail(std::format("'{}' is not a module it can run: {}", definition.module, error.data()));

	// WAMR runs a start function and these exports as it instantiates, before a call's fuel and time
	// limit are set, so a module with any of them is refused rather than run unbounded.
	if (std::ranges::find(sections.ids, kStartSection) != sections.ids.end())
		throw fail(std::format("its module '{}' has a start function", definition.module));
	pScript->memoryPages = definition.memoryPages;
	const std::int32_t exports = wasm_runtime_get_export_count(pScript->module);
	for (std::int32_t index = 0; index < exports; ++index)
	{
		wasm_export_t exported{};
		wasm_runtime_get_export_type(pScript->module, index, &exported);
		if (exported.kind == WASM_IMPORT_EXPORT_KIND_FUNC && exported.name != nullptr &&
		    std::ranges::find(kInstantiationCalls, std::string_view{exported.name}) !=
		        kInstantiationCalls.end())
			throw fail(
			    std::format(
			        "its module '{}' exports '{}', which would run as it is instantiated",
			        definition.module, exported.name));
		if (exported.kind != WASM_IMPORT_EXPORT_KIND_MEMORY)
			continue;
		const std::uint32_t initial = wasm_memory_type_get_init_page_count(exported.u.memory_type);
		if (initial > definition.memoryPages)
			throw fail(
			    std::format(
			        "its module starts with {} pages of memory, more than the {} it is allowed",
			        initial, definition.memoryPages));
		pScript->memoryPages = std::min(
		    definition.memoryPages, wasm_memory_type_get_max_page_count(exported.u.memory_type));
	}

	const std::int32_t imports = wasm_runtime_get_import_count(pScript->module);
	for (std::int32_t index = 0; index < imports; ++index)
	{
		wasm_import_t import{};
		wasm_runtime_get_import_type(pScript->module, index, &import);
		const std::string_view module =
		    import.module_name ? std::string_view{import.module_name} : std::string_view{};
		const std::string_view imported =
		    import.name ? std::string_view{import.name} : std::string_view{};
		if (module != kHostModule || import.kind != WASM_IMPORT_EXPORT_KIND_FUNC)
			throw fail(
			    std::format(
			        "it imports '{}' from '{}', which the host does not offer", imported, module));
		if (!allowed.contains(imported))
			throw fail(std::format("it imports '{}', which it is not granted", imported));
		if (!import.linked)
			throw fail(std::format("it imports '{}' with another signature than the host's", imported));
	}

	// Each type it uses laid out as the bindings it was built against laid it out (kLayoutsSection).
	if (!sections.layouts)
		Core::Log(
		    Core::Severity::Warning, kScript,
		    "Script '{}': its module '{}' carries no layouts, as one built before modules did: rebuild "
		    "it against this build's bindings (script_bindings), so a type it uses that is laid out "
		    "anew "
		    "is refused rather than misread",
		    name, definition.module);
	else
		for (const TypeLayout *pLayout : used)
		{
			// Each file the module was made of has its own line for the type.
			const std::string expected = LayoutLine(*pLayout);
			bool named = false;
			bool differs = false;
			for (const auto line : std::views::split(*sections.layouts, '\n'))
			{
				const std::string_view text{line.begin(), line.end()};
				if (!text.starts_with(pLayout->name + ' '))
					continue;
				named = true;
				differs = differs || text != expected;
			}
			if (!named || differs)
				throw fail(
				    std::format(
				        "its module '{}' was built against {} '{}': rebuild it against this build's "
				        "bindings (script_bindings)",
				        definition.module, named ? "another layout of" : "bindings without",
				        pLayout->name));
		}

	pScript->made = ++m_pImpl->making;
	pScript->layouts = std::move(sections.layouts);
	pScript->pHandlers = Instantiate(*pScript, pScript->module);
	for (const Script::Handler &handler : pScript->handlers)
	{
		wasm_function_inst_t pFunction =
		    wasm_runtime_lookup_function(pScript->pHandlers->instance, handler.function.c_str());
		if (pFunction == nullptr || !HasSignature(pFunction, pScript->pHandlers->instance, kOneI32, {}))
			throw fail(
			    std::format(
			        "its handler '{}' is not exported as void {}(const {} *)", handler.function,
			        handler.function, handler.pLayout->cName));
	}
	for (const InputFunction &input : definition.inputs)
	{
		wasm_function_inst_t pFunction =
		    wasm_runtime_lookup_function(pScript->pHandlers->instance, input.function.c_str());
		if (pFunction == nullptr || !HasSignature(pFunction, pScript->pHandlers->instance, {}, kOneF64))
			throw fail(
			    std::format(
			        "its input '{}' is not exported as double {}(void)", input.function,
			        input.function));
	}
	for (const Need &need : pScript->needs)
	{
		if (need.handler.empty())
			continue;
		wasm_function_inst_t pFunction =
		    wasm_runtime_lookup_function(pScript->pHandlers->instance, need.handler.c_str());
		if (pFunction == nullptr || !HasSignature(pFunction, pScript->pHandlers->instance, kOneI32, {}))
			throw fail(
			    std::format(
			        "its handler '{0}' is not exported as void {0}(const <type> *)", need.handler));
	}
	for (const Offered &offer : pScript->offers)
	{
		if (offer.layout.kind != OfferKind::Function)
			continue;
		wasm_function_inst_t pFunction =
		    wasm_runtime_lookup_function(pScript->pHandlers->instance, offer.function.c_str());
		const TypeLayout *pTakes = offer.layout.pTakes;
		const TypeLayout *pAnswers = offer.layout.pAnswers;
		const std::span<const wasm_valkind_t> results = pAnswers != nullptr
		                                                    ? std::span<const wasm_valkind_t>{kOneI32}
		                                                    : std::span<const wasm_valkind_t>{};
		if (pFunction == nullptr ||
		    !HasSignature(pFunction, pScript->pHandlers->instance, kTwoI32, results))
			throw fail(
			    std::format(
			        "what it offers as '{}' is not exported as {}{}(const {} *, const jettison_string "
			        "*)",
			        offer.layout.name,
			        pAnswers != nullptr ? std::format("const {} *", pAnswers->cName)
			                            : std::string{"void "},
			        offer.function, pTakes != nullptr ? pTakes->cName : std::string{"void"}));
	}
	if (!m_pImpl->gathering)
		if (const std::optional<ScriptError> misfit = m_pImpl->Misfit(*pScript))
			throw ScriptError{*misfit};
	if (!m_pImpl->pWatchdog)
		m_pImpl->pWatchdog = std::make_unique<Watchdog>();

	// A script loaded again for the same mod keeps its screens open, and hears ScreenReady again.
	if (const auto found = m_pImpl->scripts.find(name); found != m_pImpl->scripts.end())
	{
		Script &before = *found->second;
		if (!pScript->shows || before.moduleInfo->mount != pScript->moduleInfo->mount)
			m_pImpl->Lose(before);
		else
			m_pImpl->LoseMidi(before);
		m_pImpl->Remove(found);
	}
	Script &loaded = *m_pImpl->scripts.emplace(std::string{name}, std::move(pScript)).first->second;
	for (const InputFunction &input : loaded.definition.inputs)
		m_pImpl->answers.emplace(input.input, &loaded);
	m_pImpl->Wire();
	// ReloadChanged says its own.
	if (!m_pImpl->reloading)
		Core::Log(
		    Core::Severity::Info, kScript,
		    "Script '{}': {} loaded, {} handler(s), {} input(s), granted {}", loaded.name,
		    loaded.definition.module, loaded.handlers.size(), loaded.definition.inputs.size(),
		    loaded.definition.capabilities.empty() ? std::string{"nothing"}
		                                           : Core::Join(loaded.definition.capabilities, ", "));
}


std::size_t ScriptHost::LoadAll(
    const Sim::DefinitionRegistry &definitions, std::span<const std::string_view> directories,
    Reach reach)
{
	std::size_t loaded = 0;
	const std::vector<std::string> names = definitions.Names<ScriptDefinition>();
	std::vector<std::string> gone;
	for (const auto &[name, pScript] : m_pImpl->scripts)
		if (pScript->reach == reach && !std::ranges::binary_search(names, name))
			gone.push_back(name);
	for (const std::string &name : gone)
		Unload(name);
	std::erase_if(m_pImpl->left, [reach](const auto &each) { return each.first.second == reach; });
	const auto leaveOut = [&](const std::string &name, const std::exception &error)
	{
		Core::Log(Core::Severity::Error, kScript, "{}; it is left out", error.what());
		const auto *pError = dynamic_cast<const ScriptError *>(&error);
		const std::span<const Sim::DefinitionSource> sources =
		    definitions.Sources<ScriptDefinition>(name);
		m_pImpl->left.insert_or_assign(
		    std::pair{name, reach},
		    ScriptRefusal{
		        name, sources.empty() ? std::string{} : std::string{MountOf(sources.front().mount)},
		        pError != nullptr ? pError->WhatLacks() : Lack::None,
		        pError != nullptr ? pError->Lacking() : std::string{}, error.what()});
	};
	m_pImpl->gathering = true;
	for (const std::string &name : names)
	{
		try
		{
			const ScriptDefinition &definition = *definitions.Find<ScriptDefinition>(name);
			if (const auto found = m_pImpl->scripts.find(name);
			    found != m_pImpl->scripts.end() && found->second->reach == reach &&
			    found->second->definition == definition &&
			    found->second->moduleInfo == m_fileSystem.Stamp(definition.module))
			{
				++loaded;
				continue;
			}
			const auto holds = [&](std::string_view directory)
			{ return definition.module.starts_with(std::format("{}/", directory)); };
			if (!directories.empty() && std::ranges::none_of(directories, holds))
				throw ScriptError{std::format(
				    "Script '{}': its module '{}' is not under {}", name, definition.module,
				    Core::Join(directories, ", ", [](std::string_view each) { return each; }))};
			Load(name, definition, reach);
			++loaded;
		}
		catch (const std::exception &error)
		{
			leaveOut(name, error);
		}
	}
	m_pImpl->gathering = false;

	// Whatever order they loaded in; and from the first again after each, as another may call on it.
	for (auto each = m_pImpl->scripts.begin(); each != m_pImpl->scripts.end();)
	{
		const std::optional<ScriptError> misfit =
		    each->second->reach == reach ? m_pImpl->Misfit(*each->second) : std::nullopt;
		if (!misfit)
		{
			++each;
			continue;
		}
		const std::string name = each->first;
		leaveOut(name, *misfit);
		Unload(name);
		--loaded;
		each = m_pImpl->scripts.begin();
	}
	return loaded;
}


std::vector<ScriptRefusal> ScriptHost::Refused() const
{
	std::vector<ScriptRefusal> refused;
	std::ranges::copy(std::views::values(m_pImpl->left), std::back_inserter(refused));
	return refused;
}


std::size_t ScriptHost::ReloadChanged()
{
	// A pack rebuilt on the disk is opened again first, as the resource manager does before it looks.
	m_fileSystem.Refresh();

	// Gathered first, since loading a script again replaces its entry.
	struct Changed
	{
		std::string name;
		ScriptDefinition definition;
		Reach reach{Reach::World};
		std::optional<Vfs::FileInfo> info;
	};
	std::vector<Changed> changed;
	for (const auto &[name, pScript] : m_pImpl->scripts)
	{
		const std::optional<Vfs::FileInfo> info = m_fileSystem.Stamp(pScript->definition.module);

		// A module gone, as much as one that would not load, is tried again only once it changes.
		if (info == pScript->moduleInfo || (pScript->refused && info == pScript->refusedInfo))
			continue;
		changed.push_back({name, pScript->definition, pScript->reach, info});
	}
	std::size_t reloaded = 0;
	std::set<std::string> said;
	for (const auto &[name, definition, reach, info] : changed)
	{
		try
		{
			m_pImpl->reloading = true;
			Load(name, definition, reach);
			++reloaded;
			// One line a module, however many scripts are of it.
			if (said.insert(definition.module).second)
				Core::Log(
				    Core::Severity::Debug, Core::kResourceLog, "'{}' reloaded", definition.module);
		}
		catch (const std::exception &error)
		{
			Script &kept = *m_pImpl->scripts.find(name)->second;
			kept.refused = true;

			// As it was before it was read: a build that finished since is tried at the next reload.
			kept.refusedInfo = info;
			Core::Log(
			    Core::Severity::Warning, kScript, "{}; the script loaded before it is kept",
			    error.what());
		}
	}
	m_pImpl->reloading = false;
	return reloaded;
}


void ScriptHost::Unload(std::string_view name)
{
	const auto found = m_pImpl->scripts.find(name);
	if (found == m_pImpl->scripts.end())
		return;
	m_pImpl->Lose(*found->second);
	m_pImpl->Remove(found);
}


void ScriptHost::ShowOn(Screens *pScreens)
{
	m_pScreens = pScreens;
	for (const auto &[name, pScript] : m_pImpl->scripts)
		pScript->ready = false;
}


std::string_view ScriptHost::MountOf(std::size_t mount) const
{
	return m_fileSystem.Mounts()[mount].name;
}


void ScriptHost::TellReady()
{
	if (m_pScreens == nullptr)
		return;
	for (const auto &[name, pScript] : m_pImpl->scripts)
		if (pScript->shows && !std::exchange(pScript->ready, true))
			Tell(name, ScreenReady{});
}


void ScriptHost::Advance(double seconds)
{
	m_seconds = seconds;
	for (const auto &[name, pScript] : m_pImpl->scripts)
	{
		if (!std::exchange(pScript->begun, true))
			Tell(name, ScriptReady{});

		// By name, since a handler that hears one may stop or start any of them.
		std::vector<std::string> due;
		for (const auto &[timer, running] : pScript->timers)
			if (running.due <= seconds)
				due.push_back(timer);
		for (std::string &timer : due)
		{
			const auto found = pScript->timers.find(timer);
			if (found == pScript->timers.end() || found->second.due > seconds)
				continue;
			if (Script::Timer &running = found->second; running.repeats)
			{
				running.due += running.seconds;
				if (running.due <= seconds)
					running.due = seconds + running.seconds;
			}
			else
				pScript->timers.erase(found);
			Tell(name, TimerDue{std::move(timer)});
		}
	}
	m_pImpl->TellReady();
	m_pImpl->DeliverTold();
}


std::uint64_t ScriptHost::Step() const
{
	return m_pSnapshot != nullptr ? m_pSnapshot->step : 0;
}


void ScriptHost::Tell(
    std::string_view script, entt::meta_any event, std::span<const std::uint8_t> message)
{
	const auto found = m_pImpl->scripts.find(script);
	if (found == m_pImpl->scripts.end() || !event)
		return;
	bool asked = false;
	found->second->message = message;
	m_pImpl->Give(*found->second, Sim::SimEvent{.event = std::move(event)}, asked);
	found->second->message = {};
}


void ScriptHost::PlayOn(Midi *pMidi)
{
	m_pMidi = pMidi;
}


void ScriptHost::KeepFilesBy(Files *pFiles)
{
	m_pFiles = pFiles;
}


void ScriptHost::Impl::Remove(decltype(scripts)::iterator script)
{
	std::erase_if(answers, [&](const auto &entry) { return entry.second == script->second.get(); });
	scripts.erase(script);
	Wire();
}


void ScriptHost::Impl::Lose(Script &script)
{
	script.timers.clear();
	if ((script.shows || !script.definition.publishes.empty()) && host.m_pScreens != nullptr)
		host.m_pScreens->Forget(script.name);
	LoseMidi(script);
}


void ScriptHost::Impl::LoseMidi(const Script &script) const
{
	if (script.plays && host.m_pMidi != nullptr)
		host.m_pMidi->Forget(script.name);
}


void ScriptHost::Impl::Remake(Script &script)
{
	try
	{
		script.pHandlers = Instantiate(script, script.module);
	}
	catch (const ScriptError &error)
	{
		script.status.stopped = true;
		Core::Log(Core::Severity::Error, kScript, "{}; it is not called again this run", error.what());
	}
}


void ScriptHost::Withhold(
    std::string_view mod, std::span<const std::string> sent, std::span<const std::string> seen)
{
	if (sent.empty() && seen.empty())
	{
		if (const auto own = m_pImpl->withheld.find(mod); own != m_pImpl->withheld.end())
			m_pImpl->withheld.erase(own);
		return;
	}
	const auto hashes = [](std::span<const std::string> names)
	{
		std::set<entt::id_type> types;
		for (const std::string &name : names)
			if (const entt::meta_type type = Reflect::Resolve(name))
				types.insert(type.info().hash());
		return types;
	};
	const Impl::Withheld &own =
	    m_pImpl->withheld.insert_or_assign(std::string{mod}, Impl::Withheld{hashes(sent), hashes(seen)})
	        .first->second;
	if (m_pMidi != nullptr && own.sent.contains(entt::resolve<MidiHeard>().info().hash()))
		for (const auto &[name, pScript] : m_pImpl->scripts)
			if (pScript->plays && pScript->status.mod == mod)
				m_pMidi->Still(name);
}


void ScriptHost::Dispatch(const Sim::SimEvent &event)
{
	if (!event.event)
		return;
	bool asked = false;
	for (const auto &[name, pScript] : m_pImpl->scripts)
		m_pImpl->Give(*pScript, event, asked);
}


bool ScriptHost::Impl::Withholds(
    const Script &script, const entt::meta_type &type, std::set<entt::id_type> Withheld::*way) const
{
	if (withheld.empty())
		return false;
	const auto own = withheld.find(script.status.mod);
	return own != withheld.end() && (own->second.*way).contains(type.info().hash());
}


bool ScriptHost::Impl::WithholdsNow(
    const entt::meta_type &type, std::set<entt::id_type> Withheld::*way) const
{
	return std::any_of(
	    working.begin() + static_cast<std::ptrdiff_t>(actingFrom), working.end(),
	    [&](const Script *pScript) { return Withholds(*pScript, type, way); });
}


void ScriptHost::Impl::Give(Script &script, const Sim::SimEvent &event, bool &asked)
{
	const entt::meta_type type = event.event.type();
	if (Withholds(script, type, &Withheld::seen))
		return;
	for (const Script::Handler &handler : script.handlers)
	{
		if (handler.event != type.info().hash() || script.status.stopped)
			continue;
		if (!std::exchange(asked, true))
			host.m_calling = host.m_sender ? host.m_sender(event) : std::nullopt;

		Hand(script, handler.function, *handler.pLayout, ObjectOf(event.event));
	}
}


namespace
{
// Writes the object into the instance's heap: its offset, or 0 for no room.
std::uint32_t Place(
    const Bindings &bindings, wasm_module_inst_t instance, const TypeLayout &layout,
    const void *pObject)
{
	void *pNative = nullptr;
	const auto offset = static_cast<std::uint32_t>(
	    wasm_runtime_module_malloc(instance, bindings.SizeOf(layout, pObject), &pNative));
	if (offset != 0)
		bindings.Write(layout, pObject, MemoryOf(wasm_runtime_get_default_memory(instance)), offset);
	return offset;
}


// The same for a text, as a jettison_string and its bytes.
std::uint32_t PlaceText(wasm_module_inst_t instance, std::string_view text)
{
	std::array<std::uint32_t, 2> string{0, static_cast<std::uint32_t>(text.size())};
	void *pNative = nullptr;
	const auto offset = static_cast<std::uint32_t>(
	    wasm_runtime_module_malloc(instance, sizeof(string) + text.size(), &pNative));
	if (offset == 0)
		return 0;
	string[0] = offset + static_cast<std::uint32_t>(sizeof(string));
	std::memcpy(pNative, string.data(), sizeof(string));
	std::memcpy(static_cast<std::byte *>(pNative) + sizeof(string), text.data(), text.size());
	return offset;
}
} // namespace


void ScriptHost::Impl::Hand(
    Script &script, const std::string &function, const TypeLayout &layout, const void *pObject)
{
	// A trap made the instance again; the handlers' instance is whatever it is now.
	Instance &instance = *script.pHandlers;
	const std::uint32_t offset = Place(bindings, instance.instance, layout, pObject);
	if (offset == 0)
	{
		const std::string trap = std::format(
		    "no room in its heap for a {} of {} bytes", layout.name, bindings.SizeOf(layout, pObject));
		RecordTrap(script, trap, trap);
		return;
	}
	std::array<std::uint32_t, 1> cells{offset};
	if (Run(script, instance, *pWatchdog, host.m_limits.time, function, cells, 1))
	{
		FreeReads(script, instance);
		wasm_runtime_module_free(instance.instance, offset);
		return;
	}

	// A trap leaves the shadow stack where it was and the heap as it was: the handlers start
	// again from the module, and what they had kept is lost.
	Lose(script);
	if (!script.status.stopped)
		Remake(script);
}


void ScriptHost::Impl::Meet(const Script &script, Need &need) const
{
	need.pLibrary = nullptr;
	need.pOffer = nullptr;
	for (const auto &[name, pLibrary] : scripts)
	{
		// One of the world's may not lean on what a server and the other players do not have.
		if (name == script.name || (script.reach == Reach::World && pLibrary->reach != Reach::World))
			continue;
		for (const Offered &offer : pLibrary->offers)
			if (offer.layout.kind != OfferKind::Value &&
			    OfferImport(ModName(pLibrary->status.mod), offer.layout) == need.import)
			{
				need.pLibrary = pLibrary.get();
				need.pOffer = &offer;
				return;
			}
	}
}


bool ScriptHost::Impl::BuiltAgainst(const Script &script, const Need &need)
{
	if (!script.layouts)
		return true;
	const std::string expected = OfferLine(need.import, need.pOffer->layout);
	return std::ranges::any_of(
	    std::views::split(*script.layouts, '\n'),
	    [&](const auto &line) { return std::string_view{line.begin(), line.end()} == expected; });
}


void ScriptHost::Impl::Wire()
{
	for (const auto &[name, pScript] : scripts)
		for (Need &need : pScript->needs)
		{
			Meet(*pScript, need);

			// Made anew with other shapes under a script that stays: what either handed would be
			// misread.
			if (need.pOffer != nullptr && !BuiltAgainst(*pScript, need))
				need.pLibrary = nullptr;
		}
}


std::optional<ScriptError> ScriptHost::Impl::Misfit(const Script &script) const
{
	for (const Need &wanted : script.needs)
	{
		Need need = wanted;
		Meet(script, need);
		const std::string_view function =
		    std::string_view{need.import}.substr(need.import.find(':') + 1);
		const std::string_view mod = need.Mod();
		const auto fail = [&](Lack lack, std::string_view what)
		{
			return ScriptError{
			    std::format("Script '{}': it needs '{}', {}", script.name, need.import, what), lack,
			    std::string{lack == Lack::None ? std::string_view{} : function}};
		};
		if (need.pOffer == nullptr)
		{
			const bool there = std::ranges::any_of(
			    scripts,
			    [&](const auto &each)
			    {
				    return ModName(each.second->status.mod) == mod && each.first != script.name &&
				           (script.reach == Reach::Screen || each.second->reach == Reach::World);
			    });
			if (there)
				return fail(Lack::Function, "which that mod does not offer");
			continue;
		}
		if (!BuiltAgainst(script, need))
			return fail(
			    Lack::None,
			    "and its module was not built against what that mod offers now: rebuild it against the "
			    "bindings this build writes while that mod is loaded (script_bindings)");
	}
	return std::nullopt;
}


entt::meta_any ScriptHost::Impl::Take(
    const TypeLayout &layout, wasm_module_inst_t instance, std::uint32_t offset,
    std::string_view what) const
{
	wasm_memory_inst_t memory = wasm_runtime_get_default_memory(instance);
	if (memory == nullptr || offset == 0)
		throw BindingError{std::format("{}: no '{}' was given", what, layout.name)};
	entt::meta_any value = layout.type.construct();
	bindings.Read(layout, MemoryOf(memory), offset, ObjectOf(value));
	if (const std::uint32_t size = bindings.SizeOf(layout, ObjectOf(value));
	    size > Limits().handedBytes)
		throw BindingError{std::format(
		    "{}: a '{}' of {} bytes, past the {} one script may hand another", what, layout.name, size,
		    Limits().handedBytes)};
	return value;
}


const OfferLayout &ScriptHost::Impl::OwnOffer(
    const Script &script, OfferKind kind, std::string_view name)
{
	const auto own = std::ranges::find_if(
	    script.offers,
	    [&](const Offered &offer) { return offer.layout.kind == kind && offer.layout.name == name; });
	if (own == script.offers.end())
		throw std::invalid_argument{std::format(
		    "its definition does not list '{}' among what it {}", name,
		    kind == OfferKind::Event ? "tells" : "publishes")};
	return own->layout;
}


void ScriptHost::Impl::TellOthers(
    std::string_view name, std::uint32_t offset, wasm_exec_env_t environment)
{
	const Script &script = *CallingScript(environment);
	const OfferLayout &event = OwnOffer(script, OfferKind::Event, name);
	if (std::ranges::count(waiting, &script, &Told::pBy) >= Limits().told)
		throw std::invalid_argument{
		    std::format("it told more than the {} events a script may in a frame", Limits().told)};
	std::string import = OfferImport(ModName(script.status.mod), event);
	entt::meta_any value =
	    Take(*event.pTakes, wasm_runtime_get_module_inst(environment), offset, import);
	if (!WithholdsNow(value.type(), &Withheld::seen))
		waiting.push_back({&script, std::move(import), event.pTakes, std::move(value)});
}


void ScriptHost::Impl::Publish(std::string_view name, std::uint32_t offset, wasm_exec_env_t environment)
{
	const Script &script = *CallingScript(environment);
	const OfferLayout &value = OwnOffer(script, OfferKind::Value, name);
	const entt::meta_any shown =
	    Take(*value.pTakes, wasm_runtime_get_module_inst(environment), offset, name);
	if (host.m_pScreens != nullptr && !WithholdsNow(shown.type(), &Withheld::seen))
		host.m_pScreens->Publish({script.name, script.status.mod}, name, shown);
}


void ScriptHost::Impl::TellReady()
{
	for (const auto &[name, pScript] : scripts)
	{
		std::set<std::string> ready;
		for (Need &need : pScript->needs)
			if (need.pLibrary != nullptr && !need.pLibrary->status.stopped &&
			    std::exchange(need.told, need.pLibrary->made) != need.pLibrary->made)
				ready.emplace(need.Mod());
		for (const std::string &mod : ready)
			host.Tell(name, ModReady{mod});
	}
}


void ScriptHost::Impl::DeliverTold()
{
	for (const Told &told : std::exchange(waiting, {}))
	{
		bool asked = false;
		for (const auto &[name, pScript] : scripts)
			for (const Need &need : pScript->needs)
			{
				if (need.import != told.import || need.pLibrary == nullptr ||
				    need.pOffer->layout.pTakes != told.pLayout || pScript->status.stopped ||
				    Withholds(*pScript, told.value.type(), &Withheld::seen))
					continue;

				// Asked with no type, as the event may be of a type of the game's that it did not tell.
				if (!std::exchange(asked, true))
					host.m_calling = host.m_sender ? host.m_sender(Sim::SimEvent{}) : std::nullopt;
				Hand(*pScript, need.handler, *told.pLayout, ObjectOf(told.value));
			}
	}
}


std::uint32_t ScriptHost::Impl::CallOffer(
    const std::string &import, std::uint32_t offset, wasm_exec_env_t environment)
{
	Script &caller = *CallingScript(environment);
	wasm_module_inst_t asking = wasm_runtime_get_module_inst(environment);
	const Need &need = *std::ranges::find(caller.needs, import, &Need::import);

	// A mod may live without another, so it is given none, and the log says why once.
	const auto without = [&](const std::string &why) -> std::uint32_t
	{
		if (caller.told.insert(import + why).second)
			Core::Log(
			    Core::Severity::Warning, kScript, "Script '{}' calls '{}' in vain: {}", caller.name,
			    import, why);
		return 0;
	};
	if (need.pLibrary == nullptr)
		return without("no mod loaded offers it in the shapes it was built against");
	Script &library = *need.pLibrary;
	const Offered &offer = *need.pOffer;
	const auto stopped = [&]
	{ return std::format("the script '{}' was stopped: {}", library.name, library.status.lastTrap); };
	if (library.status.stopped)
		return without(stopped());
	if (std::ranges::find(working, &library) != working.end())
		return without(std::format("the script '{}' is at work already", library.name));
	if (working.size() > Limits().calls)
		return without(std::format("calls go {} deep at the most", Limits().calls));
	entt::meta_any value;
	if (offer.layout.pTakes != nullptr)
		value = Take(*offer.layout.pTakes, asking, offset, import);

	// One that has not begun does so first, for itself and not for its caller.
	if (!std::exchange(library.begun, true))
	{
		const std::optional<Sim::Controller> calling = host.m_calling;
		const std::size_t acting = std::exchange(actingFrom, working.size());
		host.Tell(library.name, ScriptReady{});
		actingFrom = acting;
		host.m_calling = calling;
		if (library.status.stopped)
			return without(stopped());
	}

	Instance &instance = *library.pHandlers;
	const std::uint32_t argument =
	    value ? Place(bindings, instance.instance, *offer.layout.pTakes, ObjectOf(value)) : 0;
	const std::uint32_t by = PlaceText(instance.instance, ModName(caller.status.mod));
	const auto release = [&]
	{
		FreeReads(library, instance);
		wasm_runtime_module_free(instance.instance, argument);
		wasm_runtime_module_free(instance.instance, by);
	};
	if (by == 0 || (value && argument == 0))
	{
		release();
		return without(std::format("the script '{}' has no room in its heap", library.name));
	}
	std::array<std::uint32_t, 2> cells{argument, by};

	// Its caller's deadline is the one that counts, and always passes before this.
	const bool returned =
	    Run(library, instance, *pWatchdog, 2 * host.m_limits.time, offer.function, cells, 2);

	// It ran on fuel of its own, so that a caller with little left cannot have it trap midway and lose
	// what it keeps for others; and the caller pays for it, and traps as it goes on if it cannot.
	const int remaining = wasm_runtime_get_instruction_count_left(environment);
	wasm_runtime_set_instruction_count_limit(
	    environment, std::max(remaining - static_cast<int>(library.status.lastFuel), 0));
	if (!returned)
	{
		Lose(library);
		if (!library.status.stopped)
			Remake(library);
		return without(std::format("the script '{}' trapped", library.name));
	}
	if (offer.layout.pAnswers == nullptr)
	{
		release();
		return 1;
	}
	entt::meta_any answer;
	try
	{
		if (cells[0] != 0)
			answer = Take(*offer.layout.pAnswers, instance.instance, cells[0], offer.layout.name);
	}
	catch (const BindingError &error)
	{
		RecordTrap(library, error.what(), error.what());
	}
	release();
	if (!answer || Withholds(caller, answer.type(), &Withheld::seen))
		return 0;
	const std::uint32_t given = Place(bindings, asking, *offer.layout.pAnswers, ObjectOf(answer));
	if (given == 0)
		throw BindingError{std::format(
		    "{}: no room in its heap for the '{}' it is answered", import, answer.type().name())};
	caller.reads.push_back(given);
	return given;
}


bool ScriptHost::Answers(std::string_view input) const
{
	return m_pImpl->answers.contains(input);
}


double ScriptHost::Input(std::string_view input, const Inputs &game)
{
	const auto found = m_pImpl->answers.find(input);
	if (found == m_pImpl->answers.end())
		throw std::invalid_argument{std::format("Script: no script answers input '{}'", input)};
	Script &script = *found->second;
	if (script.status.stopped)
		return 0.0;
	const auto answer = std::ranges::find(script.definition.inputs, input, &InputFunction::input);

	// Each input call starts from the module as it was instantiated, so its answer depends on the
	// option's inputs and on nothing a call before it did.
	std::unique_ptr<Instance> pInstance;
	try
	{
		pInstance = Instantiate(script, script.module, 0);
	}
	catch (const ScriptError &error)
	{
		script.status.stopped = true;
		Core::Log(Core::Severity::Error, kScript, "{}; it is not called again this run", error.what());
		return 0.0;
	}

	// Made from inside another of the script's calls, through an import, that call's own is put
	// back after, so it is held to its rules still.
	const Inputs *const enclosingGame = script.pGame;
	script.pGame = &game;
	std::array<std::uint32_t, 2> cells{};
	const bool returned =
	    Run(script, *pInstance, *m_pImpl->pWatchdog, m_limits.time, answer->function, cells, 0);
	script.pGame = enclosingGame;
	if (script.status.stopped)
		m_pImpl->Lose(script);
	if (!returned)
		return 0.0;
	double value = 0.0;
	std::memcpy(&value, cells.data(), sizeof(value));
	if (!std::isfinite(value))
	{
		RecordTrap(
		    script, std::format("{}: answered {}", answer->function, value),
		    std::format("input '{}' answered {}, read as 0", input, value));
		return 0.0;
	}
	return value;
}


Inputs ScriptHost::WithScripts(Inputs game)
{
	return [this, game = std::move(game)](std::string_view input)
	{ return Answers(input) ? Input(input, game) : game(input); };
}


std::optional<std::vector<std::int32_t>> ScriptHost::Call(
    std::string_view name, std::string_view function, std::span<const std::int32_t> arguments)
{
	const auto found = m_pImpl->scripts.find(name);
	if (found == m_pImpl->scripts.end())
		throw std::invalid_argument{std::format("Script: no script '{}' is loaded", name)};
	Script &script = *found->second;
	if (script.status.stopped)
		return std::nullopt;
	Instance &instance = *script.pHandlers;
	wasm_function_inst_t pFunction =
	    wasm_runtime_lookup_function(instance.instance, std::string{function}.c_str());
	if (pFunction == nullptr)
		throw std::invalid_argument{std::format("Script '{}' does not export '{}'", name, function)};
	m_calling = m_sender ? m_sender(Sim::SimEvent{}) : std::nullopt;
	const std::vector<wasm_valkind_t> parameters(arguments.size(), WASM_I32);
	const std::uint32_t results = wasm_func_get_result_count(pFunction, instance.instance);
	const std::vector<wasm_valkind_t> resultKinds(results, WASM_I32);
	if (!HasSignature(pFunction, instance.instance, parameters, resultKinds))
		throw std::invalid_argument{std::format(
		    "Script '{}': '{}' does not take {} i32s and return i32s", name, function,
		    arguments.size())};

	std::vector<std::uint32_t> cells(std::max<std::size_t>(arguments.size(), results));
	std::ranges::transform(
	    arguments, cells.begin(), [](std::int32_t value) { return static_cast<std::uint32_t>(value); });
	if (!Run(
	        script, instance, *m_pImpl->pWatchdog, m_limits.time, function, cells,
	        static_cast<std::uint32_t>(arguments.size())))
	{
		m_pImpl->Lose(script);
		if (!script.status.stopped)
			m_pImpl->Remake(script);
		return std::nullopt;
	}
	FreeReads(script, instance);
	std::vector<std::int32_t> returned(results);
	std::ranges::transform(
	    cells.begin(), cells.begin() + results, returned.begin(),
	    [](std::uint32_t cell) { return static_cast<std::int32_t>(cell); });
	return returned;
}


void ScriptHost::Impl::Send(
    const entt::meta_type &type, std::uint32_t offset, wasm_exec_env_t environment)
{
	if (host.m_pWorld == nullptr)
		throw std::logic_error{std::format("sent a '{}' with no world to send it to", type.name())};
	if (WithholdsNow(type, &Withheld::sent))
		return;
	const TypeLayout &layout = bindings.Layout(type);
	wasm_memory_inst_t memory =
	    wasm_runtime_get_default_memory(wasm_runtime_get_module_inst(environment));
	if (memory == nullptr)
		throw BindingError{"Script: the module has no memory to send from"};
	const std::span<const std::byte> bytes = MemoryOf(memory);
	entt::meta_any command = type.construct();
	bindings.Read(layout, bytes, offset, ObjectOf(command));
	const HostScript &script = *CallingScript(environment);
	Stamp(command, {host.m_calling, script.name, type.name()});
	host.m_pWorld->Commands().Push(std::move(command));
}


std::uint32_t ScriptHost::Impl::Read(
    const entt::meta_type &type, entt::entity entity, wasm_exec_env_t environment)
{
	if (host.m_pSnapshot == nullptr || host.m_pWorld == nullptr || WithholdsNow(type, &Withheld::seen))
		return 0;
	const void *pComponent = host.m_pWorld->FindShown(*host.m_pSnapshot, type.info().hash(), entity);
	if (pComponent == nullptr)
		return 0;
	HostScript &script = *CallingScript(environment);
	wasm_module_inst_t instance = wasm_runtime_get_module_inst(environment);
	const TypeLayout &layout = bindings.Layout(type);
	const std::uint32_t offset = Place(bindings, instance, layout, pComponent);
	if (offset == 0)
		throw BindingError{std::format(
		    "Script: no room in its heap for a '{}' of {} bytes", type.name(),
		    bindings.SizeOf(layout, pComponent))};
	script.reads.push_back(offset);
	return offset;
}


std::uint32_t ScriptHost::Impl::Find(
    const entt::meta_type &type, entt::entity after, std::uint32_t offset, std::uint32_t capacity,
    wasm_exec_env_t environment) const
{
	wasm_memory_inst_t memory =
	    wasm_runtime_get_default_memory(wasm_runtime_get_module_inst(environment));
	const std::span<std::byte> bytes = memory != nullptr ? MemoryOf(memory) : std::span<std::byte>{};
	const std::uint64_t size = std::uint64_t{capacity} * sizeof(entt::entity);
	if (offset > bytes.size() || size > bytes.size() - offset)
		throw BindingError{std::format(
		    "{}: an array of {} entities at {} is not within its memory", FindImport(type), capacity,
		    offset)};
	if (host.m_pSnapshot == nullptr || host.m_pWorld == nullptr || WithholdsNow(type, &Withheld::seen))
		return 0;
	std::vector<entt::entity> found(std::min(capacity, Limits().found));
	const std::size_t count =
	    host.m_pWorld->ListShown(*host.m_pSnapshot, type.info().hash(), after, found);
	if (count > 0)
		std::memcpy(bytes.data() + offset, found.data(), count * sizeof(entt::entity));
	return static_cast<std::uint32_t>(count);
}


std::vector<ScriptStatus> ScriptHost::Scripts() const
{
	std::vector<ScriptStatus> statuses;
	for (const auto &[name, pScript] : m_pImpl->scripts)
	{
		ScriptStatus status = pScript->status;
		if (const auto keys = m_pImpl->store.find(name); keys != m_pImpl->store.end())
		{
			status.storedKeys = keys->second.size();
			status.storedBytes = StoredBytes(keys->second);
		}
		std::set<std::string> missing;
		for (const Need &need : pScript->needs)
			if (need.pLibrary == nullptr || need.pLibrary->status.stopped)
				missing.emplace(need.Mod());
		status.missing.assign(missing.begin(), missing.end());
		statuses.push_back(std::move(status));
	}
	return statuses;
}


const ScriptStore &ScriptHost::Store() const
{
	return m_pImpl->store;
}


const ScriptStore &ScriptHost::Settings() const
{
	return m_pImpl->settings;
}


std::uint64_t ScriptHost::SettingsRevision() const
{
	return m_pImpl->settingsRevision;
}


void ScriptHost::SetSettings(ScriptStore settings)
{
	m_pImpl->settings = std::move(settings);
}


void ScriptHost::SetStore(ScriptStore store)
{
	m_pImpl->store = std::move(store);
	m_pImpl->waiting.clear();
	for (const auto &[name, pScript] : m_pImpl->scripts)
	{
		Script &script = *pScript;
		if (script.status.stopped)
			continue;
		m_pImpl->Lose(script);
		script.ready = false;
		script.begun = false;
		script.made = ++m_pImpl->making;
		m_pImpl->Remake(script);
	}
}


namespace
{
std::vector<std::byte> WriteKeys(const ScriptStore &store, std::string_view format)
{
	Serialise::BinaryWriter writer{format};
	writer.WriteUnsigned(store.size(), 4);
	for (const auto &[script, keys] : store)
	{
		writer.WriteName(script);
		writer.WriteUnsigned(keys.size(), 4);
		for (const auto &[key, value] : keys)
		{
			writer.WriteBytes(Core::AsBytes(key));
			writer.WriteBytes(value);
		}
	}
	return writer.Finish({kStoreVersion});
}


ScriptStore ReadKeys(std::span<const std::byte> bytes, std::string_view format)
{
	Serialise::BinaryReader reader{bytes, format, {kStoreVersion}};
	ScriptStore store;

	// A script is at least its name and its count; a key at least its two counts.
	const auto scripts = static_cast<std::uint32_t>(reader.ReadUnsigned(4));
	if (scripts > reader.Remaining() / 8)
		reader.Fail("the count of scripts is more than the data holds");
	for (std::uint32_t index = 0; index < scripts; ++index)
	{
		const std::string_view script = reader.ReadName();
		if (script.empty() || store.contains(script))
			reader.Fail(std::format("it holds the keys of '{}' twice, or of no name", script));
		ScriptKeys &keys = store[std::string{script}];
		const auto count = static_cast<std::uint32_t>(reader.ReadUnsigned(4));
		if (count > reader.Remaining() / 8)
			reader.Fail("the count of keys is more than the data holds");
		for (std::uint32_t keyIndex = 0; keyIndex < count; ++keyIndex)
		{
			const std::vector<std::byte> keyBytes = reader.ReadBytes();
			std::string key{Core::AsText(keyBytes)};
			if (const auto bad = BadKey(key))
				reader.Fail(std::format("'{}' keeps {}", script, *bad));
			std::vector<std::byte> value = reader.ReadBytes();
			if (value.empty())
				reader.Fail(std::format("'{}' keeps no bytes under '{}'", script, key));
			if (!keys.emplace(std::move(key), std::move(value)).second)
				reader.Fail(std::format("'{}' keeps a key twice", script));
		}
	}
	reader.End();
	return store;
}
} // namespace


std::vector<std::byte> WriteStore(const ScriptStore &store)
{
	return WriteKeys(store, kStoreSection);
}


ScriptStore ReadStore(std::span<const std::byte> bytes)
{
	return ReadKeys(bytes, kStoreSection);
}


std::vector<std::byte> WriteSettings(const ScriptStore &settings)
{
	return WriteKeys(settings, kSettingsFormat);
}


ScriptStore ReadSettings(std::span<const std::byte> bytes)
{
	return ReadKeys(bytes, kSettingsFormat);
}


std::vector<ScriptAction> ScriptHost::Actions() const
{
	std::vector<ScriptAction> actions;
	for (const auto &[name, pScript] : m_pImpl->scripts)
		for (const std::string &action : pScript->definition.actions)
			actions.push_back({std::string{MountOf(pScript->moduleInfo->mount)}, name, action});
	return actions;
}


std::vector<ScriptOffer> ScriptHost::Offers() const
{
	const auto named = [](const TypeLayout *pLayout)
	{ return pLayout != nullptr ? pLayout->name : std::string{}; };
	std::vector<ScriptOffer> offers;
	for (const auto &[name, pScript] : m_pImpl->scripts)
		for (const Offered &offer : pScript->offers)
			offers.push_back(
			    {std::string{ModName(pScript->status.mod)}, name, offer.layout.name,
			     named(offer.layout.pTakes), named(offer.layout.pAnswers), offer.layout.kind});
	return offers;
}


std::vector<LibraryBindings> ScriptHost::WriteLibraries() const
{
	std::map<std::string, std::vector<OfferLayout>> mods;
	for (const auto &[name, pScript] : m_pImpl->scripts)
		for (const Offered &offer : pScript->offers)
			if (offer.layout.kind != OfferKind::Value)
				mods[std::string{ModName(pScript->status.mod)}].push_back(offer.layout);
	std::vector<LibraryBindings> libraries;
	for (const auto &[mod, offers] : mods)
		libraries.push_back({mod, LibraryHeader(mod, offers), LibraryRustModule(mod, offers)});
	return libraries;
}


std::size_t ScriptHost::LoadedModules() const
{
	return m_pImpl->scripts.size();
}


namespace
{
// The types Reflect marks Script, in name order.
std::vector<entt::meta_type> ScriptTypes()
{
	std::vector<entt::meta_type> types;
	for (const auto &[id, type] : entt::resolve())
		if (type.is_class() && Reflect::HasAll(Reflect::AttributesOf(type), Reflect::Attribute::Script))
			types.push_back(type);
	std::ranges::sort(types, {}, [](const entt::meta_type &type) { return type.name(); });
	return types;
}
} // namespace


std::string ScriptHost::WriteHeader()
{
	const std::vector<entt::meta_type> types = ScriptTypes();
	return Header(m_pImpl->bindings, types, Commands(types), Reads(types));
}


std::string ScriptHost::WriteRustModule()
{
	const std::vector<entt::meta_type> types = ScriptTypes();
	return RustModule(m_pImpl->bindings, types, Commands(types), Reads(types));
}


void ScriptHost::ReadFrom(const Sim::Snapshot &snapshot)
{
	m_pSnapshot = &snapshot;
}


std::vector<entt::meta_type> ScriptHost::Commands(std::span<const entt::meta_type> types) const
{
	std::vector<entt::meta_type> commands;
	for (const entt::meta_type &type : types)
		if (m_pWorld != nullptr && m_pWorld->Accepts(type))
			commands.push_back(type);
	return commands;
}


std::vector<entt::meta_type> ScriptHost::Reads(std::span<const entt::meta_type> types) const
{
	std::vector<entt::meta_type> reads;
	for (const entt::meta_type &type : types)
		if (m_pWorld != nullptr && m_pWorld->Shows(type.info().hash()))
			reads.push_back(type);
	return reads;
}
} // namespace Jettison::Script
