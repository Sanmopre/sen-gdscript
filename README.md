# sen-gdscript

Use [Sen](https://github.com/airbus/sen) objects from Godot 4.7: discover them, read their properties, receive their
events and call their methods from GDScript. You can also generate typed GDScript from Sen STL or HLA FOM files.

A GDExtension runs a Sen kernel **inside the Godot process**, so Godot is a normal participant on the Sen bus
(through `ether`). Every value goes through Sen's runtime type information, so the extension never has to be
rebuilt when your types change.

```
 Sen processes ◄──ether──► Godot process
                           ├─ Sen kernel + bridge component   (Sen threads)
                           │     ▲ commands        │ notifications (queues)
                           └─ SenClient ───────────┘ → signals on the main thread → your GDScript
```

## Layout

| Path | Contents |
|---|---|
| `src/` | The C++ extension. `runtime/` holds the embedded kernel and bridge component, `convert/` converts Sen values to Godot values and back, `api/` holds the GDScript classes, and `codegen/` the STL/FOM → GDScript generator. |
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

Generate from the **Sen** dock (its inputs are set in Project Settings → sen/codegen) or headless:

```sh
godot --headless --path project -s res://addons/godot_sen/tools/generate.gd -- \
  --fom-dir fom/rpr --fom-dir fom/netn --mapping fom/mapping/mapping.xml --out res://sen_types/fom
godot --headless --path project -s res://addons/godot_sen/tools/generate.gd -- \
  --stl my.stl --include my/imports --out res://sen_types/mine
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

## Tests

Set `GODOT` (the Godot 4.7 executable) and `SEN_RELEASE_DIR`, then run the scripts from Git Bash:

```sh
test-env/build.bat                     # once: build the shapes + calculators packages
tools/gen_examples.sh                  # generate + compile-check res://sen_types/examples
tools/test_live.sh                     # producer over ether; covers discovery, properties, events, calls, setters, typed proxies
tools/gen_fom.sh fom/rpr fom/netn --mapping fom/mapping/mapping.xml   # generate + compile-check FOM types
tools/test_replay.sh path/to/recording # replays a recording (a400: rpr.Aircraft + rpr.Expendables on ig.result)
```

## Notes

- Do not run a kernel in the editor. `SenClient` only auto-starts when the game runs, unless `run_in_editor` is set.
- `reloadable = false`: the kernel threads make hot-reloading the extension unsafe.
- The extension is built against godot-cpp's `editor` target and used for every feature tag. A `template_release`
  build for exported games is still to do.
- Sen's own logs (spdlog) still go to stdout, not to the Godot output panel.
- `project/.godot/extension_list.cfg` is committed on purpose. Without it, the very first import of a fresh clone
  discovers the extension mid-session and Godot 4.7.2 crashes once on exit. Later opens are fine either way.
