## Headless GDScript generator for Sen types.
## godot --headless --path <project> -s res://addons/godot_sen/tools/generate.gd -- \
##     --fom-dir <dir> [--fom-dir <dir>...] [--mapping <xml>...] [--extension <xml|dir>...] \
##     [--stl <file>...] [--include <dir>...] [--settings <codegen_settings.json>...] [--out res://sen_types]
## The inputs are also copied into <out>/sen_sources/ (see SenSources) for exported games that publish objects.
extends SceneTree


func _init() -> void:
	var fom_dirs := PackedStringArray()
	var mappings := PackedStringArray()
	var extensions := PackedStringArray()
	var stl_files := PackedStringArray()
	var includes := PackedStringArray()
	var settings := PackedStringArray()
	var out_dir := "res://sen_types"

	var args := OS.get_cmdline_user_args()
	var i := 0
	while i < args.size():
		var a := args[i]
		var v := args[i + 1] if i + 1 < args.size() else ""
		match a:
			"--fom-dir": fom_dirs.append(v); i += 1
			"--mapping": mappings.append(v); i += 1
			"--extension": extensions.append(v); i += 1
			"--stl": stl_files.append(v); i += 1
			"--include": includes.append(v); i += 1
			"--settings": settings.append(v); i += 1
			"--out": out_dir = v; i += 1
			_: printerr("unknown argument: ", a)
		i += 1

	var report: Dictionary
	if not fom_dirs.is_empty():
		report = SenCodegen.generate_from_fom(fom_dirs, mappings, out_dir, extensions)
	elif not stl_files.is_empty():
		report = SenCodegen.generate_from_stl(stl_files, includes, out_dir)
	else:
		printerr("nothing to generate: pass --fom-dir or --stl")
		quit(2)
		return

	if not report.get("ok", false):
		printerr("generation failed: ", report.get("error", "?"))
		quit(1)
		return
	for w in report.get("warnings", []):
		print("warning: ", w)
	print("generated %d types in %d files into %s" % [report["types"], report["files"].size(), out_dir])
	var err := SenSources.bundle(out_dir, {"stl_files": stl_files, "stl_include_paths": includes, "fom_dirs": fom_dirs,
			"fom_mappings": mappings, "settings_files": settings})
	if err != "":
		printerr("could not bundle the type sources: ", err)
	quit(0)
