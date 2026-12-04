## Prints the hashes of the test-env types, obtained in one of three ways (one per run):
##   -- --mode=compiled   types from the compiled packages (imports: calculators, shapes)
##   -- --mode=runtime    types parsed at runtime from the STL files (no package imported)
##   -- --mode=remote     classes of the objects published by the compiled test-env producer
##   -- --mode=bundled    types parsed from the sources bundled by the generator (res://sen_types/examples)
## tools/test_type_hash.sh runs the three and compares them. Output lines: "HASH <name> <hash>".
extends SceneTree

const TYPES := [
	"calculators.Calculator", "calculators.Client",
	"shapes.Shape", "shapes.Vec2", "shapes.Geometry", "shapes.Color", "shapes.Circle", "shapes.Wall",
	"shapes.Centimeters",
]
const REMOTE_CLASSES := {"goodCalc": "calculators.Calculator", "blueCircle": "shapes.Shape"}


func _initialize() -> void:
	run.call_deferred()


func arg(name: String, fallback := "") -> String:
	for a in OS.get_cmdline_user_args():
		if a.begins_with("--%s=" % name):
			return a.get_slice("=", 1)
	return fallback


func wait_until(cond: Callable, timeout_s: float) -> bool:
	var t := Time.get_ticks_msec()
	while not cond.call():
		if Time.get_ticks_msec() - t > timeout_s * 1000.0:
			return false
		await process_frame
	return true


func run() -> void:
	var mode := arg("mode", "runtime")
	var pk := arg("packages")  # test-env/packages
	var client := root.get_node_or_null("Sen") as SenClient
	if client == null:
		client = SenClient.new()
		client.auto_start = false
		root.add_child(client)
	client.stop()  # the autoload may already run with the project settings
	var running := [false]
	client.log.connect(func(level, msg):
		print("   log[", level, "] ", msg)
		if "bridge component running" in msg:
			running[0] = true)
	client.network_enabled = mode == "remote" or mode == "fom-remote"
	var fom_classes := ["rpr.Aircraft", "rpr.Platform", "rpr.PhysicalEntity", "rpr.BaseEntity"]
	match mode:
		"compiled":
			client.library_paths = PackedStringArray([arg("bin")])
			client.imports = PackedStringArray(["calculators", "shapes"])
		"fom-runtime":
			var fom := arg("fom")  # folder with base/ rpr/ netn/ link16/ mapping/
			client.fom_dirs = PackedStringArray([fom + "/base", fom + "/rpr", fom + "/netn", fom + "/link16"])
			client.fom_mappings = PackedStringArray([fom + "/mapping/mapping.xml", fom + "/mapping/weather.xml"])
		"bundled":  # the copy of the STL bundled by the generator, extracted to user:// (what an export does)
			var src := SenSources.materialize("res://sen_types/examples")
			print("   bundled sources: ", src)
			client.stl_files = src.get("stl_files", PackedStringArray())
			client.stl_include_paths = src.get("stl_include_paths", PackedStringArray())
		"runtime", "both":
			client.stl_files = PackedStringArray([pk + "/calculators/stl/calculator.stl",
					pk + "/shapes/stl/shapes.stl", pk + "/shapes/stl/shape_listener.stl"])
			client.stl_include_paths = PackedStringArray([pk + "/shapes"])
			if mode == "both":
				client.library_paths = PackedStringArray([arg("bin")])
				client.imports = PackedStringArray(["calculators", "shapes"])
	print("   stl_files=", client.stl_files, " imports=", client.imports, " libs=", client.library_paths)
	if client.start() != OK:
		print("ERROR kernel did not start")
		quit(1)
		return
	if not await wait_until(func(): return running[0], 10.0):
		print("ERROR bridge component did not start")

	if mode == "fom-remote":
		var sub := client.open("SELECT * FROM ig.result")
		if not await wait_until(func(): return not sub.find_by_class("rpr.Aircraft").is_empty(), 30.0):
			print("ERROR no rpr.Aircraft on ig.result")
		var found := sub.find_by_class("rpr.Aircraft")
		if not found.is_empty():
			var o: SenObject = found[0]
			for c in fom_classes:
				print("HASH %s %d" % [c, o.get_class_hash(c)])
			print("SIGNATURE
", client.get_type_signature("rpr.Aircraft"))
	elif mode == "fom-runtime":
		for c in fom_classes:
			print("HASH %s %d" % [c, client.get_type_hash(c)])
		print("SIGNATURE
", client.get_type_signature("rpr.Aircraft"))
	elif mode == "remote":
		var sub := client.open("SELECT * FROM my.tutorial")
		if not await wait_until(func(): return sub.size() >= 4, 20.0):
			print("ERROR remote objects not discovered (%d)" % sub.size())
		for obj_name in REMOTE_CLASSES:
			var o: SenObject = sub.find_by_name(obj_name)
			if o != null:
				print("HASH %s %d" % [REMOTE_CLASSES[obj_name], o.get_class_hash(REMOTE_CLASSES[obj_name])])
				print("   lineage of %s: %s" % [obj_name, o.get_class_lineage()])
		print("SIGNATURE
", client.get_type_signature("shapes.Shape"))
	else:
		for t in TYPES:
			print("HASH %s %d" % [t, client.get_type_hash(t)])
		print("SIGNATURE
", client.get_type_signature("shapes.Shape"))
	client.stop()
	quit(0)
