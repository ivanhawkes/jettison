# Review: serialise

Reviewed at `4a13ecb2`, 2026-12-08, by Fable at high effort.

The module is in good order: two archives written as one pair, and a suite that round-trips awkward values,
refuses every truncation and pins the bytes. I found nothing that goes wrong in ordinary use. The thing most
worth doing is speed: the binary archive copies every field out of its object and back, and both archives
format an error's path for every value read or written. A prototype that walks in place writes the same
bytes two to four times faster and passes the suite.

## Findings

### 1. [speed] [high] The binary archive copies every field out and back, and formats the error path per value

**Fixed 2026-12-09.**

- **Where:** `source/engine/serialise/src/BinaryArchive.cpp:97` and `:365-374` (`Writer::Class`,
  `Reader::Class`), `:461` (a leaf made, then assigned), `:505-507` (an element read, then inserted),
  `:171-177` (`Intern`); `src/Shape.cpp:213-227` (`Path::Field`, `Path::Element`) and `:123`
  (`ShapeOf`), which `src/YamlArchive.cpp` calls the same way.
- **Now:** Four costs on every value, none of them the work of writing or reading it.
  `field.get(value)` returns a copy: EnTT's getter is by value (`entt/meta/utility.hpp:336`). So a class
  is written by copying each member first, a `std::vector` of records whole, and each record's own
  vectors again one level down. Reading copies the other way: an element is read into a fresh value,
  `insert` copies it into the container (`entt/meta/container.hpp:155-157`), and `field.set` copies the
  container into the object (`utility.hpp:285`). A value n classes deep is copied n times each way.
  `Path::Element` runs `std::format("[{}]", index)` and `Path::Field` appends the name, for every
  element and field, to build a text only a thrown error reads. `ShapeOf` is looked up again for each
  element of a sequence, whose elements are all one type. `Intern` makes a `std::string` of the field's
  name on every call to look it up.
  Reflect already has what an in-place walk needs, and says who does not use it: `AddressOf` is "what a
  reader needs to walk an object in place rather than copy each field out and back, as the archives do"
  (`reflect/Reflect.h:103-105`).
  This is the path of every save and world hash, every collision file (`physics/src/CollisionFile.cpp:58`,
  `:68`: a mesh's vertices and indices, a value at a time) and every message Manifest's server and
  client exchange.
- **Better:** Walk in place, and build the path when something throws.
  ```cpp
  // Writer::Class: the field where it lies, a const reference. Reader::Class the same, not const,
  // so get and set both go.
  const void *address = Reflect::AddressOf(field, const_cast<void *>(value.base().data()));
  const entt::meta_any member = field.type().from_void(address);

  // Reader, a sequence: one shape for every element, each read where the container put it.
  const Shape each = Detail::ShapeOf(type, m_path);
  auto at = elements.insert(elements.end(), fresh); // fresh: one default-constructed element
  entt::meta_any slot = *at;
  Value(slot, each);
  ```
  A leaf's components are stored straight into the object, which `Leaf`'s `static_assert` already says
  is exactly them. `Path` keeps its segments, a name's view or an index, pushed and popped by the same
  `Scope`, and `Text()` builds the string; `ShapeOf` and the map helpers take the `Path`. `Intern`
  finds by `std::string_view` (a transparent hash) before it makes a string. An empty optional is left
  out, so a class's field count is patched in once known, as each field's length already is.
  Three things to settle in the real change. Every field registered through `TypeBuilder::Field` has an
  address, so the copy-out path can go entirely rather than stay as a fallback. A `std::vector<bool>` has
  no element to refer to: no saved field is one today, so refuse it by name, or keep build-then-insert for
  it. And `OptionalTraits::value` and `make` still copy what an optional holds
  (`reflect/Reflect.h:153-161`), which is Reflect's to change.
  The YAML reader can take the same walk for the sake of one way of doing it, but has little to win:
  yaml-cpp's parse is nine tenths of a YAML read (below).
- **Checked:** A prototype, `build/reviews/modules/serialise/after/` (`prototype-binary.diff`,
  `prototype-shape-h.diff`): the binary archive in place and the lazy path in both. The module's suite
  built against it passes, 36 cases and 1180 assertions (`build-tests.sh`, `run-all.log`). The bytes and
  the YAML text are the same from both builds, by hash, for all three shapes below, so no pinned world hash
  moves. `bench.cpp` at the release flags (`-O3 -DNDEBUG`), milliseconds, each build's best of five
  rounds (`run-all.log`, `run-bench.log`):

  | Binary archive | Now, write | Prototype | Now, read | Prototype |
  | --- | --- | --- | --- | --- |
  | A mesh, 100,000 vertices and 300,000 indices | 58.4 | 14.0 | 67.8 | 15.6 |
  | 200 records of 50 records each, strings and vectors | 12.0 | 5.7 | 13.2 | 6.0 |
  | 100,000 four-field values through one writer, as a world saves | 72.3 | 50.0 | 63.8 | 39.2 |

  Other reviewers' work ran beside it and the times moved by half between rounds; the prototype was the
  faster in every round. For YAML, `YAML::Load` alone is 1149 of the 1276 ms that reading the mesh
  takes and 263 of 285 ms for the records, and in the quietest round the lazy path took a YAML write
  from 889 to 811 ms and from 191 to 177 ms. `perf record` failed here, so there is no split between the
  four costs.
- **Effort:** medium: `BinaryArchive.cpp`, `Shape.h`, `Shape.cpp`, and the call sites of `ShapeOf` in
  `YamlArchive.cpp`. No public header, no format and no caller changes.

### 2. [simplify] [medium] The binary layout is written twice, and the header's comment gives a third order

- **Where:** `source/engine/serialise/src/BinaryArchive.cpp:76-89` (`Writer::Finish`) and `:915-944`
  (`BinaryDocument::Emit`); the little-endian loop at `:117-129`, `:763-767` and `:926-930`;
  `include/jettison/serialise/Archive.h:173-174`.
- **Now:** `Finish` and `Emit` each write the magic, the revision, the table, the root's index, the
  version and the payload by hand, each with its own byte loop, of which the file has three. Two tests hold
  them together (`tests/MigrationTests.cpp:142-144`, `:226`), so nothing is wrong today, but layout
  revision 2 has to be made in both, against the standards' "one rule, one owner". The one written account
  of the layout is the comment over `BinaryArchive`, and it has the order wrong: "a header (magic, layout
  revision, version, the root type's name), a table of the names". The bytes are the magic, the revision,
  the table, the root's index in it, then the version (`Reader::Open`, `:300-318`). A reader written
  from the comment, a save inspector in Python say, takes the table's count for the version.
- **Better:** One function writes the layout, and both call it:
  ```cpp
  // The archive's layout, written here alone and read in Reader::Open.
  std::vector<std::byte> EmitArchive(
      std::span<const std::string> names, std::uint32_t root, FormatVersion version,
      std::span<const std::byte> payload);
  ```
  `Finish` interns the root and calls it; `Emit` finds the format's name, or adds it, and calls it.
  `PutUnsigned` stays as the one byte loop, which `Writer::Unsigned` calls; `Store` and `Emit`'s
  lambda go. The comment takes the order the bytes have.
- **Checked:** read both functions against `Reader::Open`; the two tests named pass.
- **Effort:** small: `BinaryArchive.cpp`, which gets shorter, and two lines of `Archive.h`.

### 3. [structure] [medium] The module lists `core` and `vfs` as dependencies and uses neither

- **Where:** `source/engine/serialise/CMakeLists.txt:2-5`; `docs/architecture.md:220`.
- **Now:** No file of the module, its tests included, includes a header of `core` or of `vfs`: an archive
  takes text or bytes and gives a value, and whoever calls it reads the file. `DEPENDS` are public
  (`cmake/JettisonModule.cmake:17`), so every module that links `serialise` links `vfs`, `net` among
  them, which touches no file system. The architecture's graph draws `serialise --> vfs`, which tells a
  reader the archives open files.
- **Better:** `DEPENDS reflect` alone, and the graph's edge deleted.
- **Checked:** `rg '#include' source/engine/serialise`. From every module's `DEPENDS`, with the two
  edges gone: the only module that loses anything is `net`, which loses `vfs` and includes none of it;
  `core` still reaches every dependant through `reflect` or its own list. In Manifest, each of the four
  targets that link `Jettison::Serialise` and include a `vfs` header names `Jettison::Vfs` itself. Not
  built: the checkout is shared with other reviewers, so its CMake was left alone; a configure and a build
  of both repositories settles it.
- **Effort:** small: two lines of CMake and one of the document.

## Looked at and sound

- **The suite** builds and passes (`ctest -R '^serialise$'`, 0.02 s). It is strong where it matters: both
  archives round-trip every field type with signed zero, NaN, the infinities, a denormal, the integer
  extremes and strings YAML would read as something else; a second write gives the same text and bytes;
  every proper prefix of a binary archive is refused; an unordered map writes the same whatever its order.
- **Numbers:** `std::to_chars` writes the shortest text and `std::from_chars` must consume the whole
  scalar, at the field's own width, so a value out of range is refused, not wrapped.
- **The binary reader's bounds:** every count and length is checked against what is left before anything is
  allocated for it; a bool byte other than 0 or 1 is refused before it is read as one.
- **Layers:** yaml-cpp makes an assigned node an alias of what it is given, and `Patch` never assigns to a
  node below, only to a mapping's slot; `RemoveFrom`'s pointers into scalars outlive the handles they came
  through, since the tree owns the text. The merge rules each have a test, the refusals too.
- **Migrations:** `Check` refuses before any step runs; `EditFirstRecord` edits a copy of the table, so an
  edit that throws changes nothing, which is tested. `PeekVersion`, `Migrate`, `EditFirstRecord` and
  `Reaches` have no caller outside the module and its suite: machinery the decision of 2026-11-23 keeps
  until the first step is written, not a finding.
- **`ReadLayered` turns a layer's `FormatVersionError` into a `FormatError`** naming the layer
  (`YamlArchive.cpp:831-834`, pinned by `LayerTests.cpp:319-321`). The callers that catch the version
  error, animation's three loaders, read single documents, so nothing loses it today.
- **YAML's speed is yaml-cpp's:** it parses 4.4 MB in 1.15 s here, nine tenths of the read. A format with
  long lists of numbers pays that whatever the archive does, as a clip file's keyframes do
  (`animation/src/ClipFile.cpp:150`); that is the format's choice, not this module's.
- **A component's chain** (`Sim::Detail::MigratingInput`) searches the table of names once for each field
  of each value (`BinaryArchive.cpp:753-760`). No chain has a step yet; look again when the first is
  written.
- **Not repeated:** the local `IsRegistered` (`Shape.cpp:114-119`) is finding 2 of reflect's record.
- **Two comments' worth, no more:** the list of field types in `Archive.h:83-93`, which
  `docs/persistence.md:51` calls the full list, leaves out `std::optional`; and `Migrations::Add` says
  "already added" for an empty step (`Migration.h:96-98`).
