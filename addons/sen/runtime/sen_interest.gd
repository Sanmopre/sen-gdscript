class_name SenInterest
extends RefCounted
## A live query on a [SenClient]: the Sen objects it matches, kept current as they come and go.
## Made by [method SenClient.create_interest].

## [param object] started matching, with its subscribed properties already set.
signal object_added(object: SenObject)
## [param object] stopped matching, left Sen, or its connection closed.
signal object_removed(object: SenObject)

## Name the interest was declared under, unique within its client.
var name := ""
## The Sen query, such as [code]SELECT animals.Cat FROM my.tutorial[/code].
var query := ""
## What every matched object subscribes to, in wire form.
var subscribe: Variant = null
var client: SenClient

var _objects := {}  # object name -> SenObject


## The objects matched now.
func objects() -> Array[SenObject]:
	var result: Array[SenObject] = []
	result.assign(_objects.values())
	return result


## The matched object named [param object_name], or null.
func find(object_name: String) -> SenObject:
	return _objects.get(object_name)


## Drops the interest and its objects. Returns whether the server confirmed it.
func release() -> bool:
	return await client.release_interest(self)


func _add(object: SenObject) -> void:
	_remove(object.object_name)
	_objects[object.object_name] = object
	object_added.emit(object)


func _remove(object_name: String) -> void:
	var object: SenObject = _objects.get(object_name)
	if object == null:
		return
	_objects.erase(object_name)
	object_removed.emit(object)


func _remove_all() -> void:
	for object_name: String in _objects.keys():
		_remove(object_name)
