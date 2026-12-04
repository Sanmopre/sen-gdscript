## Integration test against a real recording. Run with: tools/test_replay.sh <recording dir>
extends SceneTree

const REGISTRY := "res://sen_types/fom/sen_type_registry.gd"
var failures := 0


func check(cond: bool, what: String) -> void:
	if cond:
		print("  PASS ", what)
	else:
		failures += 1
		printerr("  FAIL ", what)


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
	print("== a400 recording test")
	var sen := root.get_node_or_null("Sen") as SenClient
	if sen == null:
		sen = SenClient.new()
		root.add_child(sen)
	# -- --fom=<dir>: also load the RPR FOM at runtime (remote objects of locally known classes then use the
	# extension's generic proxies)
	for a in OS.get_cmdline_user_args():
		if a.begins_with("--fom="):
			var fom := a.get_slice("=", 1)
			sen.stop()
			sen.fom_dirs = PackedStringArray([fom + "/base", fom + "/rpr", fom + "/netn", fom + "/link16"])
			sen.fom_mappings = PackedStringArray([fom + "/mapping/mapping.xml", fom + "/mapping/weather.xml"])
			print("   FOM loaded at runtime from ", fom)
	check(sen.start() == OK, "kernel started")

	var sub := sen.open("SELECT * FROM ig.result")
	check(await wait_until(func(): return sub.find_by_name("A400M_GAF_1") != null, 20.0), "A400M_GAF_1 discovered")
	await wait_until(func(): return sub.size() >= 4, 10.0)
	var classes := {}
	for o in sub.get_objects():
		classes[o.sen_class] = classes.get(o.sen_class, 0) + 1
	print("   objects on ig.result: ", sub.size(), " by class: ", classes)

	var a400: SenObject = sub.find_by_name("A400M_GAF_1")
	if a400 == null:
		quit(1)
		return
	print("   lineage: ", a400.get_class_lineage())
	print("   property names: ", a400.get_property_names())

	# --- untyped access
	var props := a400.get_properties()
	for k in props:
		print("   %s = %s" % [k, str(props[k]).left(160)])
	var spatial = a400.get_property("spatial")
	check(spatial is Dictionary and spatial.has("value"), "spatial is a variant Dictionary (type %s)" % (spatial.get("type") if spatial is Dictionary else "?"))

	var updates := {}
	a400.property_changed.connect(func(n, _v): updates[n] = updates.get(n, 0) + 1)
	await wait_until(func(): return updates.get(&"spatial", 0) >= 5, 10.0)
	check(updates.get(&"spatial", 0) >= 5, "spatial updates streamed (%s)" % [updates])

	# --- typed access through the classes generated from the FOMs
	check(ResourceLoader.exists(REGISTRY), "FOM registry generated")
	var registry = load(REGISTRY)
	var aircraft = registry.wrap(a400)
	print("   typed proxy: ", aircraft)
	check(aircraft.get_sen_class() == "rpr.Aircraft", "wrapped as rpr.Aircraft proxy")
	check(aircraft is SenRprPhysicalV20.Aircraft, "proxy is SenRprPhysicalV20.Aircraft")
	var et = aircraft.entityType
	check(et is SenRprBaseV20.EntityTypeStruct, "entityType is typed EntityTypeStruct: %s" % [et])
	var eid = aircraft.entityIdentifier
	check(eid is SenRprBaseV20.EntityIdentifierStruct, "entityIdentifier typed: %s" % [eid])
	var marking = aircraft.get("marking")
	print("   marking: ", marking)
	var force = aircraft.get("forceIdentifier")
	print("   forceIdentifier: ", force, " (enum key)")

	var sp = aircraft.spatial
	var variant_cls = registry.get_generated(sp.get("type", ""))
	print("   spatial variant type: ", sp.get("type"), " -> generated: ", variant_cls)
	var spatial_type = registry.get_generated("rpr.SpatialVariantStruct")
	if spatial_type != null:
		var typed_spatial = spatial_type.typed_value(sp)
		print("   typed spatial value: ", typed_spatial)
		check(typed_spatial is SenStruct, "spatial value converts to a typed struct (%s)" % [typed_spatial.get("SEN_TYPE") if typed_spatial is Object else typeof(typed_spatial)])

	var typed_updates := [0]
	aircraft.spatial_changed.connect(func(_v): typed_updates[0] += 1)
	await wait_until(func(): return typed_updates[0] >= 3, 10.0)
	check(typed_updates[0] >= 3, "typed spatial_changed signal (%d)" % typed_updates[0])

	# --- the expendables (chaff)
	print("   waiting for chaff (rpr.Expendables) to be released...")
	var t0 := Time.get_ticks_msec()
	await wait_until(func(): return sub.find_by_class("rpr.Expendables").size() > 0, 110.0)
	var expendables := sub.find_by_class("rpr.Expendables")
	print("   expendables after %.1fs: %d" % [(Time.get_ticks_msec() - t0) / 1000.0, expendables.size()])
	check(expendables.size() > 0, "chaff (rpr.Expendables) discovered")
	await wait_until(func(): return sub.find_by_class("rpr.Expendables").size() >= 20, 30.0)
	print("   expendables now: ", sub.find_by_class("rpr.Expendables").size(), ", aircraft: ", sub.find_by_class("rpr.Aircraft").size())
	if expendables.size() > 0:
		var chaff = registry.wrap(expendables[0])
		print("   ", chaff, " entityType=", chaff.entityType)
		check(chaff.get_sen_class() == "rpr.Expendables", "chaff wrapped as rpr.Expendables proxy")

	sub.close()
	sen.stop()
	print("== done, failures: ", failures)
	quit(1 if failures > 0 else 0)
