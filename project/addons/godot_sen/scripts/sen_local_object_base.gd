## Base of the generated `<Class>Base` classes, used to implement Sen classes in GDScript and publish them.
##
##   class MyCalc extends SenCalculator.CalculatorBase:
##       func _add(a: float, b: float):
##           current = a + b        # published with the next commit
##           return a + b
##       func _divide(a: float, b: float):
##           if b == 0.0:
##               emit_divisionByZero()
##               return fail("division by zero")
##           return a / b
##
##   var calc := MyCalc.new("myCalc")
##   calc.publish("my.tutorial", {"model": "godot"})   # static properties are given here
##
## Or with the name, bus and property values (static ones included) from a YAML file, parsed by Sen:
##
##   var calc := MyCalc.new("", "res://objects/calc.yaml")
##   calc.publish()                                     # on the file's "bus"
##
##   # calc.yaml
##   name: myCalc
##   bus: my.tutorial
##   model: godot              # property values: enumerators by name, structs as maps, sequences as lists
##   current: 0.5
##
## Method overrides may `await`: the caller gets the answer when the function returns.
class_name SenLocalObjectBase
extends RefCounted

signal published
signal publish_failed(error: String)
signal unpublished
## A writable property was set from outside (after the `_accept_<property>` check, for checked properties).
signal property_set_remotely(name: StringName, value: Variant)
## A command for this object failed (invalid value, unknown member, ...).
signal error(message: String)

## Returned by method overrides that are not implemented (the caller gets an error).
const NOT_IMPLEMENTED := &"__sen_not_implemented__"


## Returned by a method override to make the call fail with `message`.
class Failure:
	var message: String

	func _init(msg: String) -> void:
		message = msg


## The underlying object (what SenClient.publish() takes).
var sen_local: SenLocalObject


## `yaml`: a file with the object's name, bus and property values (see load_yaml).
func _init(object_name := "", yaml := "") -> void:
	sen_local = SenLocalObject.create(get_sen_class(), object_name)
	# method callables do not keep this object alive (no reference cycle through sen_local)
	sen_local.published.connect(_sen_on_published)
	sen_local.publish_failed.connect(_sen_on_publish_failed)
	sen_local.unpublished.connect(_sen_on_unpublished)
	sen_local.property_set_remotely.connect(_sen_on_remote_set)
	sen_local.error.connect(_sen_on_error)
	_sen_bind()
	if yaml != "":
		load_yaml(yaml)


## Fills the object from a YAML file, parsed by Sen's YAML loader (includes resolved). Keys are property names
## (static ones included), plus the optional "name" (used if the object has none yet), "class" (must match) and
## "bus" (used by publish() when no bus is given). A file with an "objects" list, as in a Sen kernel config, gives
## the entry whose name (or else class) matches. Nothing changes if the file has an error.
func load_yaml(path: String) -> Error:
	return sen_local.load_yaml(path)


## Qualified Sen class (overridden by the generated bases).
func get_sen_class() -> String:
	return ""


## Publishes on `bus` ("session.bus"; "" = the bus from load_yaml). `values` gives static properties (and initial
## values). Uses the "Sen" autoload unless `client` is given.
func publish(bus := "", values := {}, client: SenClient = null) -> Error:
	if bus == "":
		bus = sen_local.get_yaml_bus()
	if bus == "":
		push_error("Sen: no bus to publish %s on (give one, or a \"bus\" in its YAML)" % get_object_name())
		return ERR_INVALID_PARAMETER
	if client == null:
		var tree := Engine.get_main_loop() as SceneTree
		client = tree.root.get_node_or_null("Sen") as SenClient if tree else null
	if client == null:
		push_error("Sen: no SenClient to publish %s with" % get_object_name())
		return ERR_UNCONFIGURED
	return client.publish(bus, sen_local, values)


func unpublish() -> void:
	sen_local.unpublish()


func is_published() -> bool:
	return sen_local.is_published()


func get_object_name() -> String:
	return sen_local.name


func get_object_id() -> int:
	return sen_local.id


## Makes the current call fail (return it from a method override).
static func fail(message: String) -> Failure:
	return Failure.new(message)


func _to_string() -> String:
	return "<%s implementation '%s'>" % [get_sen_class(), get_object_name()]


# --- used by the generated code

func _get_prop(name: StringName) -> Variant:
	return sen_local.get_property(name)


func _set_prop(name: StringName, value: Variant) -> void:
	sen_local.set_property(name, value)


func _emit(name: StringName, args: Array, now: bool) -> void:
	sen_local.emit_event(name, args, now)


func _sen_answer(req: SenMethodRequest, result: Variant) -> void:
	if req.is_done():
		return
	if result is Failure:
		req.fail((result as Failure).message)
	elif result is StringName and result == NOT_IMPLEMENTED:
		req.fail("method '%s' of %s is not implemented in GDScript" % [req.method, get_sen_class()])
	else:
		req.reply(result)


## Binds the method overrides and property checks (generated bases extend it, calling super()).
func _sen_bind() -> void:
	pass


func _sen_on_published() -> void:
	published.emit()


func _sen_on_publish_failed(err: String) -> void:
	publish_failed.emit(err)


func _sen_on_unpublished() -> void:
	unpublished.emit()


func _sen_on_remote_set(name: StringName, value: Variant) -> void:
	property_set_remotely.emit(name, value)


func _sen_on_error(message: String) -> void:
	error.emit(message)
