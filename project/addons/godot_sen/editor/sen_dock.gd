@tool
## Bottom-panel dock that generates typed GDScript from HLA FOM or Sen STL files.
## Inputs are stored in Project Settings → sen/codegen/*.
extends EditorDock

const KEY_FOM_DIRS := "sen/codegen/fom_dirs"
const KEY_FOM_MAPPINGS := "sen/codegen/fom_mappings"
const KEY_STL_FILES := "sen/codegen/stl_files"
const KEY_STL_INCLUDES := "sen/codegen/stl_include_paths"
const KEY_OUTPUT := "sen/codegen/output_dir"

var _lists := {}  # settings key -> ItemList
var _tabs: TabContainer
var _output: LineEdit
var _generate_button: Button
var _log: RichTextLabel
var _dialog: EditorFileDialog
var _dialog_target := ""  # settings key the dialog result goes to


func _init() -> void:
	title = "Sen"
	default_slot = DOCK_SLOT_BOTTOM
	available_layouts = DOCK_LAYOUT_HORIZONTAL | DOCK_LAYOUT_FLOATING
	_build()


# ---------------------------------------------------------------------------------------------
# Public API (also used by the menu entry and tests)
# ---------------------------------------------------------------------------------------------

## Adds paths to one of the input lists (settings key), skipping duplicates.
func add_inputs(key: String, paths: PackedStringArray) -> void:
	var current: PackedStringArray = ProjectSettings.get_setting(key, PackedStringArray())
	for p in paths:
		var path := ProjectSettings.localize_path(p.replace("\\", "/"))
		if not current.has(path):
			current.append(path)
	_store(key, current)


func remove_selected(key: String) -> void:
	var list: ItemList = _lists[key]
	var current: PackedStringArray = ProjectSettings.get_setting(key, PackedStringArray())
	var selected := list.get_selected_items()
	selected.reverse()
	for i in selected:
		current.remove_at(i)
	_store(key, current)


func set_output_dir(dir: String) -> void:
	ProjectSettings.set_setting(KEY_OUTPUT, ProjectSettings.localize_path(dir))
	ProjectSettings.save()
	_output.text = ProjectSettings.get_setting(KEY_OUTPUT)


## Runs the generator for the active tab ("fom" or "stl"). Returns the generator report.
func generate(mode: String = "") -> Dictionary:
	if mode.is_empty():
		mode = "fom" if _tabs.current_tab == 0 else "stl"
	var out_dir := _output.text.strip_edges()
	if not out_dir.begins_with("res://"):
		_log_line("[color=red]The output folder must be inside the project (res://...).[/color]")
		return {"ok": false, "error": "output folder outside the project"}
	var report: Dictionary
	if mode == "fom":
		var dirs: PackedStringArray = ProjectSettings.get_setting(KEY_FOM_DIRS, PackedStringArray())
		if dirs.is_empty():
			_log_line("[color=orange]Add at least one FOM folder first.[/color]")
			return {"ok": false, "error": "no FOM folders"}
		_log_line("Generating from %d FOM folder(s)…" % dirs.size())
		report = SenCodegen.generate_from_fom(dirs, ProjectSettings.get_setting(KEY_FOM_MAPPINGS, PackedStringArray()), out_dir)
	else:
		var files: PackedStringArray = ProjectSettings.get_setting(KEY_STL_FILES, PackedStringArray())
		if files.is_empty():
			_log_line("[color=orange]Add at least one STL file first.[/color]")
			return {"ok": false, "error": "no STL files"}
		_log_line("Generating from %d STL file(s)…" % files.size())
		report = SenCodegen.generate_from_stl(files, ProjectSettings.get_setting(KEY_STL_INCLUDES, PackedStringArray()), out_dir)

	if not report.get("ok", false):
		_log_line("[color=red]Generation failed: %s[/color]" % report.get("error", "?"))
		return report
	for w in report.get("warnings", []):
		_log_line("[color=orange]%s[/color]" % w)
	_log_line("[color=green]Generated %d types in %d files into %s[/color]" % [report["types"], report["files"].size(), out_dir])
	# a copy of the inputs, for exported games that publish objects (types loaded at runtime)
	var inputs := {"settings_files": ProjectSettings.get_setting("sen/codegen/settings_files", PackedStringArray())}
	if mode == "fom":
		inputs["fom_dirs"] = ProjectSettings.get_setting(KEY_FOM_DIRS, PackedStringArray())
		inputs["fom_mappings"] = ProjectSettings.get_setting(KEY_FOM_MAPPINGS, PackedStringArray())
	else:
		inputs["stl_files"] = ProjectSettings.get_setting(KEY_STL_FILES, PackedStringArray())
		inputs["stl_include_paths"] = ProjectSettings.get_setting(KEY_STL_INCLUDES, PackedStringArray())
	var bundle_err := SenSources.bundle(out_dir, inputs)
	if bundle_err != "":
		_log_line("[color=orange]Could not copy the type sources: %s[/color]" % bundle_err)
	EditorInterface.get_resource_filesystem().scan()
	return report


