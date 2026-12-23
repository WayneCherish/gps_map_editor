# HiL Map Format (`.hdmap`) Specification

**Version**: `hil_map_v1`  
**Date**: 2026-12-23  
**Purpose**: Three-way map synchronization between Docker, map editor, and Orin

## Overview

The `.hdmap` format is a YAML-compatible extension of the existing waypoint format, designed for Hardware-in-the-Loop (HiL) consistency verification. It adds metadata to prove that all three systems (Docker simulation, map editor, Orin lower computer) loaded the **exact same map**.

## File Structure

```yaml
format_version: hil_map_v1        # Required: identifies this as .hdmap format
scene_id: <unique_scene_id>       # Required: scene identifier for UDP sync
checksum: sha256:<64_hex_chars>   # Required: geometry fingerprint
name: <map_name>
project: {...}                    # Optional: project metadata
basemap: {...}                    # Optional: tile map configuration
projection: {...}                 # Required: ENU origin
pois: [...]                       # Optional: points of interest
segments: [...]                   # Required: trajectory segments
```

## Metadata Fields

### `format_version`
- **Type**: string
- **Value**: `hil_map_v1`
- **Purpose**: Distinguishes `.hdmap` from legacy `.yaml` (which uses `format_version: "1.0"`)

### `scene_id`
- **Type**: string
- **Purpose**: Unique identifier for the map scene, used in UDP `GLOBAL_TRAJ` messages for three-way sync
- **Default**: Derived from `project.id` or file stem if not set
- **Example**: `rtk_demo_3km`, `demo_waypoints_debug_match1212`

### `checksum`
- **Type**: string (format: `sha256:<64_hex_chars>`)
- **Purpose**: Geometry fingerprint for verifying all three systems loaded the same map
- **Algorithm**: SHA256 over canonicalised segment geometry (see below)
- **Stability**: Recomputed by the conversion script; preserved as-is by the C++ editor on save (stale checksum after edit is a useful sync-needed signal)

## Checksum Algorithm

The checksum is computed over the **trajectory geometry only**, excluding metadata (name, basemap, project, guidance columns) so that cosmetic edits don't change the checksum.

### Canonical Form

For each segment, build a string:
```
id=<segment_id>|direction=<direction>|speed_limit_mps=<float>|frame=<frame>|points=<count>|(<x>,<y>)|(<x>,<y>)|...
```

Where:
- `segment_id`: string (e.g., `egress_parking`)
- `direction`: `forward`, `backward`, or `bidirectional`
- `speed_limit_mps`: float with 6 decimal places
- `frame`: typically `local`
- `points`: count of points in the segment
- `(x,y)`: each point as `(<x>,<y>)` with 6 decimal places

Concatenate all segments with `\n` separators, then compute SHA256.

### Python Reference Implementation

See `tools/yaml_to_hdmap.py:compute_checksum()`.

### C++ Implementation

Not yet implemented. The C++ editor preserves the checksum as-is (does not recompute on save). If recomputation is needed, implement the same algorithm as the Python script.

## Usage

### Converting Legacy YAML to `.hdmap`

```bash
# Dry-run (preview what would be converted)
python3 tools/yaml_to_hdmap.py --dry-run map/demo_waypoints.yaml

# Convert (generates .hdmap alongside original .yaml)
python3 tools/yaml_to_hdmap.py map/demo_waypoints.yaml

# Convert with backup
python3 tools/yaml_to_hdmap.py --backup-dir map/backup map/demo_waypoints.yaml

# Convert multiple files
python3 tools/yaml_to_hdmap.py map/*.yaml
```

### Loading `.hdmap` in the Editor

```bash
./build-debug/gps_map_editor map/demo_waypoints.hdmap
```

Inside the editor:
```
:map fingerprint
```

Displays:
```
map: map/demo_waypoints.hdmap | format: hil_map_v1 | scene_id: rtk_demo_3km | checksum: sha256:5baef87d... | routes: 22 | points: 1972
```

## Three-Way Sync Verification

### Docker (Upper Computer)
1. Load `.hdmap` in the simulator
2. Extract `scene_id` and `checksum` from the loaded map
3. Include them in `GLOBAL_TRAJ` UDP messages to Orin

### Map Editor
1. Load `.hdmap` file
2. Run `:map fingerprint` to display metadata
3. Manually verify or script-extract checksum for logging

### Orin (Lower Computer)
1. Receive `GLOBAL_TRAJ` message with `scene_id` and `checksum`
2. Load local `.hdmap` file
3. Compute or extract checksum
4. Compare with received checksum; log warning if mismatch

## Benefits

1. **Debugging**: When trajectories diverge, checksum comparison immediately tells you if the issue is map loading or algorithm execution
2. **CI/CD**: Automated tests can verify map integrity before running simulations
3. **Version Control**: Checksum changes when geometry changes, making git diffs more meaningful
4. **Backward Compatible**: Legacy `.yaml` files still work; `.hdmap` is opt-in

## Migration Guide

### From `.yaml` to `.hdmap`

1. Back up original YAML:
   ```bash
   mkdir -p map/backup
   cp map/*.yaml map/backup/
   ```

2. Convert:
   ```bash
   python3 tools/yaml_to_hdmap.py map/*.yaml
   ```

3. Verify:
   ```bash
   # Check checksums match
   python3 -c "import yaml, sys; sys.path.insert(0,'tools'); from yaml_to_hdmap import compute_checksum; doc=yaml.safe_load(open('map/demo_waypoints.hdmap')); print(compute_checksum(doc) == doc['checksum'])"
   ```

4. Update Docker/Orin configurations to load `.hdmap` instead of `.yaml`

### Keeping `.yaml` for Legacy Tools

Both formats can coexist. The `.yaml` files remain unchanged; `.hdmap` files are generated alongside them. Update only the systems that need three-way sync (Docker, Orin) to use `.hdmap`.

## Future Extensions

Potential additions for `hil_map_v2`:
- Per-segment checksums (for partial map updates)
- Timestamp field (for tracking map versions)
- Author/metadata block
- Compression (if file size becomes an issue)

## References

- Original waypoint format: `src/io/yaml_io.cpp`
- Conversion script: `tools/yaml_to_hdmap.py`
- C++ reader/writer: `src/io/yaml_io.cpp:readYaml()`, `writeYaml()`
- Map editor command: `src/app/application.cpp` (`:map fingerprint`)
