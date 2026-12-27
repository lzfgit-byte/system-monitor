# 系统监控（Monitor）

Windows 桌面系统监控软件：任务栏右侧实时读数 + 桌面面板（分组实时数据、设置）。
主程序为 C++ 原生 Win32，无运行时依赖，内存占用约 60 MB、CPU 占用接近 0；
CPU 温度/功率/风扇由一个提权的 .NET 辅助进程读取（需 .NET 10 Desktop Runtime）。
架构与实现细节见 [DESIGN.md](DESIGN.md)。

## 功能

- **任务栏读数窗口**：悬浮覆盖在任务栏托盘区左侧，透明背景、两行白色文字
  （模仿 TrafficMonitor 样式），点击打开面板。显示内容完全自定义：
  - **可选项目与监控数据一一对应**（20 项：下载/上传、CPU 使用率/功率/风扇/温度、
    内存、磁盘占用/读/写、GPU 使用率/功率/风扇/显存/温度、LLM 生成/预填充速度/状态、
    LLM 累计输入/输出 Token），勾选哪些显示哪些；
  - **自由排序**：设置窗口中用 ↑/↓ 调整顺序，勾选项按顺序每 2 个自动分一列
    （两行布局），数量为奇数时末位多余一项不显示（红字提示）；
  - **自定义标题**：每项可填任务栏上显示的标题，留空用默认（↓/↑/CPU/内存…）；
  - **字号**：10–28 像素可调；
  - **悬浮详情**：鼠标悬停在读数上弹出半透明详情窗，内容为自定义模板，
    每行一条，用 `$占位符` 引用实时数值（见下）。
- **屏幕额头读数条**（默认隐藏）：屏幕顶部居中的细横条，半透明底（不透明度
  0–100 可调）、灰色标题 + 按组着色的数值；设置窗口勾选"屏幕额头读数条"开关
  启用，勾选项目决定显示内容、↑/↓ 调整顺序；始终置顶，全屏应用
  （浏览器 F11 / 视频 / 游戏）之上也保持显示。
- **桌面面板**：
  - 数据区按 **CPU / GPU / 磁盘 / LLM / 其他** 五组分区，每组一个彩色标题行，
    组内项目**一行三列**排布（共 23 项），窗口宽度按字体实测自动加宽，
    数值列宽按最坏值文本预留、变化时不裁切；
  - 实时数据：CPU 使用率/功率/风扇转速/温度、内存（占用率 + 已用/总量）、
    下载/上传速度、磁盘占用与读写速度、GPU 使用率/功率/风扇转速/显存/温度、
    LLM 生成速度/预填充速度/生成状态（轮询本机推理服务的 `/metrics`，地址可配置）
  - 累计统计（**跨会话，从安装以来**）：累计运行时长、磁盘读/写总量、
    CPU/GPU 能量消耗（Wh）——按采样间隔积分得出，按天持久化到
    `%APPDATA%\Monitor\daily_stats.txt`（保留最近 30 天），重启不清零；
    运行时长为活跃监控时长（非墙钟时间），终身总量覆盖最近 30 天记录；
    LLM 累计输入/输出 Token 单独持久化到 `%APPDATA%\Monitor\llm_tokens.txt`
    （不受 30 天清理影响），由引擎 totals 增量积分得出，引擎重启只重置基线、
    累计不清零
  - 历史统计窗口（"历史统计"按钮）：分组柱状图展示最近 30 天的**每日**磁盘读写
    （GB/天）与 CPU/GPU 能量（Wh/天），柱顶标注实际数值，底部为安装以来累计；
    统计粒度只到天，不做小时级
  - 设置：开机自启、刷新间隔（0.5/1/2/5 秒）、LLM 服务地址；
    "任务栏设置"按钮打开上述自定义窗口
