# 快捷键与命令参考

工程：`src/local/tools/gps_map_editor`（原生 C++17 / OpenGL / GLFW）。

本文件是**唯一的快捷键说明源**。代码改动若涉及按键、鼠标或命令，必须同步修改本文件，
并同时更新 `src/app/application.cpp` 中的 `helpText()` 与 `shortcutText()`（两者分别是
`F1` 帮助面板与右下角常驻面板的内容）。

## 0. 快速开始：在终端打开并加载地图

只需要一个图形会话（桌面或已转发 `DISPLAY` 的终端）。下面的命令可直接复制执行。

```bash
# 1) 进入工程目录
cd /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor

# 2) 首次使用先构建（已构建过可整段跳过）
export LD_LIBRARY_PATH="$PWD/.deps/root/usr/lib/x86_64-linux-gnu"
.deps/root/usr/bin/cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
.deps/root/usr/bin/cmake --build build -j4

# 3) 启动并加载地图（运行不需要 LD_LIBRARY_PATH）
./build/gps_map_editor map/demo_waypoints.yaml
```

地图路径是第一个命令行参数，支持 `.yaml` / `.yml` / `.geojson` / `.json` / `.csv` / `.osm`。
工程自带的几个示例：

```bash
./build/gps_map_editor map/demo_waypoints.yaml         # 3 km 作业演示（22 段轨迹 + POI）
./build/gps_map_editor map/demo_waypoints_debug.yaml   # 调试用演示
./build/gps_map_editor map/example_waypoints.yaml      # 最小示例（含倒车段）
```

也可以在启动后再加载：`Ctrl+O` 输入路径打开，`Ctrl+Shift+O` 把另一条轨迹导入为新线路。

启动后建议按这个顺序熟悉一遍（都在下文有详细说明）：

1. `F` 适应视野，`B` 显隐底图，滚轮缩放、右键拖动平移；
2. `]` / `[` 切换线路，`R` 显隐其它线路；
3. `G` 看航向箭头与 10 m 预瞄连线，`K` 按综合限速看速度剖面；
4. `A` 试一次两点对齐（`Esc` 取消，不会改数据）；
5. `Ctrl+Shift+E` 导出当前线路 CSV，`F1` 展开完整帮助。

关闭窗口（或窗口管理器快捷键）即可退出。启动命令不要用 `timeout` 包裹，否则到点会被强制结束。

## 目录

