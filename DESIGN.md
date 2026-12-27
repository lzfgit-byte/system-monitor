# 系统监控（Monitor）设计文档

本文档描述 `D:\projects\monitor` 的架构与实现决策，面向后续维护者。
用户手册见 [README.md](README.md)。

---

## 1. 目标与范围

在 Windows 10/11 上提供低占用的系统监控：

- 任务栏托盘区左侧实时读数（模仿 TrafficMonitor 的两行白色文字样式）；
- 桌面面板：分组实时数据行（CPU/GPU/磁盘/LLM/其他）、显示项配置；
- 托盘图标常驻，单实例运行，配置持久化。

监控指标：CPU 使用率 / 功率 / 风扇转速 / 温度，内存，网速（上下行），
磁盘占用 / 读写速度，GPU 使用率 / 功率 / 风扇转速 / 显存 / 温度。

设计约束：

- 主程序零运行时依赖（原生 Win32 + 系统 API）；
- 采集不得阻塞 UI（独立采集线程）；
- 读取 MSR/SMU 与主板 SuperIO 需要内核权限，主程序保持普通用户权限，
  由一个提权的辅助进程代读（见 §5）。

## 2. 总体架构

### 2.1 进程模型

```
monitor.exe（普通用户）                     cputemp.exe（提权，requireAdministrator）
┌─────────────────────────────┐            ┌─────────────────────────────┐
│ UI 线程：消息循环/托盘/定时器 │            │ LibreHardwareMonitor        │
│ 采集线程：PDH/NVML/Win32 API │            │ 读 CPU MSR/SMU（温度/功率） │
│                             │            │ 读主板 SuperIO（风扇转速）  │
│ 读共享文件 ←──────────────────────────── │ 每秒写 %APPDATA%\Monitor\*.txt │
└─────────────────────────────┘            └─────────────────────────────┘
```

辅助进程仅承担主程序权限读不到的传感器；其余指标全部在主进程内直接采集。

### 2.2 线程模型与数据流

与 TrafficMonitor 相同的模式：

1. UI 线程定时器（`IDT_COLLECT`，间隔 = 配置刷新间隔）只调用
   `Collector::RequestSample()` 置一个自动复位事件；
2. 采集线程等待事件，执行 `CollectAll()`：逐项采集写入局部 `MonitorData`，
   一次性在临界区内覆盖全局快照 `g_data`，
   然后 `PostMessage(WM_DATA_UPDATED)` 通知 UI；
3. UI 收到消息后 `PanelWindow::RefreshValues()` 更新数值标签，
   任务栏读数窗口 `TaskbarWindow::Refresh()` 重绘。

快照整体替换（而非逐字段加锁）保证 UI 读到的是一致的一组数据。
（历史曲线及其 120 点环形缓冲已随面板改版移除。）

另有第二个定时器 `IDT_REPOSITION`（2 秒）：检测任务栏几何变化、重锚定
读数窗口，并充当辅助进程看门狗（§5.6）。

## 3. 模块划分

| 文件 | 职责 |
|---|---|
| `src/main.cpp` | 入口：单实例互斥体、DPI 感知、托盘图标、定时器、消息循环、辅助进程启动/停止/看门狗 |
| `src/common.h/.cpp` | `MonitorData` 快照结构、自定义消息、历史环形缓冲、格式化工具、共享文件路径 |
| `src/collector.h/.cpp` | 采集线程主体；各指标采集函数；共享文件读取（含新鲜度判断） |
| `src/pdh_query.h/.cpp` | PDH 性能计数器封装（单值查询 / 通配符实例数组查询） |
| `src/nvml_helper.h/.cpp` | NVML 动态加载封装（使用率/显存/温度/功率/风扇） |
| `src/taskbar_window.h/.cpp` | 任务栏读数悬浮窗：定位、两行网格布局、Z 序维护；悬浮详情窗口（UpdateLayeredWindow） |
| `src/panel_window.h/.cpp` | 面板窗口：分组数据行、基础设置（自启/间隔）、打开设置窗口按钮 |
| `src/settings_window.h/.cpp` | 任务栏显示设置窗口：勾选/排序/自定义标题/字号/详情模板 |
| `src/history_window.h/.cpp` | 历史统计窗口：最近 30 天每日读写/能量趋势折线、安装以来累计 |
| `src/stats_store.h/.cpp` | 跨会话累计统计存储：按天聚合、30 天保留、周期回写；LLM 累计 Token 单独持久化（`llm_tokens.txt`，不受保留期影响） |
| `src/config.h/.cpp` | INI 配置读写、开机自启注册表 |
| `tools/cputemp/` | 辅助进程（C#，net10.0-windows）：传感器读取与共享文件写入 |
| `tools/gen_icon.py` | 图标生成（纯标准库） |
| `installer/setup.iss` + `make_installer.bat` | Inno Setup 安装包脚本与一键构建脚本 |
| `installer/Languages/ChineseSimplified.isl` | 中文向导语言包（官方源码附带） |

