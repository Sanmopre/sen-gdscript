# Loads the generated registry, which preloads every generated script, checks each script reports
# the qualified name it is registered under, then pushes wire values through the generated
# conversions, properties, events and methods.
extends SceneTree


## Stands in for the jsonrpc transport: answers calls from a table and records what was sent.
class FakeClient:
	extends SenClient

	var replies := {}
	var calls := []

	func invoke(object: SenObject, method: String, wire_args: Array) -> Variant:
		calls.append([object.object_name, method, wire_args])
		return replies.get(method)

	func set_property(object: SenObject, property: String, wire: Variant) -> bool:
		calls.append([object.object_name, "set:" + property, wire])
		return true


var _failures := 0


func _init() -> void:
	var registry: GDScript = load("res://gen/sen_registry.gd")
	if registry == null:
		quit(1)
		return
	var scripts: Dictionary = registry.SCRIPTS
	for qualified_name in scripts:
		var script: GDScript = scripts[qualified_name]
		_check(script.sen_qualified_name() == qualified_name,
			"%s reports %s" % [qualified_name, script.sen_qualified_name()])

	_check_values()
	await _check_objects()

	if _failures > 0:
		quit(1)
		return
	print("OK: %d scripts load and convert" % scripts.size())
	quit(0)


func _check_values() -> void:
	_check(TestGdDirection.from_wire("south") == TestGdDirection.Value.SOUTH, "enum from_wire")
	_check(TestGdDirection.to_wire(TestGdDirection.Value.WEST) == "west", "enum to_wire")

	var point := TestGdPoint3D.from_wire({"x": 1.0, "y": 2.0, "z": 3.0})
	_check(point.x == 1.0 and point.y == 2.0 and point.z == 3.0, "inherited struct from_wire")
	_check(point.to_wire() == {"x": 1.0, "y": 2.0, "z": 3.0}, "inherited struct to_wire: %s" % [point.to_wire()])
	_check(TestGdPing.from_wire(null).to_wire() == null, "empty struct travels as null")

	var path := TestGdPath.from_wire([{"x": 1.0, "y": 2.0}, {"x": 3.0, "y": 4.0}])
	_check(path.size() == 2 and path[1].y == 4.0, "sequence from_wire")
	_check(TestGdPath.to_wire(path) == [{"x": 1.0, "y": 2.0}, {"x": 3.0, "y": 4.0}], "sequence to_wire")

	_check(TestGdMaybeDirection.from_wire(null) == null, "absent optional")
	_check(TestGdMaybeDirection.from_wire("east") == TestGdDirection.Value.EAST, "present optional")
	_check(TestGdMaybeDirection.to_wire(TestGdDirection.Value.EAST) == "east", "optional to_wire")

	var shape := TestGdShape.from_wire({"type": "test.gd.Point3D", "value": {"x": 0.0, "y": 0.0, "z": 9.0}})
	_check(shape.is_point3d() and (shape.value as TestGdPoint3D).z == 9.0, "variant from_wire")
	var made := TestGdShape.of_point(TestGdPoint.from_wire({"x": 5.0, "y": 6.0}))
	_check(made.to_wire() == {"type": "test.gd.Point", "value": {"x": 5.0, "y": 6.0}}, "variant to_wire")

	_check(TestGdObjectId.from_wire(7.0) == 7 and typeof(TestGdObjectId.from_wire(7.0)) == TYPE_INT,
		"alias of u32 from a JSON number")
	_check(TestGdRange.MAX_VALUE == 500 and TestGdAltitude.UNIT == "m", "quantity constants")

	_check(SenCodec.decode_u64("18446744073709551615") == "18446744073709551615", "u64 above 2^63 stays a String")
	_check(SenCodec.decode_u64("42") == 42, "u64 that fits is an int")
	_check(SenCodec.decode_i64("-9007199254740993") == -9007199254740993, "i64 keeps precision")


func _check_objects() -> void:
	var client := FakeClient.new()
	var sensor := TestGdSensor.new()
	sensor.object_name = "sensor1"
	sensor.client = client

	var changes := []
	sensor.heading_changed.connect(func(value: TestGdDirection.Value) -> void: changes.append(value))
	sensor.sen_receive_property("heading", "east")
	sensor.sen_receive_property("counter", "9007199254740993")
	sensor.sen_receive_property("position", {"x": 1.0, "y": 2.0})
	sensor.sen_receive_property("range", 12.0)
	_check(sensor.heading == TestGdDirection.Value.EAST and changes == [TestGdDirection.Value.EAST], "enum property")
	_check(sensor.counter == 9007199254740993, "i64 property")
	_check(sensor.position.y == 2.0, "inherited struct property")
	_check(sensor.range_ == 12, "property with a reserved name")

	var alarms := []
	sensor.alarm.connect(func(level: int, where: TestGdPoint, towards: TestGdDirection.Value) -> void:
		alarms.append([level, where.x, towards]))
	sensor.sen_receive_event("alarm", [3.0, {"x": 4.0, "y": 0.0}, "north"])
	_check(alarms == [[3, 4.0, TestGdDirection.Value.NORTH]], "event decoded: %s" % [alarms])

	client.replies["calibrate"] = true
	_check(await sensor.calibrate(0.5) == true, "method result")
	client.replies["locate"] = {"type": "test.gd.Point", "value": {"x": 1.0, "y": 1.0}}
	var located := await sensor.locate(TestGdPoint3D.new(), TestGdPing.new())
	_check(located.is_point(), "method returning a variant")
	_check(await sensor.set_period(1500000000), "property write")
	_check(client.calls[1] == ["sensor1", "locate", [{"x": 0.0, "y": 0.0, "z": 0.0}, null]], "method wire args: %s" % [client.calls[1]])
	_check(client.calls[2] == ["sensor1", "set:period", "1500000000"], "property write wire value: %s" % [client.calls[2]])

	sensor.sen_receive_property("addedByImplementation", 5.0)
	_check(sensor.untyped_properties == {"addedByImplementation": 5.0}, "undeclared property kept untyped")
	client.free()


func _check(ok: bool, what: String) -> void:
	if not ok:
		_failures += 1
		printerr("FAIL: " + what)