- **模板占位符**（悬浮详情与自定义格式通用，大小写不敏感，`$$` 表示单个 `$`）：

  | 占位符 | 含义 | 占位符 | 含义 |
  |---|---|---|---|
  | `$cpu` | CPU 使用率 | `$down` / `$up` | 下载/上传速度 |
  | `$cpupower` / `$cpufan` / `$cputemp` | CPU 功率/风扇/温度 | `$diskusage` | 磁盘占用 |
  | `$mem` | 内存使用率 | `$diskread` / `$diskwrite` | 磁盘读/写速度 |
  | `$memused` / `$memtotal` | 已用/总内存 | `$gpu` | GPU 使用率 |
  | `$gpupower` / `$gpufan` / `$gputemp` | GPU 功率/风扇/温度 | `$vram` | 显存已用/总量 |
  | `$toks` / `$prefill` | LLM 生成/预填充速度 | `$state` | LLM 生成状态 |
  | `$tokin` / `$tokout` | LLM 累计输入/输出 Token |  |  |

  示例模板行：`CPU: $cpu  温度 $cputemp  功率 $cpupower  风扇 $cpufan`。
  不可用的值显示 `--`。
- **配置模式**：设置窗口顶部下拉框可保存/切换多套配置（每套模式是一份完整
  配置快照，存于配置文件同级 `modes` 目录）；选择即切换，输入新名称后保存即
  新建/覆盖；托盘右键菜单"配置模式"子菜单可快速切换（当前模式打勾）。
- **托盘图标**：悬停显示摘要提示；左键切换面板显示；右键菜单（显示面板/
  配置模式/退出）。
- 单实例运行；配置保存于 `%APPDATA%\Monitor\config.ini`，可在设置窗口中
  更改保存位置（"浏览..."，新路径记录在 `%APPDATA%\Monitor\config_path.txt`
  引导文件中）或"导出..."另存一份副本（用于备份/分享，不改变生效路径）。

## 监控数据来源

| 指标 | 来源 | 说明 |
|---|---|---|
| CPU 使用率 | PDH 性能计数器 `\Processor Information(_Total)\% Processor Utility` | 失败时回退 `GetSystemTimes()` 累计时间差分 |
| 内存 | `GlobalMemoryStatusEx()` | 占用率 + 已用/总量，单次调用直接读取 |
| 网速 | `GetIfTable2()` 累计收发字节差分 | 64 位计数器无回绕；只统计活动状态的以太网/Wi-Fi 网卡；换算为字节/秒 |
| 磁盘占用 | PDH `\PhysicalDisk(_Total)\% Idle Time` | 利用率 = 100 − 空闲时间（NVMe 多队列空闲值可能 >100，需钳制） |
| 磁盘读写速度 | PDH `\PhysicalDisk(_Total)\Disk Read/Write Bytes/sec` | 计数器自带速率计算 |
| GPU 使用率/显存/温度/功率/风扇 | NVML（动态加载 `nvml.dll`） | 功率 `nvmlDeviceGetPowerUsage`、风扇 `nvmlDeviceGetFanSpeed`；无 NVIDIA 显卡时 GPU 使用率回退 PDH `\GPU Engine(*)\Utilization Percentage`（同任务管理器算法） |
| CPU 温度/功率/风扇 | 辅助进程 `cputemp.exe`（LibreHardwareMonitor 0.9.7-pre，net10.0-windows） | 温度/功率读 CPU MSR/SMU，风扇读主板 SuperIO 传感器（需遍历 SubHardware，其 HardwareType 为 SuperIO）；需要管理员权限（UAC 确认一次）；拒绝提权或无数据时显示 `--`；需安装 .NET 10 Desktop Runtime |
| LLM 生成速度/预填充速度/状态 | 本机推理服务 HTTP 端点 `/metrics`（WinHTTP 轮询） | 取 `metrics.live` 的 `tok_s`/`prefill_tok_s_mean`/`state`；空闲时生成速度回退为最近一条请求的解码速度；服务未启动或地址留空时显示 `--`；地址在设置窗口"LLM 地址"配置（默认 `http://127.0.0.1:8080`） |
| LLM 累计输入/输出 Token | 同上，`/metrics` 顶层 `totals` | 引擎启动以来的累计计数器（`prompt_tokens`/`output_tokens`）；监控对增量积分后持久化为"安装以来"累计（`llm_tokens.txt`），引擎重启（`since` 变化）只重置基线；低于 1 万显示原值、以上按 万/亿 格式化 |

