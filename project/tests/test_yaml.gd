## Filling objects published from GDScript from YAML files (parsed by Sen), with the runtime-loaded pubtest types.
## Network off; the objects are consumed in this process through the local proxy.
## Prints "PASS"/"FAIL" lines; exits with the number of failures.
extends SceneTree

const PUB := "res://tests/publish/"
var client: SenClient
var failures := 0


## A hand-written base, as the generator writes them (get_sen_class only: the Probe has no overrides here).
class YamlProbe extends SenLocalObjectBase:
	func get_sen_class() -> String:
		return "pubtest.Probe"


func check(cond: bool, what: String) -> void:
	if cond:
		print("  PASS ", what)
	else:
		failures += 1
		printerr("  FAIL ", what)


func wait_until(cond: Callable, timeout_s: float) -> bool:
	var t := Time.get_ticks_msec()
	while not cond.call():
		if Time.get_ticks_msec() - t > timeout_s * 1000.0:
			return false
		await process_frame
	return true


func _initialize() -> void:
	run.call_deferred()


func start_client() -> bool:
	client = root.get_node_or_null("Sen") as SenClient
	if client == null:
		client = SenClient.new()
		client.auto_start = false
		root.add_child(client)
	client.stop()
	var running := [false]
	client.log.connect(func(_level, msg):
		if "bridge component running" in msg:
			running[0] = true)
	client.network_enabled = false
	client.stl_files = PackedStringArray([ProjectSettings.globalize_path(PUB + "pubtest.stl")])
	client.codegen_settings = PackedStringArray([PUB + "codegen_settings.json"])
	if client.start() != OK:
		return false
	return await wait_until(func(): return running[0], 10.0)


func run() -> void:
	print("== yaml test")
	if not await start_client():
		check(false, "kernel started")
		quit(1)
		return

	print("-- read_yaml")
	var raw = SenLocalObject.read_yaml(PUB + "probe.yaml")
	check(raw is Dictionary and raw.get("name") == "yamlProbe", "read_yaml gives the file as a Dictionary (%s)" % [raw])

	print("-- SenLocalObject.load_yaml")
	var probe := SenLocalObject.create("pubtest.Probe", "")
	check(probe.load_yaml(PUB + "probe.yaml") == OK, "load_yaml ok")
	check(probe.name == "yamlProbe", "name from the file (%s)" % probe.name)
	check(probe.get_yaml_bus() == "yaml.pub", "bus from the file (%s)" % probe.get_yaml_bus())
	check(probe.get_property("label") == "from yaml", "static label (%s)" % probe.get_property("label"))
	check(probe.get_property("mode") == 1, "enum by name: running = 1 (%s)" % probe.get_property("mode"))
	check(is_equal_approx(probe.get_property("limit"), 42.5), "f32 limit (%s)" % probe.get_property("limit"))
	var where = probe.get_property("where")
	check(where is Dictionary and is_equal_approx(where.x, 1.5) and is_equal_approx(where.y, -2.0),
			"struct where (%s)" % [where])
	check(probe.get_property("count") == 7, "u32 count (%s)" % probe.get_property("count"))
	check(probe.get_property("notes") == "hello", "string notes")
	var samples = probe.get_property("samples")
	check(samples is Array and samples.size() == 8 and samples[7] == 8, "array samples (%s)" % [samples])

	print("-- name given in code wins; objects list")
	var named := SenLocalObject.create("pubtest.Probe", "keepMe")
	check(named.load_yaml(PUB + "probe.yaml") == OK and named.name == "keepMe", "explicit name kept (%s)" % named.name)
	var second := SenLocalObject.create("pubtest.Probe", "second")
	check(second.load_yaml(PUB + "probes.yaml") == OK, "objects list: load 'second'")
	check(second.get_property("count") == 2 and second.get_property("mode") == 2, "objects list: the 'second' entry (count %s, mode %s)" % [second.get_property("count"), second.get_property("mode")])
	var anyp := SenLocalObject.create("pubtest.Probe", "")
	check(anyp.load_yaml(PUB + "probes.yaml") == OK and anyp.name == "first", "objects list, no name: first entry of the class (%s)" % anyp.name)
	var missing := SenLocalObject.create("pubtest.Probe", "third")
	check(missing.load_yaml(PUB + "probes.yaml") != OK, "objects list: unknown name fails")

	print("-- errors (expected error messages follow)")
	var bad := SenLocalObject.create("pubtest.Probe", "")
	bad.set_property("count", 3)
	check(bad.load_yaml(PUB + "probe_bad.yaml") != OK, "unknown enumerator fails")
	check(bad.get_property("count") == 3 and bad.name == "", "nothing changed after a failed load")
	check(bad.load_yaml(PUB + "probe_unknown.yaml") != OK, "unknown property fails")
	check(bad.load_yaml(PUB + "nope.yaml") != OK, "missing file fails")

	print("-- generated-style base: _init(name, yaml) and publish() on the file's bus")
	var typed := YamlProbe.new("", PUB + "probe.yaml")
	check(typed.get_object_name() == "yamlProbe", "base named from the file")
	check(typed.publish() == OK, "publish() with the bus from the file")
	var sub := client.open("SELECT * FROM yaml.pub")
	check(await wait_until(func(): return sub.find_by_name("yamlProbe") != null, 5.0), "published object discovered")
	var remote: SenObject = sub.find_by_name("yamlProbe")
	if remote != null:
		check(remote.get_property("label") == "from yaml", "remote label (%s)" % remote.get_property("label"))
		check(remote.get_property("mode") == 1, "remote mode (%s)" % remote.get_property("mode"))
		check(remote.get_property("count") == 7, "remote count (%s)" % remote.get_property("count"))
		check(is_equal_approx(remote.get_property("where").y, -2.0), "remote where (%s)" % [remote.get_property("where")])
		check(remote.get_property("samples")[3] == 4, "remote samples (%s)" % [remote.get_property("samples")])
	typed.unpublish()
	var nobus := YamlProbe.new("noBus")
	check(nobus.publish() != OK, "publish() without a bus anywhere fails")

	client.stop()
	print("== done, failures: ", failures)
	quit(failures)
