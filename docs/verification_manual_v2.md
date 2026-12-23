# HiL Phase 4.2-4.3 验证操作手册（实测版）

**版本**：2.0（基于 2026-12-23 实测）  
**日期**：2026-12-23  
**适用对象**：验证人员、测试工程师

---

## 验证前准备

### 验证分类

**类型 A：纯命令行（无界面）**  
可在任意 Linux 终端执行，无需图形界面。已实测通过。

**类型 B：需要 GUI（图形界面）**  
必须在有 X11/Wayland 的终端执行，需要显示窗口。

### 环境确认

```bash
# 1. 确认操作系统（Ubuntu 20.04/22.04）
lsb_release -a

# 2. 确认编译器版本（g++ 9.0+）
g++ --version | head -1

# 3. 确认图形界面可用性
echo $DISPLAY
# 预期输出：:0 或 :1（如果为空，说明无图形界面，跳过 GUI 测试）
```

**预期结果**：
- 操作系统：Ubuntu 20.04/22.04
- 编译器：g++ 9.4+ 或 11.0+
- 图形界面：如果 `echo $DISPLAY` 非空，则可执行 GUI 测试

### 项目路径

```bash
# 定义项目路径（后续命令中使用）
export GME_ROOT="/home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor"
export HIL_ROOT="/home/wayne/.cache/awtest/ws/autoware/src/local-rtk"

# 确认目录存在
ls -d "$GME_ROOT" "$HIL_ROOT"
```

**预期输出**：
```
/home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor
/home/wayne/.cache/awtest/ws/autoware/src/local-rtk
```

---

## 验证步骤目录

