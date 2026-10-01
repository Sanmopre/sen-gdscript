class_name SenClient
extends Node
## Connection to a Sen process through its jsonrpc component (JSON-RPC 2.0 over WebSocket).
##
## Add it to the scene tree, since it polls the socket every frame, then open it and declare
## interests. Objects matched by an interest arrive as instances of the generated class scripts,
## with their properties kept current and their events turned into signals:
## [codeblock]
## var sen := SenClient.new()
## add_child(sen)
## if await sen.open("ws://127.0.0.1:8080") != OK:
##     return
## var cats := await sen.create_interest("cats", "SELECT animals.Cat FROM my.tutorial")
## cats.object_added.connect(func(cat: AnimalsCat) -> void: print(cat.object_name))
## [/codeblock]
##
## Interests outlive the connection: after a disconnect their objects are removed, and the next
## [method open] declares them again.

## The connection opened. Interests declared before it are declared again just before this.
signal connected
## The connection closed, by either side or by a network failure.
signal disconnected(code: int, reason: String)
## A request failed: the server answered with an error, timed out, or the connection was lost.
signal request_failed(method: String, code: int, message: String)
## The server dropped [param count] unreliable notifications while this client fell behind.
## Property values may be stale; [method refresh] the objects that matter.
signal notifications_dropped(count: int)
## The sessions and buses changed, after [method subscribe_topology]. Each entry is
## [code]{"name": String, "buses": Array[String]}[/code].
signal topology_changed(sessions: Array)

## Error code for a request that got no answer in [member request_timeout] seconds.
const ERROR_TIMEOUT := -1
## Error code for a request that could not be sent, or whose connection closed before it was
## answered.
const ERROR_DISCONNECTED := -2

## Seconds a request waits for its answer.
@export var request_timeout := 10.0
## Largest message the client can receive, in bytes. Interest updates carry type descriptions,
## which can be large for big type sets.
@export var inbound_buffer_size := 4 * 1024 * 1024
## The generated sen_registry.gd. Empty finds it through its class_name.
@export_file("*.gd") var registry_path := ""

enum _State { CLOSED, CONNECTING, OPEN }

var _socket := WebSocketPeer.new()
var _state := _State.CLOSED
var _next_id := 1
var _pending := {}  # request id -> _Request
var _interests := {}  # name -> SenInterest
var _types := {}  # qualified name -> CustomTypeSpec, as the server sent it
var _scripts := {}  # qualified name -> generated script


## One request waiting for its answer.
class _Request:
	extends RefCounted

	signal finished

	var method := ""
	var deadline_ms := 0
	var ok := false
	var result: Variant = null
	var error_code := 0
	var error_message := ""


func _init() -> void:
	# The connection keeps working while the game is paused.
	process_mode = Node.PROCESS_MODE_ALWAYS
	set_process(false)


func _exit_tree() -> void:
	if _state != _State.CLOSED:
		_socket.close()
		_on_closed(_socket.get_close_code(), "client left the scene tree")


## Connects to [param url] ([code]ws://host:port[/code]) and declares every interest this client
## already has. Returns [constant OK] once the connection is open.
func open(url: String) -> Error:
	if not is_inside_tree():
		push_error("Sen: add the SenClient to the scene tree before opening it")
		return ERR_UNCONFIGURED
	if _state != _State.CLOSED:
		close()
	_load_registry()
	_socket = WebSocketPeer.new()
	_socket.inbound_buffer_size = inbound_buffer_size
	var error := _socket.connect_to_url(url)
	if error != OK:
		push_error("Sen: cannot connect to %s: %s" % [url, error_string(error)])
		return error
	_state = _State.CONNECTING
	set_process(true)
	while _state == _State.CONNECTING:
		await get_tree().process_frame
	if _state != _State.OPEN:
		push_error("Sen: cannot connect to %s" % url)
		return ERR_CANT_CONNECT

	for interest: SenInterest in _interests.values():
		await _declare(interest)
	connected.emit()
	return OK


## Closes the connection. Interests are kept, to be declared again by the next [method open].
func close(code := 1000, reason := "") -> void:
	if _state == _State.CLOSED:
		return
	_socket.close(code, reason)
	_on_closed(code, reason)


func is_open() -> bool:
	return _state == _State.OPEN