## 4. 数据采集设计

### 4.1 各指标来源

| 指标 | 主方案 | 兜底/说明 |
|---|---|---|
| CPU 使用率 | PDH `\Processor Information(_Total)\% Processor Utility` | `GetSystemTimes()` 累计时间差分 |
| 内存 | `GlobalMemoryStatusEx()` | 占用率 + 已用/总量 |
| 网速 | `GetIfTable2()` 累计收发字节差分 | 只统计活动状态的以太网(6)/Wi-Fi(71)；64 位计数器无回绕 |
| 磁盘占用 | PDH `\PhysicalDisk(_Total)\% Idle Time` | 利用率 = 100 − 空闲；NVMe 多队列空闲值可能 >100，需钳制 |
| 磁盘读写 | PDH `Disk Read/Write Bytes/sec` | 计数器自带速率计算 |
| GPU 使用率 | NVML `nvmlDeviceGetUtilizationRates` | 无 NVIDIA 卡时 PDH `\GPU Engine(*)\Utilization Percentage` 按引擎类型求和取最大 |
| GPU 显存/温度/功率/风扇 | NVML `MemoryInfo` / `Temperature` / `PowerUsage` / `FanSpeed` | NVML 以 `LoadLibraryExW` 动态加载，函数指针按需获取，缺失时静默降级 |
| CPU 温度/功率 | 辅助进程共享文件 | 见 §5 |
| CPU 风扇 | 辅助进程共享文件（主板 SuperIO 传感器） | 见 §5.4 |
| LLM 生成/预填充速度、状态 | WinHTTP 轮询本机推理服务 `/metrics`（地址为 `[llm] api_url`） | 只取 `metrics.live` 的 `tok_s`/`prefill_tok_s_mean`/`state`（定向字段扫描，不做完整 JSON 解析、不存正文）；生成中取实时速度，空闲回退最近一条请求的解码速度；服务未启动或地址留空显示 `--` |
| LLM 累计输入/输出 Token | 同上，`/metrics` 顶层 `totals`（`since`/`prompt_tokens`/`output_tokens`） | 引擎启动以来的累计计数器；采集端与持久化基线做增量积分得到"安装以来"累计；引擎重启（`since` 变化）只重置基线、累计不清零 |

### 4.2 共享文件协议（主程序 ↔ 辅助进程）

- 路径：`%APPDATA%\Monitor\cpu_temp.txt`、`cpu_power.txt`、`cpu_fan.txt`；
- 写入方每秒覆盖写一个十进制数值，仅当值落在合理区间才写
  （温度 5–150 ℃、功率 0.5–1000 W、风扇 1–30000 RPM）；
- 读取方用 `GetFileAttributesExW` 取修改时间，**只信任 5 秒内更新的数据**
  （辅助进程异常退出后旧文件自然失效，显示 `--`）；
- 无文件/过期/解析失败一律显示 `--`，不影响其它指标。

该协议以文件为唯一通道：无共享内存/命名管道权限问题，普通用户进程可直接读。

### 4.3 数值有效性

共享文件读取统一封装为 `ReadSharedValue()`（新鲜度 + `strtod` + 区间校验），
温度/功率/风扇三个指标共用，避免三处重复逻辑。

### 4.4 跨会话累计统计（stats_store.cpp）

采集线程每轮把采样增量交给 `StatsStore::Add()`（按天聚合 + 终身累计）：

- 磁盘读/写：`累计 += 速率(bytes/s) × 采样间隔(秒)`，64 位字节计数；
- CPU/GPU 能量：`累计 += 功率(W) × 间隔(秒) / 3600`（Wh），功率不可用（-1）的轮次跳过；
- 活跃时长：采样间隔秒数累加；
- 聚合粒度只到天（每日记录 + 终身累计），历史折线按天绘制。

LLM 累计 Token 走独立通道：引擎 `totals` 是自启动累计的计数器，采集端每轮
与持久化基线（`llm_tokens.txt` 的 `since`/输入/输出）比较做增量积分；
`since` 变化说明引擎重启，只重置基线。累计值不受 daily_stats 的 30 天清理影响，
随 Flush 周期与退出回写。

持久化文件 `%APPDATA%\Monitor\daily_stats.txt`（纯 ASCII 行文本）：