1. [A1. 编译验证](#a1-编译验证) - 类型 A
2. [A2. CompareMode 单元测试](#a2-comparemode-单元测试) - 类型 A
3. [A3. UDP 集成测试](#a3-udp-集成测试) - 类型 A
4. [B1. GUI 对比模式验证](#b1-gui-对比模式验证) - 类型 B
5. [B2. 性能测试](#b2-性能测试) - 类型 B
6. [问题排查](#问题排查)

---

## A1. 编译验证

**类型**：A（纯命令行）  
**耗时**：1-3 分钟

### 步骤 1.1：编译 gps_map_editor

```bash
cd "$GME_ROOT"
export LD_LIBRARY_PATH="$PWD/.deps/root/usr/lib/x86_64-linux-gnu"
.deps/root/usr/bin/cmake --build build-debug -j4 2>&1 | tail -20
```

**预期输出**：
```
[ 58%] Built target gme_core
[ 66%] Built target gme_core_tests
[ 87%] Built target gme_render
[100%] Built target gps_map_editor
```

**验证要点**：
- ✅ 无编译错误
- ✅ 最后一行显示 `[100%] Built target gps_map_editor`

### 步骤 1.2：确认产物

```bash
ls -lh "$GME_ROOT"/build-debug/gps_map_editor "$GME_ROOT"/build-debug/gme_core_tests
```

**预期输出**：
```
-rwxrwxr-x 1 wayne wayne 9.2M Dec 23 11:08 gps_map_editor
-rwxrwxr-x 1 wayne wayne 6.8M Dec 23 11:08 gme_core_tests
```

---

## A2. CompareMode 单元测试

**类型**：A（纯命令行）  
**耗时**：< 10 秒

```bash
cd "$GME_ROOT"
./tests/compare_mode_test
```

**预期输出**：
```
=== Test CompareMode ===
Test 1 passed: initially empty
Test 2 passed: reference set
Test 3 passed: states pushed
Test 4 passed: metrics computed (lateral_rms=0.0538516 m)
Test 5 passed: buffer capped at 1000
Test 6 passed: clear works
=== All CompareMode tests passed ===
```

**验证要点**：
- ✅ 所有 6 个测试通过
- ✅ `lateral_rms` 值在 0.01-0.1 m 范围
- ✅ 最后一行显示 `=== All CompareMode tests passed ===`

---

## A3. UDP 集成测试

**类型**：A（纯命令行）  
**耗时**：~5 秒  
**说明**：测试 UDP 数据接收功能，模拟上位机发送车辆状态。

### 步骤 3.1：一键执行测试

```bash
# 启动模拟器（后台运行 5 秒）+ 运行接收测试
cd "$HIL_ROOT"
python3 tools/hil_udp_simulator.py --target 127.0.0.1 --port 15500 --duration 5 --rate 50 2>&1 &
SIM_PID=$!
sleep 1
cd "$GME_ROOT"
./tests/hil_client_test
echo "测试退出码：$?"
wait $SIM_PID 2>/dev/null
```

**预期输出**：
```
=== HilClient Integration Test ===
Starting HilClient on port 15500...
HilClient running, waiting for packets...

Received 151 states
Client received count: 151
Last seq: 198
Cached states: 151
Last state: x=9.21835 y=3.87582 theta=1.9688 v=1

✅ Test PASSED: received 151 states in 3s
测试退出码：0
=== HiL UDP Simulator ===
Target: 127.0.0.1:15500
Duration: 5.0s @ 50.0 Hz

[  1.0s] seq=50 pos=(  10.0,   1.0) hdg= 95.7 v=1.0
[  2.0s] seq=100 pos=(   9.8,   2.0) hdg=101.5 v=1.0
[  3.0s] seq=150 pos=(   9.6,   3.0) hdg=107.2 v=1.0
[  4.0s] seq=200 pos=(   9.2,   3.9) hdg=112.9 v=1.0

Done: 249 packets in 5.0s (49.8 Hz)
```

**验证要点**：
- ✅ 接收计数 ≥ 100（3 秒 × 50 Hz = 150 包）
- ✅ 最后一行显示 `✅ Test PASSED`
- ✅ 退出码为 0
- ✅ 模拟器发送 ~50 包/秒

### 可选：分步执行（便于观察）

如果需要更详细观察，可以分两个终端执行：

**终端 1**：启动模拟器（持续 10 秒）
```bash
cd "$HIL_ROOT"
python3 tools/hil_udp_simulator.py --target 127.0.0.1 --port 15500 --duration 10 --rate 50
```

**终端 2**：等待 1 秒后运行接收测试
```bash
sleep 1
cd "$GME_ROOT"
./tests/hil_client_test
```

---

## B1. GUI 对比模式验证

**类型**：B（需要图形界面）  
**耗时**：5-10 分钟  
**前置条件**：`echo $DISPLAY` 非空

### 步骤 B1.1：准备地图文件

```bash
# 检查是否已有地图文件
ls -lh "$GME_ROOT"/map/*.yaml 2>/dev/null | head -3

# 如果没有，创建测试地图
cat > /tmp/test_map.yaml << 'YAMLEOF'
format_version: "1.0"
name: test_track
projection:
  type: enu
  origin:
    latitude: 31.2304
    longitude: 121.4737
    altitude: 0.0
segments:
  - id: segment_1
    direction: forward
    speed_limit_mps: 1.0
    points:
      - {x: 0.0, y: 0.0}
      - {x: 10.0, y: 0.0}
      - {x: 20.0, y: 5.0}
      - {x: 30.0, y: 10.0}
pois: []
YAMLEOF
echo "测试地图已创建：/tmp/test_map.yaml"
```

**验证要点**：
- ✅ 地图文件包含 `origin.latitude` 和 `origin.longitude`
- ✅ 至少有一个 `segments` 段

### 步骤 B1.2：启动地图编辑器

**终端 1**（保持运行）：

```bash
cd "$GME_ROOT"
export LD_LIBRARY_PATH="$PWD/.deps/root/usr/lib/x86_64-linux-gnu"
./build-debug/gps_map_editor /tmp/test_map.yaml
```

**预期行为**：
- ✅ 窗口标题显示 "GPS Track Map Editor"
- ✅ 地图轨迹显示在窗口中央
- ✅ 底部状态栏显示地图信息

**操作说明**：
- 按 `H` 键查看帮助
- 按 `F` 键适应视图（Fit to view）
- 鼠标滚轮缩放，拖动平移

### 步骤 B1.3：启用 HiL 对比模式

**在地图编辑器窗口中操作**：

1. 按键盘 `C` 键（切换对比模式）
2. 观察底部状态栏

**预期状态栏输出**：
```
HiL compare mode on: :hil <port> to start UDP listener
```

**验证要点**：
- ✅ 状态栏显示启用提示
- ✅ 无错误消息

### 步骤 B1.4：启动 UDP 监听器

**在地图编辑器底部命令行输入**：

```
:hil start 15500
```

按 `Enter` 执行。

**预期状态栏输出**：
```
HiL UDP listener started on port 15500
```

**验证要点**：
- ✅ 命令执行成功
- ✅ 无错误消息（如 "bind failed"）

### 步骤 B1.5：启动 UDP 模拟器（新终端）

**终端 2**：

```bash
cd "$HIL_ROOT"
python3 tools/hil_udp_simulator.py --target 127.0.0.1 --port 15500 --duration 30 --rate 50
```

**预期行为**（地图编辑器窗口）：
- ✅ 地图上出现绿色或红色轨迹
- ✅ 轨迹随模拟器更新而延伸（每 20ms 更新一次）
- ✅ 最后位置有圆圈标记
- ✅ 轨迹大致呈圆形（半径 10m）

**关键验证点**：
- 🔄 **轨迹是否显示？**（最重要）
- 🔄 **轨迹颜色**：绿色=PASS，红色=FAIL
- 🔄 **轨迹位置**：是否与地图轨迹大致对齐？

**如果轨迹不显示**：
1. 检查地图文件是否有 `origin.latitude` 和 `origin.longitude`
2. 按 `F` 键适应视图
3. 尝试缩放（滚轮）查看轨迹是否在视野外
4. 检查终端输出是否有错误消息

### 步骤 B1.6：查看状态信息

**在地图编辑器命令行输入**：

```
:hil status
```

**预期状态栏输出**：
```
HiL: 150 packets, last seq 149 | lateral RMS 0.045 m PASS
```

**验证要点**：
- ✅ 接收计数递增（每秒 +50）
- ✅ 序列号连续
- ✅ 显示一致性指标（lateral RMS）
- ✅ 显示 PASS（绿色）或 FAIL（红色）

### 步骤 B1.7：停止监听器

**在地图编辑器命令行输入**：

```
:hil stop
```

**预期状态栏输出**：
```
HiL UDP listener stopped
```

**验证要点**：
- ✅ 命令执行成功
- ✅ 轨迹停止更新（但保留显示）

### 步骤 B1.8：关闭对比模式

**在地图编辑器窗口中操作**：

按键盘 `C` 键（再次切换）。

**预期状态栏输出**：
```
HiL compare mode off
```

**验证要点**：
- ✅ 轨迹消失
- ✅ 状态栏显示关闭消息

### 步骤 B1.9：关闭程序

**终端 1**：按 `Ctrl+C` 停止地图编辑器，或直接关闭窗口。

**终端 2**：模拟器会自动在 30 秒后停止，或按 `Ctrl+C` 提前停止。

---

## B2. 性能测试

**类型**：B（需要图形界面）  
**耗时**：5-10 分钟  
**前置条件**：GUI 对比模式已验证通过

### 步骤 B2.1：CPU 占用测试

**终端 1**：启动地图编辑器 + 启用对比模式 + 启动监听  
**终端 2**：启动模拟器  
**终端 3**：监控 CPU 占用

```bash
# 找到进程 PID
pgrep gps_map_editor

# 监控 CPU（替换 <PID> 为实际值）
top -p <PID>

# 或每秒输出一次
while true; do ps -p $(pgrep gps_map_editor) -o %cpu,%mem,rss --no-headers; sleep 1; done
```

**验证要点**：
- ✅ 空闲时 CPU < 10%
- ✅ 接收数据时 CPU < 50%
- ✅ 内存占用 < 200 MB

### 步骤 B2.2：长时间运行测试

**终端 1**：启动地图编辑器，启用对比模式，启动监听  
**终端 2**：启动模拟器（持续 5 分钟）

```bash
cd "$HIL_ROOT"
python3 tools/hil_udp_simulator.py --target 127.0.0.1 --port 15500 --duration 300 --rate 50
```

**终端 3**：每 30 秒检查一次内存

```bash
for i in {1..10}; do
  echo "=== 检查 $i (30s 后) ==="
  ps -p $(pgrep gps_map_editor) -o pid,ppid,%mem,%cpu,vsz,rss
  sleep 30
done
```

**验证要点**：
- ✅ 内存占用稳定（无持续增长）
- ✅ 无崩溃、无卡死
- ✅ CPU 占用可接受（< 50%）

### 步骤 B2.3：高频率测试（可选）

```bash
# 测试 100 Hz 发送
cd "$HIL_ROOT"
python3 tools/hil_udp_simulator.py --target 127.0.0.1 --port 15500 --duration 10 --rate 100
```

**验证要点**：
- ✅ 地图编辑器不崩溃
- ✅ 轨迹更新流畅
- ✅ CPU 占用 < 60%

---

## 问题排查

### 问题 1：编译失败

**错误消息**：`fatal error: hil_transport/transport.hpp: No such file or directory`

**解决方案**：
```bash
# 确认 hil_transport 路径存在
ls -d /home/wayne/.cache/awtest/ws/autoware/src/local-rtk/hil_transport

# 如果不存在，检查项目结构
cd /home/wayne/.cache/awtest/ws/autoware/src/local-rtk
find . -name "transport.hpp"
```

### 问题 2：绑定端口失败

**错误消息**：`bind() failed: Address already in use`

**解决方案**：
```bash
# 检查端口占用
lsof -i :15500
# 或
netstat -tuln | grep 15500

# 如果使用其他端口
# 在地图编辑器中：
:hil start 15501

# 启动模拟器时使用对应端口：
python3 tools/hil_udp_simulator.py --port 15501
```

### 问题 3：轨迹不显示（GUI）

**可能原因**：
1. 地图文件缺少 `origin` 字段
2. 坐标转换错误
3. 轨迹点超出视图范围

**排查步骤**：
```bash
# 1. 检查地图文件
cat /tmp/test_map.yaml | grep -A 3 "origin"

# 2. 确认有 origin.latitude 和 origin.longitude
# 输出应类似：
#   origin:
#     latitude: 31.2304
#     longitude: 121.4737

# 3. 在地图编辑器中按 F 键适应视图
# 4. 缩放地图查看轨迹是否在视野内
```

**如果仍然不显示**：
- 检查地图编辑器终端是否有错误输出
- 确认模拟器正在发送数据（观察终端输出）
- 尝试使用 `:hil status` 确认接收计数 > 0

### 问题 4：接收计数为 0

**可能原因**：
1. 模拟器未启动或已退出
2. 端口不匹配
3. 防火墙阻止

**排查步骤**：
```bash
# 1. 确认模拟器正在运行
ps aux | grep hil_udp_simulator

# 2. 确认端口一致
# 地图编辑器中：:hil start 15500
# 模拟器：--port 15500

# 3. 检查防火墙（如果启用）
sudo ufw status
# 如果阻止，添加规则：
# sudo ufw allow 15500/udp
```

### 问题 5：性能问题（GUI 卡顿）

**解决方案**：
```bash
# 1. 降低发送频率
python3 tools/hil_udp_simulator.py --rate 20

# 2. 关闭底图显示（在地图编辑器中）
# 按 B 键

# 3. 关闭其他叠加层
# 按 G 关闭 guidance，按 K 关闭 speed profile
```

---

## 验证清单

使用此清单记录验证结果，并标注哪些测试已执行、哪些跳过。

| 测试项 | 预期结果 | 实际结果 | 状态 |
|--------|----------|----------|------|
| **A1. 编译成功** | 无错误，生成可执行文件 | | ☐ |
| **A2. CompareMode 单元测试** | 6 个测试全部通过 | | ☐ |
| **A3. UDP 集成测试** | 接收 ≥100 包/3秒，退出码 0 | | ☐ |
| B1. GUI 启动 | 窗口显示，地图加载 | | ☐ |
| B1. 启用对比模式 | 状态栏提示 | | ☐ |
| B1. 启动 UDP 监听 | 命令成功 | | ☐ |
| **B1. 轨迹显示** | **绿色/红色轨迹** | | ☐ |
| **B1. 轨迹位置** | **与地图对齐** | | ☐ |
| B1. 查看状态 | 显示计数和指标 | | ☐ |
| B1. 停止监听 | 命令成功 | | ☐ |
| B1. 关闭对比模式 | 轨迹消失 | | ☐ |
| B2. 性能（CPU） | < 50% | | ☐ |
| B2. 性能（内存） | < 200 MB | | ☐ |
| B2. 长时间运行 | 无崩溃，无泄漏 | | ☐ |

**状态说明**：
- ☐ = 未执行
- ✅ = 通过
- ❌ = 失败（记录问题描述）
- ⏭️ = 跳过（无图形界面，或可选测试）

**验证人员**：__________________  
**验证日期**：__________________  
**总体结论**：☐ 通过  ☐ 部分通过  ☐ 失败  
**备注**：

---

## 反馈模板

如果发现问题，请使用以下模板反馈：

```
**问题描述**：
[简要描述问题现象]

**复现步骤**：
1. [步骤 1]
2. [步骤 2]
3. [问题出现]

**预期行为**：
[应该发生什么]

**实际行为**：
[实际发生了什么]

**环境信息**：
- 操作系统：[Ubuntu 版本]
- 编译器：[g++ 版本]
- 地图文件：[文件路径]

**日志输出**：
[粘贴相关错误消息或日志]

**截图**（如适用）：
[如有截图，请附上]
```

**快速诊断命令**（反馈时请附上输出）：
```bash
# 1. 环境信息
echo "=== 环境信息 ==="
lsb_release -a
g++ --version | head -1
echo "DISPLAY=$DISPLAY"

# 2. 项目路径确认
echo "=== 项目路径 ==="
echo "GME_ROOT=$GME_ROOT"
echo "HIL_ROOT=$HIL_ROOT"
ls -d "$GME_ROOT" "$HIL_ROOT" 2>&1

# 3. 编译状态
echo "=== 编译状态 ==="
ls -lh "$GME_ROOT"/build-debug/gps_map_editor 2>&1

# 4. 端口占用
echo "=== 端口 15500 ==="
lsof -i :15500 2>&1 || netstat -tuln | grep 15500
```

---

**文档版本**：2.0  
**最后更新**：2026-12-23  
**维护人员**：HiL 开发团队
