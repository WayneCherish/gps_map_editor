# 分步验证指南（当前实现状态）

本文按“从构建到导出、再到 Autoware 加载”的顺序，给出每一步的**操作命令**、**可见预期**和**失败排查**。
所有命令默认从工程根目录执行：

```bash
cd /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor
export LD_LIBRARY_PATH="$PWD/.deps/root/usr/lib/x86_64-linux-gnu"   # 仅本地 cmake 需要
mkdir -p /tmp/gme_verify
SAMPLE="/home/wayne/.trae-cn/attachments/772d226e-d6d0-48fd-bbc9-ae4fb68dd664_312_cargo_01.csv"
```

注意：上传的 CSV 位于只读附件目录。**先在步骤 7 把工程另存到 `/tmp/gme_verify/map.geojson`**，后续导出会默认落在 `/tmp/gme_verify/`，否则写只读目录会报错。

步骤索引：

| 步骤 | 内容 |
| --- | --- |
| 1 | 构建与自动测试 |
| 2 | 启动并导入轨迹 |
| 3 | 验证首点 XY 与航向 |
| 4 | 编辑交互 |
| 5 | 文本命令与轨迹处理 |
| 6 | 撤销 / 重做完整性 |
| 7 | 保存 / 重载 GeoJSON 工程 |
| 8 | 加载并重存 rtk_demos YAML（主保存格式） |
| 9 | 导出中心线 CSV |
| 10 | 导出 Lanelet2 OSM 并检查结构 |
| 11 | 用 Lanelet2 库复载导出的地图 |
| 12 | Autoware 官方 map loader 验证（可选） |
| 13 | GIS 底图链路（本地瓦片源） |
| 14 | 离线 / 失败占位 |
| 15 | GUI 快捷键面板与点位属性 |
| 16 | 多线路导入、分别编辑与拼接 |
| 17 | 地图动态加载 / 切换 |
| 18 | project 元数据与轨迹状态往返 |
| 19 | 两点对齐虚构轨迹到真实瓦片地图 |

---

## 步骤 1：构建与自动测试

```bash
.deps/root/usr/bin/cmake -S . -B build-debug -DCMAKE_BUILD_TYPE=Debug
.deps/root/usr/bin/cmake --build build-debug -j4
.deps/root/usr/bin/ctest --test-dir build-debug --output-on-failure
./build-debug/gme_core_tests
```

预期：

- 构建输出 `[100%] Built target gps_map_editor`。
- CTest 显示 `100% tests passed`。
- 直接运行测试输出 `all tests passed`（测试内部校验 ENU 往返、首点 XY、航向、去重/重采样/平滑、撤销、原点稳定、四种格式（CSV / GeoJSON / OSM / YAML）往返、样本 1100 点/549.34 m）。

失败排查：本地 cmake 报缺 `librhash`/`libjsoncpp` 时，确认已导出 `LD_LIBRARY_PATH`。

---

## 步骤 2：启动并导入轨迹

需要图形会话（有 `DISPLAY`）：

```bash
cd /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor
SAMPLE="/home/wayne/.trae-cn/attachments/772d226e-d6d0-48fd-bbc9-ae4fb68dd664_312_cargo_01.csv"
./build-debug/gps_map_editor "$SAMPLE"
```

预期：

- 打开窗口，轨迹自动缩放到视野内。
- 顶部状态栏类似：
  `routes 1 | active #1 312_cargo_01 [work] | 1100 pts | length 549.34 m | width 3.50 m | speed 30.00 kph | forward`
- 橙色线为当前可编辑线路，浅蓝为左右边界，白点为节点。
- 底图：当前网络无法访问 OSM，瓦片区域显示灰色占位属**预期**（见步骤 13、14）。

按 `B` 可隐藏/显示底图，按 `R` 隐藏/显示其他线路，按 `F` 重新适应视野。

---

## 步骤 3：验证首点 XY 与航向

1. 左键点击最开头的节点（变红）。
2. 查看状态栏第二行：

```
selected #0 x 0.00 y 0.00 az <0~360>
```

预期：`x`、`y` 都是 `0.00`（首点即原点）；`az` 在 0–360 之间且与轨迹起始方向一致。

3. 再点最后一个节点，`x/y` 非零，`y` 应随轨迹总体走向变化，`az` 不应出现 360.0（正北归一为 0）。