# ---------------------------------------------------------------------------------------------
# UI
# ---------------------------------------------------------------------------------------------

func _build() -> void:
	var root := HBoxContainer.new()
	root.custom_minimum_size = Vector2(0, 220)
	add_child(root)

	# --- inputs
	_tabs = TabContainer.new()
	_tabs.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_tabs.size_flags_stretch_ratio = 2.0
	root.add_child(_tabs)

	var fom := HBoxContainer.new()
	fom.name = "HLA FOM"
	_tabs.add_child(fom)
	fom.add_child(_input_list("FOM folders (each folder is a package)", KEY_FOM_DIRS, "Add folder…", EditorFileDialog.FILE_MODE_OPEN_DIR, []))
	fom.add_child(_input_list("Mapping files (optional)", KEY_FOM_MAPPINGS, "Add files…", EditorFileDialog.FILE_MODE_OPEN_FILES, ["*.xml ; Sen mapping XML"]))

	var stl := HBoxContainer.new()
	stl.name = "STL"
	_tabs.add_child(stl)
	stl.add_child(_input_list("STL files", KEY_STL_FILES, "Add files…", EditorFileDialog.FILE_MODE_OPEN_FILES, ["*.stl ; Sen STL"]))
	stl.add_child(_input_list("Include folders (for imports)", KEY_STL_INCLUDES, "Add folder…", EditorFileDialog.FILE_MODE_OPEN_DIR, []))

	# --- output + generate + log
	var right := VBoxContainer.new()
	right.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	root.add_child(right)

	var out_label := Label.new()
	out_label.text = "Output folder"
	right.add_child(out_label)
	var out_row := HBoxContainer.new()
	right.add_child(out_row)
	_output = LineEdit.new()
	_output.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_output.text = ProjectSettings.get_setting(KEY_OUTPUT, "res://sen_types")
	_output.text_submitted.connect(set_output_dir)
	_output.focus_exited.connect(func(): set_output_dir(_output.text))
	out_row.add_child(_output)
	var browse := Button.new()
	browse.text = "Browse…"
	browse.pressed.connect(_open_dialog.bind(KEY_OUTPUT, EditorFileDialog.FILE_MODE_OPEN_DIR, [], EditorFileDialog.ACCESS_RESOURCES))
	out_row.add_child(browse)

	_generate_button = Button.new()
	_generate_button.text = "Generate GDScript"
	_generate_button.custom_minimum_size = Vector2(0, 36)
	_generate_button.pressed.connect(func(): generate())
	right.add_child(_generate_button)

	_log = RichTextLabel.new()
	_log.bbcode_enabled = true
	_log.scroll_following = true
	_log.selection_enabled = true
	_log.size_flags_vertical = Control.SIZE_EXPAND_FILL
	right.add_child(_log)

	_dialog = EditorFileDialog.new()
	_dialog.dir_selected.connect(_on_dialog_paths.bind(false))
	_dialog.files_selected.connect(_on_dialog_paths.bind(true))
	add_child(_dialog)


func _input_list(label_text: String, key: String, add_text: String, mode: int, filters: Array) -> Control:
	var box := VBoxContainer.new()
	box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	var label := Label.new()
	label.text = label_text
	box.add_child(label)

	var list := ItemList.new()
	list.select_mode = ItemList.SELECT_MULTI
	list.size_flags_vertical = Control.SIZE_EXPAND_FILL
	box.add_child(list)
	_lists[key] = list

	var buttons := HBoxContainer.new()
	box.add_child(buttons)
	var add := Button.new()
	add.text = add_text
	add.pressed.connect(_open_dialog.bind(key, mode, filters, EditorFileDialog.ACCESS_FILESYSTEM))
	buttons.add_child(add)
	var remove := Button.new()
	remove.text = "Remove"
	remove.pressed.connect(remove_selected.bind(key))
	buttons.add_child(remove)

	_refresh(key)
	return box


func _open_dialog(key: String, mode: int, filters: Array, access: int) -> void:
	_dialog_target = key
	_dialog.access = access
	_dialog.file_mode = mode
	_dialog.filters = PackedStringArray(filters)
	_dialog.title = "Select folder" if mode == EditorFileDialog.FILE_MODE_OPEN_DIR else "Select files"
	_dialog.popup_file_dialog()


func _on_dialog_paths(result: Variant, _multiple: bool) -> void:
	var paths := PackedStringArray(result) if result is PackedStringArray else PackedStringArray([result])
	if _dialog_target == KEY_OUTPUT:
		set_output_dir(paths[0])
	else:
		add_inputs(_dialog_target, paths)


func _store(key: String, values: PackedStringArray) -> void:
	ProjectSettings.set_setting(key, values)
	ProjectSettings.save()
	_refresh(key)


func _refresh(key: String) -> void:
	var list: ItemList = _lists[key]
	list.clear()
	for p in ProjectSettings.get_setting(key, PackedStringArray()):
		var idx := list.add_item(p)
		list.set_item_tooltip(idx, p)


func _log_line(text: String) -> void:
	_log.append_text(text + "\n")
