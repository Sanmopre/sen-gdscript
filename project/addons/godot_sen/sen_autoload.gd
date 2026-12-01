## Autoload added by the Godot Sen plugin (as "Sen"). Configured from Project Settings → sen/*.
extends SenClient


func _init() -> void:
	config_path = ProjectSettings.get_setting("sen/config/kernel_yaml", "")
	network_enabled = ProjectSettings.get_setting("sen/config/network_enabled", true)
	frequency_hz = ProjectSettings.get_setting("sen/config/frequency_hz", 60.0)
	imports = ProjectSettings.get_setting("sen/config/imports", PackedStringArray())
	library_paths = ProjectSettings.get_setting("sen/config/library_paths", PackedStringArray())
	auto_start = ProjectSettings.get_setting("sen/config/auto_start", true)