```
D <日期> <读字节> <写字节> <CPU Wh> <GPU Wh> <活跃秒>
```

统计粒度只到天（旧版本曾写过小时行 `H …`，加载时直接忽略）。

- 启动时 `Load()`：读入全部天记录 → 汇总为终身累计 → 丢弃早于
  "今天-29 天" 的记录（ISO 日期字符串直接比较）；
- 运行中由 10 秒定时器 `IDT_FLUSH` 周期回写，退出时再回写一次；
- 跨午夜自动新建当天记录（`Add()` 内比对本地日期），历史窗口检测天记录数
  变化时重建日期下拉；
- 面板末尾 5 行显示终身累计（运行时长、磁盘读/写总量、CPU/GPU 能量）。

语义注意（真机确认过）：

- "累计运行时长"是**活跃采样时长**（两次采样间真实经过秒数之和），不是墙钟
  时间；程序关闭期间不计，但程序开着时的睡眠/休眠会折进下一次采样间隔被计入
  （dt 不设上限）；
- 终身累计是**保留窗口内**（最近 30 天）天记录之和：过期天被丢弃时对终身
  总量的贡献一并消失，故"安装以来"实际口径为"最近 30 天累计"。

## 5. 辅助进程 cputemp.exe

### 5.1 为什么需要辅助进程

CPU 温度（Tctl/Tdie）、封装功率（PPT）要读 MSR/SMU；风扇转速要访问主板
SuperIO 芯片的 IO 端口。二者都需要 Ring0 驱动权限（管理员）。主程序保持
普通用户权限以降低风险，由辅助进程代读并以文件回传。

### 5.2 提权与启动方式

- `cputemp.csproj` 嵌入 `app.manifest`：`requestedExecutionLevel = requireAdministrator`；
- 主程序用 `ShellExecuteExW` + 动词 `runas` + `SEE_MASK_NOCLOSEPROCESS` 启动它，
  在独立线程中调用，UAC 弹窗不阻塞消息循环；
- 启动时通过 `lpParameters` 传入主程序自身 PID：辅助进程每秒自查该 PID 是否
  存活，消失即自行退出（见 §5.6），保证主程序退出/被强杀后不残留；
- **不能用 `CreateProcessW`**：对 requireAdministrator 的可执行文件，非提权父进程
  会直接失败且 often 不弹 UAC（实测返回 740），详见 §9 坑 3。

### 5.3 传感器遍历的两个关键点

1. **主板对象的 `Sensors` 恒为空**：真实传感器挂在 `SubHardware`
   （`SuperIOHardware` 等子设备）上，必须递归展开硬件树（`Flatten()`）；
2. **子设备的 `HardwareType` 是 `SuperIO` 而非 `Motherboard`**：按类型过滤时
   两个都要接受，否则风扇分支永远不执行（曾导致主循环读不到风扇而 probe 能读到）。

### 5.4 CPU 风扇的选择策略

主板传感器含多个风扇接口（CPU Fan / Pump / System Fan #1..#6 / EZ-Connect）。
实测系统风扇可能比 CPU 风扇转得更快，因此**优先取名字含 "CPU" 的风扇传感器**，
不存在时退回全板转速最高的风扇。

### 5.5 依赖版本选择

- 目标框架 **net10.0-windows**、LibreHardwareMonitor **0.9.7-pre809**：
  - 0.9.4 / 0.9.6 在 Zen 5（9800X3D）上 `Tctl/Tdie` 恒为 0；
  - 0.9.7-pre 传递依赖 `System.Threading.AccessControl 11.0.0`，在 net8 上
    `Mutexes.Open` 空引用崩溃；net10 下正常；
- 运行时要求 .NET 10 Desktop Runtime（用户机已装 SDK 10）。

### 5.6 看门狗

主程序 2 秒定时器中检查辅助进程句柄：曾启动成功但已退出（崩溃/被手动关闭）时
自动重启（再次弹 UAC）；首次 UAC 被拒绝（从未启动成功）则不反复弹窗，
等待用户重启主程序。

辅助进程是提权进程，中等完整性级别的主程序/安装程序无法用 TerminateProcess/
taskkill 杀它（Access denied），旧版主程序退出后残留会锁住 BlackSharp.*.dll，
导致升级安装 DeleteFile 错误 5。现辅助进程随启动者 PID 自查自退出（正常退出/
强杀/崩溃均不残留，实测强杀主程序后辅助进程随之消失）；安装脚本
InitializeSetup 先 taskkill 同级别 monitor.exe 并等辅助进程自退再提取文件。

