# 系统监控（Monitor）设计文档

本文档描述 `D:\projects\monitor` 的架构与实现决策，面向后续维护者。
用户手册见 [README.md](README.md)。

---

## 1. 目标与范围

在 Windows 10/11 上提供低占用的系统监控：

- 任务栏托盘区左侧实时读数（模仿 TrafficMonitor 的两行白色文字样式）；
- 桌面面板：实时数据行、历史曲线、显示项配置；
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
   一次性在临界区内覆盖全局快照 `g_data`，推送历史样本，
   然后 `PostMessage(WM_DATA_UPDATED)` 通知 UI；
3. UI 收到消息后 `PanelWindow::RefreshValues()` 更新数值标签、重绘曲线区域，
   任务栏读数窗口 `TaskbarWindow::Refresh()` 重绘。

快照整体替换（而非逐字段加锁）保证 UI 读到的是一致的一组数据。
历史曲线用 120 点环形缓冲（`HistoryGraph`，1 秒间隔下约 2 分钟），
与快照共用同一临界区。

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
| `src/taskbar_window.h/.cpp` | 任务栏读数悬浮窗：定位、两行网格布局、Z 序维护 |
| `src/panel_window.h/.cpp` | 面板窗口：数据行、曲线绘制、设置控件、奇数红字提示 |
| `src/config.h/.cpp` | INI 配置读写、开机自启注册表 |
| `tools/cputemp/` | 辅助进程（C#，net10.0-windows）：传感器读取与共享文件写入 |
| `tools/gen_icon.py` | 图标生成（纯标准库） |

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

## 5. 辅助进程 cputemp.exe

### 5.1 为什么需要辅助进程

CPU 温度（Tctl/Tdie）、封装功率（PPT）要读 MSR/SMU；风扇转速要访问主板
SuperIO 芯片的 IO 端口。二者都需要 Ring0 驱动权限（管理员）。主程序保持
普通用户权限以降低风险，由辅助进程代读并以文件回传。

### 5.2 提权与启动方式

- `cputemp.csproj` 嵌入 `app.manifest`：`requestedExecutionLevel = requireAdministrator`；
- 主程序用 `ShellExecuteExW` + 动词 `runas` + `SEE_MASK_NOCLOSEPROCESS` 启动它，
  在独立线程中调用，UAC 弹窗不阻塞消息循环；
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

### 5.7 诊断入口

- `cputemp.exe --probe`：枚举全部硬件/传感器写入 `%APPDATA%\Monitor\probe.log` 后退出；
- `LHM 打开失败` 时异常堆栈写入 `cputemp_error.log`。

## 6. UI 设计

### 6.1 桌面面板（panel_window.cpp）

- 13 个数据行（标签 + 彩色数值）：CPU 使用率/功率/风扇/温度、内存、下载/上传、
  磁盘占用、GPU 使用率/功率/风扇/显存/温度；数值按硬件分组着色
  （CPU 系橙、GPU 系青、温度红、风扇灰）；
- 两条历史曲线（GDI 绘制，白底点线网格）：CPU 使用率（固定 0–100 刻度）、
  网速（自动刻度，下限 64 KB/s 防抖动），右上角绘制当前值/峰值信息；
- 设置区：任务栏显示主开关 + **奇数红字提示标签** + 10 个显示项复选框
  （4 行排列，顺序与任务栏自动分列顺序一致）+ 开机自启 + 刷新间隔下拉 +
  隐藏到托盘/退出按钮；
- 关闭按钮 = 隐藏到托盘（退出需用按钮或托盘右键菜单）；
- 所有布局常量以 96 DPI 为基准，经 `S()` 宏（`MulDiv`）按实际 DPI 缩放。

### 6.2 任务栏读数窗口（taskbar_window.cpp）

- 顶层悬浮窗：`WS_POPUP` + `WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST`，
  colorkey RGB(1,1,1) 透明背景，两行白色文字；
- 锚定：`FindWindow` 找 `TrayNotifyWnd`，窗口左缘贴其左侧、高度对齐任务栏；
  2 秒定时器检测几何变化重锚定（多显示器/分辨率变化）；
- **两行网格布局**（模仿 TrafficMonitor）：按 `Config::kItemOrder` 固定顺序收集
  启用项，每 2 项成一列（上/下两行）；列宽取两行中较宽者以保证纵向对齐；
  启用项为奇数时末位多余一项不显示（与面板红字提示呼应）；
- **Z 序维护**：点击任务栏会让 Explorer 把任务栏拉回置顶带最上层，压住读窗。
  恢复必须 `HWND_NOTOPMOST → HWND_TOPMOST` 两步（已是置顶的窗口再设 TOPMOST
  不会重排）；用 `SetWinEventHook(EVENT_OBJECT_REORDER)` 事件驱动立即恢复，
  500 ms 防抖 + 自身操作标志防自激循环，2 秒定时器兜底；
- 左键点击读窗打开面板。

### 6.3 奇数规则与红字提示

显示项允许自由勾选（含奇数）。奇数时任务栏末位多余一项不显示；
面板主开关右侧的红色 STATIC 标签实时提示"奇数时末尾一项不显示，请重新选择"
（偶数时清空）。不使用弹窗，避免打断勾选操作。

## 7. 配置设计

`%APPDATA%\Monitor\config.ini`（WritePrivateProfileString/GetPrivateProfileInt）：

```ini
[general]
refresh_interval_ms=1000     ; 500/1000/2000/5000
autostart=0                  ; 同步写 HKCU\...\Run 注册表
cpu_temp_sidecar=1           ; 是否启动辅助进程
show_panel_on_start=1
[taskbar]
enabled=1
item_down/item_up/item_cpu/item_mem/item_disk_read/item_disk_write/
item_gpu/item_vram/item_cpu_temp/item_gpu_temp=0|1
font_size=15
```

开机自启以注册表为准（`AutostartEnabled()` 读取实际状态回填复选框）。

## 8. 构建与部署

### 8.1 主程序

`build.bat`（MSVC x64）：`vcvarsall x64` → `rc.exe` 编译
`src/monitor.rc`（清单 + 图标资源）→ `cl /W3 /O2 /MT /EHsc /std:c++17 /utf-8`
→ 链接 `user32 gdi32 shell32 advapi32 iphlpapi pdh comctl32`，
`/SUBSYSTEM:WINDOWS`。输出 `build\monitor.exe`。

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
    `Start-Process taskkill -Verb RunAs`。
11. **DPI**：主进程 `SetProcessDPIAware()` + manifest 声明；全部布局常量
    以 96 DPI 基准乘缩放系数。

## 10. 验证方法

- **传感器枚举**：`cputemp.exe --probe` 输出 probe.log，用于确认芯片/传感器
  是否被识别（开发期定位 §9 坑 4 的关键工具）；
- **界面验证**：脚本截屏（`Graphics.CopyFromScreen`）+ 最近邻放大裁剪，
  核对任务栏读数、面板数据行、红字提示、标题栏；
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