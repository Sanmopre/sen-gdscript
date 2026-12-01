## Base class of the typed proxies generated for Sen classes.
## A proxy wraps a SenObject and exposes typed properties, `<prop>_changed` signals,
## one signal per Sen event and one method per Sen method (returning a SenCall).
class_name SenObjectProxy
extends RefCounted

## Emitted when the underlying Sen object disappears.
signal removed

## The wrapped object.
var sen_object: SenObject


func _init(obj: SenObject = null) -> void:
	if obj != null:
		_bind(obj)


func _bind(obj: SenObject) -> void:
	sen_object = obj
	obj.property_changed.connect(_on_property_changed)
	obj.event_received.connect(_on_event_received)
	obj.removed.connect(_on_removed)


func is_valid() -> bool:
	return sen_object != null and sen_object.valid


func get_object_name() -> String:
	return sen_object.name if sen_object else ""


func describe() -> Dictionary:
	return sen_object.describe() if sen_object else {}


func _to_string() -> String:
	return "<%s proxy of %s>" % [get_sen_class(), sen_object]


func _invoke(method: StringName, args: Array, converter: Callable = Callable()) -> SenCall:
	var c := sen_object.call_method(method, args)
	if converter.is_valid():
		c.set_result_converter(converter)
	return c


func _on_property_changed(name: StringName, value: Variant) -> void:
	_sen_dispatch_property(name, value)


func _on_event_received(name: StringName, args: Array) -> void:
	_sen_dispatch_event(name, args)


func _on_removed() -> void:
	removed.emit()


## Overridden by generated proxies.
func _sen_dispatch_property(_name: StringName, _value: Variant) -> void:
	pass


## Overridden by generated proxies.
func _sen_dispatch_event(_name: StringName, _args: Array) -> void:
	pass


## Qualified Sen class name this proxy was generated for (overridden by generated proxies).
func get_sen_class() -> String:
	return sen_object.sen_class if sen_object else ""