### 5.7 诊断入口

- `cputemp.exe --probe`：枚举全部硬件/传感器写入 `%APPDATA%\Monitor\probe.log` 后退出；
- `LHM 打开失败` 时异常堆栈写入 `cputemp_error.log`。

## 6. UI 设计

### 6.1 桌面面板（panel_window.cpp）

- 数据网格按 **CPU / GPU / 磁盘 / LLM / 其他** 五组分区：每组一个粗体彩色标题行
  （颜色与组内数值主色一致），组内项目行优先三列排布；列 X、标签宽、数值宽
  在创建前由 `MeasureLayout()` 用字体实测——标签列取最宽标签，数值列取每项
  **最坏值文本**（如 "100 %   (读 999.9 MB/s / 写 999.9 MB/s)"）的宽度，
  保证数值随时间变化不裁切；客户区宽度自适应（96 DPI 下约 800 px），
  高度按组行数累加（`m_clientH`，不再是固定常量）；
- 数值按硬件分组着色（CPU 系橙、GPU 系青、温度红、风扇灰）；累计统计归入
  各自硬件组（能量/Token 总量）与"其他"组（运行时长），见 §4.4；
- 设置区：开机自启 + 刷新间隔下拉 + **任务栏设置**按钮（打开独立设置窗口）+
  隐藏到托盘/退出按钮（右对齐）；任务栏显示项的勾选/排序/标题等设置全部在
  设置窗口中；
- 关闭按钮 = 隐藏到托盘（退出/切换配置模式需用托盘右键菜单，见 §7）；
- 面板不使用 `WS_EX_COMPOSITED`（Win11 合成样式下子控件会残留重影），
  全部走默认背景擦除（历史曲线移除后不再有整块重绘区域）；
- 所有布局常量以 96 DPI 为基准，经 `S()` 宏（`MulDiv`）按实际 DPI 缩放。

### 6.2 任务栏读数窗口（taskbar_window.cpp）

- 顶层悬浮窗：`WS_POPUP` + `WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST`，
  colorkey RGB(1,1,1) 透明背景，两行白色文字；
- 锚定：`FindWindow` 找 `TrayNotifyWnd`，窗口左缘贴其左侧、高度对齐任务栏；
  2 秒定时器检测几何变化重锚定（多显示器/分辨率变化）；
- **两行网格布局**（模仿 TrafficMonitor）：按 `Config::itemOrder`（用户自定义顺序）
  收集勾选项，每 2 项成一列（上/下两行）；单元格文本 = 自定义标题（留空用默认）
  + ": " + 带单位数值；列宽取两行中较宽者以保证纵向对齐；
  勾选项为奇数时末位多余一项不显示（与设置窗口红字提示呼应）；
- **Z 序维护**：点击任务栏会让 Explorer 把任务栏拉回置顶带最上层，压住读窗。
  用 `SetWinEventHook(EVENT_OBJECT_REORDER)` 事件驱动 + 500 ms 防抖 + 自身操作
  标志防自激，2 秒定时器兜底；但恢复前先用 `EnumWindows` 比较读窗与任务栏的
  Z 序索引（自顶向下枚举，索引小者靠上）**确认确实被压住才处理**——其它软件
  关闭、点击任务栏都会触发大量重排事件，无条件恢复会造成任务栏图标闪烁。
  Win11 实测：已置顶窗口直接再设一次 `HWND_TOPMOST` 即可回到置顶带顶部，
  无需 `NOTOPMOST → TOPMOST` 两步切换（那个来回切换把读窗摘下置顶带再装回，
  反复暴露/重绘下方任务栏区域，正是闪烁来源）；仅在个别环境下单设 TOPMOST
  不生效时才退回两步兜底。注意 `WindowFromPoint` 对 colorkey 透明像素会穿透
  读窗返回后面的任务栏，不能用它判断遮挡，只能比 Z 序索引；
- **全屏自动隐藏**：读窗是独立置顶悬浮层，全屏应用（浏览器 F11、视频全屏、
  游戏独占全屏）盖住任务栏时不会随之退场。2 秒定时器用 `EnumWindows` 自顶向下
  探测：存在可见顶层窗口完整覆盖任务栏所在屏幕（跳过桌面/壳层/自身窗口，以及
  `TextInputHost` 常驻可见、恒覆盖全屏的 `Windows.UI.Core.CoreWindow`）即视为
  全屏，隐藏读窗与悬浮详情窗，退出后恢复。最大化的普通窗口只覆盖工作区
  （不含任务栏条），不会误判；
- 左键点击读窗打开面板。

### 6.3 悬浮详情窗口（HoverWindow）

