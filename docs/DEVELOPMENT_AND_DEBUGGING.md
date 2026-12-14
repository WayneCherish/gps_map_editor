# 开发与调试指南（IDE / 命令行）

适用工程：`src/local/tools/gps_map_editor`（原生 C++17，无 Qt，OpenGL + GLFW）。
本机约定：

- 系统未安装 `cmake`，使用工程自带的 `.deps/root/usr/bin/cmake`。
- 依赖库在 `.deps/root/usr`；`CMakeLists.txt` 已把该目录加入 `CMAKE_PREFIX_PATH`，并写入 `RUNPATH`，因此 **运行生成的可执行文件不需要设置 `LD_LIBRARY_PATH`**，但 **运行本地 cmake 需要**。
- 调试器：`/usr/bin/gdb`。IDE：`/snap/bin/code`（VS Code）。无 `lldb`、无 `ninja`。
- GUI 需要 `DISPLAY`；纯命令行调试请把断点放在业务函数，不要停留在每帧渲染/事件循环里。

工程根目录记为：

```bash
cd /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor
```

## 目录

- [1. 构建（Debug / Release）](#1-构建debug--release)
- [2. IDE 进入工程](#2-ide-进入工程)
- [3. 命令行分步调试（gdb）](#3-命令行分步调试gdb)
- [4. 提交前验证清单](#4-提交前验证清单)
- [5. 功能与操作手册](#5-功能与操作手册)
- 逐项验证与预期输出见 [VERIFICATION.md](VERIFICATION.md)
- 快捷键、鼠标、命令与 CSV 列的完整清单见 [SHORTCUTS.md](SHORTCUTS.md)

---

## 1. 构建（Debug / Release）

```bash
cd /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor
export LD_LIBRARY_PATH="$PWD/.deps/root/usr/lib/x86_64-linux-gnu"   # 仅供本地 cmake 使用

# Debug（调试用，带 -g）
.deps/root/usr/bin/cmake -S . -B build-debug -DCMAKE_BUILD_TYPE=Debug
.deps/root/usr/bin/cmake --build build-debug -j4

# Release（日常运行）
.deps/root/usr/bin/cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
.deps/root/usr/bin/cmake --build build -j4
```

产物：

| 文件 | 说明 |
| --- | --- |
| `build-debug/gps_map_editor` | GUI 主程序 |
| `build-debug/gme_core_tests` | 核心与格式测试 |
| `build-debug/compile_commands.json` | IDE 智能提示所需的编译数据库 |

运行：

```bash
./build-debug/gps_map_editor /path/to/track.csv
./build-debug/gme_core_tests
.deps/root/usr/bin/ctest --test-dir build-debug --output-on-failure
```

---

## 2. IDE 进入工程

### 2.1 VS Code（已安装）

1. 打开目录：`code /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor`。
2. 安装扩展 `ms-vscode.cpptools`（C/C++）。无需 CMake Tools；若要安装 CMake Tools，请在设置中把 `cmake.cmakePath` 指向 `.deps/root/usr/bin/cmake`，并为其终端环境注入上面的 `LD_LIBRARY_PATH`。
3. 新建 `.vscode/c_cpp_properties.json`，让 IntelliSense 直接读编译数据库：

```json
{
  "configurations": [
    {
      "name": "Linux",
      "compileCommands": "${workspaceFolder}/build-debug/compile_commands.json",
      "cppStandard": "c++17",
      "intelliSenseMode": "linux-gcc-x64"
    }
  ],
  "version": 4
}
```

4. 新建 `.vscode/tasks.json`（`Ctrl+Shift+B` 一键 Debug 构建）：

```json
{
  "version": "2.0.0",
  "options": {
    "env": {
      "LD_LIBRARY_PATH": "${workspaceFolder}/.deps/root/usr/lib/x86_64-linux-gnu"
    }
  },
  "tasks": [
    {
      "label": "cmake configure (debug)",
      "type": "shell",
      "command": "${workspaceFolder}/.deps/root/usr/bin/cmake",
      "args": ["-S", ".", "-B", "build-debug", "-DCMAKE_BUILD_TYPE=Debug"],
      "problemMatcher": []
    },
    {
      "label": "build (debug)",
      "type": "shell",
      "command": "${workspaceFolder}/.deps/root/usr/bin/cmake",
      "args": ["--build", "build-debug", "-j4"],
      "dependsOn": "cmake configure (debug)",
      "group": { "kind": "build", "isDefault": true },
      "problemMatcher": ["$gcc"]
    }
  ]
}
```

5. 新建 `.vscode/launch.json`，按 `F5` 分步调试：

```json
{
  "version": "0.2.0",
  "configurations": [
    {
      "name": "调试 gps_map_editor",
      "type": "cppdbg",
      "request": "launch",
      "program": "${workspaceFolder}/build-debug/gps_map_editor",
      "args": [
        "/home/wayne/.trae-cn/attachments/772d226e-d6d0-48fd-bbc9-ae4fb68dd664_312_cargo_01.csv"
      ],
      "cwd": "${workspaceFolder}",
      "stopAtEntry": false,
      "externalConsole": false,
      "MIMode": "gdb",
      "miDebuggerPath": "/usr/bin/gdb",
      "environment": [
        { "name": "GME_TILE_URL", "value": "https://tile.openstreetmap.org/{z}/{x}/{y}.png" }
      ],
      "preLaunchTask": "build (debug)",
      "setupCommands": [
        { "text": "-enable-pretty-printing", "ignoreFailures": true },
        { "text": "set pagination off", "ignoreFailures": true }
      ]
    },
    {
      "name": "调试核心测试",
      "type": "cppdbg",
      "request": "launch",
      "program": "${workspaceFolder}/build-debug/gme_core_tests",
      "args": [],
      "cwd": "${workspaceFolder}",
      "stopAtEntry": false,
      "externalConsole": false,
      "MIMode": "gdb",
      "miDebuggerPath": "/usr/bin/gdb",
      "preLaunchTask": "build (debug)"
    }
  ]
}
```

调试时常用面板：左侧“运行和调试”看调用栈与变量；“断点”面板可加条件断点（右键断点 → 编辑条件，例如 `i == 500`）。

### 2.2 CLion

1. `File → Open` 选择 `gps_map_editor` 目录（含 `CMakeLists.txt`）。
2. CLion 自带 CMake，无需本机 cmake；本工程会自动把 `.deps/root/usr` 加入前缀路径，直接 Reload 即可解析依赖。
3. `Settings → Build, Execution, Deployment → CMake`：把 `Build type` 设为 `Debug`；若提示找不到编译器，确认使用系统 `g++`。
4. 运行/调试目标选 `gps_map_editor`，在 `Run → Edit Configurations` 的 `Program arguments` 填 CSV 路径，`Working directory` 设为工程根。
5. 底图源可用环境变量覆盖：在配置的 `Environment variables` 中加 `GME_TILE_URL=...`。

### 2.3 其他编辑器

任意支持 `compile_commands.json` 的 LSP（clangd 等）都可用：

```bash
export LD_LIBRARY_PATH="$PWD/.deps/root/usr/lib/x86_64-linux-gnu"
.deps/root/usr/bin/cmake -S . -B build-debug -DCMAKE_BUILD_TYPE=Debug -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
```

---

## 3. 命令行分步调试（gdb）

### 3.1 启动

```bash
cd /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor
gdb --args ./build-debug/gps_map_editor "/home/wayne/.trae-cn/attachments/772d226e-d6d0-48fd-bbc9-ae4fb68dd664_312_cargo_01.csv"
```

进入 gdb 后依次输入：

```gdb
set pagination off
break gme::app::Application::run
run
bt
next
step
continue
```

### 3.2 关键断点位置

| 目的 | 断点 |
| --- | --- |
| 程序入口 | `gme::app::Application::run`（[application.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/app/application.cpp#L76-L76)） |
| 文本命令解析 | `gme::app::Application::executeCommand`（[application.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/app/application.cpp#L479-L479)） |
| 鼠标点选/框选 | `gme::app::Application::handleMouseButton`（[application.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/app/application.cpp#L727-L727)） |
| 拖动节点 | `gme::app::Application::handleCursor`（[application.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/app/application.cpp#L799-L799)） |
| 插点 / 删点 | `gme::app::Application::insertPointAt`（[application.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/app/application.cpp#L896-L896)）、`deleteSelection` |
| XY 与航向重算 | `gme::recomputeDerived`（[geometry.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/core/geometry.cpp#L107-L107)） |
| 航向计算 | `gme::azimuthDegrees`（[geometry.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/core/geometry.cpp#L15-L15)） |
| 去重 / 重采样 / 平滑 | `gme::removeDuplicatePoints`、`gme::resampleByArcLength`、`gme::chaikin` |
| 文件分发 | `gme::openDocument`、`gme::saveDocument`（[document_io.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/io/document_io.cpp#L21-L40)） |
| OSM 读写 | `gme::writeOsm`（[osm_io.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/io/osm_io.cpp#L307-L307)）、`gme::readOsm` |
| 瓦片请求 | `gme::render::TileManager::fetch`、`processCompleted`、`visibleTiles`（[tile_manager.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/render/tile_manager.cpp#L283-L283)） |

按文件行号下断点也可，例如：

```gdb
break src/core/geometry.cpp:107
```

### 3.3 常用 gdb 命令

| 命令 | 作用 |
| --- | --- |
| `run` / `r` | 启动程序 |
| `next` / `n` | 单步跳过（不进入函数） |
| `step` / `s` | 单步进入函数 |
| `finish` | 运行到当前函数返回 |
| `continue` / `c` | 继续到下一个断点 |
| `bt` | 打印调用栈（`bt 5` 只看 5 层） |
| `frame N` / `f N` | 切换到栈帧 N |
| `print 表达式` / `p` | 求值，如 `p document.routes[document.activeRoute].width` |
| `p document.routes[document.activeRoute].centerline.size()` | 查看点数（需 STL pretty-printer） |
| `p document.routes[document.activeRoute].centerline[0]` | 查看首点经纬度与 XY |
| `watch document_.routes[document_.activeRoute].centerline.size()` | 监视变量变化 |
| `info breakpoints` | 列出断点 |
| `condition 1 i == 500` | 给 1 号断点加条件 |
| `delete 1` | 删除 1 号断点 |
| `disable 1` / `enable 1` | 禁用/启用 |
| `thread apply all bt` | 所有线程调用栈（排查瓦片线程） |
| `set var document_.routes[document_.activeRoute].width = 4.0` | 运行时修改变量 |

容器类观察技巧：先 `p document_.routes[document_.activeRoute].centerline.size()`，若未加载 pretty-printer，可 `p document_.routes[document_.activeRoute].centerline._M_impl._M_start[0]` 或用 `frame` + 局部变量查看。

### 3.4 批处理（可脚本化，便于 CI/复现）

```bash
gdb -batch \
  -ex 'set pagination off' \
  -ex 'break gme::app::Application::run' \
  -ex run \
  -ex 'bt 3' \
  -ex 'print argc' \
  --args ./build-debug/gps_map_editor /path/to/track.csv
```

本机已实测输出断点命中信息与 `main → Application::run` 调用栈。

### 3.5 分步调试核心算法（无需 GUI）

```bash
gdb --args ./build-debug/gme_core_tests
```

```gdb
break gme::recomputeDerived
break testUploadedSample
run
next
p document.routes[document.activeRoute].centerline[0].x
p document_.routes[document_.activeRoute].centerline[0].y
```

`testUploadedSample` 可直接验证上传轨迹：1100 点、约 549.34 m、首点 XY 为 0。

### 3.6 内存与未定义行为检查

```bash
export LD_LIBRARY_PATH="$PWD/.deps/root/usr/lib/x86_64-linux-gnu"
.deps/root/usr/bin/cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer"
.deps/root/usr/bin/cmake --build build-asan -j4
ASAN_OPTIONS=detect_leaks=1 ./build-asan/gme_core_tests
```

### 3.7 断点场景速查

1. **首点 XY 不是 0**
   `break gme::recomputeDerived` → 查看 `document.origin.valid`、`document.routes[document.activeRoute].centerline[0]`；确认导入时已固定原点。
2. **正北航向显示 360°**
   `break gme::azimuthDegrees` → 查看 `dx/dy`；实现已把 `>= 360 - 1e-6` 归一为 0。
3. **`:set` / `:dedup` 报错**
   `break Application::executeCommand` → `next` 逐步看 `tokens`、`valueOf()`、`parseNumber()` 分支。
4. **OSM 导出后无法加载**
   `break gme::writeOsm` → 查看 `document.routes[document.activeRoute].width`、`direction`、`centerline.size()`；导出后用 Lanelet2 校验：
   ```bash
   docker exec aw_dev bash -lc 'source /opt/ros/jazzy/setup.bash >/dev/null; python3 - <<PY
   import lanelet2
   proj = lanelet2.projection.LocalCartesianProjector(lanelet2.io.Origin(31.1505116022, 121.7800600107))
   m = lanelet2.io.load("/tmp/gme_out2/lanelet2_map.osm", proj)
   print(len(list(m.laneletLayer)), len(list(m.laneletLayer)[0].centerline))
   PY'
   ```
5. **底图不显示**
   `break gme::render::TileManager::fetch`，同时确认 `GME_TILE_URL`；`~/.cache/gps_map_editor/tiles/<z>/<x>/<y>.png` 有文件说明下载成功，无文件则是网络/URL 问题。断网时界面显示灰色占位属预期。
6. **退出崩溃**
   `break gme::render::Renderer::shutdown` 与 `TileManager::shutdown`，确认释放发生在 `glfwDestroyWindow` 之前。

### 3.8 本地/离线瓦片调试

`GME_TILE_URL` 支持任意 XYZ 模板：

```bash
GME_TILE_URL='https://tile.openstreetmap.org/{z}/{x}/{y}.png' ./build-debug/gps_map_editor track.csv
```

工程内收编了同一套瓦片的资源，可完全离线：

- `map/basemap/index.html`：maptalks 查看器（引擎内联，瓦片仍指向内网服务），用于人工核对 extent、中心点和取点。
- `map/basemap/fetch_tiles.sh`：把 extent 范围内的瓦片镜像到 `map/basemap/tiles/{z}/{x}/{y}.png`，默认 z12–19（`GME_TILE_MAX_ZOOM` / `GME_TILE_MIN_ZOOM` 可调）。
- `map/basemap/manifest.yaml`：抓取状态（source/extent/zoom/数量/体积/更新时间），由脚本生成。

实测：服务实际只覆盖 `121.7731–121.8569E / 31.1035–31.1752N`（小于 index.html 声明的 extent），因此 z12–19 完整镜像是 **19,977 张 / 约 95 MB**（`du` 统计 152 MB 含 4KB 块对齐），声明范围内其余 68,431 张由服务返回 404 并记为 `tiles_unavailable`；`manifest.yaml` 为 `status: complete`、`tiles_failed: 0`。样例工程默认 `zoom 18` 已包含在镜像内。

注意：仓库自带的 `map/example_waypoints.yaml`、`map/demo_waypoints*.yaml` 原点是 `31.2304/121.4737`，轨迹在其北侧约 74 km（视野约 `31.90N/121.51E`），不在内网服务覆盖范围内，在线时只能靠 OSM 回退，离线自然没有底图。验证离线请用落在上段覆盖范围内的工程。

```bash
# 首次或补全（已存在的瓦片跳过，可反复运行）
./map/basemap/fetch_tiles.sh

# 在仓库根目录直接运行即可自动使用 map/basemap/tiles，无需设置环境变量
./build-debug/gps_map_editor map/example_waypoints.yaml

# 也可以显式指定（优先级最高）
GME_TILE_DIR="$PWD/map/basemap/tiles" ./build-debug/gps_map_editor map/example_waypoints.yaml
```

瓦片目录的优先级：`GME_TILE_DIR` > 当前目录下的 `map/basemap/tiles`（或 `../map/basemap/tiles`，覆盖从 `build/`、`build-debug/` 启动）> `~/.cache/gps_map_editor/tiles`。在线源优先级：`GME_TILE_URL` > 工程 YAML 的 `basemap.source` > 内置内网瓦片服务（与 `map/basemap/index.html` 相同，`http://172.16.11.101:28080/tiles/{z}/{x}/{y}.png?v=2`）> 互联网 OpenStreetMap。

每张瓦片都是**先读本地镜像，缺失再走内网服务并写回本地，内网也拿不到才回退互联网**；互联网回退瓦片只显示、不落盘，避免把公网底图混进内网镜像。`GME_TILE_FALLBACK_URL` 可覆盖回退地址，设为空字符串则禁用回退（离线自测时使用）。`GME_TILE_DIR` 同时是读写缓存目录；磁盘缓存只按 `z/x/y` 索引、不区分瓦片源，切换底图前请换目录或清空旧瓦片。若之前按 VERIFICATION 步骤 13 跑过纯色 mock 瓦片测试，默认缓存里会留下约 40 张蓝灰色块并覆盖同坐标的真实瓦片，表现为“底图成片纯色、像没下载全”；清空缓存或改用仓库镜像即可。没有脚本时，也可以先手工按 `z/x/y.png` 放入缓存目录，或用本地 HTTP 服务：

```bash
python3 -m http.server 8766 --directory ~/.cache/gps_map_editor/tiles
GME_TILE_URL='http://127.0.0.1:8766/{z}/{x}/{y}.png' ./build-debug/gps_map_editor track.csv
```

### 3.9 GUI 调试注意事项

- 需要图形会话；纯 SSH 无 `DISPLAY` 时无法建窗，会输出 `failed to create window (is a display available?)`。
- 程序优先使用 X11（兼容 GLEW）；在 Wayland 会话下会通过 XWayland 运行。
- 事件循环单线程：在 `render`、`drawBaseMap` 等每帧函数下断点会非常频繁，建议改用条件断点或只在业务函数下断。
- 调试退出流程时注意：`Renderer::shutdown()` 必须在 GL 上下文仍有效时执行，先于 `glfwDestroyWindow`。

---

## 4. 提交前验证清单

```bash
cd /home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor
export LD_LIBRARY_PATH="$PWD/.deps/root/usr/lib/x86_64-linux-gnu"
.deps/root/usr/bin/cmake --build build-debug -j4
.deps/root/usr/bin/ctest --test-dir build-debug --output-on-failure
./build-debug/gps_map_editor /path/to/track.csv   # 手动检查底图、编辑、撤销、导出
```

完整的功能走查（17 个步骤）见 [VERIFICATION.md](VERIFICATION.md)。

---

## 5. 功能与操作手册

本节是编辑器的日常操作说明。逐项验证、预期输出与失败排查见 [VERIFICATION.md](VERIFICATION.md)。

### 5.1 GUI 常驻快捷键面板

窗口右下角常驻显示快捷键定义，右上角显示线路列表（`*` 表示当前编辑线路），不再需要先按 F1。F1 仍可展开完整帮助。

完整清单（键盘 / 鼠标 / 命令行 / CSV 列）以 [SHORTCUTS.md](SHORTCUTS.md) 为准；下表只列常用项。

| 快捷键 | 功能 |
| --- | --- |
| `1` / `2` / `3` | 给选中点切换 停车点 / 闸机 / 机位等待 |
| `4` / `5` | 给选中点切换 可换道开始 / 可换道结束 |
| `6` / `7` | 给选中点切换 卸货点 / 充电点 |
| `[` / `]` | 切换上一条 / 下一条线路 |
| `Ctrl+Shift+O` | 导入一条轨迹为新的独立线路 |
| `Ctrl+M` | 把所有线路按最近端点拼接为一条 |
| `R` | 显示 / 隐藏非当前线路 |
| `B` | 显示 / 隐藏瓦片底图 |
| `F` | 重新适应视野（fit view） |
| `Ctrl+O` / `Ctrl+S` | 打开 / 保存地图（默认 `.yaml`；另存可用 `.geojson` / `.json`） |
| `Ctrl+Shift+S` | 另存为 |
| `Ctrl+E` / `Ctrl+Shift+E` | 导出 Lanelet2 OSM（全部线路）/ 导出当前线路 CSV |
| 左键 / 拖动 / 双击线段 | 选点 / 移动点 / 插入点 |
| 右键拖动 / 滚轮 / `+` `-` | 平移 / 以光标为中心缩放 / 以屏幕中心缩放 |
| 框选 + `Delete` | 批量删除点 |
| `Ctrl+Z` / `Ctrl+Y` | 撤销 / 重做当前线路 |
| `:` 或 `/` | 打开命令输入 |

属性可叠加：同一个点可同时是「停车点 + 闸机」。再次按同一数字键会取消该属性。属性以彩色圆环绘制在线路点上，颜色依次对应上表 1–7。

### 5.2 多线路组织

- **分别编辑**：先 `Ctrl+O` 打开作业线路，再 `Ctrl+Shift+O` 导入充电线路；两条线路可能重叠，互不影响。用 `[` / `]` 切换当前线路，只有当前线路可编辑，其他线路以淡色显示。
- **拼接**：`Ctrl+M` 将所有线路按最近端点自动拼接（保留当前线路方向，必要时反转被拼接线路）。也可用 `:merge <序号>` 只合并指定线路。
- **命名/分类**：`:route name 作业线路`、`:route kind charge`；线路列表会显示名称与类型。
- **删除线路**：`:route delete <序号>`（至少保留一条）。

### 5.3 完整命令清单

```text
# 点属性（作用于选中点）
:attr stop|gate|berth_wait|lane_change_start|lane_change_end|unload|charge
:attr clear            清除选中点全部属性
:attr list             列出可用属性名

# 点限速（作用于选中点，写入 YAML 的 guidance 块）
:point origin=<kph|clear>   该点来源限速（场地标牌等）
:point max=<kph|clear>      该点上限覆盖线路最大限速
:point                      不带参数时打印选中点的 origin / max / effective

# 当前线路
:route list            列出线路
:route <序号>          切换当前线路
:route name <文本>     重命名当前线路
:route kind <文本>     设置当前线路类型（如 work / charge）
:route delete <序号>   删除线路
:merge <序号>          把指定线路拼接到当前线路
:stitch                拼接全部线路

# 轨迹处理
:set width=<米> speed=<kph> direction=forward|backward
:resample spacing=<米>      按弧长重采样
:smooth iterations=<n>      Chaikin 平滑
:dedup distance=<米>        去除重复点

# 文件与视图
:import <路径>         导入轨迹为新线路（等价 Ctrl+Shift+O）
:lane <lanelet id>     在已打开的 OSM 内切换 lanelet
:help                  显示快捷键帮助（等价 F1）
```

### 5.4 GeoJSON 工程格式（兼容保存）

保存的 `.geojson` 仍是标准 FeatureCollection，但包含多条 `role=lane` 的 Feature：

```json
{
  "type": "FeatureCollection",
  "schemaVersion": 2,
  "activeRoute": 0,
  "origin": {"latitudeDeg": 31.15, "longitudeDeg": 121.78, "elevation": 0, "valid": true},
  "features": [
    {
      "type": "Feature",
      "properties": {
        "role": "lane", "id": 1, "name": "work", "kind": "work",
        "width": 3.5, "speedLimitKph": 30, "direction": "forward",
        "predecessorIds": [], "successorIds": [],
        "pointAttributes": [[], ["stop", "gate"], ["unload"]]
      },
      "geometry": {"type": "LineString", "coordinates": [[121.78, 31.15], [121.78001, 31.15]]}
    }
  ]
}
```

`pointAttributes` 与 `coordinates` 按下标一一对应，空数组表示该点无属性。旧版单线路 GeoJSON（含 `rawTrack` + `lane`）仍可打开。OSM 导出会把每条线路写成一个独立 lanelet。

### 5.5 手工验证要点

构建 / 测试命令见 §1 与 §4，完整步骤见 [VERIFICATION.md 步骤 15–17](VERIFICATION.md)。手工检查顺序：

1. 窗口右下角出现快捷键面板，右上角出现 `routes (1)` 列表。
2. 框选若干轨迹点，按 `1`，点旁出现红色属性环；再按 `1` 属性消失。
3. 按 `Ctrl+Shift+O` 导入同一 CSV（或另一条轨迹），右上角线路数变为 2；用 `[` / `]` 切换，按 `R` 可隐藏其他线路。
4. `Ctrl+S` 默认保存为 `.yaml`；若要 GeoJSON 工程，用 `Ctrl+Shift+S` 另存为 `custom_map.geojson`。重新打开后线路数、当前线路、点位属性均保留。
5. 按 `Ctrl+M` 后线路数变为 1，轨迹按最近端点连接。
6. `Ctrl+E` 导出 OSM，Lanelet2 可加载且 lanelet 数量等于线路数。

### 5.6 rtk_demos YAML 格式（主保存格式）

编辑器现在以 `local-rtk/rtk_demos` 的航点 YAML 作为**默认保存格式**：导入任意轨迹（CSV / GeoJSON / OSM）后按 `Ctrl+S`，默认路径会落到源文件同目录的 `map.yaml`。`.yaml` / `.yml` 也可直接打开。

参考样例：[example_waypoints.yaml](file:///home/wayne/.cache/awtest/ws/autoware/src/local-rtk/rtk_demos/maps/example_waypoints.yaml) 与 [demo_waypoints.yaml](file:///home/wayne/.cache/awtest/ws/autoware/src/local-rtk/rtk_demos/maps/demo_waypoints.yaml)。

```yaml
format_version: "1.0"
name: stage2_example
project:                     # 一套瓦片地图对应一个 project（可选，旧文件无此块时按默认值）
  id: cargo_yard             # 缺省时保存时取文件名的 stem
  name: cargo yard
  created_at: "2026-12-11T00:00:00Z"
  description: shared tiles for yard tracks
basemap:                     # 底图（瓦片）与该项目的默认视图（可选）
  source: "https://tile.openstreetmap.org/{z}/{x}/{y}.png"
  center: {latitude: 31.2304, longitude: 121.4737}
  zoom: 17                   # 打开时据此还原相机
  bbox: [121.470, 31.228, 121.478, 31.234]   # min_lon, min_lat, max_lon, max_lat（可选）
projection:
  type: enu
  origin:
    latitude: 31.230400     # 单位：度
    longitude: 121.473700
    altitude: 4.0           # 单位：米
pois:
  - id: parking_start
    type: parking            # parking | gate_wait | ...
    frame: local             # local -> x,y ; geo -> latitude,longitude
    segment_id: egress_parking
    scope: track             # project（默认，所有轨迹共享）| track（仅 track_id 可见）
    track_id: egress_parking # scope=track 时必填；缺省回退到 segment_id
    x: 0.0
    y: 0.0
    yaw_deg: 90.0            # 可选
    gate_id: left            # 可选（gate_wait）
    note: "起点停车位"        # 可选（中文会原样往返，仅 GUI 文本暂不渲染）
segments:
  - id: egress_parking       # 轨迹 id（字符串，POI 的 segment_id 指向它）
    kind: work               # work | charge | 自定义
    status: raw              # raw（导入未改）| edited（编辑过）| final
    source:                  # 导入来源（手写文件可省略）
      path: /data/track.csv
      format: csv
      imported_at: "2026-12-11T01:00:00Z"
    direction: forward       # forward | reverse（reverse 映射到 Backward）
    speed_limit_mps: 1.0     # 注意是米/秒，读写时按 ×3.6 换算 speedLimitKph
    frame: local
    points:
      - {x: 0.0, y: 0.0}     # 支持 flow 与 block 两种点写法
    guidance:                # 制导列，每列一个数组，长度必须等于 points 数（可选）
      azimuth_deg: [0.000, 0.000]
      heading_deg: [0.000, 0.000]
      curvature_1pm: [null, 0.000000]
      curvature_valid: [0, 1]
      curvature_span_m: [null, 4.00]
      spd_lim_curv: [null, null]
      spd_lim_origin: [null, 8.50]    # 输入：该点来源限速（:point origin=）
      spd_lim_max: [30.00, 30.00]     # 输入：该点上限，等于段级限速表示继承
      spd_lim_effective: [30.00, 8.50]
      lookahead_distance_m: [2.00, null]
```

顶层还会写一行 `guidance_params: {lookahead_m: 10, curve_span_m: 4, lat_acc: 1}`
（会话内的制导参数，仅作记录，打开文件不改变默认值）。

字段约定 / 注意事项：

- 坐标为相对 `projection.origin` 的 ENU 局部米（`x`=东，`y`=北）。读取时由 x/y 反算经纬度，保存时写出 x/y。
- `project` / `basemap` / `kind` / `status` / `source` / `scope` 都是**可选增量字段**：旧 rtk_demos 文件缺少它们时分别落到 `status=raw`、`scope=project`、`kind=work`、无 project/basemap，读写往返不报错。
- `direction` 的取值是 `forward` / `reverse`（**不是** `backward`）；`reverse` 与编辑器的 `LaneDirection::Backward` 互转。
- 限速字段是 `speed_limit_mps`（米/秒），与 `Lane::speedLimitKph` 按 3.6 换算。
- `guidance` 块里只有 `spd_lim_origin`（`:point origin=`）与 `spd_lim_max`（`:point max=`）是输入，
  打开时保留；其余列读入时按几何重算覆盖。任一阵列长度与 `points` 不一致则整块忽略。
  `spd_lim_max` 等于段级限速时按「继承」处理，保证 `:set speed=` 仍对未覆盖的点生效。
- POI 独立于线路点存在，通过 `segment_id` 关联；`frame: geo` 的 POI 用经纬度，`frame: local` 的用 x/y。`scope: project` 的 POI 对该 project 内所有轨迹可见，`scope: track` 的只属于 `track_id` 指向的那条轨迹。
- 解析器为该 schema 子集的最小实现，支持 block / flow 点、`#` 注释、引号标量、以及“序列项与父键同级”的写法。实现见 [yaml_io.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/io/yaml_io.cpp)。
- GeoJSON 仍可通过 `Ctrl+Shift+S` 指定 `.geojson` 扩展名保存/打开，CSV / OSM 导出链路不变。

### 5.7 地图动态加载 / 切换

编辑器是单文档模型，运行时可随时打开或切换地图，切换后相机视图会自动重新框选到新轨迹。

| 操作 | 入口 | 行为 |
| --- | --- | --- |
| 替换式打开 | `Ctrl+O` → 输入路径 → Enter | 整体替换当前文档（`document_`），重置当前线路 / 撤销栈 / 选中，然后 `fitView()` 自动居中到新轨迹 |
| 追加导入 | `Ctrl+Shift+O` → 输入路径 → Enter | 不替换当前文档，把新文件的线路追加进来，新线路自动成为当前线路 |
| 命令行启动 | `./build-debug/gps_map_editor <path>` | 启动时直接打开该文件 |
| 切换 OSM lanelet | `:lane <lanelet id>` | 在已打开的 OSM 文件内切换到指定 lanelet（同文件重开） |
| 命令追加导入 | `:import <path>` | 等价于 `Ctrl+Shift+O` |

实现：[application.cpp `openPath` / `importPath`](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/app/application.cpp#L423-L466)、[fitView](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/app/application.cpp#L917-L923)、[document_io.cpp 分发](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/io/document_io.cpp)。

注意事项：

- **底图不随地图切换而重新配置**：底图是 WebMercator 全球瓦片（`B` 键开关），会随视图平移 / 缩放自动拉取对应区域瓦片，因此切到任意经纬度的地图都能正确显示该区域。瓦片源由环境变量 `GME_TILE_URL` 控制（见 VERIFICATION 步骤 13），与当前打开哪张地图无关。
- **单文档、无 tab**：没有多文档并排或最近文件缩略图切换器；切换靠手输路径或命令行。
- **当前限制（规划中）**：替换式打开（`Ctrl+O`）在当前文档有未保存修改时**不会提示**，会直接覆盖。后续计划加 dirty 标记 + 切换前确认，以及 `:recent` 最近文件列表快速切换。在那之前，切换前请先 `Ctrl+S` 存盘。

### 5.8 POI 图形化编辑（规划，待实现）

> 本节记录方案，尚未实现；落地后将操作部分迁移到 VERIFICATION.md。

现状：POI（兴趣点，来自 rtk_demos YAML 的 `pois`）已能**加载 → 渲染（菱形标记 + id 文字）→ 忠实往返保存**，但 GUI 内尚不能增删改。数据模型见 [document.hpp `Poi`](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/core/document.hpp)。

#### 5.8.1 鼠标操作（第 1 步，图形化骨架）

复用现有轨迹点编辑的鼠标交互基础设施（[application.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/app/application.cpp) 的 `handleMouseButton` / `handleCursor` / `nodeAt`）：

- **选中**：左键点击 POI 菱形标记 → 选中。新增 `poiAt(screen)` 命中测试（仿 `nodeAt`，遍历 `document_.pois` 算屏幕距离 ≤ 拾取半径），选中态存 `selectedPoi_`。
- **拖拽移动**：选中后左键拖拽 → 改 POI 坐标。local 帧改 `x/y` 后用 `EnuConverter` 同步经纬度，geo 帧反之（reader 里已有这套换算，抽成 `recomputePoiDerived(Poi&, origin)` 复用）。
- **新建**：`P` 键进入"放置 POI"模式 → 左键点击地图 → 在该坐标建默认 POI（`type=parking, frame=local`）。
- **删除**：选中后按 `Delete` 删除。
- **高亮**：渲染器 `drawPoiMarkers` 接收选中索引，给选中 POI 画高亮环。

#### 5.8.2 字段编辑（第 2 步，复用底部输入行）

**不新做弹窗**：编辑器所有文本输入都走窗口底部的常驻输入行（`inputPrompt_ + inputBuffer_`，见 [application.cpp:140-144](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/app/application.cpp#L140-L144)），已支持光标、`Backspace/Delete`、`Ctrl+V` 粘贴、`ESC` 取消、`Enter` 提交。POI 字段编辑复用这一行：

- 选中 POI → 按 `Enter`：底部行显示 `poi <id> type [parking]: `（当前值预填在方括号），输入新值回车提交，`ESC` 取消。
- 多字段（`type` / `frame` / `segment_id` / `yaw` / `gate_id` / `note`）：用 `Tab` 切到下一字段，或按数字键 `1`–`6` 直接选字段（与现有属性面板 `1`–`7` 同构）。
- 也可始终走命令：选中后按 `:` 自动带入 `:poi set <id> type=`，补值回车。

命令族（扩展 `executeCommand`，与 `:route` 同构，带 `before` 快照回滚）：

```
:poi list                  列出全部 POI
:poi select <id>           选中
:poi delete <id>           删除
:poi set <id> type=.. frame=.. segment_id=.. yaw=.. gate_id=.. note=..
:poi here id=.. type=..    在当前光标位置新建
```

#### 5.8.3 可点击属性卡片（第 3 步，可选，后续评估）

选中 POI 后在其旁绘制浮动属性卡片，点击字段进入行内编辑。需新增「面板矩形布局 + 点击命中 + 行内文本编辑」控件体系，成本较高，待前两步跑通再评估。

#### 5.8.4 前置依赖

- **撤销栈**：`LaneHistory` 目前只跟踪当前 lane 的快照，routes 增删和 pois 编辑不进 undo/redo。POI 编辑需独立的 `pois` 向量快照栈（不动现有 lane history），或把 history 升级为存整个 Document。
- **新建默认 frame**：跟随文档用 `local`（写 x/y，与 segments 一致）。
- **切换地图前未保存提示**：见 5.7，若常用动态切换建议一并补上，避免丢编辑。

### 5.9 Project：一套瓦片地图对应一个 project

一个 project = **一套瓦片底图 + 在这套底图上管理的多条轨迹 + 共享/私有的标注点**。project 的元数据和轨迹随同一个 YAML 文件保存，不需要额外的目录或数据库。

#### 5.9.1 数据模型

| 结构 | 字段 | 说明 |
| --- | --- | --- |
| `ProjectInfo` | `id` / `name` / `createdAt` / `description` | 项目标识、显示名、创建时间、备注 |
| `BasemapInfo` | `source` / `center` / `zoom` / `bbox` / `valid` | 瓦片源、默认视图、轨迹经纬度包围盒 |
| `Lane`（轨迹） | `id` / `name` / `kind` / `status` / `sourcePath` / `sourceFormat` / `importedAt` | 轨迹自身标识、生命周期与导入来源 |
| `Poi`（标注点） | `scope` / `trackId`（新增）+ 原有字段 | `scope=project` 全项目共享；`scope=track` 仅属某条轨迹 |

定义见 [document.hpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/core/document.hpp)、读写见 [yaml_io.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/io/yaml_io.cpp)。

渲染时 `scope: project` 的 POI 在任意轨迹下都显示，`scope: track` 的只在 `track_id` 对应轨迹为当前轨迹时显示（[renderer.cpp `drawPoiMarkers`](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/render/renderer.cpp)）。

#### 5.9.2 轨迹生命周期

| 状态 | 何时进入 | 含义 |
| --- | --- | --- |
| `raw` | 导入（`Ctrl+Shift+O` / `:import`）或旧文件缺省 | 刚导入，尚未编辑 |
| `edited` | 任何一次轨迹编辑（拖点、插点、删点、属性、命令、merge/stitch） | 已被人工修改 |
| `final` | 手写 YAML 指定（编辑器暂不自动置位） | 人工确认定稿 |

轨迹元数据随文件往返，`source.path` 记录导入时的**绝对路径**，`source.format` 是扩展名（`csv` / `geojson` / `osm` / `yaml`），`imported_at` 是导入时刻（UTC，ISO-8601）。

#### 5.9.3 保存与还原

- **保存**（仅 `.yaml` / `.yml`）：`prepareProjectForSave()` 补齐 `project.id`（缺省取文件名 stem）、`project.name`、`created_at`，并把**当前相机中心/缩放**写成 `basemap.center` / `basemap.zoom`，按所有轨迹经纬度重算 `basemap.bbox`；`basemap.source` 缺省取 `GME_TILE_URL`，未设置时用 OSM 默认源。
- **打开**：YAML 带 `basemap.center/zoom` 时按它还原相机视图（[applyProjectView](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/app/application.cpp#L963-L972)），否则退回 `fitView()` 自动框选轨迹。
- **瓦片源仍由环境变量控制**：运行时切换瓦片源仍用 `GME_TILE_URL`（见 VERIFICATION 步骤 13）。`basemap.source` 是记录值，暂不反向切换 `TileManager`。
- 导出 CSV / OSM / GeoJSON 不会写入 project 元数据，也不会改动 `project.id`。

#### 5.9.4 查看当前 project

运行中输入 `:track`（只读），状态栏会显示：project id/name、轨迹数量、POI 总数与共享/私有数量，以及当前轨迹的 kind、status、来源文件、导入时间。轨迹列表（`:route list` 与右上角面板）也会带上 `status`。

### 5.10 两点对齐：把虚构轨迹贴到真实瓦片地图

适用场景：轨迹是自己虚构的（CSV 里是假经纬度或假局部坐标），底图是真实瓦片坐标，需要把整条轨迹缩放、旋转、平移到真实地图上。

#### 5.10.1 操作流程

1. `Ctrl+O` 打开 project YAML，或 `Ctrl+Shift+O` 导入虚构轨迹 CSV。
2. 按 `A` 进入对齐，状态栏提示 `align: click track point 1`。
3. 左键点击轨迹上的一个节点（红色标记）。
4. 平移/缩放地图后，左键点击真实地图上该节点的对应位置（绿色标记）。
5. 重复第 3–4 步选第二组点；两组点即可解出变换并进入半透明青色预览。
6. 可选：按 `T` 再选第三组点，状态栏给出 RMS 残差用于校验。
7. `Enter` 应用（把真实经纬度写回轨迹，可 `Ctrl+Z` 撤销）；`Esc` 取消。

对齐过程中**右键拖拽平移、滚轮缩放始终可用**，因此虚构轨迹与底图相距很远时也能分别取点。对齐期间其它快捷键被吞掉，避免误编辑；`F1` 仍可切换帮助。

#### 5.10.2 数学

在 Web Mercator 米平面求解 4 参数相似变换（无镜像）：`P' = s·R(θ)·P + t`。两组点即可精确求解；三组及以上用最小二乘（Procrustes）拟合，`residual_m` 为锚点 RMS 误差。同一侧两点距离小于 0.5 m、或 `scale` 超出 `[0.01, 100]` 时判为无效，拒绝应用。

实现：[align.hpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/core/align.hpp)、[align.cpp](file:///home/wayne/.cache/awtest/ws/autoware/src/local/tools/gps_map_editor/src/core/align.cpp)。

#### 5.10.3 数据模型与保存

`Lane::alignment`（`LaneAlignment`）记录 `applied` / `scale` / `rotationDeg` / `residualM` / `appliedAt` / `anchors`，YAML 写在对应 segment 下：

```yaml
    alignment:
      mode: similarity
      scale: 1.0004
      rotation_deg: -12.5
      residual_m: 0.0
      applied_at: "2026-12-11T08:30:00Z"
      anchors:
        - track: {latitude: 31.1501, longitude: 121.7802}
          map: {latitude: 31.1503, longitude: 121.7805}
```

未对齐的轨迹不写 `alignment` 块，旧文件读取不受影响。应用对齐只把真实经纬度烘焙进当前轨迹的 `centerline`（保留 `elevation`），不改动其他轨迹或 POI。

#### 5.10.4 限制

- 只对齐当前轨迹；不支持镜像（镜像轨迹请先处理再导入）。
- 对齐后 `origin` 保持不变，局部 x/y 由 `recomputeDerived` 按新经纬度重算；若轨迹原本来自虚构 origin，ENU 原点仍停留在虚构位置，但经纬度已是真实值。
- 目前只有鼠标模式，没有 `:align` 命令。

### 5.11 制导数据：航向、预瞄、曲率与限速

`src/core/guidance.{hpp,cpp}` 在 `recomputeDerived()` 中为每条线路的每个点计算
`PointGuidance`，结果缓存在 `Lane::guidance`（与 `centerline` 等长），供渲染叠加层、
CSV 导出与 YAML 的 `guidance` 块共用，避免各处各算一套。

| 值 | 计算 |
| --- | --- |
| `headingDeg` | 中心差分切线方位角（北偏东顺时针）；`direction=backward` 时 +180 度 |
| `nextHeadingDeg` | 当前点 → 下一点的方位角 |
| `lookahead` | 沿弧长向前 10 m 的插值点（末端截断）及其方位角 |
| `curvature1pm` | 取前后各约 3–5 m（目标 4 m）的邻点，三点 Menger 曲率，左转为正 |
| `curvatureSpeedKph` | `sqrt(a_lat * R) * 3.6`，`a_lat = 1.0 m/s²`；半径 > 100 km 视为直线 |
| `hasSourceLimit` / `sourceLimitKph` | `:point origin=`，该点的来源限速（几何算不出的限速） |
| `hasMaxOverride` / `maxSpeedKph` | 点上限：默认取线路限速，`:point max=` 可单独覆盖 |
| `speedLimitKph` | `min(来源限速, 曲率限速, 上限)` |

`spd_lim_origin` / `spd_lim_max` 是**输入**而不是纯派生值：`computeGuidance()` 重算前会先
把旧的这两项（以及上限覆盖标记）拷贝出来再回填，所以任何编辑、`:set speed=`、undo 都不会
把它们冲掉；其余列照常由几何重算。保存时整套列写进 YAML 的 `guidance` 块（见 5.6），
读入时只恢复这两项。

首尾点以及离端点不足「0.75 倍曲率跨度」的点 `curvatureValid = false`；短于两倍该跨度的
泊车短段放宽为「可取到的最远邻点」。预瞄距离、曲率跨度和横向加速度可用
`:set lookahead=<米>` / `:set curve_span=<米>` / `:set lat_acc=<米/秒²>` 在会话内调整
（`GuidanceOptions` 挂在 `Document` 上，默认 10 m / 4 m / 1.0 m/s²，保存时写进 YAML 的
`guidance_params` 仅作记录，打开文件仍恢复默认值；不带参数的 `:set` 打印当前值）。
所有约定、CSV 列定义与 YAML 制导块说明见
[SHORTCUTS.md](SHORTCUTS.md#5-制导数据csv-列与-yaml-块)。

控制坐标系由 `makeControlFrame()` / `toControlFrame()` 提供：原点在起点、+x 为车头朝向、
+y 为左侧；倒车线路的 heading 已翻转，因此 +x 始终是车辆实际前进方向。

点级限速用 `:point origin=<kph|clear>` / `:point max=<kph|clear>` 设置（作用于选中点，
保留选区、标记 `edited`、可 undo）；状态栏选中点信息里会显示 `origin` 与 `(point)` 覆盖标记。

可视化：`G` 开航向箭头 + 10 m 预瞄连线，`K` 开按综合限速着色的速度剖面；倒车轨迹
（`direction=backward`）无需叠加层，始终以品红色显示。



