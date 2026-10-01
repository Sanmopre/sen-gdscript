# sen-godot

Use [Sen](https://github.com/airbus/sen) objects from Godot 4.4+ as typed GDScript classes.

Point the addon at your STL (or HLA FOM) files and it generates a GDScript class for every Sen
type. Connect to a running Sen and the objects it publishes show up as instances of those
classes. Their properties stay current, events become signals, and methods are calls you
`await`. Everything autocompletes in the editor.

```gdscript
cat.position_changed.connect(func(position: AnimalsVec2) -> void: print(position.x))
cat.made_sound.connect(func(content: String) -> void: print(content))
await cat.jump_to_location(10, 20)
```

## How it works

```
 STL / FOM files ──sen-gdgen──▶ res://sen_generated/*.gd    (once, in the editor)

 Sen process                         Godot
 ┌─────────────────────┐  WebSocket  ┌────────────────────────────────────────┐
 │ your objects        │  JSON-RPC   │ SenClient ─▶ SenInterest ─▶ AnimalsCat │
 │ + jsonrpc component │◀───────────▶│              (generated classes)       │
 └─────────────────────┘             └────────────────────────────────────────┘
```

- **The generator** (`sen-gdgen`, bundled with the addon) reads your types with Sen's own
  parsers and writes one `.gd` script per type. You run it from **Project > Tools > Sen**.
- **The client** (`SenClient`) talks to Sen's `jsonrpc` component over a WebSocket. You declare
  *interests*, which are live queries such as `SELECT * FROM my.tutorial`. The client turns each
  matched object into an instance of its generated class, then keeps it updated.

No native code runs in Godot, so new or changed types need no rebuild: regenerate, and Godot
picks up the scripts. Godot only consumes objects for now; publishing them from Godot needs
support in Sen first.

## Install

Linux x86_64. The bundled generator needs glibc 2.38 and GCC 13.2's libstdc++ or newer
(Ubuntu 24.04, Debian 13, Fedora 39 or later).

1. Get `sen-godot-<version>-linux.x86_64.zip` (or [build it](#development)).
2. Copy its `addons/sen` folder into your project, so you get `<project>/addons/sen/plugin.cfg`:
   ```bash
   unzip sen-godot-<version>-linux.x86_64.zip -d /tmp/sg
   cp -r /tmp/sg/sen-godot-<version>-linux.x86_64/addons/sen <project>/addons/
   ```
   The folder must be named `sen`. To upgrade, delete the old `addons/sen` first.
3. In Godot, enable **Sen** under **Project > Project Settings > Plugins**.
4. Under **Project Settings > General > Sen > Generator**, set `stl_files`, plus `stl_import_dirs`
   if they `import` other files. For FOM, set `input` to `FOM` and fill in `fom_dirs` and
   `fom_mappings`.
5. Run **Project > Tools > Sen > Generate bindings**. Run it again whenever your types change.

## Quick start

In the Sen process, load the jsonrpc component:

```yaml
load:
  - name: jsonrpc
    address: 0.0.0.0
    port: 8080
```

In Godot:

```gdscript
extends Node

func _ready() -> void:
    var sen := SenClient.new()
    add_child(sen)  # it polls the socket every frame, so it lives in the tree
    if await sen.open("ws://127.0.0.1:8080") != OK:
        return

    var animals := await sen.create_interest("animals", "SELECT * FROM my.tutorial")
    animals.object_added.connect(func(object: SenObject) -> void:
        var cat := object as AnimalsCat
        if cat:
            print(cat.taxonomy.species, " at ", cat.position.x)
            await cat.jump_to_location(10, 20))
```

The `animals` names come from Sen's own example package (`examples/packages/animals`).

## Reference

### The client

- **Interests.** `create_interest(name, query, properties = "*", events = "*", max_rate_hz = 0)`
  subscribes every matched object to all its properties and events by default. Instead, pass a
  list of Sen member names, or `null` for none. `object_added` fires with the values already
  set, and `object_removed` fires when an object leaves. `objects()` and `find(name)` read the
  current set.
- **Classes.** An object arrives as the generated class for its Sen class. If that class has
  no script, it arrives as its nearest generated parent, so `animals.CatImpl` arrives as
  `AnimalsCat`. If nothing matches, it arrives as a plain `SenObject`, with its values in
  `untyped_properties`.
- **Failures.** Failed requests return `false`, `null` or a default value, and are reported
  through `push_error` and `request_failed`. Nothing throws.
- **Connection.** After a disconnect, interests drop their objects and the next `open()`
  declares them again. If you get `notifications_dropped`, call `refresh(object)`. The rest of
  the jsonrpc API is available through `request(method, params)`, plus the wrappers `ping()`,
  `list_topology()` and `subscribe_*`/`unsubscribe_*`.

### Generated code

| Sen | GDScript |
|---|---|
| class | `extends SenObject` (or its first parent). Properties are typed and read-only. Dynamic properties also get a `<name>_changed` signal, and writable ones a `set_<name>()` you await. Events are typed signals and methods are coroutines. |
| struct | A typed `var` per field, plus `from_wire()` and `to_wire()`. Inherits its parent struct's script. |
| enum | `enum Value { ... }` with the Sen keys, used in types as `<ClassName>.Value`. |
| variant | `type`, `value`, plus `of_<alt>()` constructors and `is_<alt>()` checks. |
| sequence, optional, alias, quantity | Conversions to typed values. Sequences return `Array[T]`. Quantities also get `UNIT`, `MIN_VALUE` and `MAX_VALUE`. |

| Sen | GDScript type |
|---|---|
| `bool`, `u8`..`u32`, `i16`..`i64`, `f32`/`f64`, `string` | `bool`, `int`, `float`, `String` |
| `u64` | `int`, or a decimal `String` above 2^63 - 1 |
| `Duration` / `TimeStamp` | `int` nanoseconds / RFC 3339 `String` |
| `optional<T>` | `T` for structs and variants, else `Variant`; `null` when absent |

Naming:
- **Types:** `animals.Cat` becomes `class_name AnimalsCat` in `animals/cat.gd`. The package is
  part of the name because GDScript has a single global class namespace.
- **Members:** they become snake_case, and the Sen names are kept for the wire.
- **Reserved names:** a name GDScript reserves gets a trailing `_` (`range` becomes `range_`).
- **Multiple parents:** a class with several Sen parents extends the first one.
- **Not generated:** local-only methods.

### Generator settings

| Setting | What |
|---|---|
| `input` | `STL` or `FOM` |
| `stl_files`, `stl_import_dirs` | STL files to generate, and the directories their `import`s resolve against |
| `fom_dirs`, `fom_mappings` | FOM XML directories and mapping files |
| `codegen_settings` | Optional cli_gen settings JSON |
| `output_dir` | Where scripts go, inside the project (default `res://sen_generated`) |
| `executable` | Optional `sen-gdgen` to use instead of the bundled one, for example one built on an older distro |

Paths can be absolute or `res://`. Regenerating rewrites only the files that changed and deletes
scripts whose type is gone. It never touches files without the generated header. The generator
runs only in the editor, and `addons/sen/bin` is left out of exports.

The generator also runs outside Godot. It takes `cli_gen`'s inputs plus `-o`:

```bash
sen-gdgen stl cat.stl dog.stl -i <stl include dirs> -o <project>/sen_generated
sen-gdgen fom -d <fom dirs> -m mapping.xml -o <project>/sen_generated
```

## Development

This needs the Sen Conan package in the local cache (currently `sen/d7d6b968`, built with the
`sen_clang` profile in `basic` mode).

```bash
conan install . --profile=sen_clang --build=missing -o 'sen/*:mode=basic' --output-folder=build
cmake --preset conan-clang-release
cmake --build --preset conan-clang-release
ctest --test-dir build --output-on-failure
./scripts/package_linux.sh    # -> dist/sen-godot-<version>-linux.x86_64.zip
```

Tests:

- **Generator:** checks the shape of the generated scripts for a fixture covering every type kind.
- **In Godot** (`godot` on `PATH`, or `-DGODOT_EXECUTABLE=...`): loads every generated script
  with the common warnings treated as errors and round-trips wire values. It also drives the
  addon's menu in a headless editor.
- **FOM:** runs when `STD_FOM_PATH` points at the standard FOM data.
- **Live:** runs the client against a real Sen serving the `animals` example. Enable it with
  `-DSEN_LIVE_EXECUTABLE=<sen with jsonrpc>` and
  `-DSEN_LIVE_ANIMALS_STL=<sen>/examples/packages/animals/stl`.

Layout:

| Path | What |
|---|---|
| `generator/` | `sen-gdgen` (C++), with its inja templates |
| `addons/sen/` | The addon: editor plugin (`plugin.gd`, `editor/`) and runtime (`runtime/`) |
| `test/` | Fixtures and test drivers |
| `scripts/` | Packaging |

Still to do: builds for other platforms and older distros, and an example project.

## License

[Apache License 2.0](LICENSE). The bundled generator includes Sen's `libcore` (Apache-2.0); its
licence and those of its third-party dependencies ship next to it in `addons/sen/bin/`.
