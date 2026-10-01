"""Runs sen-gdgen on the fixture and checks the shape of what it writes.

stdlib only, so the generator tests do not need Godot. Usage: check_generated.py <sen-gdgen> <fixture.stl> <out-dir>
"""

import shutil
import subprocess
import sys
from pathlib import Path

# relative path -> (class_name, extends, kind)
EXPECTED = {
    "test/gd/direction.gd": ("TestGdDirection", "RefCounted", "enum"),
    "test/gd/point.gd": ("TestGdPoint", "RefCounted", "struct"),
    "test/gd/point3d.gd": ("TestGdPoint3D", "TestGdPoint", "struct"),
    "test/gd/path.gd": ("TestGdPath", "RefCounted", "sequence"),
    "test/gd/maybe_direction.gd": ("TestGdMaybeDirection", "RefCounted", "optional"),
    "test/gd/object_id.gd": ("TestGdObjectId", "RefCounted", "alias"),
    "test/gd/altitude.gd": ("TestGdAltitude", "RefCounted", "quantity"),
    "test/gd/range.gd": ("TestGdRange", "RefCounted", "quantity"),
    "test/gd/ping.gd": ("TestGdPing", "RefCounted", "struct"),
    "test/gd/shape.gd": ("TestGdShape", "RefCounted", "variant"),
    "test/gd/locatable.gd": ("TestGdLocatable", "SenObject", "class"),
    "test/gd/sensor.gd": ("TestGdSensor", "TestGdLocatable", "class"),
}


def fail(message: str) -> None:
    print(f"FAIL: {message}")
    sys.exit(1)


def main() -> None:
    generator, fixture, out_dir = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3])
    shutil.rmtree(out_dir, ignore_errors=True)
    subprocess.run([generator, "stl", str(fixture), "-o", str(out_dir)], check=True)

    written = {p.relative_to(out_dir).as_posix() for p in out_dir.rglob("*.gd")}
    expected = set(EXPECTED) | {"sen_registry.gd"}
    if written != expected:
        fail(f"unexpected file set\n  missing: {sorted(expected - written)}\n  extra: {sorted(written - expected)}")

    for rel, (class_name, base, kind) in EXPECTED.items():
        lines = (out_dir / rel).read_text().splitlines()
        if lines[1] != f"class_name {class_name}":
            fail(f"{rel}: line 2 is {lines[1]!r}")
        if lines[2] != f"extends {base}":
            fail(f"{rel}: line 3 is {lines[2]!r}")
        if f'\treturn "{kind}"' not in lines:
            fail(f"{rel}: sen_kind() does not return {kind!r}")

    point = (out_dir / "test/gd/point.gd").read_text().splitlines()
    if point[3] != "## A point on the ground.":
        fail(f"point.gd: doc comment is {point[3]!r}")

    # Members reach the scripts with their GDScript names and their Sen names on the wire.
    sensor = (out_dir / "test/gd/sensor.gd").read_text()
    for needle in [
        "signal reading(value: float)",
        "signal alarm(level: int, where: TestGdPoint, towards: TestGdDirection.Value)",
        "signal last_seen_changed(value: String)",
        "var last_seen: String:",
        '\t\t"lastSeen":',
        "var range_: int:",  # reserved name, guarded
        "signal range_changed(value: int)",
        "func set_heading(value: TestGdDirection.Value) -> bool:",
        "func rename(label_: String) -> bool:",  # argument would shadow the property
        "func history(count: int) -> Array[TestGdPoint]:",
        "\tawait _sen_invoke(\"reset\", [])",
    ]:
        if needle not in sensor:
            fail(f"sensor.gd has no {needle!r}")
    for absent in ["func set_counter", "func heartbeat", "signal serial_changed"]:
        if absent in sensor:
            fail(f"sensor.gd has {absent!r}")  # read-only, local-only, static

    point3d = (out_dir / "test/gd/point3d.gd").read_text()
    if "\tsuper._sen_read(wire)" not in point3d or '\tz = float(wire["z"])' not in point3d:
        fail("point3d.gd does not read its parent's fields and its own")

    registry = (out_dir / "sen_registry.gd").read_text()
    for rel in EXPECTED:
        entry = f'preload("{rel}")'
        if entry not in registry:
            fail(f"registry has no {entry}")
    if '\t"test.gd.Sensor": preload("test/gd/sensor.gd"),' not in registry.splitlines():
        fail("registry entry for test.gd.Sensor is malformed")

    print(f"OK: {len(EXPECTED)} types")


if __name__ == "__main__":
    main()
