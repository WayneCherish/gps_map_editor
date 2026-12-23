# .hdmap 三方地图同步操作手册

**文档版本**: 1.0  
**最后更新**: 2026-12-23  
**适用场景**: Docker / 地图编辑器 / Orin Nano 8G 三方地图同步校验

---

## 1. 概述

本文档描述如何使用 `.hdmap` 格式和 MAP_META 协议实现三方地图同步校验：
- **Docker (上位机)**: 运行 AUTOWARE 仿真，发布全局轨迹
- **地图编辑器 (gps_map_editor)**: 加载/编辑轨迹，发布地图元数据 (MAP_META)
- **Orin Nano 8G (下位机)**: 接收轨迹和控制指令，回传车辆状态

三方通过 MAP_META 消息中的 `scene_id` 和 `checksum` 验证是否加载了同一份地图。

---

## 2. 准备工作

### 2.1 确认网络配置

**网络拓扑**:
- Orin Nano 8G: `172.16.21.112` (wlan0)
- Docker / 上位机: `172.16.21.250` (假设)
- UDP 命令端口: `5500`
- UDP 状态端口: `15500`

**检查 Orin 网络**:
```bash
ssh jetson@172.16.21.112
ifconfig wlan0
```

**检查上位机网络**:
```bash
# 在 Docker 宿主机或容器内
ip addr show
```

### 2.2 确认文件位置

**地图编辑器工程** (上位机):
```bash
cd /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor
```

**地图文件**:
```bash
ls -la map/*.hdmap map/*.yaml map/backup/
```

预期输出:
```
map/demo_waypoints.hdmap
map/demo_waypoints_debug.hdmap
map/demo_waypoints_debug_match1212.hdmap
map/backup/demo_waypoints.yaml
map/backup/demo_waypoints_debug.yaml
map/backup/demo_waypoints_debug_match1212.yaml
```

---

## 3. 地图格式转换与校验

### 3.1 转换 YAML 到 .hdmap

**操作位置**: 上位机 (Docker 宿主机)

```bash
cd /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor

# 预览转换 (不写入文件)
python3 tools/yaml_to_hdmap.py --dry-run \
    map/demo_waypoints.yaml \
    map/demo_waypoints_debug.yaml \
    map/demo_waypoints_debug_match1212.yaml

# 执行转换 (生成 .hdmap 文件)
python3 tools/yaml_to_hdmap.py \
    map/demo_waypoints.yaml \
    map/demo_waypoints_debug.yaml \
    map/demo_waypoints_debug_match1212.yaml
```

**预期输出**:
```
Converted: map/demo_waypoints.yaml -> map/demo_waypoints.hdmap
  scene_id: rtk_demo_3km
  checksum: sha256:...
  segments: 22, points: 1972
...
```

### 3.2 校验 checksum

**操作位置**: 上位机 (Docker 宿主机)

```bash
cd /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor

python3 - <<'PY'
import sys, yaml
from pathlib import Path
sys.path.insert(0, 'tools')
from yaml_to_hdmap import compute_checksum

for p in sorted(Path('map').glob('*.hdmap')):
    doc = yaml.safe_load(p.read_text())
    ok = compute_checksum(doc) == doc.get('checksum')
    pts = sum(len(s.get('points', [])) for s in doc.get('segments', []))
    print(f"{p.name}: valid={ok} scene_id={doc.get('scene_id')} pts={pts}")
PY
```

**预期输出** (三个文件都应该是 `valid=True`):
```
demo_waypoints.hdmap: valid=True scene_id=rtk_demo_3km pts=1972
demo_waypoints_debug.hdmap: valid=True scene_id=rtk_demo_debug pts=1257
demo_waypoints_debug_match1212.hdmap: valid=True scene_id=demo_waypoints_debug_match1212 pts=1236
```

---

## 4. 地图编辑器加载 .hdmap 并发布 MAP_META

