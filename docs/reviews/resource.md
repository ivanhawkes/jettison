# Review: resource

Reviewed at `27ca0e28`, 2026-12-08, by Fable at high effort.

The module is sound: I found no wrong answer in ordinary play, and releases, reloads and late requests thrown
at loads in flight all came out right. Its weight is in one place, the making of one type from another, where
three flags guard a case the suite never makes. The one thing most worth doing is to give a type asked for
late a read of its own, which takes those flags out.

## Findings

### 1. [simplify] [medium] A type asked for late restarts its source's read, and three flags exist to undo it

**Fixed 2026-12-10.**

- **Where:** `source/engine/resource/src/ResourceManager.cpp:62-65` (`Slot::made`), `:93-96`
  (`Dependent::always` and `skipped`), `:206-212`, `:277-292` (`TakeDependents`), `:298-314` (`Supply`),
  `:406-407` and `:607-611` (`ReloadAll`).
- **Now:** When a type is asked for after its source's value was dropped (`Loader::keep` false, which
  `Animation::ModelFile` alone is), `Supply` starts the source's own read again, and every slot made from the
  path rides on it. So that the others are not made again, a slot carries `made`, written in three places; the
  read's list carries `always = !slot.made || slot.inFlight`; and the worker works out `skipped` from the
  file's stamp before and after. Whether a slot can be left `Loading` for good rests on those three,
  `inFlight` and the ticket, read together. The suite holds none of it. It passes with `|| slot.inFlight`
  taken out, with `made` not set in `StartDerive`, and with a skipped slot left in flight; and the first of
  those leaves a slot `Loading` for ever, once a third slot of the path is asked for between a read's landing
  and the makings that landing started.
- **Better:** Let the late slot read for itself: one job reads the file, decodes the source and makes that one
  type, and only that slot is finished. The source's slot and the others made from it are not touched, so a
  read of the source is always a reload and always makes everything made from it. `made`, `always`,
  `skipped`, the comparison of stamps and `ReloadAll`'s first loop go; `Supply` asks
  `slot.status != Status::Loading || slot.inFlight`; and `StartDerive` takes no value to mean "read it":

  ```cpp
  worker.Enqueue(
      [&files = fileSystem, reader = sourcePool.loader, loader = pool.loader,
       source = std::move(source), path = slot.path, result]() mutable
      {
          if (!source)
          {
              *result = ReadFile(files, *reader, path); // Start's read, as a function both call
              source = result->value;
          }
          if (source)
              *result = Derive(*loader, source.get(), path);
      },
      /* the completion as it is */);
  ```

  What it costs: two types asked for late in one frame read the file once each, and a file that changed
  between its source's read and a late type's is read once more at the next poll, three reads where there are
  two today. `ResourceManager.h:68-69` and `docs/files-and-mods.md:406` lose "unless the file is as it was".
  The decision that the parse is dropped (`docs/decisions.md:491-501`) stands as it is.
- **Checked:** `build/reviews/modules/resource/proto/ResourceManager.cpp` is the change whole, at 632 lines
  for 648. The suite passes on it unchanged (20 cases, 128 assertions), and so do the probes named under
  "Looked at and sound" but the one that counts the extra read (`proto.log`). The three changes the suite
  passes with are `mut/m01`, `m22` and `m37` (`mutate.log`); the slot left `Loading` is the first case of
  `extra2_tests.cpp` against `m01` (`extra2.log`).
- **Effort:** small: the one source file, two comments and a line of the document.

### 2. [structure] [medium] A reference is released by hand, at twenty-two places in seven owners

