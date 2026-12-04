## Publishing objects implemented in GDScript (types loaded at runtime from tests/publish/pubtest.stl).
##   -- --mode=local      publish and consume in this process (local proxy), network off   [default]
##   -- --mode=producer   publish pubtest.Probe "gdProbe" and calculators.Calculator "gdCalc" on my.pub, then
##                        serve until --seconds=N elapse (for test_publish_live.sh)
##   -- --mode=consumer   another process: finds the objects on my.pub and exercises them over the network
## Prints "PASS"/"FAIL" lines; exits with the number of failures.
extends SceneTree

const PUB := "res://tests/publish/"
var client: SenClient
var failures := 0


func check(cond: bool, what: String) -> void:
	if cond:
		print("  PASS ", what)
	else:
		failures += 1
		printerr("  FAIL ", what)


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


func _initialize() -> void:
	run.call_deferred()


func start_client(network: bool) -> bool:
	client = root.get_node_or_null("Sen") as SenClient
	if client == null:
		client = SenClient.new()
		client.auto_start = false
		root.add_child(client)
	client.stop()  # the autoload may already run with the project settings
	var running := [false]
	client.log.connect(func(level, msg):
		if level > 0 or "loaded" in msg:
			print("   log[", level, "] ", msg)
		if "bridge component running" in msg:
			running[0] = true)
	client.network_enabled = network
	var pk := arg("packages")  # test-env/packages, for calculators.Calculator
	var stl := PackedStringArray([ProjectSettings.globalize_path(PUB + "pubtest.stl")])
	if arg("bin") != "":  # use the compiled calculators package instead of its STL
		client.library_paths = PackedStringArray([arg("bin")])
		client.imports = PackedStringArray(["calculators"])
	elif pk != "":
		stl.append(pk + "/calculators/stl/calculator.stl")
	client.stl_files = stl
	client.codegen_settings = PackedStringArray([PUB + "codegen_settings.json"])
	if client.start() != OK:
		return false
	return await wait_until(func(): return running[0], 10.0)


## Creates the Probe with its handlers.
func make_probe(obj_name: String) -> SenLocalObject:
	var probe := SenLocalObject.create("pubtest.Probe", obj_name)
	probe.set_property("mode", 1)  # running
	probe.where = {"x": 1.5, "y": -2.0}  # dot access goes through set_property
	probe.set_property("count", 7)
	probe.implement("add", func(req: SenMethodRequest): return req.args[0] + req.args[1])
	probe.implement("describePoint", func(req: SenMethodRequest):
		req.reply("(%s, %s)" % [req.args[0].x, req.args[0].y]))
	probe.implement("slowDouble", func(req: SenMethodRequest):
		await create_timer(0.5).timeout
		req.reply(req.args[0] * 2))
	probe.implement("explode", func(req: SenMethodRequest): req.fail("kaboom"))
	probe.implement("reset", func(_req): probe.set_property("count", 0))
	probe.set_validator("limit", func(v): return true if v <= 100.0 else "limit must be <= 100")
	return probe


func make_calc(obj_name: String) -> SenLocalObject:
	var calc := SenLocalObject.create("calculators.Calculator", obj_name)
	calc.implement("add", func(req):
		var r: float = req.args[0] + req.args[1]
		calc.set_property("current", r)
		return r)
	calc.implement("divide", func(req):
		if req.args[1] == 0.0:
			calc.emit_event("divisionByZero")
			req.fail("division by zero")
			return
		return req.args[0] / req.args[1])
	return calc


func run() -> void:
	var mode := arg("mode", "local")
	print("== publish test (", mode, ")")
	if not await start_client(mode != "local"):
		check(false, "kernel started")
		quit(1)
		return
	match mode:
		"local":
			await test_probe("local.pub", true)
		"producer":
			await produce()
		"consumer":
			await consume()
		"load-producer":
			await load_produce()
		"load-consumer":
			await load_consume()
	client.stop()
	print("== done, failures: ", failures)
	quit(failures)