- 快速开始：见 [0. 快速开始](#0-快速开始在终端打开并加载地图)
- 快捷键：见 [1. 键盘](#1-键盘)
- 鼠标：见 [2. 鼠标](#2-鼠标)
- 命令行：见 [3. 命令行](#3-命令行)
- 可视化配色：见 [4. 可视化配色](#4-可视化配色)
- CSV 导出列与 YAML 制导块：见 [5. 制导数据：CSV 列与 YAML 块](#5-制导数据csv-列与-yaml-块)

---

## 1. 键盘

### 1.1 文件

| 快捷键 | 功能 |
| --- | --- |
| `Ctrl+O` | 打开地图文件（`.yaml` / `.yml` / `.geojson` / `.json` / `.osm` / `.csv`） |
| `Ctrl+Shift+O` | 导入一条轨迹为**新的独立线路**（当前地图保持不变） |
| `Ctrl+S` | 保存。已打开工程文件时直接覆盖；打开的是导入轨迹时默认另存为同目录 `map.yaml` |
| `Ctrl+Shift+S` | 另存为 |
| `Ctrl+E` | 导出 Lanelet2 `.osm`（全部线路） |
| `Ctrl+Shift+E` | 导出**当前线路** CSV（含航向 / 预瞄 / 曲率 / 限速列，见第 5 节） |

### 1.2 线路（track / route）

| 快捷键 | 功能 |
| --- | --- |
| `[` / `]` | 切换到上一条 / 下一条线路 |
| `Ctrl+M` | 把所有线路按最近端点拼接为一条（保留当前线路方向） |
| `R` | 显示 / 隐藏非当前线路 |
| `F` | 重新适应视野（fit view） |

> 同一时刻只有一条**活动线路**可编辑：节点拾取、拖动、插入、删除、属性、两点对齐、
> undo 都只作用于它。其它线路以淡色显示作参考。

### 1.3 视图与叠加层

| 快捷键 | 功能 |
| --- | --- |
| `B` | 显示 / 隐藏瓦片底图 |
| `+` / `-`（含小键盘） | 以屏幕中心放大 / 缩小 |
| 滚轮 | 以光标为中心缩放 |
| `G` | 制导叠加层：每个采样点的**航向箭头** + 到 **10 m 预瞄点**的连线 |
| `K` | 速度剖面叠加层：按**综合限速**给轨迹分段着色，灰色表示该点无法计算曲率 |
| `F1` | 展开 / 收起完整帮助 |

### 1.4 编辑

| 快捷键 | 功能 |
| --- | --- |
| `Delete` / `Backspace` | 删除选中点（不允许删空整条线路） |
| `Esc` | 清空当前选择 |
| `Ctrl+Z` / `Ctrl+Y` | 撤销 / 重做当前线路 |
| `1` | 选中点切换 `stop`（停车点） |
| `2` | 选中点切换 `gate`（闸机） |
| `3` | 选中点切换 `berth_wait`（机位等待） |
| `4` | 选中点切换 `lane_change_start`（可换道开始） |
| `5` | 选中点切换 `lane_change_end`（可换道结束） |
| `6` | 选中点切换 `unload`（卸货点） |
| `7` | 选中点切换 `charge`（充电点） |
| `;` 或 `/` | 打开命令行（提示符 `> `） |

属性可叠加（同一个点可以同时是停车点 + 闸机）；再次按同一数字键取消该属性。

### 1.5 两点对齐（`A`）

把虚构轨迹贴到真实瓦片地图上：

| 阶段 / 按键 | 说明 |
| --- | --- |
| `A` | 进入对齐：依次点击「轨迹节点 1」→「地图位置 1」→「轨迹节点 2」→「地图位置 2」 |
| `Enter` | 在预览阶段应用（把相似变换烘焙进经纬度，可撤销） |
| `T` | 在预览阶段追加第 3 组点，用于核对残差 |
| `Esc` | 取消对齐 |
| `A` | 对齐过程中再按一次等同取消 |

对齐期间其它快捷键被吞掉，避免误编辑；右键拖拽平移、滚轮缩放始终可用。

---

## 2. 鼠标

| 操作 | 功能 |
| --- | --- |
| 左键单击节点（9 px 内） | 选中该节点 |
| 左键拖动节点 | 移动节点 |
| 左键在空白处拖动 | 框选节点 |
| 双击线段（7 px 内） | 在该处插入节点 |
| 右键拖动 | 平移视图 |
| 滚轮 | 以光标为中心缩放 |

---

## 3. 命令行

按 `;` 或 `/` 打开，`Enter` 执行，`Esc` 退出。参数用空格分隔，`key=value` 形式。

### 3.1 点属性（作用于选中点）

```text
:attr stop|gate|berth_wait|lane_change_start|lane_change_end|unload|charge
:attr clear            清除选中点的全部属性
:attr list             列出可用属性名
```

### 3.2 点限速（作用于选中点）

```text
:point origin=<kph|clear>   该点的「来源限速」（场地标牌等几何算不出的限速），clear 取消
:point max=<kph|clear>      该点的上限覆盖线路最大限速，clear 回到线路值
:point                      不带参数时打印选中点的 origin / max / effective
```

生效限速 = `min(来源限速, 曲率限速, 上限)`。与 `:attr` 一样：保留选区、把线路标记为
`edited`、可 `Ctrl+Z` 撤销。两项都写入 YAML 的 `guidance` 块（见 5.4），CSV 只体现结果
（`max_speed_kph` / `speed_limit_kph`），不单列来源限速。

### 3.3 线路管理

```text
:route list            列出线路（当前线路带 *）
:route <序号>          切换当前线路（序号从 1 开始）
:route name <文本>     重命名当前线路
:route kind <文本>     设置当前线路类型（work / charge / 自定义）
:route delete <序号>   删除线路（至少保留一条）
:merge <序号>          把指定线路拼接到当前线路
:stitch                拼接全部线路（等价 Ctrl+M）
```

### 3.4 轨迹处理与制导参数

```text
:set width=<米>         线路宽度
:set speed=<kph>        线路最大限速（会进入 CSV 的 max_speed_kph）
:set direction=forward|backward|bidirectional
                        行驶方向；backward 表示倒车（停车位倒车），
                        该线路所有点的 heading_deg 会翻转 180 度
:set lookahead=<米>     预瞄距离，默认 10，取值 (0, 200]
:set curve_span=<米>    曲率前后邻点的目标弧长，默认 4，取值 [0.2, 50]；
                        实际接受窗口为目标值的 ±25%（默认即 3–5 m）
:set lat_acc=<米/秒²>   曲率限速用的横向加速度上限，默认 1.0，取值 (0, 20]
:set                    不带参数时打印当前制导参数

:dedup distance=<米>    去除重复点
:resample spacing=<米>  按弧长重采样
:smooth iterations=<n>  Chaikin 平滑（1..10）
```

`lookahead` / `curve_span` / `lat_acc` 只影响派生数据（航向、预瞄、曲率、限速）与会话内视图，
保存时会写进 YAML 的 `guidance_params` 作为记录，但打开文件仍恢复默认值，也不会把线路标记为
`edited`。

### 3.5 文件与信息

```text
:import <路径>         导入轨迹为新线路（等价 Ctrl+Shift+O）
:lane <lanelet id>     在已打开的 OSM 内切换 lanelet
:track                 打印当前 project / 线路 / 对齐信息
:help                  打开帮助面板（等价 F1）
```

---

## 4. 可视化配色

| 元素 | 颜色 |
| --- | --- |
| 当前线路（可编辑） | 橙色，带节点手柄与车道边界 |
| 非当前线路 | 淡蓝色；`kind=charge` 为淡紫色 |
| **倒车线路 / 倒车点** | 品红色（`direction=backward`，始终显示，无需开叠加层） |
| 起点 | 绿色菱形 |
| 终点 | 红色菱形 |
| 选中节点 | 红色圆点 |
| 点属性 | 彩色圆环（1..7 对应上表顺序） |
| `G` 航向箭头 | 青色；倒车点为品红 |
| `G` 预瞄连线 | 青色细线 + 端点小圆（10 m 预瞄点） |
| `K` 速度剖面 | 红 → 橙 → 黄 → 浅绿 → 绿 五档；灰色 = 曲率不可计算 |

节点拾取半径 9 px，线段拾取半径 7 px，双击判定 0.35 s / 8 px。

---

## 5. 制导数据：CSV 列与 YAML 块

`Ctrl+Shift+E` 导出**当前线路**。表头固定顺序如下（`ele` 仅当存在高程时出现）：

```text
latitude,longitude,x,y,azimuth_deg,
heading_deg,next_heading_deg,reverse,point_role,
lookahead_x,lookahead_y,lookahead_heading_deg,lookahead_distance_m,
curvature_1pm,curvature_valid,curvature_span_m,
curvature_speed_kph,max_speed_kph,speed_limit_kph,
ctrl_x,ctrl_y[,ele]
```

坐标系：`x/y` 与 `ctrl_x/ctrl_y` 均为 ENU 米（东 / 北）。角度为**北偏东顺时针**的度，
范围 `[0, 360)`。轨迹按点序行驶。

### 5.1 字段含义

| 列 | 含义 |
| --- | --- |
| `azimuth_deg` | 路径切线方位角（中心差分平滑），不做倒车翻转 |
| `heading_deg` | **车辆航向**：前进线路等于切线；倒车线路为切线 + 180 度 |
| `next_heading_deg` | 当前点 → 下一个点的连线方位角；最后一个点为空 |
| `reverse` | `1` = 倒车（停车位倒车）点，`0` = 正常点 |
| `point_role` | `start` / `middle` / `end`，首尾点显式标记，防止下游误用 |
| `lookahead_x/y` | 沿轨迹向前 10 m 的预瞄点（末端会截断到终点） |
| `lookahead_heading_deg` | 当前点 → 预瞄点的方位角 |
| `lookahead_distance_m` | 预瞄点实际距离（末端小于 10 m）；末点为**空** |
| `curvature_1pm` | 三点曲率，单位 1/m，左转为正；不可计算时为空 |
| `curvature_valid` | `1` = 曲率有效，`0` = 不可计算 |
| `curvature_span_m` | 实际使用的前后邻点弧长中较小值（正常约 3–5 m） |
| `curvature_speed_kph` | 曲率限速 `v = sqrt(a_lat * R) * 3.6`；直线或无效时为空 |
| `max_speed_kph` | 该点上限：线路最大限速（`:set speed=`），或用 `:point max=` 单独覆盖的值 |
| `speed_limit_kph` | 综合限速 = `min(来源限速, 曲率限速, 上限)`；没有来源限速与曲率限速时等于上限 |
| `ctrl_x/ctrl_y` | 换算到**整条轨迹控车坐标系**的坐标：原点在起点，+x 为车头朝向，+y 为左侧 |

### 5.2 计算约定（默认值，可命令行调整）

| 参数 | 默认值 | 命令行 | 说明 |
| --- | --- | --- | --- |
| 预瞄距离 | 10 m | `:set lookahead=<米>` | 沿折线弧长取点，末端截断 |
| 曲率前后跨度 | 目标 4 m（窗口 3–5 m） | `:set curve_span=<米>` | 按弧长选邻点，接受窗口为 ±25%；点距 0.2 m 时约等于前后各第 20 点 |
| 横向加速度上限 | 1.0 m/s² | `:set lat_acc=<米/秒²>` | 曲率限速 `v = sqrt(a_lat * R)`，取值 (0, 20] |
| 最短可算轨迹 | 6 m | 随 `curve_span` 变化 | 短于 1.5 倍跨度时放宽为「可取到的最远邻点」 |

当前生效值可用不带参数的 `:set` 查看，例如：

```text
:set lookahead=6.0 curve_span=3.0 lat_acc=0.8
:set
guidance params: lookahead 6.00 m | curve span 3.00 m | lat acc 0.80 m/s2
```

这三项是**会话级设置**：保存时会写进 YAML 顶层的 `guidance_params` 作为记录，但打开文件时
仍按默认值恢复，不做覆盖；修改后所有线路的派生列立即重算。

### 5.3 空值与异常约定

下游解析时以 `curvature_valid`、`point_role`、`reverse` 为准，不要假设字段非空：

- 每条轨迹的**首尾点** `curvature_valid = 0`（至少一侧没有达到最小邻点跨度的点，
  默认 3 m）。若线路短于两倍最小跨度，首尾之外的点用放宽规则计算，仍可能为 0。
- 末端 `lookahead_*` 为空；`point_role = end` 的点不要用于预瞄或前馈控制。
- 直线段 `curvature_1pm` 约为 0，`curvature_speed_kph` 为空（不构成限速约束）。
- `curvature_span_m` 明显小于 3 m 时说明点距过密或轨迹过短，曲率仅供参考。
- 倒车点的 `heading_deg` 已翻转，`ctrl_x` 仍是「车头方向为正」，无需在下游再次翻转。

### 5.4 YAML 制导块（随地图保存）

`Ctrl+S` 保存 `.yaml` 时，除了几何还会写入顶层 `guidance_params` 与每段的 `guidance` 块：
**每列一个数组，长度等于该段 `points` 的点数**。

```yaml
guidance_params: {lookahead_m: 10, curve_span_m: 4, lat_acc: 1}
segments:
  - id: main_lane
    points:
      - {x: 0.0, y: 0.0}
      - {x: 0.0, y: 2.0}
    guidance:
      azimuth_deg: [0.000, 0.000]
      heading_deg: [0.000, 0.000]
      curvature_1pm: [null, 0.000000]
      curvature_valid: [0, 1]
      curvature_span_m: [null, 4.00]
      spd_lim_curv: [null, null]
      spd_lim_origin: [null, 8.50]
      spd_lim_max: [30.00, 30.00]
      spd_lim_effective: [30.00, 8.50]
      lookahead_distance_m: [2.00, null]
```

读取规则（`src/io/yaml_io.cpp`）：

- 只有 `spd_lim_origin`（`:point origin=`）与 `spd_lim_max`（`:point max=`）是**输入**，
  打开文件后保留；其余列是快照，读入时按当前几何与制导参数重算并覆盖。
- `spd_lim_origin` 为 `null` 表示该点没有来源限速。
- `spd_lim_max` 与段级 `speed_limit_mps` 相等视为「继承线路值」，不等时才是该点覆盖，
  因此 `:set speed=` 仍能改到所有未单独覆盖的点。
- 任一阵列长度与 `points` 不一致时，**整块忽略**（按几何重新推导），不报错、不影响打开。
- `guidance_params` 仅作记录，打开文件不改变会话默认值（默认 10 m / 4 m / 1.0 m/s²）。

CSV 与 YAML 列对应关系（CSV 沿用旧列名，数值等价）：

| YAML | CSV | 说明 |
| --- | --- | --- |
| `azimuth_deg` | `azimuth_deg` | 相同 |
| `heading_deg` | `heading_deg` | 相同（倒车已翻转） |
| `curvature_1pm` | `curvature_1pm` | 相同 |
| `curvature_valid` | `curvature_valid` | 相同 |
| `curvature_span_m` | `curvature_span_m` | 相同 |
| `spd_lim_curv` | `curvature_speed_kph` | 同一数值 |
| `spd_lim_max` | `max_speed_kph` | 同一数值 |
| `spd_lim_effective` | `speed_limit_kph` | 同一数值 |
| `spd_lim_origin` | 无 | CSV 不单列，结果已体现在 `speed_limit_kph` |
| `lookahead_distance_m` | `lookahead_distance_m` | 相同 |

把 `map/` 下已有的旧地图升级为带制导列的格式：用编辑器打开后 `Ctrl+S` 覆盖保存即可，
`guidance_params` 与每段的 `guidance` 块会自动补全，不需要手工编辑；保存后文件会明显变大
（制导列按点展开，示例地图约 75 KB → 250 KB）。

