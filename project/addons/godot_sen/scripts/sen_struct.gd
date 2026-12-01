## Base class of the GDScript structs generated from Sen STL/FOM types.
## Generated subclasses provide `from_dict(Dictionary)` and `to_dict()`; a struct instance can be
## passed directly to SenObject.call_method / set_property (it is converted with to_dict()).
class_name SenStruct
extends RefCounted


func _to_string() -> String:
	return "%s%s" % [get("SEN_TYPE"), str(call("to_dict"))]


## Recursively converts structs/arrays into plain Variants (Dictionaries/Arrays).
static func _plain(v: Variant) -> Variant:
	if v is Object and v != null and (v as Object).has_method("to_dict"):
		return (v as Object).call("to_dict")
	if v is Array:
		return (v as Array).map(func(e): return _plain(e))
	return v


static func _as_dict(v: Variant) -> Dictionary:
	return v if v is Dictionary else {}


static func _as_array(v: Variant) -> Array:
	return v if v is Array else []


static func _opt(v: Variant, conv: Callable) -> Variant:
	return null if v == null else conv.call(v)
