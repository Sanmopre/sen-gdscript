# Drives a real Sen through SenClient: the animals example's cat (rufus) and dog (elon), with the
# generated bindings. Run by check_live.sh, which starts the Sen process and sets SEN_URL.
extends SceneTree

var _failures := 0


func _initialize() -> void:
	_run()


func _run() -> void:
	var client := SenClient.new()
	root.add_child(client)
	# The root joins the tree only after _initialize.
	await process_frame

	# The Sen process may still be starting.
	var opened := false
	for attempt in 40:
		if await client.open(OS.get_environment("SEN_URL")) == OK:
			opened = true
			break
		await create_timer(0.25).timeout
	if not _check(opened, "connects"):
		_finish()
		return
	_check(await client.ping(), "ping")

	var interest := await client.create_interest("animals", "SELECT * FROM my.tutorial")
	if not _check(interest != null, "interest accepted"):
		_finish()
		return
	await _until(func() -> bool: return interest.objects().size() == 2)

	# CatImpl and DogImpl have no scripts; their generated parents stand in.
	var cat := interest.find("rufus") as AnimalsCat
	var dog := interest.find("elon") as AnimalsDog
	if not _check(cat != null and dog != null, "objects arrive as their generated classes: %s" % [interest.objects()]):
		_finish()
		return
	_check(cat.taxonomy.species == "F. catus" and cat.taxonomy.type == "Mammalia", "struct property: %s" % [cat.taxonomy.to_wire()])

	var sounds := []
	cat.made_sound.connect(func(content: String) -> void: sounds.append(content))
	dog.made_sound.connect(func(content: String) -> void: sounds.append(content))
	var positions := []
	cat.position_changed.connect(func(value: AnimalsVec2) -> void: positions.append([value.x, value.y]))

	for jump in 3:
		await cat.jump_to_location(10 + jump, 20)
	await dog.good_dog()
	await _until(func() -> bool: return sounds.size() == 2 and cat.position.x == 12)
	_check(cat.position.x == 12 and cat.position.y == 20, "property follows method calls: %s" % [cat.position.to_wire()])
	_check(positions.has([12, 20]), "change signal: %s" % [positions])
	_check(sounds.has("meow!") and sounds.has("wuff!"), "events: %s" % [sounds])

	# taxonomy is not writable, so Sen refuses; the failure is reported, not raised.
	var refused := []
	client.request_failed.connect(func(method: String, code: int, _message: String) -> void: refused.append([method, code]))
	_check(not await client.set_property(cat, "taxonomy", cat.taxonomy.to_wire()), "write to a read-only property fails")
	_check(refused == [["setProperty", -32005]], "failure reported: %s" % [refused])

	_check(await client.refresh(dog), "refresh")
	var sessions := await client.list_topology()
	_check(sessions.size() > 0, "topology lists sessions: %s" % [sessions])

	var removed := []
	interest.object_removed.connect(func(object: SenObject) -> void: removed.append(object.object_name))
	_check(await interest.release(), "release")
	_check(removed.size() == 2 and interest.objects().is_empty(), "release removes objects: %s" % [removed])

	var closed := []
	client.disconnected.connect(func(code: int, _reason: String) -> void: closed.append(code))
	client.close()
	_check(closed == [1000], "disconnected signal: %s" % [closed])
	_check(not await client.ping(), "requests fail once closed")
	_finish()


func _until(condition: Callable, seconds := 5.0) -> void:
	var deadline := Time.get_ticks_msec() + int(seconds * 1000.0)
	while not condition.call() and Time.get_ticks_msec() < deadline:
		await process_frame


func _check(ok: bool, what: String) -> bool:
	if not ok:
		_failures += 1
		printerr("FAIL: " + what)
	return ok


func _finish() -> void:
	if _failures == 0:
		print("OK: live checks pass")
	quit(1 if _failures > 0 else 0)