- 鼠标悬停在读窗区域上时，在其上方（右对齐）弹出深色半透明详情窗，
  内容为 `Config::detailLines` 模板经 `ExpandTemplate()` 展开的实时值；
- 读窗背景是 colorkey 抠像，**透明像素不接收鼠标消息**，WM_MOUSEMOVE 只在
  文字笔画上触发；因此悬停检测用 100 ms 定时器轮询 `GetCursorPos` 与读窗
  矩形（见 §9 坑 12），整个读数区域悬停都有效；
- 窗口为 `WS_POPUP` + `WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_NOACTIVATE |
  WS_EX_TOOLWINDOW`，`WM_NCHITTEST` 返回 `HTTRANSPARENT` 不拦截鼠标；
  内容用 32 位 DIB + `UpdateLayeredWindow`（ULW_ALPHA）逐像素合成，
  尺寸不变时复用 DIB，仅重绘文本；
- 详情文字为仿宋、常规粗细（FW_NORMAL + 灰度抗锯齿；深色底上 ClearType
  渲染会显得偏粗）；
- 数据更新（WM_DATA_UPDATED）与读窗重锚定时若详情窗可见则重渲染，保持数值新鲜。

### 6.4 设置窗口（settings_window.cpp）与奇数规则

- 项目列表**双列 10 行**（20 项，前一半左列、后一半右列），每行：勾选框 +
  项目名 + 标题编辑框 + ↑/↓ 排序按钮；窗口 720×640，比旧单列 460×838 更宽更矮；
  行按 `itemOrder` 位置渲染（与任务栏展示顺序一致），排序后整体重同步；
- **顶部配置模式行**：下拉框（列表选择即切换为对应模式；输入新名称后保存即新建/覆盖）
  + "保存为模式"/"删除模式"按钮 + 灰色说明小字；列表由 `modes` 目录实时枚举
  （见 §7），编辑框显示当前生效模式名；其余内容整体下移 30px 腾出该行；
- 编辑框用 `EN_CHANGE` 实时保存（标题、字号、详情模板），`m_syncing` 标志
  抑制配置回填时触发的伪事件；
- 勾选奇数时末位一项不显示，窗口内红色 STATIC 标签实时提示（偶数时清空）；
- 详情模板为多行编辑框，每行一条模板，占位符说明以灰色小字列于其上方；
- 底部配置文件路径行只读显示当前生效路径；"浏览..."更改保存位置
  （写引导文件并立即保存），"导出..."另存副本（见 §7）；
- "恢复默认"重置顺序/勾选/标题/模板；字号编辑框限 10–28，变更后
  `TaskbarWindow::RecreateFont()` 立即生效。

### 6.5 历史统计窗口（history_window.cpp）

- 分组柱状图，横轴为日期（升序，最多 30 天）：磁盘每日读写（GB/天，蓝=读 红=写）、
  CPU/GPU 每日能量（Wh/天，橙=CPU 青=GPU）；每天两根柱并排，柱顶标注实际数值
  （紧凑格式：≥1 万用"万"、≥100 取整、≥1 一位小数、<1 两位小数）；天数多导致标注重叠时
  自动上移错开避让；顶部预留标注带、底部预留日期刻度带；
- 底部绘制首/四分位/中/尾五个 MM-DD 日期刻度，对齐相应天槽中心；
  纵轴按最大值自适应（下限防抖）；
- 底部显示安装以来终身累计；数据更新时 `RefreshCharts()` 重绘；
  空数据时显示提示文字，避免越界（曾在此崩溃过一次）。

### 6.6 屏幕额头读数条（overlay_window.cpp）

- 屏幕顶部居中的细横条悬浮窗（`MonitorOverlayWindow`）：`WS_EX_LAYERED |
  WS_EX_TOPMOST | WS_EX_NOACTIVATE`，逐像素 Alpha（UpdateLayeredWindow）
  深色半透明底，灰色标题 + 按组着色的数值（配色与面板数值一致、深色底提亮）；
- **默认隐藏**：配置 `[overlay] enabled=0`；设置窗口顶部开关勾选后才创建/显示；
  显示项目由设置窗口"额头读数条显示项目"网格勾选（4 列 × 5 行），
  首次加载默认勾选 CPU 使用率/CPU 温度/GPU 使用率/GPU 温度/显存；
  **顺序可排序**：每行带 ↑/↓ 按钮交换 `overlay_order` 中的位置（配置持久化）；
- **背景不透明度可配置**：`overlay_bg_alpha_pct`（0–100，默认 70；
  0 全透明、100 不透明），设置窗口数字框实时生效；
