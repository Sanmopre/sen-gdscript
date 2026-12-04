## Implementing Sen classes in GDScript with the generated `<Class>Base` classes, consumed in the same process with
## the generated proxies. Types are loaded at runtime: calculators (STL) and the RPR FOM.
##   -- --packages=<test-env/packages> --fom=<FOM dir with base/ rpr/ netn/ link16/ mapping/>
## Needs tools/gen_examples.sh and tools/gen_fom.sh run (the generated scripts in res://sen_types).
extends SceneTree

const EXAMPLES := "res://sen_types/examples/sen_type_registry.gd"
const FOM := "res://sen_types/fom/sen_type_registry.gd"

var client: SenClient
var failures := 0


## A calculator implemented in GDScript.
class GdCalc extends SenCalculator.CalculatorBase:
	func _add(a: float, b: float) -> float:
		current = a + b
		return a + b

	func _divide(a: float, b: float):
		if b == 0.0:
			emit_divisionByZero()
			return fail("division by zero")
		current = a / b
		return a / b

	func _divideByCurrent(a: float):  # answers later
		await Engine.get_main_loop().create_timer(0.3).timeout
		return a / current
	# addWithCurrent is left unimplemented on purpose


## An RPR aircraft published by GDScript (what an IG would do for its own entities).
class GdAircraft extends SenRprPhysicalV20.AircraftBase:
	pass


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


func run() -> void:
	print("== typed publish test")
	client = root.get_node_or_null("Sen") as SenClient
	client.stop()
	var running := [false]
	client.log.connect(func(level, msg):
		if level > 0 or "loaded" in msg:
			print("   log[", level, "] ", msg)
		if "bridge component running" in msg:
			running[0] = true)
	client.network_enabled = false
	var pk := arg("packages")
	var fom := arg("fom")
	client.stl_files = PackedStringArray([pk + "/calculators/stl/calculator.stl"])
	client.fom_dirs = PackedStringArray([fom + "/base", fom + "/rpr", fom + "/netn", fom + "/link16"])
	client.fom_mappings = PackedStringArray([fom + "/mapping/mapping.xml", fom + "/mapping/weather.xml"])
	check(client.start() == OK and await wait_until(func(): return running[0], 15.0), "kernel started")
	await test_calculator()
	await test_aircraft()
	client.stop()
	print("== done, failures: ", failures)
	quit(failures)


func test_calculator() -> void:
	var registry = load(EXAMPLES)
	check(registry.base_class("calculators.Calculator") == SenCalculator.CalculatorBase,
			"registry.base_class(calculators.Calculator) is CalculatorBase")
	var calc := GdCalc.new("typedCalc")
	check(calc.publish("local.calc", {"model": "typed"}) == OK, "GdCalc.publish()")
	check(await wait_until(func(): return calc.is_published(), 3.0), "GdCalc published")

	var sub := client.open("SELECT calculators.Calculator FROM local.calc")
	check(await wait_until(func(): return sub.find_by_name("typedCalc") != null, 5.0), "typedCalc discovered")
	var obj: SenObject = sub.find_by_name("typedCalc")
	if obj == null:
		return
	var proxy = registry.wrap(obj)
	check(proxy is SenCalculator.Calculator, "wrapped by the generated proxy")
	check(proxy.model == "typed", "model = typed")

	var r: Array = await proxy.add(2.0, 3.0).completed
	check(r[0] and is_equal_approx(r[1], 5.0), "add(2, 3) = 5 (%s)" % [r])
	check(await wait_until(func(): return is_equal_approx(proxy.current, 5.0), 3.0), "current = 5 after add")
	check(is_equal_approx(calc.current, 5.0), "the implementation reads its own current (5)")

	var dz := [0]
	proxy.divisionByZero.connect(func(): dz[0] += 1)
	r = await proxy.divide(1.0, 0.0).completed
	check(not r[0] and r[2] == "division by zero", "divide(1, 0) fails (%s)" % [r])
	check(await wait_until(func(): return dz[0] == 1, 3.0), "typed divisionByZero signal on the proxy")

	r = await proxy.divideByCurrent(10.0).completed
	check(r[0] and is_equal_approx(r[1], 2.0), "divideByCurrent(10) = 2 after an await (%s)" % [r])
	r = await proxy.addWithCurrent(1.0).completed
	check(not r[0] and "not implemented" in r[2], "unimplemented addWithCurrent fails (%s)" % [r])

	var gone := [false]
	proxy.removed.connect(func(): gone[0] = true)
	calc.unpublish()
	check(await wait_until(func(): return gone[0], 3.0), "proxy sees the calculator removed")


