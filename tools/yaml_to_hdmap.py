#!/usr/bin/env python3
"""Convert the rtk_demos waypoint YAML format to the HiL ``.hdmap`` format.

The ``.hdmap`` format is intentionally YAML-compatible so the existing C++
parser keeps working. It only adds the metadata the HiL three-way sync needs
to prove that Docker, the map editor and Orin all loaded the same map:

  * ``format_version: hil_map_v1``
  * ``scene_id``    - a unique scene identifier (defaults to the project id or
                      the file stem)
  * ``checksum``    - ``sha256:<hex>`` over the canonicalised segment geometry

Usage:
    python3 tools/yaml_to_hdmap.py map/demo_waypoints.yaml
    python3 tools/yaml_to_hdmap.py --in-place map/*.yaml
    python3 tools/yaml_to_hdmap.py --backup-dir map/backup map/demo_waypoints.yaml

The script is idempotent: re-running it on an already-converted ``.hdmap``
recomputes the checksum and leaves the rest untouched.
"""

from __future__ import annotations

import argparse
import hashlib
import re
import shutil
import sys
from pathlib import Path
from typing import Any

try:
    import yaml
except ImportError:  # pragma: no cover
    sys.stderr.write("error: PyYAML is required (pip install pyyaml)\n")
    raise


HIL_FORMAT_VERSION = "hil_map_v1"
CHECKSUM_PREFIX = "sha256:"


def _fmt_number(value: Any) -> str:
    """Render a number the same way regardless of source precision.

    Coordinates are stored with full double precision in the YAML; the
    checksum must be stable across round-trips, so we normalise to 6 decimal
    places (micrometre-level) before hashing.
    """
    if value is None:
        return "null"
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, int):
        return str(value)
    if isinstance(value, float):
        return f"{value:.6f}"
    return str(value)


def _canonical_segment(segment: dict[str, Any]) -> str:
    """Stable string representation of one segment for checksum hashing."""
    parts: list[str] = []
    parts.append("id=" + str(segment.get("id", "")))
    parts.append("direction=" + str(segment.get("direction", "")))
    parts.append("speed_limit_mps=" + _fmt_number(segment.get("speed_limit_mps")))
    parts.append("frame=" + str(segment.get("frame", "")))
    points = segment.get("points") or []
    parts.append(f"points={len(points)}")
    for point in points:
        if not isinstance(point, dict):
            continue
        parts.append(
            f"({ _fmt_number(point.get('x')) },{ _fmt_number(point.get('y')) })"
        )
    return "|".join(parts)


def compute_checksum(document: dict[str, Any]) -> str:
    """SHA256 over the canonicalised segment geometry.

    Only the fields that affect the trajectory are hashed: segment id,
    direction, speed limit, frame and the (x, y) point list. Metadata such as
    ``name``, ``basemap``, ``project`` or per-point guidance columns are
    deliberately excluded so that cosmetic edits do not change the checksum.
    """
    segments = document.get("segments") or []
    hasher = hashlib.sha256()
    hasher.update(f"format={HIL_FORMAT_VERSION}\n".encode("utf-8"))
    for segment in segments:
        if not isinstance(segment, dict):
            continue
        hasher.update(_canonical_segment(segment).encode("utf-8"))
        hasher.update(b"\n")
    return CHECKSUM_PREFIX + hasher.hexdigest()


def derive_scene_id(document: dict[str, Any], source_path: Path) -> str:
    """Pick a stable scene identifier from the document or the file name."""
    project = document.get("project") or {}
    if isinstance(project, dict):
        project_id = project.get("id")
        if isinstance(project_id, str) and project_id.strip():
            return project_id.strip()
    name = document.get("name")
    if isinstance(name, str) and name.strip():
        return name.strip()
    return source_path.stem


def convert(document: dict[str, Any], source_path: Path) -> dict[str, Any]:
    """Return a new dict with the ``.hdmap`` metadata applied."""
    out: dict[str, Any] = dict(document)
    out["format_version"] = HIL_FORMAT_VERSION
    out.setdefault("scene_id", derive_scene_id(document, source_path))
    # Always recompute so stale checksums never survive an edit.
    out["checksum"] = compute_checksum(out)
    # Re-order so the metadata block sits at the top of the file for humans.
    ordered: dict[str, Any] = {}
    for key in ("format_version", "scene_id", "checksum", "name"):
        if key in out:
            ordered[key] = out.pop(key)
    for key, value in out.items():
        ordered[key] = value
    return ordered