## 架构（参考 TrafficMonitor 的设计）

```
main.cpp            入口：托盘图标、定时器、消息循环、单实例、辅助进程管理
collector.cpp       采集线程：定时器只置事件，线程执行采集后写全局快照并通知 UI
pdh_query.cpp       PDH 性能计数器封装（单值 / 通配符实例数组）
nvml_helper.cpp     NVML 动态加载封装
taskbar_window.cpp  任务栏读数窗口（顶层透明悬浮窗覆盖任务栏托盘区左侧）+ 悬浮详情窗口
overlay_window.cpp  屏幕额头读数条（顶部居中细横条，默认隐藏，始终置顶）
panel_window.cpp    面板窗口（分组数据行 + 基础设置）
settings_window.cpp 任务栏显示设置窗口（配置模式/勾选/排序/标题/字号/详情模板）
config.cpp          INI 配置与开机自启注册表
```

线程模型与 TrafficMonitor 一致：**UI 定时器触发 → 独立采集线程工作 → 完成后
PostMessage 通知界面刷新**，采集不阻塞 UI。

与 TrafficMonitor 的三点差异：

1. 网速用 `GetIfTable2`（64 位计数器）替代 `GetIfTable`（32 位，4 GB 回绕需特判）；
2. 任务栏读数用顶层悬浮窗覆盖任务栏区域，而非 `SetParent` 嵌入子窗口——
   Win11 任务栏的合成渲染下嵌入的 layered 子窗口不显示（实测），悬浮方案更可靠；
3. 面板窗口创建后必须调用 `SetWindowPos(..., SWP_FRAMECHANGED)` 重算窗口框架——
   Win11 下带 `WS_CAPTION` 的窗口有时创建时不带非客户区（表现为标题栏丢失，实测）。

## 构建

依赖：Visual Studio 2022 Build Tools（C++ 工作负载）+ Windows SDK；
CPU 温度辅助进程另需 .NET SDK 10（目标框架 net10.0-windows；0.9.7-pre 对 Zen 5
温度读取有支持，net8 下其依赖的 System.Threading.AccessControl 11 会崩溃）。

```bat
:: 主程序（输出 build\monitor.exe）
build.bat            :: 编译
build.bat run        :: 编译并运行

:: CPU 温度辅助进程（输出复制到 build\ 目录，与 monitor.exe 同目录）
dotnet publish tools\cputemp -c Release -o build_sidecar
copy build_sidecar\* build\
```

图标由 `tools\gen_icon.py` 生成（纯标准库）。

### 安装包

依赖 Inno Setup 6：`winget install -e --id JRSoftware.InnoSetup`。

```bat
installer\make_installer.bat [版本号]
```

不传版本号时读根目录 `VERSION` 文件——它也是 exe 文件属性版本的单一来源
（`build.bat` 据其生成版本资源头），安装包命名/显示版本与 exe 资源同源。

脚本依次：编译主程序 → 发布辅助进程到 `dist\sidecar` → 过滤中间产物后
暂存到 `dist\stage` → 用 iscc 编译，产出 **`dist\Monitor-Setup-<版本号>.exe`**。

安装包为**按用户安装**（装到 `%LOCALAPPDATA%\Programs\Monitor`，安装/卸载
都不需要管理员权限），中文/英文双语言向导，可选桌面快捷方式与"开机自动运行"
（写 HKCU Run，与程序内设置同一键值格式）。卸载不删除 `%APPDATA%\Monitor`
下的配置与累计统计。主程序带版本信息资源（如 1.1.0.0），文件属性可见版本。

## 使用

- 直接运行 `build\monitor.exe`；首次启动显示面板并隐藏到托盘需点"隐藏到托盘"。
- 任务栏读数与 TrafficMonitor 同时运行时会重叠（两者都锚定托盘区左侧），保留其一即可。
- CPU 温度/功率/风扇：启动时辅助进程会请求一次 UAC 提权；点"是"后每秒更新，
  点"否"则这三项显示 `--`（其余指标不受影响）。辅助进程意外退出时主程序会自动重启它；
  主程序退出（含被强杀）时辅助进程随之自行关闭，不会残留占用文件。