- 字体用灰度抗锯齿（`ANTIALIASED_QUALITY`）：ClearType 在半透明深色底上显粗
  （与悬浮详情窗同款处理，见 §6.3）；
- **始终置顶**：2 秒定时器重申 `HWND_TOPMOST`（单设一次即可，见坑 16），
  全屏应用（浏览器 F11/视频/游戏）盖住任务栏时读窗随之隐藏（§6.2），
  但额头条仍显示在所有窗口最上层；
- 不拦截鼠标（`WM_NCHITTEST` 返回 `HTTRANSPARENT`），尺寸随内容/数据变化重建 DIB。

## 7. 配置设计

`%APPDATA%\Monitor\config.ini`（WritePrivateProfileString/GetPrivateProfileInt）：

```ini
[general]
refresh_interval_ms=1000     ; 500/1000/2000/5000
autostart=0                  ; 同步写 HKCU\...\Run 注册表
cpu_temp_sidecar=1           ; 是否启动辅助进程
show_panel_on_start=1
active_mode=                 ; 最近加载/保存的配置模式名（空 = 未使用模式）
[taskbar]
enabled=1
font_size=15
order=down,up,cpu,...        ; 全部 20 项 ID 的展示顺序（用户可任意排序）
shown=down,up,cpu,mem        ; 勾选显示的项 ID 列表
[overlay]
enabled=0                    ; 屏幕额头读数条开关（默认隐藏）
shown=cpu,cputemp,gpu,gputemp,vram ; 额头条勾选显示项 ID 列表
order=cpu,cputemp,gpu,...    ; 额头条显示顺序（↑/↓ 排序，全部 20 项 ID）
alpha_pct=70                 ; 背景不透明度 0-100（0 全透明、100 不透明）
[labels]
<id>=                        ; 每项自定义标题，空 = 默认标题
[detail]
lines=5                      ; 悬浮详情模板行数（0–32）
line_1=CPU: $cpu 温度 $cputemp ...
[llm]
api_url=http://127.0.0.1:8080 ; LLM 推理服务地址，留空 = 不监控生成速度
```

旧版本（`item_*` 布尔键）自动迁移：已勾选项排前（保持旧展示顺序）、
未勾选项按规范顺序补后；首次加载即回写新格式并删除旧键。

**配置模式（快照）**：模式文件存放在生效配置文件同级目录的 `modes` 子文件夹
（`<名称>.ini`，与 config.ini 同格式的完整快照）。设置窗口顶部下拉框/按钮管理：
`SaveMode` 把当前配置存为模式（同名覆盖、空名自动编号"模式N"）；
`SwitchMode` 把模式文件加载为当前配置并回写生效文件（`active_mode` 记入
[general] 供下次启动回填下拉框）；`DeleteMode` 删除模式文件。切换后整体刷新
（`OnModeSwitched`：显隐读窗/额头条、重建字号、同步设置窗口）。托盘右键菜单
"配置模式"子菜单列出全部模式（当前模式打勾），点击即切换。

**配置文件路径可自定义**：启动时先读引导文件
`%APPDATA%\Monitor\config_path.txt`（UTF-16 明文路径），其目录存在则采用，
否则回退默认 `%APPDATA%\Monitor\config.ini`。设置窗口"浏览..."调用
`Config::SetPath()`：写引导文件并立即把当前配置保存到新的位置；
"导出..."调用 `Config::SaveAs()` 仅另存副本。Save 内部统一为 `SaveTo(path)`。
注意：共享文件协议（cpu_temp.txt 等）仍在默认 `%APPDATA%\Monitor` 目录，
不随配置路径迁移。

开机自启以注册表为准（`AutostartEnabled()` 读取实际状态回填复选框）。

## 8. 构建与部署

### 8.1 主程序

`build.bat`（MSVC x64）：`vcvarsall x64` → `rc.exe` 编译
`src/monitor.rc`（清单 + 图标资源）→ `cl /W3 /O2 /MT /EHsc /std:c++17 /utf-8`
→ 链接 `user32 gdi32 shell32 advapi32 iphlpapi pdh comctl32 winhttp`，
`/SUBSYSTEM:WINDOWS`。输出 `build\monitor.exe`。

**版本号单一来源**：根目录 `VERSION` 文件（如 `1.1.0`）。`build.bat` 读取它
（可用参数或 `MONITOR_VERSION` 环境变量覆盖），拆成四段生成
`build\app_version.h`（`APP_VERSION_NUM` / `APP_VERSION_STR` 宏），
`src/monitor.rc` 以 `#include` 引用，exe 文件属性版本因此始终等于发版版本；
`make_installer.bat` 默认读同一文件，安装包命名/显示版本与 exe 资源同源。
发版流程：改 `VERSION` 文件并提交 → 跑 `make_installer.bat`（不带参数）。

