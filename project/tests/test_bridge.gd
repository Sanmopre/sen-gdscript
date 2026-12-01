## Integration test against the test-env producer (shapes + calculators). Run with: tools/test_live.sh
extends SceneTree

var client: SenClient
var failures := 0


func check(cond: bool, what: String) -> void:
	if cond:
		print("  PASS ", what)
	else:
		failures += 1
		printerr("  FAIL ", what)


func wait_frames(n: int) -> void:
	for i in n:
		await process_frame


func wait_until(cond: Callable, timeout_s: float) -> bool:
	var t := Time.get_ticks_msec()
	while not cond.call():
		if Time.get_ticks_msec() - t > timeout_s * 1000.0:
			return false
		await process_frame
	return true


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	print("== godot_sen integration test")
	client = root.get_node_or_null("Sen") as SenClient  # the plugin's autoload, if enabled
	if client == null:
		client = SenClient.new()
		client.auto_start = false
		root.add_child(client)
	client.log.connect(func(level, msg): print("   log[", level, "] ", msg))
	check(client.start() == OK, "kernel started")

	# --- in-process: the kernel publishes its own objects on local.kernel
	var kernel_sub := client.open("SELECT * FROM local.kernel")
	check(await wait_until(func(): return kernel_sub.size() > 0, 5.0), "kernel objects discovered (local.kernel)")
	for o in kernel_sub.get_objects():
		print("   kernel object: ", o, " props=", (o as SenObject).get_property_names())

	# --- cross-process: shapes and calculators from the producer
	var sub := client.open("SELECT * FROM my.tutorial")
	var added := []
	sub.object_added.connect(func(o): added.append(o))
	check(await wait_until(func(): return sub.size() >= 4, 15.0), "4 remote objects discovered (got %d)" % sub.size())
	for o in sub.get_objects():
		print("   remote object: ", o)

	var calc: SenObject = sub.find_by_name("goodCalc")
	check(calc != null, "found goodCalc")
	if calc:
		print("   goodCalc describe: ", JSON.stringify(calc.describe()).left(400))
		check(calc.get_property("model") == "superCalc", "static property model == superCalc (%s)" % calc.get_property("model"))
		var call := calc.call_method("add", [3, 4])
		var r = await call.completed
		check(call.ok and is_equal_approx(call.result, 7.0), "add(3,4) == 7 (%s)" % [r])
		await wait_frames(10)
		check(is_equal_approx(calc.get_property("current"), 7.0), "property current updated to 7 (%s)" % calc.get_property("current"))
		check(is_equal_approx(calc.current, 7.0), "dynamic property access calc.current")
		var bad := calc.call_method("add", ["x", 4])
		await bad.completed
		check(not bad.ok, "bad argument type rejected: " + bad.error)

	var div_events := []
	var bad_calc: SenObject = sub.find_by_name("badCalc")
	if bad_calc:
		bad_calc.event_received.connect(func(n, a): div_events.append(n))
		var d := calc.call_method("divide", [1, 0])
		await d.completed
		print("   divide(1,0) ok=", d.ok, " error=", d.error)
		calc.event_received.connect(func(n, a): div_events.append(n))
		var d2 := calc.call_method("divide", [1, 0])
		await d2.completed
		await wait_frames(10)
		check(div_events.has(&"divisionByZero"), "event divisionByZero received (%s)" % [div_events])

	var circle: SenObject = sub.find_by_name("blueCircle")
	check(circle != null, "found blueCircle")
	if circle:
		print("   blueCircle properties: ", circle.get_properties())
		var geo: Dictionary = circle.get_property("geometry")
		check(geo.get("type", "") == "shapes.Circle", "variant geometry type is shapes.Circle (%s)" % geo)
		check(circle.get_property("position") is Dictionary, "struct property position is a Dictionary")
		var moved := [0]
		circle.property_changed.connect(func(n, v): if n == &"position": moved[0] += 1)
		var walls := []
		circle.event_received.connect(func(n, a): if n == &"collidedWithWall": walls.append(a))
		await wait_until(func(): return moved[0] > 3, 5.0)
		check(moved[0] > 3, "position changes streamed (%d updates)" % moved[0])
		# writable property: color is an enum (red=0, green=1, blue=2)
		var set_call := circle.set_property("color", 1)
		await set_call.completed
		check(set_call.ok, "set_property color=green ok (%s)" % set_call.error)
		await wait_until(func(): return circle.get_property("color") == 1, 3.0)
		check(circle.get_property("color") == 1, "color now green (1) (%s)" % circle.get_property("color"))
		var frozen_call := circle.set_property("frozen", true)
		await frozen_call.completed
		check(frozen_call.ok, "set frozen=true")
		await wait_until(func(): return circle.get_property("frozen") == true, 3.0)
		check(circle.get_property("frozen") == true, "frozen now true")
		var ro := circle.set_property("position", {"x": 1.0, "y": 2.0})
		await ro.completed
		check(not ro.ok, "non-writable property rejected: " + ro.error)
		print("   walls hit so far: ", walls)

	# --- typed generated proxies (if res://sen_types/examples was generated)
	if ResourceLoader.exists("res://sen_types/examples/sen_type_registry.gd") and circle and calc:
		var registry = load("res://sen_types/examples/sen_type_registry.gd")
		var shape = registry.wrap(circle)
		print("   typed proxy: ", shape)
		check(shape.get_sen_class() == "shapes.Shape" or shape.get_sen_class() == "shapes.ShapeImpl", "proxy class " + shape.get_sen_class())
		var pos = shape.position
		check(pos != null and pos.get("SEN_TYPE") == "shapes.Vec2", "typed struct position: %s" % [pos])
		var typed_calc = registry.wrap(calc)
		var c2: SenCall = typed_calc.add(10.0, 5.0)
		await c2.completed
		check(c2.ok and is_equal_approx(c2.result, 15.0), "typed proxy add(10,5) == 15 (%s)" % c2.result)
		var got_pos := []
		shape.position_changed.connect(func(v): got_pos.append(v))
		var f2: SenCall = shape.set_frozen(false)
		await f2.completed
		await wait_until(func(): return got_pos.size() > 0, 5.0)
		check(got_pos.size() > 0 and got_pos[0].get("SEN_TYPE") == "shapes.Vec2", "typed position_changed signal (%d)" % got_pos.size())

	# --- shutdown
	sub.close()
	client.stop()
	check(not client.is_running(), "kernel stopped")
	print("== done, failures: ", failures)
	quit(1 if failures > 0 else 0)
