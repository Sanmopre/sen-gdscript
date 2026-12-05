@tool
extends EditorPlugin

const AUTOLOAD_NAME := "Sen"
const MENU_ITEM := "Sen: Generate GDScript types…"
const SenDock := preload("res://addons/godot_sen/editor/sen_dock.gd")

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
	"sen/codegen/settings_files": [TYPE_PACKED_STRING_ARRAY, PROPERTY_HINT_NONE, "", PackedStringArray()],
	"sen/publish/runtime_types": [TYPE_BOOL, PROPERTY_HINT_NONE, "", true],
	"sen/publish/extra_type_dirs": [TYPE_PACKED_STRING_ARRAY, PROPERTY_HINT_NONE, "", PackedStringArray()],
}

var _dock: EditorDock


func _enter_tree() -> void:
	for key in SETTINGS:
		var spec: Array = SETTINGS[key]
		if not ProjectSettings.has_setting(key):
			ProjectSettings.set_setting(key, spec[3])
		ProjectSettings.set_initial_value(key, spec[3])
		ProjectSettings.add_property_info({"name": key, "type": spec[0], "hint": spec[1], "hint_string": spec[2]})
		ProjectSettings.set_as_basic(key, true)  # visible without "Advanced Settings"
	if not ProjectSettings.has_setting("autoload/" + AUTOLOAD_NAME):
		add_autoload_singleton(AUTOLOAD_NAME, "res://addons/godot_sen/sen_autoload.gd")

	# Bottom panel tab "Sen" (next to Output / Debugger), also reachable from Project → Tools.
	_dock = SenDock.new()
	add_dock(_dock)
	add_tool_menu_item(MENU_ITEM, func(): _dock.make_visible())


func _exit_tree() -> void:
	remove_tool_menu_item(MENU_ITEM)
	if _dock:
		remove_dock(_dock)
		_dock.queue_free()
		_dock = null


func _disable_plugin() -> void:
	remove_autoload_singleton(AUTOLOAD_NAME)