func produce() -> void:
	var probe := make_probe("gdProbe")
	check(client.publish("my.pub", probe, {"label": "from godot"}) == OK, "publish gdProbe")
	var calc := make_calc("gdCalc")
	check(client.publish("my.pub", calc, {"model": "godotCalc"}) == OK, "publish gdCalc")
	check(await wait_until(func(): return probe.is_published() and calc.is_published(), 5.0), "both published")
	var ticks := 0
	probe.property_set_remotely.connect(func(p, v): print("   remote set ", p, " = ", v))
	var end := Time.get_ticks_msec() + int(arg("seconds", "40")) * 1000
	while Time.get_ticks_msec() < end:
		await create_timer(0.25).timeout
		ticks += 1
		probe.set_property("samples", [ticks, ticks + 1, 0, 0, 0, 0, 0, 0])
	probe.unpublish()
	calc.unpublish()


func consume() -> void:
	var sub := client.open("SELECT * FROM my.pub")
	check(await wait_until(func(): return sub.find_by_name("gdProbe") != null and sub.find_by_name("gdCalc") != null,
			20.0), "remote gdProbe and gdCalc discovered")
	var calc: SenObject = sub.find_by_name("gdCalc")
	if calc:
		print("   gdCalc class hash remote ", calc.get_class_hash(), " local ", client.get_type_hash("calculators.Calculator"),
				" imports=", client.imports)
		check(calc.get_class_hash() == client.get_type_hash("calculators.Calculator"),
				"gdCalc has the same class hash as the local calculators.Calculator")
		var typed := client.open("SELECT calculators.Calculator FROM my.pub")
		check(await wait_until(func(): return typed.find_by_name("gdCalc") != null, 5.0),
				"SELECT calculators.Calculator finds gdCalc")
		check(calc.get_property("model") == "godotCalc", "gdCalc model (static) = godotCalc")
		var r: Array = await calc.call_method("add", [2.5, 4.0]).completed
		check(r[0] and is_equal_approx(r[1], 6.5), "remote gdCalc.add(2.5, 4) = 6.5 (%s)" % [r])
		check(await wait_until(func(): return is_equal_approx(calc.get_property("current"), 6.5), 3.0),
				"gdCalc.current follows (6.5)")
		var dz := [0]
		calc.event_received.connect(func(n, _a): if n == "divisionByZero": dz[0] += 1)
		r = await calc.call_method("divide", [1.0, 0.0]).completed
		check(not r[0] and "division by zero" in r[2], "remote gdCalc.divide(1, 0) fails (%s)" % [r])
		check(await wait_until(func(): return dz[0] == 1, 3.0), "divisionByZero event received remotely")
	var probe: SenObject = sub.find_by_name("gdProbe")
	if probe:
		print("   remote class hash ", probe.get_class_hash(), " local ", client.get_type_hash("pubtest.Probe"))
		check(probe.get_class_hash() == client.get_type_hash("pubtest.Probe"), "same class hash on both sides")
		await exercise(probe, null)
		var s0: int = probe.get_property("samples")[0]
		check(await wait_until(func(): return probe.get_property("samples")[0] > s0, 3.0),
				"samples updates arrive (%d -> %d)" % [s0, probe.get_property("samples")[0]])