注意：`build.bat` 必须保持 **ASCII + CRLF**（cmd 解析）；源文件含中文，
编译必须带 `/utf-8`；`collector.h` 的头文件包含顺序有要求
（`ws2def.h`/`ws2ipdef.h`/`ifdef.h` 先于 `iphlpapi.h`）。

`src/monitor.manifest`：声明 common controls v6（主题外观）、
Win10/11 兼容 GUID、`dpiAware = true`。

### 8.2 辅助进程

```bat
dotnet publish tools\cputemp -c Release -o build_sidecar
copy build_sidecar\* build\
```

输出需与 `monitor.exe` 同目录（主程序按自身目录定位 `cputemp.exe`）。
LibreHardwareMonitor 的托管库位于输出 `runtimes\win-x64\lib\net10.0\` 下，
递归复制即可。

### 8.3 安装包（installer/）

`installer/make_installer.bat` 一键构建：编译主程序 → `dotnet publish`
辅助进程到 `dist\sidecar`（干净目录，避免 build\ 内运行中的文件锁）→
暂存 `monitor.exe` + 辅助进程文件到 `dist\stage`（排除 pdb/obj 等中间产物）→
iscc 编译 `setup.iss`，产出 `dist\Monitor-Setup-<版本>.exe`。

- **按用户安装**：`PrivilegesRequired=lowest`，安装/卸载均无需 UAC；目录页
  默认值 `DefaultDirName={code:GetInstallDir}`：已安装过则读注册表
  `Inno Setup: App Path`/`InstallLocation` 沿用原目录（升级展示并默认到正确
  位置），未安装回退 `{userpf}\Monitor`；
- 双语言向导：中文（`installer/Languages/ChineseSimplified.isl`，取自官方
  仓库，Inno 6.3+ 的 UTF-8 无 BOM 文件直接可读）+ 英文；
- 可选任务：桌面快捷方式、"开机自动运行"（写 HKCU Run 的 `MonitorApp` 值，
  与程序内 `Config::SetAutostart` 同键同格式：带引号的完整路径）；卸载时删除该值；
- `CloseApplications=yes`：安装时若程序在运行（monitor.exe 锁定自身），
  走重启管理器提示关闭；
- `InitializeSetup`：提取文件前先 taskkill 同级别 monitor.exe/cputemp.exe 并
  用 `ping -n 3` 阻塞约 2 秒等提权辅助进程自退出，避免其 DLL 被占用导致
  DeleteFile 错误 5（Inno 常量须写 `{sys}\taskkill.exe`，缺闭合括号会报
  Unknown constant）；
- 版本号可外部覆盖：脚本用 `#ifndef MyAppVersion` 包住默认值，
  `iscc /DMyAppVersion=x.y.z` 或 bat 的第一个参数生效；
- 主程序新增 VERSIONINFO 资源（`src/monitor.rc`，1.0.0.0），文件属性与
  安装包显示版本号。

## 9. 实测坑清单

按发现顺序记录，均为真机验证过的结论：

1. **SxS 激活失败**：`cputemp` 的 manifest 含中文注释且在第 6 行重复声明
   `xmlns`，Windows 激活上下文报 "Invalid Xml syntax"，进程根本启动不了
   （温度恒 `--`）。改为极简 manifest（无注释、不重复声明）解决。
2. **LHM 版本与框架**：见 §5.5（Zen 5 温度 0 值 / net8 下 AccessControl 11 崩溃）。
3. **CreateProcessW 不提权**：对 requireAdministrator 的 exe，非提权父进程调用
   静默失败且不弹 UAC。改用 `ShellExecuteExW` + `runas`。
4. **主板传感器在 SubHardware**：见 §5.3。probe（不过滤类型）能读到、
   主循环（按 Motherboard 过滤）读不到的差异即由此而来。
5. **任务栏 Z 序**：见 §6.2。仅靠 2 秒定时器恢复会让读窗"丢失几秒"。
6. **标题栏丢失**：Win11 下面板窗口有时创建时不分配非客户区
   （窗口矩形 == 客户区，无标题栏）。创建后调用
   `SetWindowPos(..., SWP_FRAMECHANGED)` 强制重算框架解决；对照实验表明
   与 `WS_EX_COMPOSITED`、`CW_USEDEFAULT` 无关，属创建时偶发时序问题。