### 4.1 启动地图编辑器 (有图形界面)

**操作位置**: 上位机 (有显示器的机器)

```bash
cd /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor
export LD_LIBRARY_PATH="$PWD/.deps/root/usr/lib/x86_64-linux-gnu"

# 加载 .hdmap 文件
./build-debug/gps_map_editor map/demo_waypoints_debug.hdmap
```

**预期**: 编辑器窗口打开，显示轨迹。

### 4.2 查看地图指纹

**操作位置**: 地图编辑器命令行界面

```
:map fingerprint
```

**预期输出**:
```
map: map/demo_waypoints_debug.hdmap | format: hil_map_v1 | scene_id: rtk_demo_debug | checksum: sha256:... | routes: 22 | points: 1257
```

### 4.3 发布 MAP_META 给 Orin

**操作位置**: 地图编辑器命令行界面

假设 Orin IP 为 `172.16.21.112`，命令端口 `5500`:

```
:hil publish-map 172.16.21.112 5500
```

**预期输出**:
```
MAP_META sent to 172.16.21.112:5500 | scene_id: rtk_demo_debug | checksum: sha256:...
```

**同时**: 可以给 Docker 上位机也发送一份 (假设 Docker 也运行 hil_gateway 监听 5500):
```
:hil publish-map 172.16.21.250 5500
```

---

## 5. UDP 模拟器测试 (本地回环)

### 5.1 启动 hil_orin (模拟下位机)

**操作位置**: 上位机或 Orin (本地测试可在上位机)

```bash
cd /home/wayne/.cache/awtest/ws/autoware/src/local-rtk/hil_orin

# 编译 (如果尚未编译)
mkdir -p build
cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j4

# 运行 (监听 15500 端口)
./hil_main 127.0.0.1 15500 15500
```

**预期输出**:
```
=== hil_orin: bare-metal HiL program ===
Peer: 127.0.0.1:15500
Local port: 15500
Control freq: 50 Hz
Starting main loop...
```

### 5.2 启动 UDP 模拟器 (发送轨迹 + MAP_META)

**操作位置**: 上位机 (新终端窗口)

```bash
cd /home/wayne/.cache/awtest/ws/autoware/src/local-rtk/tools

# 发送 GLOBAL_TRAJ + MAP_META + VEHICLE_STATE 到 15500 端口
python3 hil_udp_simulator.py \
    --target 127.0.0.1 --port 15500 \
    --duration 10 --rate 20 \
    --follow-map /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/map/demo_waypoints_debug.hdmap \
    --send-global-traj --global-traj-target 127.0.0.1:15500 \
    --send-map-meta /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/map/demo_waypoints_debug.hdmap \
    --map-meta-period 2 --map-meta-target 127.0.0.1:15500 \
    --source-id 3
```

**预期输出** (模拟器):
```
=== HiL UDP Simulator ===
Target: 127.0.0.1:15500
Duration: 10.0s @ 20.0 Hz
Mode: follow-map
Map: .../demo_waypoints_debug.hdmap
Loaded 47 map points, path length 10.85 m
GLOBAL_TRAJ: 47 points -> 127.0.0.1:15500 (sent once at start)
MAP_META: scene_id='rtk_demo_debug' checksum_len=71 -> 127.0.0.1:15500 every 2.0s
```

**预期输出** (hil_orin):
```
[MAP_META] scene_id=rtk_demo_debug checksum=sha256:...
[GLOBAL_TRAJ] Received 47 waypoints, total_length=10.8536 m
[PLAN] Goal reached
[PLAN] Goal reached
...
```

### 5.3 观察地图编辑器接收 VEHICLE_STATE

**操作位置**: 地图编辑器 (已启动 `:hil start 15500`)

如果地图编辑器也监听了 15500 端口，它会接收到模拟器发送的 VEHICLE_STATE，并在对比模式下显示轨迹偏差。

---

## 6. 实际三方部署