对应实现：[recomputeDerived](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/core/geometry.cpp#L107-L107)、[azimuthDegrees](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/core/geometry.cpp#L15-L15)。

---

## 步骤 4：编辑交互

每做完一项都可按 `Ctrl+Z` 恢复，再做下一项。

| 操作 | 观察点 | 预期 |
| --- | --- | --- |
| 按住节点拖动 | 状态栏 selected 行 | `x/y/az` 实时变化，松开后形变保留 |
| 在线段上双击 | 状态栏消息 + 点数 | 消息 `point inserted`，`... pts` 加 1 |
| 空白处按住左键拖出矩形 | 状态栏消息 | 松开后显示 `N points selected`，范围内节点变红 |
| 按 `Delete` | 状态栏消息 | `points deleted`，点数减少 |
| 框选全部点后按 `Delete` | 状态栏 | 拒绝删除并提示 `cannot delete every point` |
| 右键拖动 / 滚轮 | 视图 | 平移 / 以光标为中心缩放（状态栏 `zoom` 数值同步变化） |
| `+` / `-` | 视图 | 以屏幕中心缩放，滚轮不可用时可用 |
| `Ctrl+Z` / `Ctrl+Y` | 状态栏消息 | `undo` / `redo`，图形与点数同步回退/前进 |

对应实现：[handleMouseButton](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/app/application.cpp#L727-L727)、[handleCursor](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/app/application.cpp#L799-L799)、[insertPointAt](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/app/application.cpp#L896-L896)。

---

## 步骤 5：文本命令与轨迹处理

按 `:`（即 `Shift+;`）或 `/` 打开底部输入行，输入命令（**不带冒号**），Enter 执行，Esc 取消。

建议按下列顺序逐条验证，每条执行后观察状态栏：

| 命令 | 预期 |
| --- | --- |
| `set width=4 speed=20 direction=forward` | 状态栏 `width 4.00 m`、`speed 20.00 kph`、`forward` |
| `resample spacing=2.0` | 点数变为 **276**（549.34 m 按 2 m 重采样），起点/终点不变 |
| `smooth iterations=1` | 点数翻倍：接上一步（276 点）为 **552**；若直接对 1100 点平滑则为 2200 |
| `dedup distance=0.05` | 点数不变（原始采样间距约 0.5 m，无 5 cm 内重复点） |
| `resample spacing=0` | 报错 `resample spacing must be positive`，点数不变 |
| `help` | 显示快捷键帮助（等价 `F1`） |

所有成功命令都会写入撤销栈，`Ctrl+Z` 可逐步回退；失败命令不改变数据。

对应实现：[executeCommand](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/app/application.cpp#L479-L479)、[geometry.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/core/geometry.cpp)。

---

## 步骤 6：撤销 / 重做完整性

1. 连续执行步骤 5 的 3 条成功的修改命令。
2. 连按 `Ctrl+Z` 三次：每次点数/属性应精确回到上一步，最终回到 `1100 pts`、`width 3.50`。
3. 连按 `Ctrl+Y` 三次：恢复到最新状态。
4. 在撤销状态下再执行一条新命令，然后按 `Ctrl+Y`：应无变化（新修改清空重做栈）。

对应实现：[history.hpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/core/history.hpp)。

---

## 步骤 7：保存 / 重载 GeoJSON 工程

1. `Ctrl+Shift+S`，输入 `/tmp/gme_verify/map.geojson`，Enter。
2. 状态栏出现 `saved /tmp/gme_verify/map.geojson`。
3. 检查文件结构：

```bash
python3 - <<'PY'
import json
d = json.load(open('/tmp/gme_verify/map.geojson'))
print('schema', d['schemaVersion'], 'features', len(d['features']), 'active', d['activeRoute'])
print('roles', [f['properties']['role'] for f in d['features']])
lane = d['features'][0]
print({k: lane['properties'][k] for k in ('id','name','kind','width','speedLimitKph','direction')})
print('lane_points', len(lane['geometry']['coordinates']))
print('attrs_sample', lane['properties']['pointAttributes'][:3])
print('origin', d['origin'])
PY
```

预期：`schema 2`、`features 1`、`roles ['lane']`、`lane_points` 与界面点数一致、`pointAttributes` 长度与点数一致（无属性时为 `[]`）、`origin.valid True`。

4. `Ctrl+O`，输入同一路径，Enter：点数、宽度、限速、方向与保存前一致。

对应实现：[geojson_io.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/io/geojson_io.cpp)。

---

## 步骤 8：加载并重存 rtk_demos YAML（主保存格式）

1. 启动并直接打开样例：

```bash
cd /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor
export LD_LIBRARY_PATH="$PWD/.deps/root/usr/lib/x86_64-linux-gnu"
./build-debug/gps_map_editor "/home/wayne/.cache/awtest/ws/autoware/src/local-rtk/rtk_demos/maps/example_waypoints.yaml"
```

2. 预期：窗口内渲染 3 段折线与 3 个菱形 POI 标记（带 id 文字）；状态栏 origin 有效。

3. 用 Python 核对结构（`python3-yaml` 已安装）：

```bash
python3 - <<'PY'
import yaml
p = "/home/wayne/.cache/awtest/ws/autoware/src/local-rtk/rtk_demos/maps/example_waypoints.yaml"
d = yaml.safe_load(open(p))
print('format', d['format_version'], 'name', d['name'])
print('origin', d['projection']['origin'])
print('segments', [(s['id'], s['direction'], s['speed_limit_mps'], len(s['points'])) for s in d['segments']])
print('pois', [(poi['id'], poi['type'], poi.get('frame')) for poi in d['pois']])
PY
```

4. 在编辑器里按 `Ctrl+S`：默认路径应为源文件同目录的 `map.yaml`（对 CSV/OSM/GeoJSON 导入的轨迹同样默认 `.yaml`）；另存为 `.geojson` 仍走 GeoJSON。

5. 重新打开重存的 `map.yaml`，确认线路数、方向（`reverse` 段仍为 Backward）、限速、点坐标与 POI 均保留。自动往返由 `testYamlRoundTrip` 与 `testLoadRtkSampleYaml` 覆盖（见步骤 1 的 ctest）。

对应实现：[yaml_io.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/io/yaml_io.cpp)。

---

## 步骤 9：导出中心线 CSV

1. `Ctrl+Shift+E`，默认路径应为 `/tmp/gme_verify/centerline.csv`，直接 Enter。
2. 检查：

```bash
head -3 /tmp/gme_verify/centerline.csv
wc -l /tmp/gme_verify/centerline.csv
```

预期：首行为 `latitude,longitude,x,y,azimuth_deg`（任一点带高程时追加 `,ele` 列），行数 = 点位数 + 1；首点 x、y 为 `0,0`。

---

## 步骤 10：导出 Lanelet2 OSM 并检查结构

1. `Ctrl+E`，默认 `/tmp/gme_verify/lanelet2_map.osm`，Enter。
2. 结构检查（以 1100 点为例）：

```bash
cd /tmp/gme_verify
grep -c '<node' lanelet2_map.osm        # 3300 = 3 × 点数
grep -c '<way' lanelet2_map.osm         # 3
grep -c '<relation' lanelet2_map.osm    # 1
grep 'k="type"' lanelet2_map.osm | tail -4
grep 'k="speed_limit"\|k="one_way"\|k="subtype"' lanelet2_map.osm
cat map_projector_info.yaml
```

预期：

- 点数为 `3 × 中心线点数`（左边界、右边界、中心线各一套节点）。
- 3 个 way：`left`、`right`、`centerline`；1 个 lanelet relation，成员 role 为 `left/right/centerline`。
- 标签包含 `type=lanelet`、`type=centerline`、`subtype=road`、`one_way=yes`、`speed_limit=30`。
- `map_projector_info.yaml` 为 `projector_type: LocalCartesian`，`map_origin` 与首点一致。

对应实现：[osm_io.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/io/osm_io.cpp#L307-L307)。

---

## 步骤 11：用 Lanelet2 库复载导出的地图

把文件送进带 Lanelet2 的容器并解析：

```bash
docker cp /tmp/gme_verify/lanelet2_map.osm aw_dev:/tmp/lanelet2_map.osm
docker exec aw_dev bash -lc 'source /opt/ros/jazzy/setup.bash >/dev/null 2>&1; python3 - <<PY
import lanelet2
proj = lanelet2.projection.LocalCartesianProjector(
    lanelet2.io.Origin(31.1505116022, 121.7800600107))
m = lanelet2.io.load("/tmp/lanelet2_map.osm", proj)
ll = list(m.laneletLayer)
print("lanelets", len(ll))
print("centerline_pts", len(ll[0].centerline), "left", len(ll[0].leftBound), "right", len(ll[0].rightBound))
print("attrs", dict(ll[0].attributes))
PY'
```

预期：`lanelets 1`，中心线点数与导出时一致，属性含 `subtype=road`、`speed_limit=30` 等。

> 上面的原点经纬度取自本样本首点；换数据时用 `head -2 /tmp/gme_verify/map.geojson` 或状态栏中的 `map_origin` 值替换。

---

## 步骤 12（可选）：Autoware 官方 map loader 验证

该步骤用于确认 Autoware 规划链路能真正消费导出地图，需要发布 `MapProjectorInfo`。

1. 把地图送入 `autoware_sim`：

```bash
docker cp /tmp/gme_verify/lanelet2_map.osm autoware_sim:/tmp/lanelet2_map.osm
```

2. 在宿主机创建 `/tmp/gme_check.py`（发布投影信息并监听地图话题）：

```python
import time
import rclpy
from rclpy.node import Node
from rclpy.qos import QoSProfile, DurabilityPolicy, ReliabilityPolicy
from autoware_map_msgs.msg import MapProjectorInfo, LaneletMapBin
from geographic_msgs.msg import GeoPoint

rclpy.init()
node = Node('gme_map_check')
qos = QoSProfile(depth=1, durability=DurabilityPolicy.TRANSIENT_LOCAL,
                 reliability=ReliabilityPolicy.RELIABLE)
publisher = node.create_publisher(MapProjectorInfo, '/map/map_projector_info', qos)
received = {'count': 0, 'bytes': 0}

def callback(msg):
    received['count'] += 1
    received['bytes'] = len(msg.data)
    print('RECEIVED LaneletMapBin bytes=%d' % len(msg.data), flush=True)

node.create_subscription(LaneletMapBin, '/map/vector_map', callback, qos)
msg = MapProjectorInfo()
msg.projector_type = 'LocalCartesian'
msg.vertical_datum = 'WGS84'
msg.map_origin = GeoPoint(latitude=31.1505116022, longitude=121.7800600107, altitude=0.0)

end = time.time() + 15
while time.time() < end:
    publisher.publish(msg)
    rclpy.spin_once(node, timeout_sec=0.3)
print('RESULT lanelet_bins=%d bytes=%d' % (received['count'], received['bytes']), flush=True)
rclpy.shutdown()
```

3. 启动 loader 并运行检查：

```bash
docker cp /tmp/gme_check.py autoware_sim:/tmp/gme_check.py
docker exec autoware_sim bash -lc 'source /opt/autoware/setup.bash >/dev/null 2>&1;
ros2 run autoware_map_loader autoware_lanelet2_map_loader --ros-args \
  --params-file /home/aw/ws/autoware/src/core/autoware_core/map/autoware_map_loader/config/lanelet2_map_loader.param.yaml \
  -p lanelet2_map_path:=/tmp/lanelet2_map.osm > /tmp/gme_loader.log 2>&1 &
sleep 2; python3 /tmp/gme_check.py 2>&1 | tail -5;
echo "--- loader log"; grep -i "load\|error" /tmp/gme_loader.log | tail -5; pkill -f autoware_lanelet2_map_loader; true'
```

预期：loader 日志包含 `Succeeded to load lanelet2_map. Map is published.`，检查脚本打印 `RESULT lanelet_bins=1 bytes=<非零>`。

已知现象：日志可能出现 `format_version` 缺失警告，Autoware 仍能正常加载；当前样本地图同样没有该标签。

---

## 步骤 13：GIS 底图链路（本地瓦片源）

本机直连 OSM 瓦片服务器会被重置，因此用本地瓦片源验证“下载 → 解码 → 缓存 → 渲染”链路。

1. 生成一个返回 256×256 纯色 PNG 的最小瓦片服务（宿主机执行，保持运行）：

```python
# 保存为 /tmp/tile_server.py 后运行：python3 /tmp/tile_server.py
import http.server, zlib, struct

def png():
    w = h = 256
    raw = b''.join(b'\x00' + bytes([90, 120, 150]) * w for _ in range(h))
    def chunk(t, d):
        c = struct.pack('>I', len(d)) + t + d
        return c + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    ihdr = struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', ihdr) +
            chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))

DATA = png()

class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header('Content-Type', 'image/png')
        self.send_header('Content-Length', str(len(DATA)))
        self.end_headers()
        self.wfile.write(DATA)
    def log_message(self, *a):
        pass

http.server.HTTPServer(('127.0.0.1', 8766), H).serve_forever()
```

2. 另开终端清空缓存并带本地源启动：

```bash
cd /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor
rm -rf ~/.cache/gps_map_editor/tiles
GME_TILE_URL='http://127.0.0.1:8766/{z}/{x}/{y}.png' timeout 8 ./build-debug/gps_map_editor "$SAMPLE"
find ~/.cache/gps_map_editor/tiles -name '*.png' | wc -l
```

预期：窗口内底图变为蓝灰色块（不再全灰）；缓存目录出现约 40 张 `z/x/y.png`（数量随窗口大小与缩放变化）。

GME\_TILE\_URL='<http://127.0.0.1:8766/{z}/{x}/{y}.png>' ./build-debug/gps\_map\_editor map/demo\_waypoints\_debug.yaml

> 注意：这些纯色 mock 瓦片会留在默认缓存里，并按 `z/x/y` 命中。之后用真实底图前必须清空（`rm -rf ~/.cache/gps_map_editor/tiles`）或改用 `GME_TILE_DIR` 指向 `map/basemap/tiles`，否则会看到成片纯色块，看起来像“底图下载不全”。

3. 验证磁盘缓存可复用：断开本地服务后再启动，底图仍能从缓存显示。

4. 仓库自带的离线瓦片（z12–19）：

```bash
./map/basemap/fetch_tiles.sh        # 已存在的瓦片跳过，可重复运行
cat map/basemap/manifest.yaml       # 状态：source / extent / zoom / 数量 / 体积 / 更新时间
GME_TILE_DIR="$PWD/map/basemap/tiles" \
GME_TILE_URL='http://127.0.0.1:1/{z}/{x}/{y}.png' \
GME_TILE_FALLBACK_URL='' \
  timeout 8 ./build-debug/gps_map_editor /tmp/gme_airport.yaml
```

预期：`manifest.yaml` 为 `status: complete`，`zoom {min: 12, max: 19}`、`tiles_present: 19977`、`tiles_unavailable: 68431`（服务实际覆盖 `121.7731–121.8569E / 31.1035–31.1752N`，小于声明 extent）、`tiles_failed: 0`、`bytes` 约 95 MB；把 `GME_TILE_URL` 指向不可达地址后，默认 `zoom 18` 底图仍能正常显示（只读 `map/basemap/tiles`）。`map/basemap/index.html` 是同一套瓦片的 maptalks 查看器，可直接用浏览器打开核对范围与取点。

5. 自动使用本地镜像 + 在线补齐（不设任何环境变量，从仓库根目录启动）：

```bash
# 删除一张视野内的 z18 瓦片，重启后应由工程 basemap.source（内网服务）重新下载并写回原路径
rm map/basemap/tiles/18/219749/107181.png
timeout 8 ./build-debug/gps_map_editor /tmp/gme_airport.yaml
ls -l map/basemap/tiles/18/219749/107181.png

# 只读本地镜像的证据：禁用回退后仍能看到对 map/basemap/tiles 的 openat
GME_TILE_URL='http://127.0.0.1:1/{z}/{x}/{y}.png' GME_TILE_FALLBACK_URL='' \
  strace -f -e trace=openat -o /tmp/trace.txt timeout 5 ./build-debug/gps_map_editor /tmp/gme_airport.yaml
grep -c 'map/basemap/tiles' /tmp/trace.txt
```

预期：被删除的瓦片重新出现且 md5 不变；`grep` 计数大于 0。瓦片目录优先级为 `GME_TILE_DIR` > 当前目录的 `map/basemap/tiles`（或 `../map/basemap/tiles`）> `~/.cache/gps_map_editor/tiles`；在线源优先级为 `GME_TILE_URL` > 工程 `basemap.source` > 内置内网瓦片服务 > 互联网 OpenStreetMap（回退瓦片只显示不落盘）。

---

2026年12月11日

wayne\@wayne-NUC:\~/.cache/awtest/ws/autoware/src/local/tools/gps\_map\_editor$ ./map/basemap/fetch_tiles.sh        # 已存在的瓦片跳过，可重复运行
cat map/basemap/manifest.yaml       # 状态：source / extent / zoom / 数量 / 体积 / 更新时间
GME_TILE_DIR="$PWD/map/basemap/tiles" \
GME\_TILE\_URL='<http://127.0.0.1:1/{z}/{x}/{y}.png>' \
GME\_TILE\_FALLBACK\_URL='' \
timeout 8 ./build-debug/gps\_map\_editor /tmp/gme\_airport.yaml
z12: x 3433-3435, y 1674-1676 -> 9 tiles
z13: x 6866-6870, y 3348-3352 -> 25 tiles
z14: x 13732-13740, y 6696-6704 -> 81 tiles
z15: x 27464-27480, y 13392-13408 -> 289 tiles
z16: x 54928-54960, y 26784-26816 -> 1089 tiles
z17: x 109856-109920, y 53568-53632 -> 4225 tiles
downloading 5718 tiles from <http://172.16.11.101:28080> (parallel 8) ...
pending: 1311 (skipped known 404)
done: 1311 present, 68431 unavailable (404), 0 failed, 95M

# 本地瓦片镜像状态，由 fetch\_tiles.sh 生成，请勿手工编辑。

status: complete
source: "<http://172.16.11.101:28080/tiles/{z}/{x}/{y}.png?v=2>"
extent: \[121.728515625, 31.05293398570515, 121.904296875, 31.203404950917392]
zoom: {min: 12, max: 17}
layout: tiles/{z}/{x}/{y}.png
tiles\_expected: 5718
tiles\_present: 1311
tiles\_unavailable: 68431
tiles\_failed: 0
bytes: 99482965
updated\_at: "2026-12-11T09:41:46Z"
usage: "export GME\_TILE\_DIR=/home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps\_map\_editor/map/basemap/tiles"
wayne\@wayne-NUC:~~/.cache/awtest/ws/autoware/src/local/tools/gps\_map\_editor~~$ GME_TILE_DIR="$PWD/map/basemap/tiles" GME\_TILE\_URL='<http://127.0.0.1:1/{z}/{x}/{y}.png>' GME\_TILE\_FALLBACK\_URL='' timeout 8 ./build-debug/gps\_map\_editor map/demo\_waypoints\_debug.yaml
wayne\@wayne-NUC:/.cache/awtest/ws/autoware/src/local/tools/gps\_map\_editor$ GME_TILE_DIR="$PWD/map/basemap/tiles" GME\_TILE\_URL='<http://127.0.0.1:1/{z}/{x}/{y}.png>' GME\_TILE\_FALLBACK\_URL='' ./build-debug/gps\_map\_editor map/demo\_waypoints\_debug.yaml
wayne\@wayne-NUC:~~/.cache/awtest/ws/autoware/src/local/tools/gps\_map\_editor~~$ GME_TILE_URL='http://127.0.0.1:8766/{z}/{x}/{y}.png' timeout 8 ./build-debug/gps_map_editor "$SAMPLE"^C
wayne\@wayne-NUC:/.cache/awtest/ws/autoware/src/local/tools/gps\_map\_editor$ GME_TILE_URL='http://127.0.0.1:8766/{z}/{x}/{y}.png' timeout 8 ./build-debug/gps_map_editor map/demo_waypoints_debug.yaml 
wayne@wayne-NUC:~/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor$ GME\_TILE\_URL='<http://127.0.0.1:8766/{z}/{x}/{y}.png>' ./build-debug/gps\_map\_editor map/demo\_waypoints\_debug.yaml
^C
wayne\@wayne-NUC:\~/.cache/awtest/ws/autoware/src/local/tools/gps\_map\_editor$ ./map/basemap/fetch_tiles.sh    
z12: x 3433-3435, y 1674-1676 -> 9 tiles
z13: x 6866-6870, y 3348-3352 -> 25 tiles
z14: x 13732-13740, y 6696-6704 -> 81 tiles
z15: x 27464-27480, y 13392-13408 -> 289 tiles
z16: x 54928-54960, y 26784-26816 -> 1089 tiles
z17: x 109856-109920, y 53568-53632 -> 4225 tiles
downloading 5718 tiles from http://172.16.11.101:28080 (parallel 8) ...
pending: 1311 (skipped known 404)
done: 1311 present, 68431 unavailable (404), 0 failed, 95M
wayne@wayne-NUC:~/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor$ cat map/basemap/manifest.yaml # 状态：source / extent / zoom / 数量 / 体积 / 更新时间

# 本地瓦片镜像状态，由 fetch\_tiles.sh 生成，请勿手工编辑。

status: complete
source: "<http://172.16.11.101:28080/tiles/{z}/{x}/{y}.png?v=2>"
extent: \[121.728515625, 31.05293398570515, 121.904296875, 31.203404950917392]
zoom: {min: 12, max: 17}
layout: tiles/{z}/{x}/{y}.png
tiles\_expected: 5718
tiles\_present: 1311
tiles\_unavailable: 68431
tiles\_failed: 0
bytes: 99482965
updated\_at: "2026-12-11T09:47:17Z"
usage: "export GME\_TILE\_DIR=/home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps\_map\_editor/map/basemap/tiles"
wayne\@wayne-NUC:~~/.cache/awtest/ws/autoware/src/local/tools/gps\_map\_editor~~$ GME_TILE_DIR="$PWD/map/basemap/tiles" \
wayne\@wayne-NUC:/.cache/awtest/ws/autoware/src/local/tools/gps\_map\_editor$ GME_TILE_URL='http://127.0.0.1:1/{z}/{x}/{y}.png' \
wayne@wayne-NUC:~/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor$ GME\_TILE\_FALLBACK\_URL='' \
timeout 8 ./build-debug/gps\_map\_editor map/demo\_waypoints\_debug.yaml
wayne\@wayne-NUC:\~/.cache/awtest/ws/autoware/src/local/tools/gps\_map\_editor\$ GME\_TILE\_FALLBACK\_URL=GME\_TILE\_DIR ./build-debug/gps\_map\_editor map/demo\_waypoints\_debug.yaml

<br />

## 步骤 14：离线 / 失败占位

GME\_TILE\_DIR="\$PWD/map/basemap/tiles" GME\_TILE\_URL='<http://127.0.0.1:1/{z}/{x}/{y}.png>' GME\_TILE\_FALLBACK\_URL='' ./build-debug/gps\_map\_editor map/demo\_waypoints\_debug.yaml

<br />

不设置 `GME_TILE_URL`，或把它指向不可达地址（同时禁用互联网回退，否则会去拉 OSM）：

```bash
GME_TILE_URL='http://127.0.0.1:1/{z}/{x}/{y}.png' GME_TILE_FALLBACK_URL='' \
  timeout 6 ./build-debug/gps_map_editor "$SAMPLE"; echo "exit=$?"
```

预期：程序不崩溃（`timeout` 返回 124），底图为灰色占位，轨迹与状态栏正常。

---

## 步骤 15：GUI 快捷键面板与点位属性

1. 启动后不做任何操作，检查窗口：
   - 右下角常驻显示快捷键面板（包含 `1 stop ... 7 charge`、`[ ] route`、`Ctrl+M stitch` 等）。
   - 右上角显示 `routes (1) active #1`，当前线路前带 `*`。
   - 按 `F1` 展开完整帮助，再按一次收起。
2. 框选 2–3 个轨迹点，依次按 `1`、`2`：
   - 点旁出现红色（停车点）与橙色（闸机）同心属性环。
   - 状态栏 `attrs:` 后同时列出 `stop gate`，验证属性可叠加。
3. 再按一次 `1`：红色环消失，`attrs` 只剩 `gate`。
4. 按 `Ctrl+Z` / `Ctrl+Y`：属性环与状态栏同步回退/恢复。
5. 用命令验证：`:attr unload` 给选中点加卸货点，`:attr clear` 清空，`:attr list` 列出全部属性名。

对应实现：[document.hpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/core/document.hpp)、[application.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/app/application.cpp)、[renderer.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/render/renderer.cpp)。

---

## 步骤 16：多线路导入、分别编辑与拼接

1. `Ctrl+Shift+O`，输入同一样本 CSV 路径，Enter：
   - 右上角变为 `routes (2) active #2`，新线路自动成为当前线路。
   - 旧线路以淡蓝色显示；按 `R` 可隐藏/显示非当前线路。
2. 按 `[` / `]` 切换线路，确认只有当前线路显示节点、可拖动和编辑；两条重叠轨迹互不影响。
3. 分别给两条线路设置属性并 `:route kind charge`、`:route name 充电线`，观察右上角线路列表更新。
4. `Ctrl+S` 保存为 `/tmp/gme_verify/custom_map.geojson`，再 `Ctrl+O` 重新打开：
   - 线路数、当前线路、名称、类型、属性均保留。
5. `Ctrl+M`：线路数变为 1，状态栏显示 `stitched 2 routes into 1`，轨迹按最近端点连接。
6. `Ctrl+E` 导出 OSM 后检查：`grep -c '<relation'` 应等于导出前的线路数（每条线路一个 lanelet）。

对应实现：[geometry.cpp `stitchPolylines`](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/core/geometry.cpp)、[geojson_io.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/io/geojson_io.cpp)、[osm_io.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/io/osm_io.cpp)。

---

## 步骤 17：地图动态加载 / 切换

1. 先打开一张地图（例如 rtk_demos 的 YAML）：

```bash
cd /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor
export LD_LIBRARY_PATH="$PWD/.deps/root/usr/lib/x86_64-linux-gnu"
./build-debug/gps_map_editor "/home/wayne/.cache/awtest/ws/autoware/src/local-rtk/rtk_demos/maps/example_waypoints.yaml"

./build-debug/gps_map_editor "/home/wayne/文档/Trae-CN/temp_20261128_01/sample-map/demo_waypoints_debug.yaml"
```

2. 验证替换式打开 + 视图自动跟随：`Ctrl+O`，输入 demo 路径，Enter：
   - 窗口内容整体替换为 demo 的 22 段轨迹，右上角线路数更新。
   - 相机**自动重新框选**到新轨迹范围（`fitView`），轨迹居中显示；按 `F` 可再次手动框选。
   - 底图（若 `B` 开启）平移到新经纬度区域并自动拉取对应瓦片。

3. 验证追加导入不替换：`Ctrl+Shift+O`，输入同一路径，Enter：
   - 右上角线路数翻倍（追加而非覆盖），新导入线路成为当前线路。
   - 按 `[` / `]` 可在原线路与新线路间切换。

4. 验证命令行直接打开 + 同一文件切换 lanelet（OSM）：关闭后用 OSM 路径启动，再 `:lane <id>` 切换到另一个 lanelet，内容更新、视图重框选。

5. 注意（当前限制）：`Ctrl+O` 替换打开时若当前文档有未保存修改**不会提示**，会直接覆盖——切换前请先 `Ctrl+S`。此行为为规划中的改进项（dirty 提示 + `:recent` 最近文件）。

对应实现：[application.cpp `openPath` / `importPath` / `fitView`](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/app/application.cpp)、[document_io.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/io/document_io.cpp)。

---

## 步骤 18：project 元数据与轨迹状态往返

1. 准备一个可写目录，并用既有样例地图启动编辑器：

```bash
cd /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor
export LD_LIBRARY_PATH="$PWD/.deps/root/usr/lib/x86_64-linux-gnu"
mkdir -p /tmp/gme_verify && cp map/example_waypoints.yaml /tmp/gme_verify/base.yaml
./build-debug/gps_map_editor /tmp/gme_verify/base.yaml
```

2. `Ctrl+Shift+O` 导入一条 CSV（例如 `map/772d226e-d6d0-48fd-bbc9-ae4fb68dd664_312_cargo_01.csv`），导入后 `:track` 应显示该轨迹 `status raw`，并带 `<- <绝对路径> (csv)` 与 `@ <UTC 时间>`。
3. 拖动一个节点或执行 `:dedup distance=0.05`，把当前轨迹从 `raw` 变为 `edited`。
4. `:track`：状态栏应显示 `project ... | tracks N | pois A shared B track-private C`，并显示当前轨迹 `status edited` 与来源信息。
5. `Ctrl+S`，保存路径输入 `/tmp/gme_verify/yard.yaml`（此时 project id 缺省取文件名 `yard`），再检查文件头：

```bash
sed -n '1,20p' /tmp/gme_verify/yard.yaml
```

应包含 `project: {id, name, created_at}`、`basemap: {source, center, zoom, bbox}`，以及每段轨迹的 `kind` / `status` / `source: {path, format, imported_at}`。

6. `Ctrl+O` 重新打开 `/tmp/gme_verify/yard.yaml`：
   - 相机按 `basemap.center/zoom` 还原（不再自动框选）；按 `F` 可手动框选。
   - `:track` 显示的 project id / 轨迹状态 / 来源与保存前一致。
   - 手写 `scope: track` + `track_id` 的 POI 只在对应轨迹上出现，`scope: project`（或省略）的 POI 在任意轨迹下都显示。

对应实现：[document.hpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/core/document.hpp)、[yaml_io.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/io/yaml_io.cpp)、[application.cpp `importPath` / `prepareProjectForSave` / `applyProjectView`](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/app/application.cpp)。

---

## 步骤 19：两点对齐虚构轨迹到真实瓦片地图

1. 用内网瓦片源打开演示工程（含一条虚构轨迹 `/tmp/gme_airport.yaml`）：

```bash
cd /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor
export LD_LIBRARY_PATH="$PWD/.deps/root/usr/lib/x86_64-linux-gnu"
export DISPLAY=:0
export GME_TILE_URL='http://172.16.11.101:28080/tiles/{z}/{x}/{y}.png?v=2'
./build-debug/gps_map_editor /tmp/gme_airport.yaml
```

2. 按 `A`，状态栏出现 `align: click track point 1`。
3. 左键点轨迹上的一个节点（红色圆点），再在底图上点它的真实对应位置（绿色圆点）；重复一次选第二组点。
4. 两组点完成后出现青色半透明预览，状态栏显示 `align preview: scale ... rotation ... deg residual ... m`。按 `T` 再选第三组点，`residual` 应变为非零，用于校验。
5. `Enter` 应用：轨迹跳到真实位置，状态栏显示 `aligned track: scale ... rotation ... deg residual ... m (Ctrl+Z undoes)`；`Ctrl+Z` 可撤销。
6. `Ctrl+S` 保存为 `/tmp/gme_verify/aligned.yaml`，检查 segment 下的对齐块：

```bash
grep -A12 'alignment:' /tmp/gme_verify/aligned.yaml
```

应包含 `mode: similarity`、`scale`、`rotation_deg`、`residual_m`、`applied_at`，以及两条 `anchors`（`track` / `map` 各一组经纬度）。
7. `Ctrl+O` 重新打开该文件，`:track` 应显示 `alignment scale ... rot ... deg residual ... m anchors 2`。

失败排查：点轨迹时报 `align: click a node of the active track` 说明没点中节点（放大后再点）；`track anchors are too close together` 说明两组轨迹点太近，换相距更远的两个点。对齐过程中右键拖拽平移、滚轮缩放始终可用，轨迹和底图相距很远时也能分别取点。

对应实现：[align.hpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/core/align.hpp) / [align.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/core/align.cpp)、[application.cpp `startAlignment` / `handleAlignmentClick` / `applyAlignment`](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/app/application.cpp)、[yaml_io.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/io/yaml_io.cpp)、[renderer.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/render/renderer.cpp)。

---

## 实现与验证步骤对照

| 计划模块 | 验证步骤 | 关键源码 |
| --- | --- | --- |
| 坐标与首点原点 | 步骤 3、1（单测） | `src/core/geo.cpp`、`src/core/geometry.cpp` |
| 轨迹算法 | 步骤 5、1 | `src/core/geometry.cpp` |
| 撤销/重做 | 步骤 4、6 | `src/core/history.hpp` |
| OpenGL 渲染与交互 | 步骤 2、4、13、14 | `src/render/`、`src/app/application.cpp` |
| 瓦片底图 | 步骤 13、14 | `src/render/tile_manager.cpp` |
| CSV 适配 | 步骤 9 | `src/io/csv_io.cpp` |
| GeoJSON 工程 | 步骤 7 | `src/io/geojson_io.cpp` |
| YAML 格式（主保存格式） | 步骤 8 | `src/io/yaml_io.cpp` |
| project / basemap / 轨迹元数据 | 步骤 18 | `src/core/document.hpp`、`src/io/yaml_io.cpp`、`src/app/application.cpp` |
| 两点对齐（虚构轨迹 → 真实地图） | 步骤 19、1（单测） | `src/core/align.cpp`、`src/app/application.cpp`、`src/io/yaml_io.cpp`、`src/render/renderer.cpp` |
| 多线路与拼接 | 步骤 16 | `src/core/geometry.cpp`、`src/io/geojson_io.cpp` |
| 地图动态加载 / 切换 | 步骤 17 | `src/app/application.cpp`、`src/io/document_io.cpp` |
| 点位属性 | 步骤 15、16 | `src/core/document.hpp`、`src/app/application.cpp` |
| GUI 快捷键面板 | 步骤 15 | `src/app/application.cpp`、`src/render/renderer.cpp` |
| POI 加载 / 渲染 / 往返（含共享/私有 scope） | 步骤 8、18（编辑 UI 待实现） | `src/core/document.hpp`、`src/io/yaml_io.cpp`、`src/render/renderer.cpp` |
| Lanelet2 适配 | 步骤 10、11 | `src/io/osm_io.cpp` |
| Autoware 加载 | 步骤 12 | 导出产物 + `map_projector_info.yaml` |

## 当前已自动验证 / 需人工确认

- 已自动验证（本次实现后实测）：构建、CTest（含多线路 GeoJSON 往返、点位属性往返、线路拼接、多 lanelet OSM 导出、**YAML 往返与 rtk_demos 样例加载/重存**、**project/basemap/轨迹 status+来源/POI scope 往返**、**两点对齐数学：2 点精确解、3 点残差、退化拒绝、elevation 保留、alignment YAML 往返**）、GUI 启动、1100 点导入、40 张瓦片下载与缓存、OSM 结构、Lanelet2 复载、Autoware loader 发布、**加载 example_waypoints.yaml / demo_waypoints.yaml 与带 basemap 的 project YAML 不崩溃且 POI 正常渲染**、**本地瓦片镜像 z12–19 共 19,977 张 / 95 MB（manifest `status: complete`、`tiles_failed: 0`），`GME_TILE_DIR` 指向镜像且 `GME_TILE_URL` 不可达时默认 zoom 18 仍正常启动**。
- 需人工确认（无法脚本化）：拖动/框选/插点的手感、撤销后的视觉一致性、状态栏读数是否与预期逐项吻合、**`Ctrl+O` 切换地图后视图自动居中、`Ctrl+Shift+O` 追加导入线路数变化、保存后重开按 basemap 还原视图、`:track` 元数据与文件一致、按 `A` 走完两点/三点对齐的预览效果与 `Enter` 应用后的落点**。

两个文件已经移动到机场离线图的范围内，命令如下（不带 `timeout`）：

```
cd /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor
./build-debug/gps_map_editor map/demo_waypoints_debug.yaml
./build-debug/gps_map_editor map/demo_waypoints.yaml

```

## 具体改动

两个文件的头部现在都是：

```
basemap:
  source: "http://172.16.11.101:28080/tiles/{z}/{x}/{y}.png?v=2"
  center: {latitude: 31.150429513396, longitude: 121.785530000000}
  zoom: 18
projection:
  type: enu
  origin:
    latitude: 31.150429513396
    longitude: 121.785530000000

```

- **原点/底图中心**：机场离线图参考点 `31.15043 / 121.78069`，向东约 480 m 取 `121.78553`。原因是 `rtk_demo_3km` 东西宽 2.33 km，正好放在参考点时最西端有约 46 m 落在镜像边界外（z19 会缺 4 张瓦片）；东移后完全落入覆盖范围。
- **局部坐标重定心**：所有点与 POI 的 `x/y` 减去各自包围盒中心，轨迹形状不变，整体平移到机场；POI 跟着一起走，`segment_id` 关系不变。
- **新增 `basemap:` 块**：打开即定位到机场、z18，并记录内网瓦片源。

## 验证

| 检查                               | 结果                                                                     |
| :------------------------------- | :--------------------------------------------------------------------- |
| z18 / z19 所需瓦片缺失数                | `demo_waypoints` 0 / 0，`demo_waypoints_debug` 0 / 0                    |
| 实际启动 `demo_waypoints.yaml`       | `strace` 记录 **273 次**对 `map/basemap/tiles/...` 的 `openat`，全部本地读取，无网络请求 |
| 实际启动 `demo_waypoints_debug.yaml` | 启动正常，无报错                                                               |

在仓库根目录直接运行即可，不需要设置 `GME_TILE_DIR`（会自动发现 `map/basemap/tiles`）。这两个文件在 `map/` 下且未被 git 跟踪，如需保留原坐标请先备份；需要我恢复原位置的话告诉我。