## Declares a live query. Objects it matches, now and later, arrive through the interest's
## [signal SenInterest.object_added].
##
## [param properties] and [param events] pick what every matched object subscribes to:
## [code]"*"[/code] for all of them, an [Array] of Sen member names, or null for none.
## [param max_rate_hz] caps how often an object's property updates arrive; 0 means no cap.
## Returns null if the server rejects the interest.
func create_interest(interest_name: String, query: String, properties: Variant = "*", events: Variant = "*",
		max_rate_hz := 0.0) -> SenInterest:
	if _interests.has(interest_name):
		push_error("Sen: there already is an interest named %s" % interest_name)
		return null
	var interest := SenInterest.new()
	interest.client = self
	interest.name = interest_name
	interest.query = query
	interest.subscribe = _subscribe_block(properties, events, max_rate_hz)
	# Registered before the request: the server sends the initial matches before its answer.
	_interests[interest_name] = interest
	if not await _declare(interest):
		_interests.erase(interest_name)
		return null
	return interest


## The interest named [param interest_name], or null.
func get_interest(interest_name: String) -> SenInterest:
	return _interests.get(interest_name)


## Drops an interest and its objects. Returns whether the server confirmed it.
func release_interest(interest: SenInterest) -> bool:
	if _interests.get(interest.name) != interest:
		return false
	_interests.erase(interest.name)
	interest._remove_all()
	if not is_open():
		return true
	return (await _call("releaseInterest", {"interestName": interest.name})).ok


## Calls [param method] (its Sen name) on [param object] with wire arguments. Returns the wire
## result, or null if the call failed.
func invoke(object: SenObject, method: String, wire_args: Array) -> Variant:
	var request := await _call("invoke", {
		"interestName": object.interest_name,
		"objectName": object.object_name,
		"methodName": method,
		"argsJson": _to_json(wire_args),
	})
	# The result is JSON text; methods returning nothing answer with null or nothing.
	if not request.ok or not request.result is String or (request.result as String).is_empty():
		return null
	return JSON.parse_string(request.result)


## Writes [param property] (its Sen name) on [param object]. Returns whether Sen accepted it.
func set_property(object: SenObject, property: String, wire: Variant) -> bool:
	return (await _call("setProperty", {
		"interestName": object.interest_name,
		"objectName": object.object_name,
		"propertyName": property,
		"value": _to_json(wire),
	})).ok


## Reads every property of [param object] from Sen, updating it as a change would. Use it for
## objects whose properties are not subscribed, or after [signal notifications_dropped].
func refresh(object: SenObject) -> bool:
	var request := await _call("getObjectsBatchState", {
		"interestName": object.interest_name,
		"objectNames": [object.object_name],
		"propertyNames": null,
	})
	if not request.ok:
		return false
	for state: Dictionary in request.result:
		if state.get("objectName") == object.object_name:
			_apply_values(object, state.get("properties", []))
	return true


## Subscribes [param object] to changes of [param property] (its Sen name).
func subscribe_property(object: SenObject, property: String, max_rate_hz := 0.0) -> bool:
	return (await _call("subscribeProperty", _member_params(object, "propertyName", property, max_rate_hz))).ok


func unsubscribe_property(object: SenObject, property: String) -> bool:
	return (await _call("unsubscribeProperty", _member_params(object, "propertyName", property))).ok


## Subscribes [param object] to [param event] (its Sen name).
func subscribe_event(object: SenObject, event: String) -> bool:
	return (await _call("subscribeEvent", _member_params(object, "eventName", event))).ok


func unsubscribe_event(object: SenObject, event: String) -> bool:
	return (await _call("unsubscribeEvent", _member_params(object, "eventName", event))).ok


## Subscribes [param object] to all its properties and events.
func subscribe_all(object: SenObject, max_rate_hz := 0.0) -> bool:
	return (await _call("subscribeAll", _member_params(object, "", "", max_rate_hz))).ok


func unsubscribe_all(object: SenObject) -> bool:
	return (await _call("unsubscribeAll", _member_params(object, "", ""))).ok


## Round trip to the server. Returns whether it answered.
func ping() -> bool:
	return (await _call("ping", {})).ok


## The sessions and buses the server sees now: [code]{"name": String, "buses": Array}[/code] each.
func list_topology() -> Array:
	var request := await _call("listTopology", {})
	return request.result if request.ok and request.result is Array else []


