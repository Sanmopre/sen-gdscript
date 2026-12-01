## Live Sen object browser.
## - Lists every object matching a query, with live property values.
## - Calls methods (arguments as a JSON array) and logs results and events.
## - Draws shapes.Shape objects (from the Sen "shapes" example) using the generated typed proxies.
extends Control

const DEFAULT_QUERY := "SELECT * FROM my.tutorial"

var sen: SenClient
var sub: SenSubscription
var selected: SenObject

var _query: LineEdit
var _status: Label
var _objects: Tree
var _props: Tree
var _methods: OptionButton
var _args: LineEdit
var _log: RichTextLabel
var _canvas: ShapeCanvas
var _prop_items := {}  # StringName -> TreeItem


func _ready() -> void:
	sen = get_node_or_null("/root/Sen") as SenClient
	if sen == null:
		sen = SenClient.new()
		sen.name = "SenClient"
		add_child(sen)
	_build_ui()
	sen.log.connect(func(level, msg): _log_line(msg, ["gray", "orange", "red"][clampi(level, 0, 2)]))
	sen.error.connect(func(msg): _log_line("kernel error: " + msg, "red"))
	if not sen.is_running():
		sen.start()
	_open_query()


func _process(_delta: float) -> void:
	_status.text = "kernel %s | %d objects" % ["running" if sen.is_running() else "stopped", sub.size() if sub else 0]


# ---------------------------------------------------------------------------------------------
# Subscription
# ---------------------------------------------------------------------------------------------

func _open_query() -> void:
	if sub:
		sub.close()
	_objects.clear()
	_objects.create_item()
	_select(null)
	sub = sen.open(_query.text)
	sub.object_added.connect(_on_added)
	sub.object_removed.connect(_on_removed)
	sub.error.connect(func(msg): _log_line("query error: " + msg, "red"))
	_log_line("opened: " + _query.text, "cyan")


func _on_added(obj: SenObject) -> void:
	var item := _objects.create_item(_objects.get_root())
	item.set_text(0, obj.name)
	item.set_text(1, obj.sen_class)
	item.set_metadata(0, obj)
	obj.event_received.connect(func(n, a): _log_line("%s ⚡ %s%s" % [obj.name, n, a], "yellow"))
	_canvas.track(obj)
	_log_line("+ %s (%s)" % [obj.name, obj.sen_class], "green")


func _on_removed(obj: SenObject) -> void:
	var item := _objects.get_root().get_first_child() if _objects.get_root() else null
	while item:
		if item.get_metadata(0) == obj:
			item.free()
			break
		item = item.get_next()
	if selected == obj:
		_select(null)
	_canvas.untrack(obj)
	_log_line("- %s" % obj.name, "orange")


# ---------------------------------------------------------------------------------------------
# Selection / properties
# ---------------------------------------------------------------------------------------------

func _select(obj: SenObject) -> void:
	if selected and selected.property_changed.is_connected(_on_prop_changed):
		selected.property_changed.disconnect(_on_prop_changed)
	selected = obj
	_props.clear()
	_prop_items.clear()
	_methods.clear()
	var root := _props.create_item()
	if obj == null:
		return
	var desc := obj.describe()
	for p in desc.get("properties", []):
		var it := _props.create_item(root)
		it.set_text(0, p["name"] + (" ✎" if p["writable"] else ""))
		it.set_tooltip_text(0, "%s\n%s" % [p["type"]["name"], p["description"]])
		it.set_text(1, str(obj.get_property(p["name"])))
		_prop_items[StringName(p["name"])] = it
	for m in desc.get("methods", []):
		var sig := PackedStringArray()
		for a in m["args"]:
			sig.append("%s: %s" % [a["name"], a["type"]["name"]])
		_methods.add_item("%s(%s)" % [m["name"], ", ".join(sig)])
		_methods.set_item_metadata(_methods.item_count - 1, m["name"])
	obj.property_changed.connect(_on_prop_changed)


func _on_prop_changed(name: StringName, value: Variant) -> void:
	if _prop_items.has(name):
		_prop_items[name].set_text(1, str(value))


func _call_selected() -> void:
	if selected == null or _methods.selected < 0:
		return
	var method: String = _methods.get_item_metadata(_methods.selected)
	var args = JSON.parse_string(_args.text if _args.text.strip_edges() != "" else "[]")
	if not args is Array:
		_log_line("arguments must be a JSON array, e.g. [3, 4]", "red")
		return
	_log_line("→ %s.%s%s" % [selected.name, method, args], "cyan")
	var call := selected.call_method(method, args)
	await call.completed
	if call.ok:
		_log_line("← %s = %s" % [method, call.result], "green")
	else:
		_log_line("← %s failed: %s" % [method, call.error], "red")


# ---------------------------------------------------------------------------------------------
# UI
# ---------------------------------------------------------------------------------------------

func _log_line(text: String, color: String = "white") -> void:
	_log.append_text("[color=%s]%s[/color]\n" % [color, text])