**Fixed 2026-12-10.** `Resource::Held<T>` owns the reference in render (`Renderer`'s grades, `ModelCache`, `MaterialCache`), scene's update and sequence systems and ui's images; `Scene::RigComponent` keeps its plain handle, the record's "developer's call", released by `Scene::Destroy` and `Clear` as before.

- **Where:** `source/engine/resource/include/jettison/resource/ResourceManager.h:112-115` and `:213-217`.
  The owners: `ui/src/RmlInterfaces.cpp:407-412`, `:430`, `:475-476`, `:492`;
  `scene/src/SceneSystems.cpp:308-319`, `:413-420`, `:717-721`; `scene/src/Scene.cpp:1166-1170`,
  `:1199-1205`; `render/src/vulkan/Renderer.cpp:348-355`, `:1579-1582`, `:1609-1613`;
  `render/src/vulkan/ModelCache.cpp:155-160`, `:321`, `:358`; `render/src/vulkan/MaterialCache.cpp:677-686`,
  `:728-735`.
- **Now:** "Each Load is paired with one Release", and the pairing is each owner's to write: six of them loop
  over what they hold in a destructor, a `Destroy` or a `Clear`; seven sites say
  `if (!handle.IsNull()) Release(handle)`; two order by hand "the new loaded before the old are let go"
  (`MaterialCache.cpp:677-686`, `SceneSystems.cpp:413-420`), and a `failed` flag in the UI's table of images
  whose job is to remember that a handle was released already. A path added to any of them that forgets its
  release keeps a file loaded, and reloading, for the run; one that releases twice throws from wherever it is.
  The house rule is that every type but a GPU object uses RAII (`docs/architecture.md:371-372`), and a
  reference is not one: what it guards that is goes through `Loader::retire`.
- **Better:** One move-only owner beside the handle; the plain handle stays for a key or a component.

  ```cpp
  // A counted reference, released when it goes or is assigned over. It goes before the manager does.
  template <typename T> class Held
  {
    public:
      Held() = default;
      Held(ResourceManager &manager, std::string_view virtualPath); // Load
      Held(Held &&other) noexcept;
      Held &operator=(Held &&other) noexcept; // takes the other's, then releases its own
      ~Held();                                // Release, unless empty
      ResourceHandle<T> Handle() const;

    private:
      ResourceManager *m_pManager{nullptr};
      ResourceHandle<T> m_handle;
  };
  ```

  The maps hold `Held<T>` and their loops go; `Renderer.cpp:1579-1582` becomes
  `m_gradeHandle = path.empty() ? Held<ColourLut>{} : Held<ColourLut>{m_resources, path}`; assignment gives
  "new before old" at both sites; the UI's `failed` is an empty `Held`. `ModelCache::Destroy` and
  `MaterialCache::Destroy` still clear their maps where they release now, since that order is the device's.
  Whether `Scene::RigComponent` holds one is the developer's call. It would let `registry.destroy` and
  `clear` release a rig with no help from `Scene::Destroy` and `Scene::Clear`, and the ground sample and the
  belt benchmark, which emplace the component themselves (`samples/ground/src/GroundGame.cpp:179`,
  `test/belt_benchmark.cpp:250`), would no longer lean on the scene to release what they loaded; it makes the
  component move-only.
- **Checked:** read every `Load<` and `Release(` outside the module (`rg` over `source`; `../manifest` uses
  neither): 22 releases, none missing today. Not built.
- **Effort:** medium: some thirty lines here and a test; the seven owners, each a little shorter.

### 3. [tests] [medium] The suite passes with a load in flight read again at every poll, and with no interval

**Fixed 2026-12-10.**

- **Where:** `source/engine/resource/src/ResourceManager.cpp:642` and `:617` (`!inFlight`), `:597-599` (the
  poll interval) and `:329` (the ticket); `source/engine/resource/tests/ResourceTests.cpp`.
- **Now:** Of seventeen changes of a line or two to the source, each built against the suite, eight fail it
  and nine pass. Of the nine, one changes nothing that shows, one is `ChangeChecks`, whose one caller is
  scene's, and three are finding 1's flags. The four left:
  - `:642`, `CheckForChanges` not passing over a slot in flight. A first load's stamp is not set yet, so
    every poll starts its read again and the ticket drops the read before: once the loads in flight take
    longer together than the poll interval, none would ever land. `:617` is the same guard in `ReloadAll`,
    for one read too many.
  - `:597-599`, the interval taken out: `Update` then checks every file every frame, some 4 µs a loose file
    (below). Every case that polls sets the interval to nothing.
  - `:329`, a result taken without its ticket: a making that was overtaken is finished all the same, a
    revision too many, and for a model an upload too many.
- **Better:** Three cases, each a few lines on the suite's `Scratch` and a held worker
  (`ResourceTests.cpp:421-423`):
  1. A load with the worker held, `CheckForChanges` twice, the worker let go: one read and revision 1. Then
     `ReloadAll` twice: two reads and revision 2.
  2. Three types made from a source not kept, the third asked for while the second's making is in flight:
     all three ready at revision 1, two reads, `Loading() == 0`. It is the case finding 1's flags lack, and
     it holds for that finding's change too.
  3. A `pollInterval` of an hour: a file changed, `Update`, the worker settled: revision still 1 and
     `ChangeChecks() == 0`.
- **Checked:** `build/reviews/modules/resource/mutate.sh` built the suite against each file of `mut/`
  (`mutate.log`). Cases 1 and 2 are written, in `extra2_tests.cpp`: they pass on the source and on finding 1's
  sketch, and fail `m12`, `m11`, `m03` and finding 1's `m01` (`extra2.log`). Case 3 is not written.
- **Effort:** small: the test file, some sixty lines.

## Looked at and sound

- **The suite:** builds and passes (`ctest -R '^resource$'`, 0.12 s).
- **Loads in flight:** `build/reviews/modules/resource/extra_tests.cpp`, against the source as it is: one of
  two made types released while their read is in flight; `ReloadAll` during a source's first read, kept and
  not; a late making overtaken by its source's reload; a file changed between a source's read and a late
  type's. Each ends with every slot ready, nothing `Loading` and the reads the header promises. A slot
  released in flight and used again is covered by the suite: the generation and the ticket drop each result.
- **What outlives what:** a load's work holds its loader, shared, and the file system, and nothing of the
  manager; its completion finds the manager through a weak pointer. No worker-side function of the twelve
  loaders registered captures its owner, so a decode still running as the renderer goes touches nothing freed.
  A making from a kept value cannot run beside that value's `retire`: the one worker runs them in order.
- **A `finish` that calls back:** one that loads another resource of its type can move the slots, and the slot
  is found again after (the suite's settled case); `ModelCache::Upload` releases other models from its
  `finish` and leaves its own file out.
- **What it costs:** `TryGet` 4 ns a call and `Loading()` 1.7 µs over 2,000 slots. `CheckForChanges` takes 7
  to 8 ms over 2,000 loose files under two directory mounts, some 4 µs a file, on the main thread at each
  poll of a development build; a file in a pack costs a lookup. Nothing at the test content's size; the
  check is the first thing to move to the worker when a game holds thousands of loose files. Debug build.
- **One thread of decodes:** the test content's 21 model files become rigs through the manager in 32 ms on
  the one worker; the same parses alone took 27 ms on one thread and 11 ms on four (`load_probe.cpp`, debug
  build). Not worth a design at this size; textures were not timed.
- **The bytes carried to `finish`** in a field of the value, by the clip, control, blend space and sequence
  loaders, are [reflect's finding 1](reflect.md), whose change lets them parse in `decode`. `Loader` needs no
  stage of its own for it.
- **A gap with no caller:** a source not kept that had a `finish` and a `retire` would be dropped at
  `ResourceManager.cpp:421-422` without its `retire` (the probe counts one finish and no retire).
  `Animation::ModelFile`, the one such source, has neither.
- **Documents:** the header and `docs/files-and-mods.md`'s section say what the code does. The list of who
  registers what (`:411-412`) leaves out control files, blend spaces and control rigs.