## Starts [signal topology_changed], which first fires with the current topology.
func subscribe_topology() -> bool:
	return (await _call("subscribeTopology", {})).ok


func unsubscribe_topology() -> bool:
	return (await _call("unsubscribeTopology", {})).ok


## Sends any jsonrpc method with named [param params], for what this class has no wrapper for.
## Returns the result, or null on failure (also the result of methods that return nothing).
func request(method: String, params := {}) -> Variant:
	var answer := await _call(method, params)
	return answer.result if answer.ok else null


func _process(_delta: float) -> void:
	_socket.poll()
	match _socket.get_ready_state():
		WebSocketPeer.STATE_OPEN:
			if _state == _State.CONNECTING:
				_state = _State.OPEN
			while _socket.get_available_packet_count() > 0:
				var packet := _socket.get_packet()
				if _socket.was_string_packet():
					_on_message(packet.get_string_from_utf8())
		WebSocketPeer.STATE_CLOSED:
			_on_closed(_socket.get_close_code(), _socket.get_close_reason())
			return
	_expire_requests()


func _on_closed(code: int, reason: String) -> void:
	set_process(false)
	var was_open := _state == _State.OPEN
	_state = _State.CLOSED
	var pending := _pending
	_pending = {}
	for request: _Request in pending.values():
		_finish_error(request, ERROR_DISCONNECTED, "connection closed")
	for interest: SenInterest in _interests.values():
		interest._remove_all()
	if was_open:
		disconnected.emit(code, reason)


func _on_message(text: String) -> void:
	var message: Variant = JSON.parse_string(text)
	if not message is Dictionary:
		push_warning("Sen: ignoring a message that is not a JSON object")
		return
	if message.has("id") and message.get("id") != null:
		_on_response(message)
	elif message.has("method"):
		_on_notification(str(message["method"]), message.get("params", {}))


func _on_response(message: Dictionary) -> void:
	var id := int(message["id"])
	var request: _Request = _pending.get(id)
	if request == null:
		return
	_pending.erase(id)
	var error: Variant = message.get("error")
	if error is Dictionary:
		var detail: Variant = error.get("data")
		var text := str(error.get("message", "error"))
		if detail != null:
			text += ": " + str(detail)
		_finish_error(request, int(error.get("code", 0)), text)
		return
	request.ok = true
	request.result = message.get("result")
	request.finished.emit()


func _on_notification(method: String, params: Variant) -> void:
	if not params is Dictionary:
		return
	match method:
		"interestUpdate":
			_on_interest_update(params)
		"propertyChanged":
			var object := _find_object(params)
			if object != null:
				_apply_values(object, params.get("values", []))
		"eventTriggered":
			var object := _find_object(params)
			if object != null:
				var args: Variant = JSON.parse_string(str(params.get("args", "[]")))
				object.sen_receive_event(str(params.get("eventName")), args if args is Array else [])
		"notificationsDropped":
			notifications_dropped.emit(int(SenCodec.decode_i64(params.get("count", 0))))
		"topologyChanged":
			topology_changed.emit(params.get("sessions", []))


func _on_interest_update(params: Dictionary) -> void:
	for spec: Variant in params.get("types", []):
		if spec is Dictionary and spec.has("qualifiedName"):
			_types[spec["qualifiedName"]] = spec
	var interest: SenInterest = _interests.get(params.get("interestName"))
	if interest == null:
		return
	for object_name: Variant in params.get("removed", []):
		interest._remove(str(object_name))
	for entry: Variant in params.get("added", []):
		if not entry is Dictionary:
			continue
		var object := _make_object(str(entry.get("qualifiedClassName", "")))
		object.client = self
		object.interest_name = interest.name
		object.object_name = str(entry.get("objectName", ""))
		_apply_values(object, entry.get("currentValues", []))
		interest._add(object)


func _apply_values(object: SenObject, values: Variant) -> void:
	if not values is Array:
		return
	for pair: Variant in values:
		if pair is Dictionary:
			object.sen_receive_property(str(pair.get("propertyName")), JSON.parse_string(str(pair.get("value", "null"))))


func _find_object(params: Dictionary) -> SenObject:
	var interest: SenInterest = _interests.get(params.get("interestName"))
	return interest.find(str(params.get("objectName"))) if interest != null else null


