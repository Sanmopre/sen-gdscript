## SenEntityStates: dead reckoning, the host's clock, silent hosts and the placing of nodes, without a Sen bus (the entities are
## fed by hand). Prints "PASS"/"FAIL" lines and the numbers measured; exits with the number of failures.
extends SceneTree

const FPW := 1
const RVW := 3
const SPEED := 250.0
const START := Vector3(4900000.0, -300000.0, 4050000.0)

var failures := 0


func check(cond: bool, what: String) -> void:
	if cond:
		print("  PASS ", what)
	else:
		failures += 1
		printerr("  FAIL ", what)


func spatial(algorithm: int, x: float, y: float, z: float, velocity := Vector3.ZERO, orientation := Vector3.ZERO,
		rates = null, acceleration := Vector3.ZERO) -> Dictionary:
	var value := {
		"worldLocation": {"x": x, "y": y, "z": z},
		"isFrozen": false,
		"orientation": {"psi": orientation.x, "theta": orientation.y, "phi": orientation.z},
		"velocityVector": {"xVelocity": velocity.x, "yVelocity": velocity.y, "zVelocity": velocity.z},
	}
	if algorithm in [RVW, 4, 7, 8]:
		value["accelerationVector"] = {"xAcceleration": acceleration.x, "yAcceleration": acceleration.y, "zAcceleration": acceleration.z}
	if rates != null:
		value["angularVelocity"] = {"xAngularVelocity": rates.x, "yAngularVelocity": rates.y, "zAngularVelocity": rates.z}
	return {"key": algorithm, "value": value}


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	await process_frame
	check(ClassDB.class_exists(&"SenEntityStates"), "the class is there")
	straight_line()
	host_clock()
	clock_set()
	silent_host()
	repeats_and_nowhere()
	turn()
	nodes()
	speed()
	print("RESULT: %s (%d failures)" % ["PASS" if failures == 0 else "FAIL", failures])
	quit(failures)


## An entity along x at 250 m/s, an update every `every` seconds made at host time t, here at `arrival.call(t, i)`; shown at 60 Hz.
## Returns how far behind the truth it is shown (m; least, most) and the speed between frames (m/s; least, most).
func fly(states: SenEntityStates, timed: bool, every: float, arrival: Callable, host_ahead := 1000.0) -> PackedFloat64Array:
	states.clear()
	states.track_id(1, null)
	var behind_min := INF
	var behind_max := -INF
	var speed_min := INF
	var speed_max := -INF
	var sent := 0
	var waiting: Array = [] # [arrival, made]
	var before := NAN
	for frame in 60 * 8:
		var now := 10.0 + frame / 60.0
		while sent * every + 10.0 <= now + 0.5:
			var made := sent * every + 10.0
			waiting.append([arrival.call(made, sent), made])
			sent += 1
		var left: Array = []
		for update in waiting:
			if update[0] <= now:
				var s := spatial(FPW, START.x + SPEED * (update[1] - 10.0), START.y, START.z, Vector3(SPEED, 0, 0))
				if timed:
					states.update_spatial_timed(1, s, update[1] + host_ahead, update[0])
				else:
					states.update_spatial(1, s, now) # as a script does it: stamped with the frame it is seen in
			else:
				left.append(update)
		waiting = left
		states.advance(now)
		if states.get_flags().is_empty() or states.get_flags()[0] == 0:
			continue
		var x := states.get_values()[0]
		if frame > 120:
			var behind := START.x + SPEED * (now - 10.0) - x
			behind_min = minf(behind_min, behind)
			behind_max = maxf(behind_max, behind)
			speed_min = minf(speed_min, (x - before) * 60.0)
			speed_max = maxf(speed_max, (x - before) * 60.0)
		before = x
	return PackedFloat64Array([behind_min, behind_max, speed_min, speed_max])


func straight_line() -> void:
	print("-- a straight line, updates at once")
	var states := SenEntityStates.new()
	var r := fly(states, true, 0.1, func(made, _i): return made)
	print("   behind %.3f .. %.3f m, speed %.2f .. %.2f m/s" % [r[0], r[1], r[2], r[3]])
	check(absf(r[0]) < 0.01 and absf(r[1]) < 0.01, "shown where it is")
	check(absf(r[2] - SPEED) < 0.5 and absf(r[3] - SPEED) < 0.5, "at its speed")


