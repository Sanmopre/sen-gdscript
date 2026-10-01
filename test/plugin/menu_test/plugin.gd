@tool
extends EditorPlugin
# Test only: presses Sen > Generate bindings inside a running editor, then checks the editor
# registered the generated class names. Presses it during the startup scan on purpose: a rescan
# requested mid-scan is dropped unless the plugin waits for it.


func _ready() -> void:
	await get_tree().process_frame
	var sen: EditorPlugin = null
	for node in get_tree().root.find_children("*", "EditorPlugin", true, false):
		if node.get_script() and node.get_script().resource_path == "res://addons/sen/plugin.gd":
			sen = node
	if sen == null:
		_finish(false, "sen plugin not loaded")
		return

	sen._menu.id_pressed.emit(sen.MENU_GENERATE)

	for i in 200:  # up to ~10 s
		await get_tree().create_timer(0.05).timeout
		var classes := ProjectSettings.get_global_class_list().map(func(c): return c["class"])
		if classes.has(&"TestGdSensor") and classes.has(&"SenGeneratedRegistry"):
			_finish(true, sen._dialog.dialog_text)
			return
	_finish(false, "classes not registered; dialog: " + sen._dialog.dialog_text)


func _finish(ok: bool, message: String) -> void:
	print("MENU_TEST: %s %s" % ["OK" if ok else "FAIL", message.replace("\n", " ")])
	get_tree().quit(0 if ok else 1)
