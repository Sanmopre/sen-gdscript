# sen-gdscript

Use [Sen](https://github.com/airbus/sen) objects from Godot 4.7: discover them, read their properties, receive their
events and call their methods from GDScript. You can also **publish objects implemented in GDScript** (properties,
methods, events) and generate typed GDScript from Sen STL or HLA FOM files.

A GDExtension runs a Sen kernel **inside the Godot process**, so Godot is a normal participant on the Sen bus
(through `ether`). Every value goes through Sen's runtime type information, so the extension never has to be
rebuilt when your types change.

```
 Sen processes ◄──ether──► Godot process
                           ├─ Sen kernel + bridge component   (Sen threads)
                           │     ▲ commands        │ notifications (queues)
                           └─ SenClient ───────────┘ → signals on the main thread → your GDScript
```

## Install (users)

1. Download `sen-gdscript-<version>-windows-x64.zip` from
   [Releases](https://github.com/Sanmopre/sen-gdscript/releases) and unzip it into your Godot project's root, so
   that `res://addons/godot_sen/` exists. The zip already contains the Sen runtime DLLs, so you don't need to install Sen.
2. Make sure the [Microsoft Visual C++ 2015–2022 x64 runtime](https://aka.ms/vs/17/release/vc_redist.x64.exe) is
   installed (most machines already have it).
3. Open the project and enable **Project → Project Settings → Plugins → Godot Sen**. This adds the `Sen` autoload
   and the **Sen** tab in the bottom panel (the type generator).
4. Optional: generate typed GDScript for your STL/FOM types (see [Typed GDScript](#typed-gdscript-from-stl-or-fom)).

Requirements: Godot 4.7 and Sen 0.7.2 on the other side of the bus. The release zip is for Windows x64; on Linux
x86_64 (glibc 2.35+, e.g. Ubuntu 22.04) build the addon from source, see [Build (Linux)](#build-linux).

Exporting works as usual. Godot copies `godot_sen.dll` and the Sen DLLs next to the exported `.exe` (both debug and
release exports have been tested). On first run, Windows may ask to allow network access, because `ether` needs it to
reach other Sen processes.

If another Sen version's `bin` folder is on `PATH`, it can shadow the bundled DLLs when Sen loads plugins.
Keep only one Sen version on `PATH`, or none.

## Layout

| Path | Contents |
|---|---|
| `src/` | The C++ extension. `runtime/` holds the embedded kernel and bridge component, the runtime type loader and the objects published from GDScript (`scripted_object`), `convert/` converts Sen values to Godot values and back, `api/` holds the GDScript classes, and `codegen/` the STL/FOM → GDScript generator. |
| `extern/godot-cpp` | godot-cpp, as a submodule. |
| `project/addons/godot_sen/` | **The addon.** It contains the `.gdextension` file, the editor plugin (the Sen dock and Project Settings), the `Sen` autoload, the base classes that generated code uses, and the headless tools. Copy this folder into your own project. |
| `project/demo/` | A live object browser: a method-call panel, an event log, and a shapes canvas. |
| `project/tests/` | Integration tests. |
| `test-env/` | The Sen side for the tests: the `shapes` and `calculators` example packages (from airbus/sen, Apache-2.0) and a producer config. |
| `tools/` | Scripts that generate code, compile-check it and run the tests. |

## Build (Windows)

You need the Sen release (e.g. `sen-0.7.2-amd64-windows-msvc-19.44...`) and Visual Studio with **the same MSVC toolset
that Sen was built with** (14.44 for 0.7.2). Sen passes STL objects between DLLs, so build Release/RelWithDebInfo only.

```bat
git submodule update --init
set SEN_RELEASE_DIR=C:\path\to\sen-0.7.2-...-release
build.bat
```

The build places `godot_sen.dll` and the Sen runtime DLLs in `project/addons/godot_sen/bin/`. Close the Godot editor
before rebuilding, because Windows locks DLLs that are in use.

## Build (Linux)

You need the Sen Linux release (`sen-0.7.2-x86_64-linux-gnu-12.3.0-release.tar.gz` from
[airbus/sen releases](https://github.com/airbus/sen/releases)), GCC 12 (the compiler Sen 0.7.2 was built with), CMake
3.24+ and Ninja. On Ubuntu 22.04: `sudo apt install gcc-12 g++-12 ninja-build cmake`.

```sh
git submodule update --init
export SEN_RELEASE_DIR=/path/to/sen-0.7.2-x86_64-linux-gnu-12.3.0-release
./build.sh
```

The build places `libgodot_sen.so` and the Sen runtime libraries (`libcore.so.0.7.2`, `libkernel.so.0.7.2`,
`libutil.so.0.7.2`, `libspdlog.so.1.17`, `libether.so`) in `project/addons/godot_sen/bin/`. `libgodot_sen.so` and the Sen
libraries find each other through `RUNPATH $ORIGIN`, in the addon and next to an exported executable.

## Packaging a release

```sh
build.bat                      # cmd, with SEN_RELEASE_DIR set
tools/package.sh               # Git Bash, with SEN_RELEASE_DIR set
```

`tools/package.sh` writes `dist/sen-gdscript-<version>-windows-x64.zip`. The version comes from
`project/addons/godot_sen/plugin.cfg`. The zip contains `addons/godot_sen/` with:

- `bin/`: the extension and the Sen runtime DLLs
- `licenses/`: sen-gdscript, Sen (Apache-2.0), godot-cpp (MIT), and the third-party licenses shipped with the Sen
  release
- `INSTALL.txt`

To publish, create a GitHub Release with tag `v<version>` and attach the zip.

## Use

Enable the plugin. It adds the `Sen` autoload (a `SenClient`), which is configured in
**Project Settings → sen/config**: an optional kernel YAML, network on/off, update frequency, and package imports
or library paths.

```gdscript
var sub := Sen.open("SELECT * FROM my.tutorial")             # any Sen query
sub.object_added.connect(func(obj: SenObject):
    print(obj.name, " ", obj.sen_class, " ", obj.get_properties())
    obj.property_changed.connect(func(name, value): print(name, " = ", value))
    obj.event_received.connect(func(name, args): print(name, args)))

var calc := sub.find_by_name("goodCalc")
var call := calc.call_method("add", [3, 4])                    # always asynchronous
await call.completed
print(call.ok, " ", call.result, " ", call.error)              # true 7.0 ""
calc.set_property("someWritableProperty", 1)                   # also returns a SenCall
print(calc.describe())                                         # properties / methods / events with types
```

Values arrive as plain Godot types:

| Sen type | Godot value |
|---|---|
| numbers | `int` / `float` |
| enums | `int` key |
| structs | `Dictionary` |
| variants | `{"key", "type", "value"}` |
| sequences | `Array` |
| optionals | the value or `null` |

Object names are not unique across processes, so identify objects by `id`.

### Typed GDScript from STL or FOM

**In the editor:**

1. Open the **Sen** tab in the bottom panel (next to Output / Debugger), or use
   **Project → Tools → Sen: Generate GDScript types…**.

   ![The Sen tab in the bottom panel](docs/images/gen_1_sen_tab.png)

2. On the **HLA FOM** tab, use **Add folder…** to add FOM folders (each folder becomes a package) and **Add files…**
   to add optional Sen mapping XMLs. On the **STL** tab, use **Add files…** for STL files and **Add folder…** for the
   include folders their imports need. The pickers can browse anywhere on disk.

   ![Folder picker](docs/images/gen_2_folder_picker.png)

3. Choose an **Output folder** inside the project (**Browse…**).

   ![Inputs filled in](docs/images/gen_3_inputs.png)

4. Click **Generate GDScript**. The log shows the result, and the new scripts appear in the FileSystem dock, ready to
   use.

   ![After generating](docs/images/gen_4_generated.png)

   The STL tab works the same way:

   ![STL tab](docs/images/gen_5_stl_tab.png)

The inputs are saved in Project Settings → `sen/codegen/*`, so they persist and are shared through `project.godot`.
(The screenshots come from an editor set to Spanish, so a few built-in labels such as "Eliminar" (Remove) are translated.)

**Headless** (CI or scripts):

```sh
godot --headless --path project -s res://addons/godot_sen/tools/generate.gd --   --fom-dir fom/rpr --fom-dir fom/netn --mapping fom/mapping/mapping.xml --out res://sen_types/fom
godot --headless --path project -s res://addons/godot_sen/tools/generate.gd --   --stl my.stl --include my/imports --out res://sen_types/mine
```

The generator writes one script per package (e.g. `class_name SenRprBaseV20`). It contains enums, `SenStruct` classes
(`from_dict` / `to_dict`), variant helpers, and `SenObjectProxy` classes with typed properties, `<prop>_changed` signals,
event signals, and methods that return a `SenCall`. Each output folder also gets a registry whose name comes from the
folder (`res://sen_types/fom` → `SenFomTypeRegistry`):

```gdscript
var aircraft = SenFomTypeRegistry.wrap(obj)                    # the most specific generated proxy
if aircraft is SenRprPhysicalV20.Aircraft:
    print(aircraft.entityType.countryCode)                     # typed struct
    aircraft.spatial_changed.connect(func(v): print(v))
```

Names that clash with Godot classes or GDScript keywords get a `_` suffix (`shapes.Color` → `SenShapes.Color_`).
Generate each package into one output folder only.

## Publishing objects from GDScript

GDScript can implement Sen classes and publish objects on a bus, with the same controls as a C++ implementation:
properties (committed together and sent to the network), events (`onCommit` or `now`), methods (answered at once or
after an `await`), writable and checked properties. No C++ and no compiled Sen package are needed. The classes come
from the same STL / FOM files the generator uses, parsed when the kernel starts.

**Types.** With **Project Settings → `sen/publish/runtime_types`** on (the default), the `Sen` autoload loads the
generator's inputs (`sen/codegen/*`) at startup. A `SenClient` you create yourself takes them in `stl_files`,
`stl_include_paths`, `fom_dirs`, `fom_mappings` and `codegen_settings`. Checked properties and deferred methods come
from Sen codegen settings files (`sen/codegen/settings_files`, the same JSON `sen gen` uses).
Types generated earlier into other output folders (say an STL package in `res://sen_types/ig` next to the FOM in
`res://sen_types/fom`) are loaded too when their folders are listed in `sen/publish/extra_type_dirs`: the autoload
reads the sources bundled there (`<folder>/sen_sources/`, see *Exported games*).
Types loaded this way get exactly the hashes compiled Sen packages give them (quantities and aliases are normalised as
the C++ generator does), so C++ peers that use compiled packages see the same classes. A type that is already known,
for example from an imported package, is kept. The full RPR FOM (959 types) takes about 0.3 s to load.

**Typed (generated).** For every class the generator writes a `<Class>Base` next to the proxy. Extend it and override
the `_<method>` functions:

```gdscript
class_name MyCalc extends SenCalculator.CalculatorBase

func _add(a: float, b: float) -> float:
    current = a + b                       # typed property; published with the next commit
    return a + b

func _divide(a: float, b: float):
    if b == 0.0:
        emit_divisionByZero()             # one emit_<event>(args..., now := false) per event
        return fail("division by zero")   # the caller gets this error
    return a / b

func _divideByCurrent(a: float):
    await Engine.get_main_loop().create_timer(0.5).timeout   # the caller waits for the answer
    return a / current

func _accept_limit(value: float) -> Variant:     # generated only for checked properties
    return true if value <= 100.0 else "limit must be <= 100"
```

```gdscript
var calc := MyCalc.new("myCalc")
calc.publish("my.tutorial", {"model": "godot"})  # static properties are given here
calc.property_set_remotely.connect(func(p, v): print(p, " := ", v))
...
calc.unpublish()
```

Methods you don't override fail with "not implemented". The registry also has `base_class("pkg.Class")`.
An RPR entity is published the same way (`extends SenRprPhysicalV20.AircraftBase`; its static `entityIdentifier` and
`alternateEntityType` go in `publish()`).

**From YAML.** An object's name, bus and property values (static ones included) can come from a YAML file. Sen's
own YAML loader reads it, the one kernel configs use, so includes work as there. Each value is converted to its
property's type by Sen (`adaptVariant`): enumerators by name, structs as maps, sequences as lists.

```yaml
# res://objects/calc.yaml
name: myCalc               # used if the object was not given a name
class: calculators.Calculator   # optional; must match
bus: my.tutorial           # optional; used by publish() without a bus
model: godot               # a static property
current: 0.5
```

```gdscript
var calc := MyCalc.new("", "res://objects/calc.yaml")   # or calc.load_yaml(path) before publishing
calc.publish()                                          # on the file's bus
```

A file with an `objects` list, as in a kernel config, holds several objects. `load_yaml` takes the entry with the
object's name, or, when the object has no name, the first entry of its class. If the file has an error (unknown
property, a value that does not fit), the object is left unchanged and `load_yaml` returns an error.
`SenLocalObject.load_yaml(path)` does the same for untyped objects. `SenLocalObject.read_yaml(path)` returns the file
as plain Godot values.

**Untyped.** `SenLocalObject` is the object underneath, usable on its own:

```gdscript
var probe := SenLocalObject.create("pubtest.Probe", "probe1")
probe.set_property("count", 7)                          # or probe.count = 7
probe.implement("add", func(req: SenMethodRequest): return req.args[0] + req.args[1])
probe.implement("slow", func(req: SenMethodRequest):
    await get_tree().create_timer(1.0).timeout
    req.reply(42))                                      # or req.fail("why")
probe.set_validator("limit", func(v): return v <= 100.0)  # checked property
Sen.publish("my.bus", probe, {"label": "static value"})
probe.emit_event("pinged", [3, {"x": 1.0, "y": 2.0}])   # with the next commit; emit_event(..., true) = Emit::now
```

How it behaves:

- Property values set in one frame are sent to the kernel together at the start of the next frame, so they land in
  the same Sen commit. Commits happen on the bridge thread at `sen/config/frequency_hz`.
- Calls from other components or processes reach GDScript on the main thread. A handler answers with its return
  value, `req.reply()` / `req.fail()`, or later after an `await`. A request nobody answers fails when it is freed.
- Unpublishing (or stopping the kernel) fails the calls still waiting for an answer.
- `Emit::now` events go only to listeners in the same process, as in Sen's C++ API.
- Lambdas given to `implement()` that capture the object keep it alive (a reference cycle). The generated bases use
  method callables, which don't.
- Measured: 200 objects × 3 properties changed every frame cost about 1 ms of GDScript per frame. A consumer in
  another process received all ~36,000 changes/s (60 Hz commits) with a median delay of 32 ms.

**Exported games.** The generator also copies its inputs into `<output folder>/sen_sources/` (with a `sources.cfg`).
In an exported game, or when the original files are missing, the autoload extracts them to `user://sen_sources/` and
loads the types from there. FOM directories keep their names inside the bundle (`fom_<i>/<directory>`), because Sen
names a FOM's package after its directory: `rpr.Aircraft` stays `rpr.Aircraft`, and objects published by other
processes are recognised. Add `*.stl, *.xml, *.json, *.cfg` to the export preset's **Filters to export non-resource
files**.

### How it works (and why it is possible without C++)

In Sen, a class is normally implemented in C++: `sen gen` turns the STL/FOM into a C++ base class, you derive from it,
compile a package and load it into a kernel. Publishing from GDScript works without that step because of three
properties of Sen:

**1. The C++ generator only reads runtime type information.** `sen gen` parses STL/FOM files into
`sen::Type` objects (`ClassType`, `StructType`, `QuantityType`, …) and then prints C++ from them. The parsers are part
of the Sen libraries, so the extension runs them itself when the kernel starts (`runtime/type_loader`) and registers
the resulting types in the kernel's type registry, exactly where a compiled package would put them.

A type's hash is computed from its structure, not from the code that defines it, so a type built at runtime gets the
same hash as the compiled one, provided it is built the same way. The STL parser leaves two things in a different
form from what the C++ generator produces, so `canonicalizeTypes` normalises them before registering:

- quantities without explicit bounds get `numeric_limits<T>::lowest()/max()` as min/max, as the generated C++ does;
- aliases are resolved to the type they name (compiled code never sees the alias).

After that, compiled vs runtime hashes are identical for every type tested (the calculator/shapes examples and the
RPR FOM classes seen in real recordings), which is what lets C++ peers that use compiled packages accept GDScript
objects as instances of their classes. Types that are already registered (for example by an imported package) are
kept as they are.

**2. Every Sen object is a `NativeObject` behind a small set of virtual hooks.** The C++ that `sen gen` writes for a
class is mostly glue: it overrides a fixed set of `NativeObject` hooks (`SEN_IMPL_GEN_NATIVE_MEMBERS`) to read and
write properties, serialise changes at commit, dispatch incoming calls and describe events. Nothing in those hooks
needs to know the class at compile time, so `runtime/scripted_object` implements them once, generically, from the
`ClassType` reflection data:

- property values are stored as `sen::Var`, double-buffered (current / next) like generated code, and serialised with
  Sen's own `writeToStream` for the property's type and transport (confirmed, unicast, multicast);
- at commit (on the kernel thread, under the object's lock) changed values become current, change notifications go
  out, and events emitted `onCommit` are queued to the bus; `now` events only go to local listeners, as in C++;
- incoming calls arrive as Sen call forwarders, which may be answered later. Getters are answered at once from the
  current value; setters of writable properties are applied (or, for checked properties, first sent to GDScript for
  validation); methods are "parked" and sent to GDScript, and the forwarder runs when GDScript replies.

**3. The kernel builds proxies through factories stored in the class.** For a class to be discovered locally or
remotely, the kernel asks its `ClassType` for proxy makers, which compiled packages provide. `runtime/class_builder`
rebuilds every runtime class with makers of its own: a generic remote object (from Sen's kernel) for objects in other
processes, and a proxy over `ScriptedObject` for local ones. Makers are not part of the hash, so the class stays
identical on the wire. This is also what lets Godot consume runtime-loaded classes that no compiled package defines.

**Threads.** The kernel runs on its own threads and GDScript on Godot's main thread; they never touch each other's
data. GDScript sends commands (publish, property values, events, call replies) through a queue that the bridge
component drains every kernel cycle; the kernel sends notifications back (published, incoming call, remote set,
errors) that `SenClient` turns into signals on the main thread. Property values set during one frame are sent in one
batch, so they land in the same Sen commit.

```
 GDScript (main thread)                     Sen kernel (bridge component thread)
 MyCalc / SenLocalObject  ──commands──►     ScriptedObject : NativeObject ──► bus ──► other components / processes
   _add(), current = …                        commit, serialise, call forwarders
   signals, req.reply() ◄──notifications──    parked calls, remote sets
```

**Typed layer.** The generated `<Class>Base` classes are plain GDScript on top of `SenLocalObject`: typed property
accessors, one `emit_<event>()` per event, and a `_sen_bind()` that registers each `_<method>` override (and each
`_accept_<property>` check) as the handler for that member. A method that `await`s returns a function state, which
the extension treats as "answer later".

## Entities (RPR `spatial`) in C++

`SenEntityStates` shows where RPR entities are for every frame, with Sen's own dead reckoning library (`sen::util`), in
one call per frame instead of script code per entity:

```gdscript
var states := SenEntityStates.new()
states.track(object, node)                  # once per entity: `node` (a Node3D, or null) is placed by place()
# every frame
states.begin_frame(now, Engine.time_scale)  # the clock of your scene (s) at this instant
states.advance(now)                         # dead-reckoned and smoothed: get_ids(), get_values() (x, y, z, psi, theta, phi), get_flags()
states.place(origin_x, origin_y, origin_z, ecef_to_engine_basis)
```

* A tracked object's `spatial` no longer becomes a Dictionary at every update, and `property_changed` is not emitted for it
  (`SenObject.defer_property`); `get_property("spatial")` still gives the current value.
* Each update is placed in time by **the host's commit time**, not by the frame it is seen in. The host's clock is not
  ours: the smallest difference seen (the fastest update) is taken as the difference of the clocks, so what stays is the
  delay of the fastest update; the jitter above it is gone. `use_commit_time = false` stamps updates when they arrive.
  `get_stats()` tells the delay measured above the fastest update.
* `max_age` (seconds, 0 = off): a moving entity whose host says nothing for that long stays where it was then and gets
  `FLAG_STALE`, instead of flying on for ever.
* The settings are those of Sen's `DrConfig`, plus `unrated_orientation_*` for updates without angular velocity and
  `set_stops(id, true)` for entities that stop when their braking has used up their speed.
* `SenObject.get_property_age(name)` and `get_property_commit_time(name)` tell when any property was last committed.

## Tests

Set `GODOT` (the Godot 4.7 executable) and `SEN_RELEASE_DIR`, then run the scripts from Git Bash:

```sh
test-env/build.bat                     # once: build the shapes + calculators packages
tools/gen_examples.sh                  # generate + compile-check res://sen_types/examples
tools/test_live.sh                     # producer over ether; covers discovery, properties, events, calls, setters, typed proxies
tools/gen_fom.sh fom/rpr fom/netn --mapping fom/mapping/mapping.xml   # generate + compile-check FOM types
tools/test_replay.sh path/to/recording [--fom=<FOM dir>]  # replays a recording (a400: rpr.Aircraft + rpr.Expendables on ig.result); --fom also loads the FOM at runtime
tools/test_publish_live.sh             # publishing from GDScript: in-process, across processes (consumer uses compiled packages), and typed (FOM_DIR=<FOM dir>)
godot --headless --path project -s res://tests/test_entity_states.gd   # SenEntityStates: dead reckoning, host clock, silent hosts (no network)
godot --headless --path project -s res://tests/test_yaml.gd   # objects filled from YAML (in-process, no network)
tools/test_type_hash.sh                # hashes: compiled vs runtime-loaded vs bundled vs remote (FOM_DIR + RECORDING add the RPR comparison)
```

## Notes

- Do not run a kernel in the editor. `SenClient` only auto-starts when the game runs, unless `run_in_editor` is set.
- `reloadable = false`: the kernel threads make hot-reloading the extension unsafe.
- One DLL serves the editor and both export types. It is built against godot-cpp's `editor` target, and debug and
  release exports have been tested with it.
- Sen's own logs (spdlog) still go to stdout, not to the Godot output panel.
- `project/.godot/extension_list.cfg` is committed on purpose. Without it, the very first import of a fresh clone
  discovers the extension mid-session and Godot 4.7.2 crashes once on exit. Later opens are fine either way.