## An instance of the generated script for [param qualified_name], or of the nearest generated
## parent class for classes without one, such as implementation classes.
func _make_object(qualified_name: String) -> SenObject:
	var script: Variant = _script_for(qualified_name, {})
	if script == null:
		return SenObject.new()
	return script.new()


func _script_for(qualified_name: String, visited: Dictionary) -> Variant:
	if _scripts.has(qualified_name):
		return _scripts[qualified_name]
	if visited.has(qualified_name):
		return null
	visited[qualified_name] = true
	var spec: Dictionary = _types.get(qualified_name, {})
	var data: Variant = spec.get("data")
	if data is Dictionary and data.get("type") == "sen.kernel.ClassTypeSpec":
		for parent: Variant in data.get("value", {}).get("parents", []):
			var script: Variant = _script_for(str(parent), visited)
			if script != null:
				_scripts[qualified_name] = script
				return script
	return null


func _load_registry() -> void:
	var path := registry_path
	if path.is_empty():
		for entry: Dictionary in ProjectSettings.get_global_class_list():
			if entry["class"] == &"SenGeneratedRegistry":
				path = entry["path"]
	if path.is_empty() or not ResourceLoader.exists(path):
		push_warning("Sen: no generated bindings found; objects will be plain SenObjects")
		_scripts = {}
		return
	var registry: GDScript = load(path)
	_scripts = {}
	for qualified_name: String in registry.SCRIPTS:
		var script: GDScript = registry.SCRIPTS[qualified_name]
		if script.sen_kind() == "class":
			_scripts[qualified_name] = script


func _declare(interest: SenInterest) -> bool:
	return (await _call("createInterest", {
		"interestName": interest.name,
		"query": interest.query,
		"subscribe": interest.subscribe,
		"withSchemas": null,
	})).ok


func _subscribe_block(properties: Variant, events: Variant, max_rate_hz: float) -> Variant:
	if properties == null and events == null:
		return null
	return {
		"properties": _member_selector(properties),
		"events": _member_selector(events),
		"maxRateHz": max_rate_hz if max_rate_hz > 0.0 else null,
	}


func _member_selector(selection: Variant) -> Variant:
	if selection == null:
		return null
	if selection is String and selection == "*":
		return {"type": "sen.components.jsonrpc.WildcardSelection", "value": {}}
	return {"type": "sen.components.jsonrpc.NamedSelection", "value": {"memberNames": Array(selection)}}


func _member_params(object: SenObject, key: String, member: String, max_rate_hz := -1.0) -> Dictionary:
	var params := {"interestName": object.interest_name, "objectName": object.object_name}
	if not key.is_empty():
		params[key] = member
	if max_rate_hz >= 0.0:
		params["maxRateHz"] = max_rate_hz if max_rate_hz > 0.0 else null
	return params


## Sends a request and waits for its answer. Failures are reported here, so callers only check
## [member _Request.ok].
func _call(method: String, params: Dictionary) -> _Request:
	var request := _Request.new()
	request.method = method
	if _state != _State.OPEN:
		_finish_error(request, ERROR_DISCONNECTED, "not connected")
		return request
	var id := _next_id
	_next_id += 1
	var envelope := {"jsonrpc": "2.0", "id": id, "method": method}
	if not params.is_empty():
		envelope["params"] = params
	var error := _socket.send_text(_to_json(envelope))
	if error != OK:
		_finish_error(request, ERROR_DISCONNECTED, "cannot send: " + error_string(error))
		return request
	request.deadline_ms = Time.get_ticks_msec() + int(request_timeout * 1000.0)
	_pending[id] = request
	await request.finished
	return request


func _expire_requests() -> void:
	var now := Time.get_ticks_msec()
	for id: int in _pending.keys():
		var request: _Request = _pending[id]
		if now >= request.deadline_ms:
			_pending.erase(id)
			_finish_error(request, ERROR_TIMEOUT, "no answer after %.1f s" % request_timeout)


func _finish_error(request: _Request, code: int, message: String) -> void:
	request.ok = false
	request.error_code = code
	request.error_message = message
	push_error("Sen: %s failed (%d): %s" % [request.method, code, message])
	request_failed.emit(request.method, code, message)
	request.finished.emit()


## Doubles keep every digit; integers stay integers.
static func _to_json(value: Variant) -> String:
	return JSON.stringify(value, "", false, true)
