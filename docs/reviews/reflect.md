# Review: reflect

Reviewed at `09e287c9`, 2026-12-10, by Sol at high effort.

Reflect is a small layer over EnTT, and the shell now registers its types before workers use them.
The most valuable remaining change is to enforce closure on fields and enumerators as well as types.

## Findings

### 4. [resilience] [medium] A retained builder can still change closed reflection tables

**Fixed 2026-12-10.**

- **Where:** `source/engine/reflect/src/Reflect.cpp:35` (`CheckTypeName`) and
  `source/engine/reflect/include/jettison/reflect/Reflect.h:200` (`TypeBuilder::Field`) and
  `:236` (`EnumBuilder::Value`).
- **Now:** The guard checks new builders. A builder created during start-up can still add fields and
  enumerators after closure. Both append to EnTT's field vector. A concurrent reader can race that
  append, and even on one thread a growing vector can invalidate field handles the UI or console has
  already cached (`source/engine/ui/src/DataModel.cpp:164`,
  `source/engine/ui/imgui/src/Console.cpp:271`). Production registrations reviewed here finish their
  chains during start-up. The guard leaves a hole for callers that keep a builder across that boundary.
- **Better:** Share the closure check between type, field and enumerator registration, before touching
  EnTT or the optional traits table. Extend the closure test to retain both kinds of builder, refuse
  additions while closed, and check that the existing fields and enumerators stay available.
- **Checked:** `build/reviews/modules/reflect/closed_builder.cpp`, linked against the debug library,
  added two fields and an enumerator while closed. A fresh lookup of the original field returned a
  different handle. EnTT's `meta/factory.hpp:83-92` appends to the vector and `meta/meta.hpp:808-809`
  and `:1313-1315` show that the handle points into it. The probe used one thread.
- **Effort:** small, in `Reflect.h`, `Reflect.cpp` and the closure test.

### 2. [structure] [medium] Callers repeat the test for whether a type was registered

**Fixed 2026-12-10.**

- **Where:** `source/engine/reflect/src/Reflect.cpp:43` (`CheckTypeName`),
  `source/engine/serialise/src/Shape.cpp:114` and `source/engine/script/src/Bindings.cpp:140`
  (the two `IsRegistered` helpers). Other spellings are in `source/engine/sim/src/SimWorld.cpp:75`,
  `source/engine/sim/src/DefinitionRegistry.cpp:71`, `source/engine/ui/imgui/src/Console.cpp:115`
  and `:256`, and `source/engine/ui/src/DataModel.cpp:114` and `:120`.
- **Now:** EnTT gives even unregistered types a non-empty handle. Callers that know this look up its
  type information again. The data model goes through the type's name and searches the alias table
  for the type it already has. A handle obtained before registration can keep an empty name. Looking
  up that handle by type information retrieves the registered name.
- **Better:** Give Reflect one `RegisteredType(type)` lookup that returns the registered handle or an
  empty one. Callers that need a predicate can test the result, and `SimWorld` can take its name.
  Use it in the data model in place of the alias lookup. Keep the separate field check in
  `source/engine/script/src/ScriptHost.cpp:79`, where the question is whether there is anything to walk.
- **Checked:** Read each caller and EnTT's overloads (`meta/resolve.hpp:60-75`, `:92-104`). The same
  scratch probe found the registration by type information using a handle obtained before registration.
- **Effort:** small, in Reflect and the listed serialise, script, sim and UI callers.

### 3. [structure] [medium] Two reflection attributes have no production readers

**No longer holds 2026-12-10:** `Editable` went with the DRY and YAGNI audit (Y3) and `Moddable` as
recorded below; `Saved`, `Console` and `Script` each have readers.

- **Where:** `source/engine/reflect/include/jettison/reflect/Reflect.h:15` (`Attribute`),
  `docs/persistence.md:19` and `docs/glossary.md:568`.
- **Now:** The persistence table assigns `Moddable` to the definition registry and `Editable` to the
  inspector. The registry accepts any registered class (`source/engine/sim/src/DefinitionRegistry.cpp:71`),
  and the inspector is still unbuilt (`docs/scope.md:316`). Manifest marks its definition fields with
  `Saved | Moddable` (`../manifest/source/game/content/src/Definitions.cpp:58`), which gives readers
  the same behaviour as `Saved` alone. The unused bits imply controls that no caller applies.
- **Better:** Remove both bits and their registration arguments, preserving the remaining flag values.
  Reduce the persistence table and glossary to the attributes with readers. If `Moddable` is meant
  to become an actual gate, put that check on the definition type in `DefinitionRegistry::LoadWith`
  and remove the bit from fields.
- **Checked:** Searched both source trees for reads and registrations of the two attributes and read
  the definition registry's load path. The only reads of either bit are in Reflect's attribute tests.
- **Effort:** small, spread across Reflect, registration files in both repositories and the two documents.
- **Removed 2026-12-10**: `Moddable` went from Reflect, its registrations and the documents.

## Looked at and sound

- The locked `clang-debug` build and `reflect` suite passed. `clangd --check` passed for both units.
- The earlier first-use race is fixed on the shell paths reviewed. Clip, control, blend-space and
  sequence loaders register before handing YAML to the worker. The shell registers scene, material,
  save, world-content, audio and mod records before closing the tables, and joins its readers while
  the guard is still held (`source/engine/app/src/Application.cpp:1284`, `:2595`). Manifest's client
  registers through its start-up hook, and the standalone server opens its journal before serving.
- Duplicate and colliding names are refused before the conflicting entry is inserted. The Reflect suite
  pins field order, enum name lookup and member addresses. Binary writing uses the address as a const
  reference, and reading walks the mutable field. The serialise tests exercise engaged and empty
  optional fields in both archives (`source/engine/serialise/tests/SerialiseTests.cpp:647`).
