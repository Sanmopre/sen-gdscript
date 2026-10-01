class_name SenObject
extends RefCounted
## A Sen object seen through the jsonrpc component. Every generated class script extends this.
##
## A [SenClient] creates these for the objects its interests match, feeds them property values and
## events as they arrive, and carries out the method calls and property writes they make.
## Generated subclasses decode the wire values into typed properties and signals; this base only
## routes them.

## Any property of this object changed. [param value] is the decoded, typed value.
signal property_changed(property: String, value: Variant)
## Any event of this object fired. [param args] holds the decoded, typed arguments in order.
signal event_received(event: String, args: Array)

## Name of the object inside its interest.
var object_name := ""
## Interest the object was matched by.
var interest_name := ""
## Connection that delivers this object's updates and carries out its calls. Null until a client
## adopts the object.
var client: SenClient
## Wire values of properties the generated class does not declare, by Sen name. Holds every
## property of an object whose class has no generated script.
var untyped_properties := {}


static func sen_qualified_name() -> String:
	return ""


static func sen_kind() -> String:
	return "class"


## Called by the client with a property value straight from the wire (JSON-decoded), using the
## Sen property name. Properties the generated class does not declare land in
## [member untyped_properties] and still reach [signal property_changed], with the wire value.
func sen_receive_property(property: String, wire: Variant) -> void:
	if not _sen_apply_property(property, wire):
		untyped_properties[property] = wire
		property_changed.emit(property, wire)


## Called by the client with an event's wire arguments in declaration order, using the Sen event
## name. Events the generated class does not declare still reach [signal event_received], with
## the wire arguments.
func sen_receive_event(event: String, wire_args: Array) -> void:
	if not _sen_apply_event(event, wire_args):
		event_received.emit(event, wire_args)


## Overridden by generated classes: decodes and stores the property, emits its signals, and
## returns false when the class has no such property.
func _sen_apply_property(_property: String, _wire: Variant) -> bool:
	return false


## Overridden by generated classes: decodes the arguments, emits the event's signals, and returns
## false when the class has no such event.
func _sen_apply_event(_event: String, _wire_args: Array) -> bool:
	return false


## Calls a Sen method with wire-encoded arguments. Returns the wire-encoded result, or null when
## the call fails or there is no client.
func _sen_invoke(method: String, wire_args: Array) -> Variant:
	if client == null:
		push_error("Sen: cannot call %s.%s: the object has no client" % [sen_qualified_name(), method])
		return null
	return await client.invoke(self, method, wire_args)


## Writes a Sen property with a wire-encoded value. Returns whether the write was accepted.
func _sen_set_property(property: String, wire: Variant) -> bool:
	if client == null:
		push_error("Sen: cannot set %s.%s: the object has no client" % [sen_qualified_name(), property])
		return false
	return await client.set_property(self, property, wire)


func _sen_read_only(property: String) -> void:
	push_error("Sen: %s.%s is read-only" % [sen_qualified_name(), property])
