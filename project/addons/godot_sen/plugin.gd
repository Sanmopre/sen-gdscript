@tool
extends EditorPlugin

const AUTOLOAD_NAME := "Sen"
var SETTINGS := {
	"sen/config/kernel_yaml": [TYPE_STRING, PROPERTY_HINT_FILE, "*.yaml", ""],
	"sen/config/network_enabled": [TYPE_BOOL, PROPERTY_HINT_NONE, "", true],
	"sen/config/frequency_hz": [TYPE_FLOAT, PROPERTY_HINT_RANGE, "1,1000,1", 60.0],
	"sen/config/imports": [TYPE_PACKED_STRING_ARRAY, PROPERTY_HINT_NONE, "", PackedStringArray()],
	"sen/config/library_paths": [TYPE_PACKED_STRING_ARRAY, PROPERTY_HINT_NONE, "", PackedStringArray()],
	"sen/config/auto_start": [TYPE_BOOL, PROPERTY_HINT_NONE, "", true],
	"sen/codegen/fom_dirs": [TYPE_PACKED_STRING_ARRAY, PROPERTY_HINT_NONE, "", PackedStringArray()],
	"sen/codegen/fom_mappings": [TYPE_PACKED_STRING_ARRAY, PROPERTY_HINT_NONE, "", PackedStringArray()],
	"sen/codegen/stl_files": [TYPE_PACKED_STRING_ARRAY, PROPERTY_HINT_NONE, "", PackedStringArray()],
	"sen/codegen/stl_include_paths": [TYPE_PACKED_STRING_ARRAY, PROPERTY_HINT_NONE, "", PackedStringArray()],
	"sen/codegen/output_dir": [TYPE_STRING, PROPERTY_HINT_DIR, "", "res://sen_types"],
}

var _dock: Control
var _log: RichTextLabel


func _enter_tree() -> void:
	for key in SETTINGS:
		var spec: Array = SETTINGS[key]
		if not ProjectSettings.has_setting(key):
			ProjectSettings.set_setting(key, spec[3])
		ProjectSettings.set_initial_value(key, spec[3])
		ProjectSettings.add_property_info({"name": key, "type": spec[0], "hint": spec[1], "hint_string": spec[2]})
	if not ProjectSettings.has_setting("autoload/" + AUTOLOAD_NAME):
		add_autoload_singleton(AUTOLOAD_NAME, "res://addons/godot_sen/sen_autoload.gd")

	_dock = _build_dock()
	add_control_to_dock(DOCK_SLOT_RIGHT_UL, _dock)


func _exit_tree() -> void:
	if _dock:
		remove_control_from_docks(_dock)
		_dock.queue_free()


func _disable_plugin() -> void:
	remove_autoload_singleton(AUTOLOAD_NAME)


func _build_dock() -> Control:
	var root := VBoxContainer.new()
	root.name = "Sen"

	var title := Label.new()
	title.text = "Sen type generation"
	root.add_child(title)

	var help := Label.new()
	help.autowrap_mode = TextServer.AUTOWRAP_WORD
	help.text = "Configure inputs in Project Settings → sen/codegen (FOM directories + mapping XMLs, or STL files + include paths), then generate typed GDScript."
	root.add_child(help)

	var gen_fom := Button.new()
	gen_fom.text = "Generate from FOM"
	gen_fom.pressed.connect(_generate.bind(true))
	root.add_child(gen_fom)

	var gen_stl := Button.new()
	gen_stl.text = "Generate from STL"
	gen_stl.pressed.connect(_generate.bind(false))
	root.add_child(gen_stl)

	_log = RichTextLabel.new()
	_log.fit_content = true
	_log.scroll_following = true
	_log.custom_minimum_size = Vector2(0, 160)
	_log.size_flags_vertical = Control.SIZE_EXPAND_FILL
	root.add_child(_log)
	return root


func _generate(from_fom: bool) -> void:
	var out_dir: String = ProjectSettings.get_setting("sen/codegen/output_dir", "res://sen_types")
	var report: Dictionary
	if from_fom:
		var dirs: PackedStringArray = ProjectSettings.get_setting("sen/codegen/fom_dirs", PackedStringArray())
		if dirs.is_empty():
			_log.append_text("[color=orange]sen/codegen/fom_dirs is empty[/color]\n")
			return
		report = SenCodegen.generate_from_fom(dirs, ProjectSettings.get_setting("sen/codegen/fom_mappings", PackedStringArray()), out_dir)
	else:
		var files: PackedStringArray = ProjectSettings.get_setting("sen/codegen/stl_files", PackedStringArray())
		if files.is_empty():
			_log.append_text("[color=orange]sen/codegen/stl_files is empty[/color]\n")
			return
		report = SenCodegen.generate_from_stl(files, ProjectSettings.get_setting("sen/codegen/stl_include_paths", PackedStringArray()), out_dir)

	if not report.get("ok", false):
		_log.append_text("[color=red]generation failed: %s[/color]\n" % report.get("error", "?"))
		return
	for w in report.get("warnings", []):
		_log.append_text("[color=orange]%s[/color]\n" % w)
	_log.append_text("generated %d types in %d files into %s\n" % [report["types"], report["files"].size(), out_dir])
	EditorInterface.get_resource_filesystem().scan()
