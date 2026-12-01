## Loads every .gd under a folder and reports the ones that fail to compile.
## godot --headless --path <project> -s res://addons/godot_sen/tools/check_scripts.gd -- res://sen_types
extends SceneTree

func _init() -> void:
	var args := OS.get_cmdline_user_args()
	var root := args[0] if args.size() > 0 else "res://sen_types"
	var failed := 0
	var total := 0
	for path in _collect(root):
		if path == get_script().resource_path:
			continue
		total += 1
		var s: GDScript = ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_IGNORE)
		if s == null or not s.can_instantiate():
			failed += 1
			printerr("FAILED: ", path)
	print("checked %d scripts, %d failed" % [total, failed])
	quit(1 if failed > 0 else 0)

func _collect(dir: String) -> PackedStringArray:
	var out := PackedStringArray()
	for f in DirAccess.get_files_at(dir):
		if f.ends_with(".gd"):
			out.append(dir.path_join(f))
	for d in DirAccess.get_directories_at(dir):
		out.append_array(_collect(dir.path_join(d)))
	return out
