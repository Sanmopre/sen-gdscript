## The Sen type sources (STL, FOM XML, mapping XML, codegen settings JSON) bundled into the project, so that an
## exported game can load the types it publishes at runtime (the original files live outside the project).
##
## bundle():      copies the inputs into <out_dir>/sen_sources/ and writes sources.cfg (done when generating).
## materialize(): in a running game, extracts the bundle to user://sen_sources/ (the Sen parsers need real files)
##                and returns the absolute paths to give to SenClient.
##
## Exports: add "*.stl, *.xml, *.json, *.cfg" to the export preset's "Filters to export non-resource files".
class_name SenSources
extends RefCounted

const DIR := "sen_sources"
const CFG := "sources.cfg"


## Copies the inputs. Directories (FOM folders, STL include paths) are copied recursively (*.xml, *.stl).
## Returns "" or an error.
static func bundle(out_dir: String, inputs: Dictionary) -> String:
	var root := out_dir.path_join(DIR)
	_remove_dir(root)
	DirAccess.make_dir_recursive_absolute(root)
	var cfg := ConfigFile.new()
	var include_roots := {}  # original include dir -> bundled dir
	var err := ""

	var includes := PackedStringArray()
	for i in inputs.get("stl_include_paths", PackedStringArray()).size():
		var src: String = _abs(inputs["stl_include_paths"][i])
		var dst := root.path_join("include_%d" % i)
		err += _copy_dir(src, dst, ["stl"])
		include_roots[src] = dst
		includes.append(dst)
	cfg.set_value("stl", "include_paths", includes)

	var stl := PackedStringArray()
	for i in inputs.get("stl_files", PackedStringArray()).size():
		var src: String = _abs(inputs["stl_files"][i])
		var dst := ""
		for inc in include_roots:  # keep files under an include path where imports expect them
			if src.begins_with(inc + "/"):
				dst = include_roots[inc].path_join(src.substr(inc.length() + 1))
		if dst == "":
			dst = root.path_join("stl_%d" % i).path_join(src.get_file())
			err += _copy_file(src, dst)
		stl.append(dst)
	cfg.set_value("stl", "files", stl)

	var fom := PackedStringArray()
	for i in inputs.get("fom_dirs", PackedStringArray()).size():
		var src: String = _abs(inputs["fom_dirs"][i])
		# Sen names a FOM's package after its directory (types/fom/rpr -> rpr.Aircraft): keep the name, or the
		# bundled types (fom_1.Aircraft) would not match the objects other processes publish.
		var dst := root.path_join("fom_%d" % i).path_join(src.get_file())
		err += _copy_dir(src, dst, ["xml"])
		fom.append(dst)
	cfg.set_value("fom", "dirs", fom)

	for key in ["fom_mappings", "settings_files"]:
		var out := PackedStringArray()
		for i in inputs.get(key, PackedStringArray()).size():
			var src: String = _abs(inputs[key][i])
			var dst := root.path_join("%s_%d" % [key, i]).path_join(src.get_file())
			err += _copy_file(src, dst)
			out.append(dst)
		cfg.set_value("fom" if key == "fom_mappings" else "codegen", "mappings" if key == "fom_mappings" else "settings", out)

	cfg.save(root.path_join(CFG))
	return err


## The bundle of a generated output folder where it is (res:// paths, fine wherever the files are real files, as
## in the editor): {stl_files, stl_include_paths, fom_dirs, fom_mappings, codegen_settings}, or {} if none.
static func read(out_dir: String) -> Dictionary:
	var cfg := ConfigFile.new()
	if cfg.load(out_dir.path_join(DIR).path_join(CFG)) != OK:
		return {}
	return {
		"stl_files": PackedStringArray(cfg.get_value("stl", "files", PackedStringArray())),
		"stl_include_paths": PackedStringArray(cfg.get_value("stl", "include_paths", PackedStringArray())),
		"fom_dirs": PackedStringArray(cfg.get_value("fom", "dirs", PackedStringArray())),
		"fom_mappings": PackedStringArray(cfg.get_value("fom", "mappings", PackedStringArray())),
		"codegen_settings": PackedStringArray(cfg.get_value("codegen", "settings", PackedStringArray())),
	}


## Extracts a bundle (res://...) to user://<target_name>/ and returns
## {stl_files, stl_include_paths, fom_dirs, fom_mappings, codegen_settings} as absolute paths, or {} if none.
## Give each bundle its own `target_name` when extracting several.
static func materialize(out_dir: String, target_name := DIR) -> Dictionary:
	var root := out_dir.path_join(DIR)
	var cfg := ConfigFile.new()
	if cfg.load(root.path_join(CFG)) != OK:
		return {}
	var target := "user://" + target_name
	var map_path := func(p: String) -> String:
		return ProjectSettings.globalize_path(target.path_join(p.substr(root.length() + 1)))
	# copy every file listed (and the content of the bundled directories)
	_extract_dir(root, target)
	var result := {}
	result["stl_files"] = _map_all(cfg.get_value("stl", "files", PackedStringArray()), map_path)
	result["stl_include_paths"] = _map_all(cfg.get_value("stl", "include_paths", PackedStringArray()), map_path)
	result["fom_dirs"] = _map_all(cfg.get_value("fom", "dirs", PackedStringArray()), map_path)
	result["fom_mappings"] = _map_all(cfg.get_value("fom", "mappings", PackedStringArray()), map_path)
	result["codegen_settings"] = _map_all(cfg.get_value("codegen", "settings", PackedStringArray()), map_path)
	return result


static func _map_all(paths: PackedStringArray, f: Callable) -> PackedStringArray:
	var out := PackedStringArray()
	for p in paths:
		out.append(f.call(p))
	return out


static func _abs(p: String) -> String:
	return ProjectSettings.globalize_path(p).replace("\\", "/").trim_suffix("/")


static func _copy_file(src: String, dst: String) -> String:
	DirAccess.make_dir_recursive_absolute(dst.get_base_dir())
	var data := FileAccess.get_file_as_bytes(src)
	if data.is_empty() and not FileAccess.file_exists(src):
		return "cannot read %s\n" % src
	var f := FileAccess.open(dst, FileAccess.WRITE)
	if f == null:
		return "cannot write %s\n" % dst
	f.store_buffer(data)
	return ""


static func _copy_dir(src: String, dst: String, exts: Array) -> String:
	var d := DirAccess.open(src)
	if d == null:
		return "cannot open %s\n" % src
	var err := ""
	for f in d.get_files():
		if f.get_extension().to_lower() in exts:
			err += _copy_file(src.path_join(f), dst.path_join(f))
	for sub in d.get_directories():
		if not sub.begins_with("."):
			err += _copy_dir(src.path_join(sub), dst.path_join(sub), exts)
	return err


static func _extract_dir(src: String, dst: String) -> void:
	DirAccess.make_dir_recursive_absolute(dst)
	for f in DirAccess.get_files_at(src):
		if f.ends_with(".import") or f.ends_with(".uid"):
			continue
		_copy_file(src.path_join(f), dst.path_join(f))
	for sub in DirAccess.get_directories_at(src):
		_extract_dir(src.path_join(sub), dst.path_join(sub))


static func _remove_dir(path: String) -> void:
	if not DirAccess.dir_exists_absolute(path):
		return
	for f in DirAccess.get_files_at(path):
		DirAccess.remove_absolute(path.path_join(f))
	for sub in DirAccess.get_directories_at(path):
		_remove_dir(path.path_join(sub))
	DirAccess.remove_absolute(path)