### 6.1 Orin 侧部署

**操作位置**: Orin Nano 8G

```bash
# 复制 hil_orin 可执行文件到 Orin
scp /home/wayne/.cache/awtest/ws/autoware/src/local-rtk/hil_orin/build/hil_main \
    jetson@172.16.21.112:~/hil_main

# SSH 到 Orin
ssh jetson@172.16.21.112

# 运行 (监听 5500，发送给上位机 172.16.21.250:5500)
~/hil_main 172.16.21.250 5500 5500
```

**预期**: Orin 等待接收 GLOBAL_TRAJ 和 MAP_META。

### 6.2 上位机侧部署 (Docker)

**操作位置**: Docker 容器或宿主机

启动 AUTOWARE 仿真 + hil_gateway (如果已配置):
```bash
# 在 aw_dev 容器内
ros2 launch hil_gateway hil_gateway.launch.py \
    target_ip:=172.16.21.112 \
    target_port:=5500
```

或者手动运行 UDP 模拟器 (不依赖 ROS2):
```bash
cd /home/wayne/.cache/awtest/ws/autoware/src/local-rtk/tools

python3 hil_udp_simulator.py \
    --target 172.16.21.112 --port 5500 \
    --duration 300 --rate 50 \
    --follow-map /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/map/demo_waypoints_debug.hdmap \
    --send-global-traj --global-traj-target 172.16.21.112:5500 \
    --send-map-meta /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/map/demo_waypoints_debug.hdmap \
    --map-meta-period 5 --map-meta-target 172.16.21.112:5500 \
    --source-id 1
```

### 6.3 地图编辑器侧

**操作位置**: 上位机 (地图编辑器)

1. 启动编辑器并加载 `.hdmap`:
   ```bash
   ./build-debug/gps_map_editor map/demo_waypoints_debug.hdmap
   ```

2. 启动 HiL 对比模式 (监听 Orin 回传的状态):
   ```
   :hil start 15500
   ```

3. 发布 MAP_META 给 Orin:
   ```
   :hil publish-map 172.16.21.112 5500
   ```

4. 查看对比结果:
   ```
   :hil status
   ```

   按 `C` 键切换对比模式显示。

---

## 7. 验证清单

### 7.1 三方 checksum 一致性

- [ ] 地图编辑器 `:map fingerprint` 显示 `checksum: sha256:...`
- [ ] Orin 日志显示 `[MAP_META] scene_id=... checksum=sha256:...`
- [ ] 两者 checksum 完全相同

### 7.2 轨迹接收

- [ ] Orin 日志显示 `[GLOBAL_TRAJ] Received N waypoints, total_length=X.XX m`
- [ ] N 与地图文件中的点数一致
- [ ] Orin 日志显示 `[PLAN] ...` 或 `[STATE] ...` (控制循环运行)

### 7.3 状态回传

- [ ] 地图编辑器 `:hil status` 显示 `HiL: N packets, last seq M`
- [ ] N > 0 (已接收到 VEHICLE_STATE)
- [ ] 按 `C` 键显示对比轨迹，有彩色线段

---

## 8. 故障排查

### 8.1 MAP_META 未收到

**症状**: Orin 日志无 `[MAP_META]` 行

**排查**:
1. 检查网络连通性:
   ```bash
   # Orin 侧
   ping 172.16.21.250
   
   # 上位机侧
   ping 172.16.21.112
   ```

2. 检查防火墙:
   ```bash
   # 确保 UDP 5500 端口未被防火墙阻止
   sudo ufw status
   ```

3. 检查地图编辑器是否加载了 `.hdmap` (不是 `.yaml`):
   ```
   :map fingerprint
   ```
   预期: `format: hil_map_v1`

### 8.2 GLOBAL_TRAJ 未收到

**症状**: Orin 日志无 `[GLOBAL_TRAJ]` 行