func host_clock() -> void:
	print("-- 30 ms of network and up to 30 ms more, unevenly")
	seed(7)
	var late := PackedFloat64Array()
	for i in 200:
		late.append(0.03 + randf() * 0.03)
	var arrival := func(made, i): return made + late[i % late.size()]
	var states := SenEntityStates.new()
	var by_frame := fly(states, false, 0.1, arrival)
	var timed := fly(states, true, 0.1, arrival)
	var stats := states.get_stats()
	print("   stamped at the frame:   behind %.2f .. %.2f m, speed %.1f .. %.1f m/s" % [by_frame[0], by_frame[1], by_frame[2], by_frame[3]])
	print("   by the host's clock:    behind %.2f .. %.2f m, speed %.1f .. %.1f m/s" % [timed[0], timed[1], timed[2], timed[3]])
	print("   delay above the fastest update: mean %.1f ms, most %.1f ms" % [stats.mean_delay_ms, stats.max_delay_ms])
	check(timed[1] - timed[0] < 0.6, "by the host's clock the entity keeps its distance (within 0.6 m, was %.1f m)" % (by_frame[1] - by_frame[0]))
	check(timed[3] - timed[2] < 1.5, "and its speed (within 1.5 m/s, was %.1f)" % (by_frame[3] - by_frame[2]))
	check(timed[1] < 8.5, "it is behind by the fastest update only (%.2f m: 30 ms are 7.5 m)" % timed[1])
	states.use_commit_time = false
	var off := fly(states, true, 0.1, arrival)
	check(off[1] - off[0] > 3.0 * (timed[1] - timed[0]), "use_commit_time off: stamped at arrival (%.1f m)" % (off[1] - off[0]))


func clock_set() -> void:
	print("-- the host's clock is set while it runs")
	var states := SenEntityStates.new()
	states.track_id(1, null)
	var last := 0.0
	for i in 100:
		var made := 10.0 + i * 0.1
		var host := made + (500.0 if i < 50 else -3000.0) # set back by an hour, nearly
		states.update_spatial_timed(1, spatial(FPW, START.x + SPEED * i * 0.1, START.y, START.z, Vector3(SPEED, 0, 0)), host, made + 0.02)
		states.advance(made + 0.05)
		last = states.get_values()[0]
	var truth := START.x + SPEED * (99 * 0.1 + 0.05)
	check(absf(truth - last) < 8.0, "the entity is still where it should be (%.2f m off)" % (truth - last))


func silent_host() -> void:
	print("-- a host that says nothing more")
	var states := SenEntityStates.new()
	states.track_id(1, null)
	states.track_id(2, null)
	states.update_spatial(1, spatial(FPW, START.x, START.y, START.z, Vector3(SPEED, 0, 0)), 10.0)
	states.update_spatial(2, spatial(FPW, START.x, START.y, START.z), 10.0) # stands
	states.advance(610.0)
	check(absf(states.get_values()[0] - START.x - SPEED * 600.0) < 1.0, "without a limit it flies on: 150 km in ten minutes")
	check(states.get_flags()[0] == SenEntityStates.FLAG_SPATIAL, "and is not marked")
	states.max_age = 12.0
	states.advance(610.0)
	check(absf(states.get_values()[0] - START.x - SPEED * 12.0) < 1.0, "with a limit of 12 s it stays where it was after 12 s")
	check(states.get_flags()[0] == SenEntityStates.FLAG_SPATIAL | SenEntityStates.FLAG_STALE, "and is marked")
	check(states.get_flags()[1] == SenEntityStates.FLAG_SPATIAL, "one that stands is not: it has nothing to say")
	check(states.get_stats().stale == 1, "the count says one")
	states.update_spatial(1, spatial(FPW, START.x + 5.0, START.y, START.z, Vector3(SPEED, 0, 0)), 611.0)
	states.advance(611.5)
	check(states.get_flags()[0] == SenEntityStates.FLAG_SPATIAL, "an update brings it back")


func repeats_and_nowhere() -> void:
	print("-- repeats and the centre of the Earth")
	var states := SenEntityStates.new()
	states.track_id(1, null)
	check(not states.update_spatial(1, spatial(FPW, 0, 0, 0), 1.0) and not states.has_spatial(1), "an update at the Earth's centre is no place")
	var s := spatial(FPW, START.x, START.y, START.z, Vector3(SPEED, 0, 0))
	check(states.update_spatial(1, s, 10.0), "the first update counts")
	check(not states.update_spatial(1, s, 10.5), "the same again does not")
	states.advance(11.0)
	check(absf(states.get_values()[0] - START.x - SPEED) < 0.01, "and does not pull the entity back")
	check(states.get_update(1).velocity.is_equal_approx(Vector3(SPEED, 0, 0)) and states.get_update(1).time == 10.0, "get_update gives the host's words")
	check(states.get_algorithm(1) == FPW, "and get_algorithm its algorithm")


func turn() -> void:
	print("-- a turn of 2 g with rates (RVW)")
	var states := SenEntityStates.new()
	states.smoothing = false
	var exact := circle(states)
	print("   not smoothed: off the circle by at most %.3f m, heading by %.3f degrees" % [exact[0], exact[1]])
	check(exact[0] < 0.05, "it stays on the circle")
	check(exact[1] < 0.05, "and turns with it")
	states.smoothing = true
	var smooth := circle(states)
	print("   smoothed: %.3f m, %.3f degrees" % [smooth[0], smooth[1]])
	check(smooth[0] < 1.0 and smooth[1] < 0.05, "smoothed it cuts the turn by less than a metre")


