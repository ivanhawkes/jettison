# Review: reflect

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

Registration and lookup are sound in the paths I checked. The most useful change is to let archive
writers borrow the value inside an optional, so saving a record with a list avoids copying the list.

## Findings

### 8. [speed] [medium] Unwrapping an optional copies its entire contents on every write

- **Where:** `source/engine/reflect/include/jettison/reflect/Reflect.h:207-215` (`OptionalOf::GetValue`
  and `Make`). The callers are in `source/engine/serialise/src/BinaryArchive.cpp:136-139,285-290,630-636`,
  `source/engine/serialise/src/YamlArchive.cpp:183,227-233,754-761` and
  `source/engine/serialise/src/Json.cpp:52-54,78`.
- **Now:** The binary writer borrows the field, then `GetValue` constructs an owning `meta_any` from
  the contained lvalue. Saving a journey with confiscated cargo copies every lot in `Customs::taken`
  (`../manifest/source/game/world/include/manifest/world/State.h:584-589,632` and
  `../manifest/source/game/world/src/State.cpp:1257-1260,1274`). YAML and JSON already copy the
  field through `field.get` before unwrapping it. On read, `Make` copies the decoded value again.
- **Better:** Give writers a const view using `entt::forward_as_meta(**optional.try_cast<T>())`,
  valid while the optional stays alive and engaged. Keep an owning copy when readers need to edit
  an existing default, then move the decoded value into the optional from `value.cast<Value &>()`.
  Test that the view points at the original object and that a partial read keeps nested defaults.
- **Checked:** `build/reviews/modules/reflect/copies.cpp` passed a borrowed field holding a vector of
  100 copy-counting elements through the registered traits. I measured 100 copies in `value` and
  another 100 in `make`. The const view made none and returned the original vector's address.
- **Effort:** medium, across Reflect, the three writers, the two readers and their tests.

## Looked at and sound

- The clang-debug build and Reflect suite passed through `scripts/heavy.sh` with five build jobs
  and four CTest jobs. All 13 cases and 96 assertions passed.
- The count check distinguishes values even when two names alias one value. Manifest's command
  registrations now use trailing counts. Both archive writers walk EnTT's field range directly,
  and Reflect no longer links core.
- Retained builders check closure before adding optional traits or changing EnTT's tables.
  The collision tests check that a refused name cannot retrieve the original type or field.