**排查**:
1. 检查模拟器是否运行且 `--send-global-traj` 参数正确
2. 检查 `--global-traj-target` 是否指向 Orin IP 和端口
3. 检查 Orin 是否在正确的端口监听 (`hil_main` 第三个参数)

### 8.3 Checksum 不一致

**症状**: 地图编辑器和 Orin 显示的 checksum 不同

**原因**: 三方加载了不同版本的地图文件

**解决**:
1. 确认三方使用的 `.hdmap` 文件完全相同 (可用 `sha256sum` 对比)
2. 重新运行地图编辑器并发布 MAP_META
3. 重启 Orin 上的 `hil_main`

---

## 9. 后续扩展

### 9.1 闭环仿真

当前为开环记录模式 (Orin 只接收轨迹并回传状态，不接收控制指令)。后续可扩展为闭环:
- 地图编辑器接收 Orin 的 VEHICLE_STATE
- 计算偏差并生成 CONTROL_CMD
- 发送 CONTROL_CMD 给 Orin
- Orin 执行控制指令

### 9.2 实车数据回灌

未来支持从 MCAP bag 文件回放实车数据:
- 解析 `/localization/kinematic_state` 话题
- 转换为 VEHICLE_STATE 消息
- 与仿真轨迹对比

### 9.3 多地图场景切换

支持动态切换地图:
- 地图编辑器发布 MAP_META (新 scene_id)
- Orin 检测到 checksum 变化，清空轨迹存储
- 等待新的 GLOBAL_TRAJ

---

## 附录 A: 协议速查

### MAP_META (msg_type=9)

**Payload 结构**:
```c
struct HilMapMeta {
    uint32_t scene_id_len;   // scene_id 字符串长度
    uint32_t checksum_len;   // checksum 字符串长度 (71 = "sha256:" + 64 hex)
    int64_t timestamp_us;    // 发送时间戳 (微秒)
    // 后接 scene_id_len 字节 UTF-8 字符串
    // 后接 checksum_len 字节 UTF-8 字符串
};
```

**总长度**: 16 + scene_id_len + checksum_len 字节  
**示例**: scene_id="rtk_demo_debug" (14 字节), checksum="sha256:..." (71 字节)  
**总 payload**: 16 + 14 + 71 = 101 字节

---

## 附录 B: 常用命令

### 地图编辑器命令

| 命令 | 说明 |
|------|------|
| `:map fingerprint` | 显示当前地图的 scene_id, checksum, 格式 |
| `:hil start <port>` | 启动 UDP 监听器，接收 VEHICLE_STATE |
| `:hil stop` | 停止 UDP 监听器 |
| `:hil status` | 显示接收包计数和偏差指标 |
| `:hil threshold <m>` | 设置横向偏差阈值 (米) |
| `:hil publish-map <ip> [port]` | 发布 MAP_META 给指定目标 |
| `C` (键盘) | 切换对比模式显示 |

### UDP 模拟器参数

| 参数 | 说明 |
|------|------|
| `--target <ip>` | 目标 IP |
| `--port <port>` | 目标端口 |
| `--duration <sec>` | 运行时长 (秒) |
| `--rate <hz>` | 发送频率 (Hz) |
| `--follow-map <path>` | 沿地图轨迹发送 VEHICLE_STATE |
| `--send-global-traj` | 同时发送 GLOBAL_TRAJ |
| `--global-traj-target <ip:port>` | GLOBAL_TRAJ 目标 (默认同 --target) |
| `--send-map-meta <hdmap>` | 同时发送 MAP_META |
| `--map-meta-period <sec>` | MAP_META 重发周期 (默认 5 秒) |
| `--map-meta-target <ip:port>` | MAP_META 目标 (默认同 --target) |
| `--offset <m>` | 横向偏移 (米)，用于测试偏差显示 |
| `--offset-wave <m>` | 横向振荡幅度 (米) |

---

**文档结束**  
如有疑问或发现问题，请记录详细日志并联系开发者。