func test_aircraft() -> void:
	var registry = load(FOM)
	var ac := GdAircraft.new("IRIS_OWNSHIP")
	var et := SenRprBaseV20.EntityTypeStruct.new()
	et.entityKind = 1
	et.domain = 2
	et.countryCode = 225
	et.category = 1
	ac.entityType = et
	ac.spatial = {"type": "SpatialFPStruct", "value": {
		"worldLocation": {"x": 4.9e6, "y": -0.6e6, "z": 4.0e6},
		"isFrozen": false,
		"orientation": {"psi": 0.1, "theta": 0.2, "phi": 0.3},
		"velocityVector": {"xVelocity": 100.0, "yVelocity": 0.0, "zVelocity": 0.0}}}
	var eid := SenRprBaseV20.EntityIdentifierStruct.new()
	eid.federateIdentifier.siteID = 7
	eid.federateIdentifier.applicationID = 42
	eid.entityNumber = 1
	check(ac.publish("local.ig", {"entityIdentifier": eid, "alternateEntityType": et}) == OK,
			"GdAircraft.publish() (static entityIdentifier, alternateEntityType)")
	check(await wait_until(func(): return ac.is_published(), 3.0), "aircraft published")

	var sub := client.open("SELECT rpr.Aircraft FROM local.ig")
	check(await wait_until(func(): return sub.find_by_name("IRIS_OWNSHIP") != null, 5.0), "aircraft discovered")
	var obj: SenObject = sub.find_by_name("IRIS_OWNSHIP")
	if obj == null:
		return
	check(obj.get_class_hash() == client.get_type_hash("rpr.Aircraft"), "class hash = runtime rpr.Aircraft")
	var proxy = registry.wrap(obj)
	check(proxy is SenRprPhysicalV20.Aircraft, "wrapped as the generated rpr.Aircraft proxy")
	var t = proxy.entityType
	check(t is SenRprBaseV20.EntityTypeStruct and t.countryCode == 225 and t.domain == 2,
			"entityType read back typed (%s)" % [t])
	var id = proxy.entityIdentifier
	check(id.federateIdentifier.applicationID == 42 and id.entityNumber == 1, "entityIdentifier (%s)" % [id])
	var sp = proxy.spatial
	check(sp is Dictionary and sp.get("value", {}).get("worldLocation", {}).get("x", 0.0) == 4.9e6,
			"spatial read back (%s)" % [sp.get("type") if sp is Dictionary else sp])

	var n := [0]
	proxy.spatial_changed.connect(func(_v): n[0] += 1)
	for i in 5:
		ac.spatial = {"type": "SpatialFPStruct", "value": {
			"worldLocation": {"x": 4.9e6 + i * 10.0, "y": -0.6e6, "z": 4.0e6},
			"isFrozen": false,
			"orientation": {"psi": 0.1, "theta": 0.2, "phi": 0.3},
			"velocityVector": {"xVelocity": 100.0, "yVelocity": 0.0, "zVelocity": 0.0}}}
		await create_timer(0.05).timeout
	check(await wait_until(func(): return n[0] >= 4, 3.0), "spatial_changed streamed (%d)" % n[0])
	ac.unpublish()