## Publishes a probe on `bus` and consumes it from this process.
func test_probe(bus: String, _local: bool) -> void:
	var probe := make_probe("gdProbe")
	var failed := [""]
	var probe2 := SenLocalObject.create("pubtest.Probe", "noLabel")
	probe2.publish_failed.connect(func(e): failed[0] = e)
	check(client.publish(bus, probe2) == OK, "publish without label is posted")
	check(await wait_until(func(): return failed[0] != "", 3.0) and not probe2.is_published(),
			"publish without the static 'label' fails (%s)" % failed[0])
	check(client.publish(bus, probe, {"label": "from godot"}) == OK, "publish posted")
	check(await wait_until(func(): return probe.is_published(), 3.0), "published (id %d)" % probe.id)

	var sub := client.open("SELECT * FROM %s" % bus)
	check(await wait_until(func(): return sub.find_by_name("gdProbe") != null, 5.0), "own object discovered")
	var remote: SenObject = sub.find_by_name("gdProbe")
	if remote == null:
		return
	await exercise(remote, probe)

	# events
	var evs := []
	remote.event_received.connect(func(n, a): evs.append([n, a]))
	probe.emit_event("pinged", [3, {"x": 9.0, "y": 8.0}])
	probe.emit_event("nowEvent", ["immediate"], true)
	check(await wait_until(func(): return evs.size() >= 2, 3.0), "2 events received (%s)" % [evs])
	var names := evs.map(func(e): return e[0])
	check("pinged" in names and "nowEvent" in names, "pinged and nowEvent received")
	for e in evs:
		if e[0] == "pinged":
			check(e[1][0] == 3 and is_equal_approx(e[1][1].x, 9.0), "pinged args (%s)" % [e[1]])

	# unpublish
	var removed := [false]
	remote.removed.connect(func(): removed[0] = true)
	probe.unpublish()
	check(not probe.is_published(), "unpublished locally")
	check(await wait_until(func(): return removed[0], 3.0), "consumer sees the object removed")


## Checks done identically in-process (`local` = the SenLocalObject) and across processes (`local` = null).
func exercise(remote: SenObject, local: SenLocalObject) -> void:
	check(remote.get_property("label") == "from godot", "label (static) = %s" % remote.get_property("label"))
	check(remote.get_property("mode") == 1 or str(remote.get_property("mode")) == "running",
			"mode = %s" % remote.get_property("mode"))
	var w = remote.get_property("where")
	check(w is Dictionary and is_equal_approx(w.x, 1.5) and is_equal_approx(w.y, -2.0) or
			(w is Object and is_equal_approx(w.x, 1.5)), "where = %s" % [w])
	check(remote.get_property("samples").size() == 8, "fixed sequence default (8 elements)")

	# property changes
	if local:
		local.set_property("count", 42)
		local.set_property("notes", "hello")
		check(await wait_until(func(): return remote.get_property("count") == 42, 3.0), "count change arrives (42)")
		check(remote.get_property("notes") == "hello", "notes (confirmed) arrives in the same commit")

	# methods
	var r: Array = await remote.call_method("add", [2.0, 3.0]).completed
	check(r[0] and is_equal_approx(r[1], 5.0), "add(2, 3) = 5 (%s)" % [r])
	r = await remote.call_method("describePoint", [{"x": 1.0, "y": 2.0}]).completed
	check(r[0] and r[1] == "(1.0, 2.0)" or r[1] == "(1, 2)", "describePoint = %s" % [r])
	var t0 := Time.get_ticks_msec()
	r = await remote.call_method("slowDouble", [21]).completed
	check(r[0] and r[1] == 42 and Time.get_ticks_msec() - t0 >= 400, "slowDouble(21) = 42 after %d ms (%s)" %
			[Time.get_ticks_msec() - t0, r])
	r = await remote.call_method("explode", []).completed
	check(not r[0] and "kaboom" in r[2], "explode fails with its message (%s)" % [r])
	r = await remote.call_method("notImplemented", []).completed
	check(not r[0] and "not implemented" in r[2], "unimplemented method fails (%s)" % [r])

	# writable properties
	var sets := []
	if local:
		local.property_set_remotely.connect(func(p, v): sets.append([p, v]))
	r = await remote.set_property("mode", 2).completed
	check(r[0], "set mode = failed accepted (%s)" % [r])
	check(await wait_until(func(): return remote.get_property("mode") == 2 or str(remote.get_property("mode")) == "failed",
			3.0), "mode change visible (%s)" % remote.get_property("mode"))
	r = await remote.set_property("limit", 50.0).completed
	check(r[0], "checked limit = 50 accepted (%s)" % [r])
	r = await remote.set_property("limit", 500.0).completed
	check(not r[0] and "<= 100" in r[2], "checked limit = 500 rejected (%s)" % [r])
	check(await wait_until(func(): return is_equal_approx(remote.get_property("limit"), 50.0), 3.0),
			"limit stays 50 (%s)" % remote.get_property("limit"))
	if local:
		check(sets.size() == 2 and sets[0][0] == "mode" and sets[1][0] == "limit",
				"property_set_remotely for mode and limit (%s)" % [sets])
		check(is_equal_approx(local.get_property("limit"), 50.0), "local object sees limit = 50")

	# a method that changes properties
	r = await remote.call_method("reset", []).completed
	check(r[0], "reset() ok")
	check(await wait_until(func(): return remote.get_property("count") == 0, 3.0), "reset() sets count to 0")