def dump(document: dict[str, Any]) -> str:
    """Serialise with a stable key order and full precision floats."""

    class _Dumper(yaml.SafeDumper):
        def ignore_aliases(self, data):  # type: ignore[override]
            return True

    def _represent_str(dumper, data):
        if "\n" in data:
            return dumper.represent_scalar("tag:yaml.org,2002:str", data, style="|")
        return dumper.represent_scalar("tag:yaml.org,2002:str", data)

    def _represent_list(dumper, data):
        # Keep guidance columns (azimuth_deg, curvature, etc.) in flow style
        # so they stay compact. But trajectory points must stay block-style:
        # one point per line, matching the original YAML format that the C++
        # editor parser expects.
        # Heuristic: if the list contains dicts with 'x'/'y' keys, it's points.
        is_points = (len(data) > 0 and isinstance(data[0], dict) 
                     and 'x' in data[0] and 'y' in data[0])
        if not is_points and len(data) > 10:
            return dumper.represent_sequence("tag:yaml.org,2002:seq", data, flow_style=True)
        return dumper.represent_sequence("tag:yaml.org,2002:seq", data, flow_style=False)

    _Dumper.add_representer(str, _represent_str)
    _Dumper.add_representer(list, _represent_list)
    return yaml.dump(
        document,
        Dumper=_Dumper,
        sort_keys=False,
        allow_unicode=True,
        width=1024,
        default_flow_style=False,
    )


def convert_file(
    source: Path,
    *,
    in_place: bool = False,
    backup_dir: Path | None = None,
    output: Path | None = None,
    dry_run: bool = False,
) -> Path:
    """Convert one ``.yaml`` file to ``.hdmap``.

    Returns the path that was written (or would have been written in dry-run).
    """
    if source.suffix not in (".yaml", ".yml"):
        raise ValueError(f"source must be a .yaml/.yml file, got: {source}")
    text = source.read_text(encoding="utf-8")
    document = yaml.safe_load(text)
    if not isinstance(document, dict):
        raise ValueError(f"{source}: expected a YAML mapping at the root")

    converted = convert(document, source)
    serialised = dump(converted)

    if dry_run:
        print(f"[dry-run] would convert {source}")
        print(f"  scene_id: {converted['scene_id']}")
        print(f"  checksum: {converted['checksum']}")
        print(f"  segments: {len(converted.get('segments') or [])}")
        points = sum(len(s.get('points') or []) for s in converted.get('segments') or [])
        print(f"  points:   {points}")
        return source

    if in_place:
        # Backup the original YAML before overwriting it.
        if backup_dir is not None:
            backup_dir.mkdir(parents=True, exist_ok=True)
            backup_path = backup_dir / source.name
            if not backup_path.exists():
                shutil.copy2(source, backup_path)
        # Write the converted content back to a .hdmap file alongside the
        # original. The original .yaml is left untouched unless --replace is
        # given (see main()).
        target = source.with_suffix(".hdmap")
        target.write_text(serialised, encoding="utf-8")
        return target

    if output is not None:
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_text(serialised, encoding="utf-8")
        return output

    target = source.with_suffix(".hdmap")
    target.write_text(serialised, encoding="utf-8")
    return target


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("sources", nargs="+", type=Path, help="input .yaml file(s)")
    parser.add_argument(
        "--in-place",
        action="store_true",
        help="write <stem>.hdmap next to each source (default behaviour)",
    )
    parser.add_argument(
        "--backup-dir",
        type=Path,
        default=None,
        help="copy each source YAML here before converting (skips if already present)",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=None,
        help="explicit output path (only valid with a single source)",
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="print what would be converted without writing anything",
    )
    args = parser.parse_args(argv)

    if args.output is not None and len(args.sources) != 1:
        parser.error("--output requires exactly one source")

    written: list[Path] = []
    for source in args.sources:
        if not source.exists():
            sys.stderr.write(f"error: {source}: no such file\n")
            return 2
        try:
            target = convert_file(
                source,
                in_place=args.in_place,
                backup_dir=args.backup_dir,
                output=args.output,
                dry_run=args.dry_run,
            )
        except Exception as exc:  # noqa: BLE001
            sys.stderr.write(f"error: {source}: {exc}\n")
            return 1
        written.append(target)
        if not args.dry_run:
            print(f"converted {source} -> {target}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