## A circle of 2 km radius in the x-y plane at 200 m/s: 0.1 rad/s about z (body z with psi = heading, theta = phi = 0). Returns the
## most it is off (m) and its heading is off (degrees).
func circle(states: SenEntityStates) -> PackedFloat64Array:
	states.clear()
	states.track_id(1, null)
	var radius := 2000.0
	var rate := 0.1
	var worst := 0.0
	var worst_heading := 0.0
	for frame in 60 * 6:
		var now := 10.0 + frame / 60.0
		if frame % 6 == 0:
			var a := rate * (now - 10.0)
			var velocity := Vector3(-sin(a), cos(a), 0) * radius * rate
			var acceleration := Vector3(-cos(a), -sin(a), 0) * radius * rate * rate
			states.update_spatial(1, spatial(RVW, START.x + radius * cos(a), START.y + radius * sin(a), START.z, velocity,
				Vector3(a + PI / 2.0, 0, 0), Vector3(0, 0, rate), acceleration), now)
		states.advance(now)
		var v := states.get_values()
		var a_now := rate * (now - 10.0)
		if frame > 60:
			worst = maxf(worst, Vector2(v[0] - START.x - radius * cos(a_now), v[1] - START.y - radius * sin(a_now)).length())
			worst_heading = maxf(worst_heading, absf(angle_difference(v[3], a_now + PI / 2.0)))
	return PackedFloat64Array([worst, rad_to_deg(worst_heading)])


func nodes() -> void:
	print("-- the nodes")
	var states := SenEntityStates.new()
	var node := Node3D.new()
	node.visible = false
	root.add_child(node)
	states.track_id(1, node)
	# Heading along ECEF +y (psi 90 degrees), level, at 100 m along x from the origin
	states.update_spatial(1, spatial(0, START.x + 100.0, START.y, START.z, Vector3.ZERO, Vector3(PI / 2.0, 0, 0)), 1.0)
	states.advance(2.0)
	states.place(START.x, START.y, START.z, Basis.IDENTITY)
	check(node.visible, "placed nodes are shown")
	check(node.global_position.is_equal_approx(Vector3(100, 0, 0)), "at the place, from the origin, in doubles")
	check((-node.global_basis.z).is_equal_approx(Vector3(0, 1, 0)), "its -Z looks where the entity heads")
	check(node.global_basis.x.is_equal_approx(Vector3(-1, 0, 0)), "its +X is the entity's right")
	check(node.global_basis.y.is_equal_approx(Vector3(0, 0, -1)), "its +Y is the entity's up")
	states.set_shown(0, START.x, START.y + 5.0, START.z, 0, 0, 0)
	states.place(START.x, START.y, START.z, Basis.IDENTITY)
	check(node.global_position.is_equal_approx(Vector3(0, 5, 0)), "set_shown changes what is placed")
	node.free()
	states.place(START.x, START.y, START.z, Basis.IDENTITY)
	check(true, "a node that is gone does no harm")
	states.untrack(1)
	check(states.size() == 0 and not states.has(1), "untrack forgets")


func speed() -> void:
	print("-- 1000 entities")
	var states := SenEntityStates.new()
	var holder := Node3D.new()
	root.add_child(holder)
	for i in 1000:
		var node := Node3D.new()
		holder.add_child(node)
		states.track_id(i + 1, node)
	var total_update := 0
	var total_advance := 0
	var total_place := 0
	for frame in 300:
		var now := 10.0 + frame / 60.0
		if frame % 6 == 0:
			var t := Time.get_ticks_usec()
			for i in 1000:
				states.update_spatial(i + 1, spatial(RVW, START.x + i * 50.0 + 200.0 * (now - 10.0), START.y, START.z, Vector3(200, 0, 0),
					Vector3(0.3, 0.1, 0), Vector3(0, 0, 0.05), Vector3(0, 1, 0)), now)
			total_update += Time.get_ticks_usec() - t
		var t0 := Time.get_ticks_usec()
		states.advance(now)
		var t1 := Time.get_ticks_usec()
		states.place(START.x, START.y, START.z, Basis.IDENTITY)
		total_advance += t1 - t0
		total_place += Time.get_ticks_usec() - t1
	print("   per frame: dead reckoning %.3f ms, placing %.3f ms; 1000 updates from dictionaries %.3f ms" % [
		total_advance / 300000.0, total_place / 300000.0, total_update / 50000.0])
	check(total_advance / 300000.0 < 2.0, "dead reckoning 1000 entities takes under 2 ms a frame")
	holder.free()