## Load: N probes, 3 properties changed per frame each ("where" carries the send time, ms since epoch).
func load_produce() -> void:
	var n := int(arg("count", "200"))
	var probes: Array[SenLocalObject] = []
	for i in n:
		var p := SenLocalObject.create("pubtest.Probe", "load%03d" % i)
		client.publish("my.load", p, {"label": "load"})
		probes.append(p)
	check(await wait_until(func(): return probes.all(func(p): return p.is_published()), 10.0), "%d probes published" % n)
	var end := Time.get_ticks_msec() + int(arg("seconds", "25")) * 1000
	var frame := 0
	var work_us := 0
	var frames_in_window := 0
	var t_window := Time.get_ticks_msec()
	while Time.get_ticks_msec() < end:
		await process_frame
		var t0 := Time.get_ticks_usec()
		frame += 1
		var now_ms := Time.get_unix_time_from_system() * 1000.0
		for p in probes:
			p.set_property("count", frame)
			p.set_property("where", {"x": now_ms, "y": float(frame)})
			p.set_property("mode", frame % 3)
		work_us += Time.get_ticks_usec() - t0
		frames_in_window += 1
		if Time.get_ticks_msec() - t_window >= 5000:
			print("   producer: %.1f fps, GDScript set_property cost %.2f ms/frame for %d objects x 3 props" %
					[frames_in_window * 1000.0 / (Time.get_ticks_msec() - t_window), work_us / 1000.0 / frames_in_window, n])
			work_us = 0
			frames_in_window = 0
			t_window = Time.get_ticks_msec()
	for p in probes:
		p.unpublish()


func load_consume() -> void:
	var n := int(arg("count", "200"))
	var sub := client.open("SELECT * FROM my.load")
	check(await wait_until(func(): return sub.size() >= n, 30.0), "%d probes discovered (%d)" % [n, sub.size()])
	var changes := [0]
	client.object_added.connect(func(_o): pass)
	for o in sub.get_objects():
		(o as SenObject).property_changed.connect(func(_n, _v): changes[0] += 1)
	var lat := []
	var t_end := Time.get_ticks_msec() + int(arg("seconds", "12")) * 1000
	var t_start := Time.get_ticks_msec()
	while Time.get_ticks_msec() < t_end:
		await create_timer(0.1).timeout
		var now_ms := Time.get_unix_time_from_system() * 1000.0
		for o in sub.get_objects().slice(0, 20):
			var w = (o as SenObject).get_property("where")
			if w is Dictionary and w.x > 0.0:
				lat.append(now_ms - w.x)
	var secs := (Time.get_ticks_msec() - t_start) / 1000.0
	lat.sort()
	if lat.is_empty():
		check(false, "latency samples")
		return
	print("   consumer: %d property changes/s received; age of the value read: median %.1f ms, p95 %.1f ms, max %.1f ms" %
			[changes[0] / secs, lat[lat.size() / 2], lat[int(lat.size() * 0.95)], lat[-1]])
	check(lat[lat.size() / 2] < 100.0, "median age below 100 ms")
