# Review: reflect

Reviewed at `a8256ae1`, 2026-12-08, by Fable at high effort.

The module is small and careful: some 420 lines over EnTT's meta tables, with the checks EnTT leaves to
assertions made real and tested, colliding hashes included. What it lacks is a way to hold its own first
rule, that registration ends before anything reads the tables. Some thirty `RegisterTypes` functions run on
first use instead, one loader reads the tables on the I/O worker meanwhile, and closing that is the thing
most worth doing.

## Findings

### 1. [bug] [high] Types are registered on first use, mid-run, while the I/O worker reads the tables

**Fixed 2026-12-09.**

- **Where:** the rule, `source/engine/reflect/include/jettison/reflect/Reflect.h:169`, and where it could
  be held, `source/engine/reflect/src/Reflect.cpp:26` (`Detail::CheckTypeName`). The reader on the worker:
  `render/src/vulkan/MaterialCache.cpp:293-298`, whose decode calls `ReadMaterial`
  (`render/src/Material.cpp:241-245`). The writers: each `RegisterTypes()` a parser calls, among them
  `animation/src/ClipFile.cpp:146`, `animation/src/BlendSpace.cpp:278`,
  `animation/src/ControlFile.cpp:112`, `scene/src/Sequence.cpp:423`, `sim/src/SaveGame.cpp:117`, and
  Manifest's `game/space/src/Cruise.cpp:903` and `game/host/src/Journal.cpp:352`.
- **Now:** The header says "Registration happens at start-up, before any reader walks the tables, and is
  not thread-safe", and nothing holds a caller to it. The convention that grew is the opposite: a module
  registers inside a `static const bool registered`, the first time one of its parsers is called, on
  whichever thread calls it. EnTT keeps its types in one `dense_map`, which every `entt::resolve<T>()`,
  `meta_any::type()` and `meta_data::type()` searches (`entt/meta/node.hpp:276-280`) and every new type
  is inserted into (`entt/meta/factory.hpp:144-146`); `FindOptional`'s `std::map` (`Reflect.cpp:17-21`)
  is written and read the same way.
  A material file is decoded on the I/O worker (`resource/ResourceManager.h:31-33`) through the YAML
  archive, which reads the tables at every field. Render's own types are in by then (the default program,
  `MaterialCache.cpp:249`), so the worker only reads; but while it does, the main thread registers whatever
  is used for the first time after start-up: a clip, blend space, control or sequence file landing, the
  first save or load, a game's own types. When an insert moves the map's storage under a read, the reader
  walks freed memory: a crash, or a registered type reported as unregistered, at a moment no run repeats.
  It is rare. It needs a first use to land inside a material's decode and the storage to move on it, which
  happens a handful of times among the 390 types the engine and Manifest register, and which registration
  moves it changes with every type added. A game's step thread (`app/src/StepThread.h`,
  `Game::StepsBesideFrame`) reads beside the frame in the same way.
  The code knows. The clip loader says "the archive reads the reflection tables, which the main thread may
  be registering into" (`ClipFile.cpp:219-221`), and three more follow it (`BlendSpace.cpp:335-336`,
  `ControlFile.cpp:203-204`, `Sequence.cpp:565-566`): each hides the file's bytes in a field of a
  half-made value and parses them in `finish`, on the main thread, inside a frame. The material loader was
  not given the same treatment.
- **Better:** Reflect holds its own rule, and registration moves to where the rule says it is.
  ```cpp
  // While one lives, RegisterType and RegisterEnum throw RegistrationError naming the type. Held by
  // whoever runs a thread that reads the tables, once its start-up has registered everything.
  class RegistrationClosed;
  ```
  It counts in an atomic that `CheckTypeName` reads. `Application` holds one from the end of `Init`
  (`app/src/Application.cpp:1192-1210`) to shutdown, so a late registration fails by name in the first run
  that reaches it rather than racing in one run in thousands; a suite, which holds none, registers as it
  does now. Then each `Register...Loader` calls its module's `RegisterTypes()` (it runs on the main thread
  in `InitResources`, before any decode), the shell calls `Sim::RegisterSaveTypes()` beside
  `Sim::RegisterTypes()` (`Application.cpp:726`), and a game's `RegisterTypes` reaches all of its own.
  The calls at the parsers stay: nothing in the app, and what registers in a test. With the tables still,
  the four loaders parse in `decode` as the material loader does, their byte-hiding and its comments go,
  and YAML parsing leaves the frame.
  If that waits, a stopgap: parse `MaterialDefinition` in `finish` as the other four do. Six lines, and
  the rule still unheld.
- **Checked:** read each path above; of the twelve loaders only `MaterialDefinition`'s decode reads the
  tables on the worker. `build/reviews/modules/reflect/race.cpp`, against `Reflect.cpp` itself: one thread
  registers 400 types while another calls `Reflect::Resolve`, `entt::resolve` and `FindOptional`. Built
  plain at `-O2` it died of a segmentation fault in five runs of five. Under ThreadSanitizer it reported two
  data races and a heap-use-after-free, the reader in `entt::resolve` (`resolve.hpp:69`, from
  `Reflect.cpp:83`) and the writer growing the map in the factory (`factory.hpp:146`), and then the reader
  faulted. The control, every registration first and then the same million reads, was clean in both
  builds. The probe is the mechanism concentrated; I did not catch it in the app, where the window is
  microseconds a run.
- **Effort:** medium: `Reflect.h`, `Reflect.cpp` and a test (some twenty lines); `Application`; the
  registration functions of animation, scene and sim reached from start-up; Manifest's
  `Game::RegisterTypes`, which the guard will check by itself; and the four loaders, which get shorter.

