@tool
extends EditorPlugin
## Editor entry point: registers the generator settings and the Project > Tools > Sen menu.

const Generator := preload("editor/generator.gd")

const MENU_NAME := "Sen"
const MENU_GENERATE := 0
const MENU_SETTINGS := 1

var _menu: PopupMenu
var _dialog: AcceptDialog


func _enter_tree() -> void:
	Generator.register_settings()

	_menu = PopupMenu.new()
	_menu.add_item("Generate bindings", MENU_GENERATE)
	_menu.add_item("Generator settings...", MENU_SETTINGS)
	_menu.id_pressed.connect(_on_menu_id_pressed)
	add_tool_submenu_item(MENU_NAME, _menu)

	_dialog = AcceptDialog.new()
	_dialog.title = "Sen"
	EditorInterface.get_base_control().add_child(_dialog)


func _exit_tree() -> void:
	remove_tool_menu_item(MENU_NAME)
	if is_instance_valid(_menu):
		_menu.queue_free()
	if is_instance_valid(_dialog):
		_dialog.queue_free()


func _on_menu_id_pressed(id: int) -> void:
	match id:
		MENU_GENERATE:
			_generate()
		MENU_SETTINGS:
			_report("Generator settings are under Project > Project Settings > General > Sen > Generator.\n\n"
				+ "Pick the input kind, then the STL files (and their import directories) or the FOM "
				+ "directories and mapping files. Output goes to %s." % Generator.output_dir())


func _generate() -> void:
	var result := Generator.generate()
	print(result.log)
	if result.ok:
		_rescan()
		_report("Generated %d scripts into %s." % [result.files.size(), Generator.output_dir()]
			+ ("\nRemoved %d stale scripts." % result.removed if result.removed > 0 else ""))
	else:
		push_error("Sen: " + result.log)
		_report("Generation failed:\n\n" + result.log)


## Picks up new and changed scripts so their class names autocomplete straight away. A scan
## requested while another is running is dropped, so wait that one out first.
func _rescan() -> void:
	var filesystem := EditorInterface.get_resource_filesystem()
	while filesystem.is_scanning():
		await get_tree().process_frame
	filesystem.scan()


func _report(text: String) -> void:
	_dialog.dialog_text = text
	_dialog.popup_centered()