func _build_ui() -> void:
	set_anchors_preset(PRESET_FULL_RECT)
	var margin := MarginContainer.new()
	margin.set_anchors_preset(PRESET_FULL_RECT)
	for side in ["left", "right", "top", "bottom"]:
		margin.add_theme_constant_override("margin_" + side, 8)
	add_child(margin)
	var vbox := VBoxContainer.new()
	margin.add_child(vbox)

	var top := HBoxContainer.new()
	vbox.add_child(top)
	_query = LineEdit.new()
	_query.text = DEFAULT_QUERY
	_query.size_flags_horizontal = SIZE_EXPAND_FILL
	_query.text_submitted.connect(func(_t): _open_query())
	top.add_child(_query)
	var open := Button.new()
	open.text = "Open"
	open.pressed.connect(_open_query)
	top.add_child(open)
	_status = Label.new()
	top.add_child(_status)

	var split := HSplitContainer.new()
	split.size_flags_vertical = SIZE_EXPAND_FILL
	vbox.add_child(split)

	_objects = Tree.new()
	_objects.columns = 2
	_objects.hide_root = true
	_objects.column_titles_visible = true
	_objects.set_column_title(0, "Object")
	_objects.set_column_title(1, "Class")
	_objects.custom_minimum_size = Vector2(300, 0)
	_objects.item_selected.connect(func(): _select(_objects.get_selected().get_metadata(0)))
	split.add_child(_objects)

	var right := VSplitContainer.new()
	split.add_child(right)
	var upper := HSplitContainer.new()
	upper.size_flags_vertical = SIZE_EXPAND_FILL
	right.add_child(upper)

	var detail := VBoxContainer.new()
	detail.size_flags_horizontal = SIZE_EXPAND_FILL
	upper.add_child(detail)
	_props = Tree.new()
	_props.columns = 2
	_props.hide_root = true
	_props.column_titles_visible = true
	_props.set_column_title(0, "Property")
	_props.set_column_title(1, "Value")
	_props.size_flags_vertical = SIZE_EXPAND_FILL
	detail.add_child(_props)
	var call_row := HBoxContainer.new()
	detail.add_child(call_row)
	_methods = OptionButton.new()
	_methods.size_flags_horizontal = SIZE_EXPAND_FILL
	call_row.add_child(_methods)
	_args = LineEdit.new()
	_args.placeholder_text = "[3, 4]"
	_args.custom_minimum_size = Vector2(120, 0)
	call_row.add_child(_args)
	var call_btn := Button.new()
	call_btn.text = "Call"
	call_btn.pressed.connect(_call_selected)
	call_row.add_child(call_btn)

	_canvas = ShapeCanvas.new()
	_canvas.custom_minimum_size = Vector2(320, 240)
	upper.add_child(_canvas)

	_log = RichTextLabel.new()
	_log.bbcode_enabled = true
	_log.scroll_following = true
	_log.custom_minimum_size = Vector2(0, 160)
	right.add_child(_log)


## Draws shapes.Shape objects through the generated typed proxies (res://sen_types/examples).
class ShapeCanvas extends Control:
	const REGISTRY := "res://sen_types/examples/sen_type_registry.gd"
	const COLORS := [Color.RED, Color.GREEN, Color.DODGER_BLUE]
	var shapes := {}  # SenObject -> SenObjectProxy

	func track(obj: SenObject) -> void:
		if not obj.is_a("shapes.Shape") or not ResourceLoader.exists(REGISTRY):
			return
		var proxy = load(REGISTRY).wrap(obj)
		shapes[obj] = proxy
		proxy.position_changed.connect(func(_v): queue_redraw())
		proxy.color_changed.connect(func(_v): queue_redraw())

	func untrack(obj: SenObject) -> void:
		shapes.erase(obj)
		queue_redraw()

	func _gui_input(event: InputEvent) -> void:
		# click a shape to toggle its writable "frozen" property
		if event is InputEventMouseButton and event.pressed:
			for proxy in shapes.values():
				if _to_screen(proxy.position).distance_to(event.position) < 20:
					proxy.set_frozen(not proxy.frozen)

	func _to_screen(p) -> Vector2:
		return Vector2(p.x, p.y) / 100.0 * size

	func _draw() -> void:
		draw_rect(Rect2(Vector2.ZERO, size), Color(0.08, 0.08, 0.1))
		for proxy in shapes.values():
			var pos: Vector2 = _to_screen(proxy.position)
			var col: Color = COLORS[clampi(proxy.color, 0, 2)]
			var geo: Dictionary = proxy.geometry
			match geo.get("type", ""):
				"shapes.Circle":
					draw_circle(pos, 14, col)
				"shapes.Rectangle":
					draw_rect(Rect2(pos - Vector2(16, 10), Vector2(32, 20)), col)
				_:
					draw_colored_polygon(PackedVector2Array([pos + Vector2(0, -16), pos + Vector2(14, 10), pos + Vector2(-14, 10)]), col)
			draw_string(get_theme_default_font(), pos + Vector2(18, 4), proxy.get_object_name() + (" (frozen)" if proxy.frozen else ""))
