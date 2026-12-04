## Autoload added by the Godot Sen plugin (as "Sen"). Configured from Project Settings → sen/*.
extends SenClient


func _init() -> void:
	config_path = ProjectSettings.get_setting("sen/config/kernel_yaml", "")
	network_enabled = ProjectSettings.get_setting("sen/config/network_enabled", true)
	frequency_hz = ProjectSettings.get_setting("sen/config/frequency_hz", 60.0)
	imports = ProjectSettings.get_setting("sen/config/imports", PackedStringArray())
	library_paths = ProjectSettings.get_setting("sen/config/library_paths", PackedStringArray())
	auto_start = ProjectSettings.get_setting("sen/config/auto_start", true)
	# Types for publishing objects from GDScript: the generator's inputs, parsed when the kernel starts. An exported
	# game (or a machine without the original files) uses the copy bundled by the generator (SenSources).
	if ProjectSettings.get_setting("sen/publish/runtime_types", true):
		var src := {
			"stl_files": ProjectSettings.get_setting("sen/codegen/stl_files", PackedStringArray()),
			"stl_include_paths": ProjectSettings.get_setting("sen/codegen/stl_include_paths", PackedStringArray()),
			"fom_dirs": ProjectSettings.get_setting("sen/codegen/fom_dirs", PackedStringArray()),
			"fom_mappings": ProjectSettings.get_setting("sen/codegen/fom_mappings", PackedStringArray()),
			"codegen_settings": ProjectSettings.get_setting("sen/codegen/settings_files", PackedStringArray()),
		}
		var missing := false
		for key in ["stl_files", "fom_dirs"]:
			for p in src[key]:
				missing = missing or not (FileAccess.file_exists(p) or DirAccess.dir_exists_absolute(p))
		if OS.has_feature("template") or missing:
			var bundled := SenSources.materialize(ProjectSettings.get_setting("sen/codegen/output_dir", "res://sen_types"))
			if not bundled.is_empty():
				src = bundled
		stl_files = src["stl_files"]
		stl_include_paths = src["stl_include_paths"]
		fom_dirs = src["fom_dirs"]
		fom_mappings = src["fom_mappings"]
		codegen_settings = src["codegen_settings"]