### 2. [structure] [medium] "Is this type registered?" has no function, so seven files each wrote their own

- **Where:** `serialise/src/Shape.cpp:114-119` and `script/src/Bindings.cpp:140-143` (the same
  `IsRegistered`, twice); `ui/imgui/src/Console.cpp:115-118` and `:256`; `sim/src/SimWorld.cpp:73`;
  `sim/src/DefinitionRegistry.cpp:71`; `ui/src/DataModel.cpp:114` and `:120`;
  `script/src/ScriptHost.cpp:83`.
- **Now:** `entt::resolve<T>()` and `meta_data::type()` give a node for any type EnTT has seen, registered
  or not, so every reader of the tables has to ask the question, and Reflect, which explains the trap in
  its own source (`Reflect.cpp:28-29`), does not answer it. Six sites spell it
  `entt::resolve(type.info())`, one with the explanation copied beside it. `DataModel` asks
  `Reflect::Resolve(type.name())`, which hashes the name and walks every registered type to find the one
  it started from (`entt/meta/resolve.hpp:63-75`). `ScriptHost` asks `!Reflect::Fields(type).empty()`,
  which builds a vector to count it and calls a registered class with no fields unregistered. All work
  today; the next reader will write a fourth.
- **Better:** one function in `Reflect.h`, and the nine sites call it:
  ```cpp
  // Whether the type was registered with RegisterType or RegisterEnum. EnTT has a node for every type
  // it has seen, so a meta_type that is not empty says nothing either way.
  bool IsRegistered(const entt::meta_type &type); // type && entt::resolve(type.info())
  ```
  The two local helpers and the copied comment go.
- **Checked:** read the nine sites; `rg 'entt::resolve\(.*info\(\)\)|IsRegistered' source ../manifest/source`
  finds no others of the first spelling.
- **Effort:** small: `Reflect.h`, `Reflect.cpp`, a line in the suite, and the seven files, in serialise,
  script, sim and ui.

### 3. [structure] [medium] Two of the five attributes are read by nothing, and the document says they are

- **Where:** `source/engine/reflect/include/jettison/reflect/Reflect.h:15-30` (`Attribute`);
  `docs/persistence.md:22-23`; `docs/glossary.md:571-572`.
- **Now:** `Moddable` is given to 37 types outside tests and, through six `kDefined` constants
  (`Saved | Moddable`), to some 370 fields, 281 of them in Manifest's
  `game/content/src/Definitions.cpp`. No code tests for it: the definition registry loads any registered
  class (`sim/src/DefinitionRegistry.cpp:71`), as the header's own comment admits, and in Manifest's
  definitions no saved field is without it, so it tells nothing apart. `Editable` is set and read nowhere
  but Reflect's suite, for an inspector that is not built (`docs/scope.md:316`). `docs/persistence.md`
  gives each a reader, "the definition registry" and "the editor inspector", so whoever marks a type today
  is promised a check that does not happen.
- **Better:** the developer's choice. Cut both until something reads them: the enumeration keeps `Saved`,
  `Console` and `Script`, the `kDefined` constants become `Attribute::Saved`, and the table in
  `docs/persistence.md` lists three. Or give `Moddable` its reader, at the one place there is: the
  registry refuses to load a type without it, the mark stays on types, and it comes off fields, where
  nothing short of the layered archive refusing a patch could ever read it. I would cut: a `Load<T>` call
  is written by hand, so the check would catch nothing, and the bit is one line to bring back.
- **Checked:** `rg 'Attribute::(Moddable|Editable)' source ../manifest/source` finds registrations only,
  and `DefinitionRegistry.cpp` names no attribute. No card in either kanban mentions `Moddable`.
- **Effort:** small but wide for the cut: `Reflect.h`, about fifty lines across twelve registration files
  in the two repositories, three lines of the suite and two documents. The other way is a line in
  `DefinitionRegistry.cpp`, a test and the same sweep of the fields.

## Looked at and sound

- **The suite** builds and passes (`ctest -R '^reflect$'`, 0.01 s).
- **The registration checks**, read against EnTT 4.0.0's factory: its duplicate-name check is an assertion
  (`factory.hpp:54-64`) and a field registered twice replaces the first without a word (`:83-92`), so
  Reflect's own checks are needed, they run before the factory exists, and a refused type or field leaves
  nothing behind. The suite covers a type twice, a name twice, a field twice, and colliding hashes of
  both.
- **Order:** EnTT keeps a type's fields in a vector, so registration order is what `Fields` returns and
  an archive writes; the suite pins it.
- **`Fields`' vector:** 49 ns a call for a type of seven fields at `-O2`, against 11 ns for the bare walk
  and 52 ns to walk and read the six saved ones (`fields_cost.cpp`). An archive writing 100,000 values
  spends 4 ms there, which is not worth a range type.
- **The whole of `<entt/entt.hpp>`** in the header is right, not waste: every unit that registers a field
  must see `entt/meta/container.hpp`, or one unit makes a vector's type node without its container traits
  and another with.
- **`Name`, `AddressOf`, the optional traits:** a name that would dangle does not compile; a field's
  address costs a hash compare and a call, each frame, for the UI; the traits were read against both
  archives. `OptionalOf::Make` (`Reflect.h:158-161`) copies the value it is handed where it could move
  it, which matters only for an optional of something large.
- **Two comments' worth, no more:** EnTT 4.0.0 leaves the user 16 bits of traits, not the header's 15
  (`entt/meta/node.hpp:43-60`), so it is a seventeenth attribute that fails to compile. And the module
  lists `core` in its CMake and includes nothing of it.