7. **32 位网卡计数器回绕**：`GetIfTable` 的 32 位字节数 4 GB 回绕需特判，
   改用 `GetIfTable2`（64 位）后直接差分。
8. **NVMe 空闲时间 >100%**：多队列磁盘 `% Idle Time` 可超 100，占用率需钳制。
9. **GPU 风扇 0 RPM 是真实值**：idle 风扇停转模式，NVML 返回 0，不是读取失败。
10. **提权进程清理**：普通 shell 无法 taskkill 提权的 cputemp，需
    `Start-Process taskkill -Verb RunAs`。根治靠辅助进程随启动者 PID 自查
    自退出（§5.6），不再依赖外部杀进程。
11. **DPI**：主进程 `SetProcessDPIAware()` + manifest 声明；全部布局常量
    以 96 DPI 基准乘缩放系数。
12. **colorkey 透明像素不接收鼠标**：读窗背景为色键抠像，鼠标只有落在文字
    笔画上才产生 WM_MOUSEMOVE，悬停详情因此改用定时器轮询光标位置实现。
13. **SetWindowPos 忘加 SWP_NOMOVE|SWP_NOSIZE 会把窗口缩成 0×0**：
    外部脚本调整窗口层级时踩到过（设置窗口被压扁），属调用方注意事项。
14. **按钮"重影"**：右对齐按钮坐标写错——"隐藏到托盘"只比"退出"左移 6 px，
    两按钮重叠、露出底下按钮的边框，看起来像重影；修正间距。同时面板去掉
    `WS_EX_COMPOSITED`（Win11 合成残留伪影）。
15. **验证脚本把面板抬成置顶后未还原**：截图前用 `HWND_TOPMOST` 置顶面板，
    拍完忘记 `HWND_NOTOPMOST` 还原，运行中的面板就一直压在置顶带里——
    此后打开设置/历史窗口虽然成为前台窗口，Z 序却仍在面板下面，
    看起来像"子窗口开到主窗口后面"。排查时读 exstyle 确认
    （面板 `WS_EX_TOPMOST` 位被置上）；脚本抬层级后必须还原。
    常量易混：`-1` 是 `HWND_TOPMOST`、`0` 才是 `HWND_TOP`、`-2` 是
    `HWND_NOTOPMOST`——用 `-1` 抬完忘记还原即此坑（已踩两次）。
16. **任务栏图标闪烁**：读窗"重申置顶"原本无条件做 `NOTOPMOST → TOPMOST`
    两步切换，而 `EVENT_OBJECT_REORDER` 在其它软件关闭、点击任务栏时大量触发，
    每次切换都把读窗摘下置顶带再装回，反复暴露/重绘读窗下方的任务栏区域 →
    图标闪烁。修复：先用 `EnumWindows` Z 序索引确认真被任务栏压住才处理，
    且 Win11 下单设一次 `HWND_TOPMOST` 即可回到置顶带顶部、无需两步切换
    （见 §6.2）。另：`WindowFromPoint` 对 colorkey 透明像素穿透，判断遮挡
    不能靠它，只能比 Z 序索引。

## 10. 验证方法

- **传感器枚举**：`cputemp.exe --probe` 输出 probe.log，用于确认芯片/传感器
  是否被识别（开发期定位 §9 坑 4 的关键工具）；
- **界面验证**：脚本截屏（`Graphics.CopyFromScreen`）+ 最近邻放大裁剪，
  核对任务栏读数、面板数据行、红字提示、标题栏；
  脚本用 `SetWindowPos` 抬窗口层级截图后，务必 `HWND_NOTOPMOST` 还原
  （见 §9 坑 15）；核对 Z 序用 `EnumWindows` 枚举顺序 + exstyle；
- **端到端**：重启主程序 → 点一次 UAC"是" → 核对三个共享文件每秒更新与
  面板显示值一致；
- 真机基准：Ryzen 7 9800X3D + RTX 5070 Ti + MSI B850M GAMING WIFI6E，
  Win11 1920×1080（任务栏 48 px），普通用户权限运行。

## 11. 已知限制

- GPU 指标依赖 NVIDIA NVML；无 N 卡时仅使用率有 PDH 兜底，
  功率/风扇/显存/温度显示 `--`；
- CPU 风扇依赖主板 SuperIO 芯片在 LHM 支持列表内（本项目主板为
  NCT6687 系，风扇接口命名依主板映射表）；
- 仅支持主显示器（任务栏读窗锚定主任务栏托盘区）；
- 与 TrafficMonitor 同时运行会重叠（都锚定托盘区左侧）；
- 辅助进程需要 .NET 10 Desktop Runtime 与一次 UAC 确认。
