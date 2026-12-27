#pragma once
// ============================================================
// 公共定义：监控数据结构、自定义消息、工具函数
// ============================================================

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

// ---- 自定义窗口消息 ----
#define WM_DATA_UPDATED (WM_APP + 1)   // 监控数据已更新（采集线程发出）
#define WM_SHOW_PANEL   (WM_APP + 2)   // 请求显示面板窗口
#define WM_TRAYICON     (WM_APP + 3)   // 托盘图标回调消息
#define WM_REFRESH_UI   (WM_APP + 4)   // 配置变化，刷新界面

// ---- 监控数据快照 ----
struct MonitorData {
    // CPU
    int cpu_usage = 0;                 // 使用率百分比 (0-100)

    // 内存
    int mem_usage = 0;                 // 使用率百分比
    uint64_t mem_used_mb = 0;          // 已用内存 MB
    uint64_t mem_total_mb = 0;         // 总内存 MB

    // 网速（字节/秒）
    uint64_t net_down_bps = 0;         // 下载速度
    uint64_t net_up_bps = 0;           // 上传速度

    // 磁盘
    int disk_usage = 0;                // 活动百分比 (0-100)
    uint64_t disk_read_bps = 0;        // 读取速度 字节/秒
    uint64_t disk_write_bps = 0;       // 写入速度 字节/秒

    // GPU
    bool gpu_available = false;        // 是否取到 GPU 数据
    int gpu_usage = 0;                 // GPU 使用率百分比
    uint64_t gpu_vram_used_mb = 0;     // 显存已用 MB
    uint64_t gpu_vram_total_mb = 0;    // 显存总量 MB

    // 温度（摄氏度；-1 表示不可用）
    int cpu_temp = -1;
    int gpu_temp = -1;

    // 功率（瓦；-1 表示不可用）
    double gpu_power_w = -1;
    double cpu_power_w = -1;

    // 风扇转速（RPM；-1 表示不可用）
    int gpu_fan_rpm = -1;
    int cpu_fan_rpm = -1;

    // LLM 推理（轮询 Strata 本地服务 /metrics；-1/未知 = 不可用）
    bool llm_available = false;        // 本轮成功读到 /metrics 的 live 数据
    double llm_tok_s = -1;             // 生成速度 tok/s（仅生成中有效）
    double llm_prefill_tok_s = -1;     // 预填充速度 tok/s（仅读取中有效）
    int llm_state = -1;                // LlmState 枚举值

    // LLM 累计 token（安装以来持久化，见 stats_store llm_tokens.txt）
    bool llm_totals_ok = false;        // 本轮读到 /metrics 的 totals
    uint64_t llm_total_in = 0;         // 累计输入 token
    uint64_t llm_total_out = 0;        // 累计输出 token

    // 本次运行累计统计（从启动到现在）
    // 跨会话累计统计（从安装以来，持久化于 daily_stats.txt）
    uint64_t uptime_seconds = 0;          // 累计活跃时长（秒）
    uint64_t total_disk_read_bytes = 0;   // 磁盘读取字节累计
    uint64_t total_disk_write_bytes = 0;  // 磁盘写入字节累计
    double cpu_energy_wh = 0;             // CPU 能量消耗累计（Wh）
    double gpu_energy_wh = 0;             // GPU 能量消耗累计（Wh）
};

// ---- 任务栏显示项与模板占位符 ----
// 全部监控指标的规范顺序（相关项相邻，作为默认顺序）。
// 任务栏可勾选项与面板监控数据一一对应：监控多少项，任务栏就能选多少项。
enum TaskItemId {
    ITEM_DOWN = 0,       // 下载速度
    ITEM_UP,             // 上传速度
    ITEM_CPU,            // CPU 使用率
    ITEM_CPU_POWER,      // CPU 功率
    ITEM_CPU_FAN,        // CPU 风扇转速
    ITEM_CPU_TEMP,       // CPU 温度
    ITEM_MEM,            // 内存使用率
    ITEM_DISK_USAGE,     // 磁盘占用
    ITEM_DISK_READ,      // 磁盘读取速度
    ITEM_DISK_WRITE,     // 磁盘写入速度
    ITEM_GPU,            // GPU 使用率
    ITEM_GPU_POWER,      // GPU 功率
    ITEM_GPU_FAN,        // GPU 风扇转速
    ITEM_VRAM,           // GPU 显存
    ITEM_GPU_TEMP,       // GPU 温度
    ITEM_TOKS,           // LLM 生成速度
    ITEM_PREFILL,        // LLM 预填充速度
    ITEM_STATE,          // LLM 生成状态
    ITEM_TOKIN,          // LLM 累计输入 token
    ITEM_TOKOUT,         // LLM 累计输出 token
    ITEM_COUNT
};

// llm_state 字段取值
enum LlmState {
    LLM_STATE_UNKNOWN = -1,   // 服务不可达或未加载模型
    LLM_STATE_IDLE = 0,       // 空闲
    LLM_STATE_GENERATING = 1, // 生成中
    LLM_STATE_READING = 2,    // 读取（预填充）中
    LLM_STATE_LOADING = 3,    // 载入模型中
    LLM_STATE_UNLOADING = 4,  // 释放模型中
    LLM_STATE_OTHER = 5,      // 其它状态
};

struct TaskItemInfo {
    const wchar_t* id;            // 占位符名（模板中写作 $id）
    const wchar_t* name;          // 设置界面中的名称
    const wchar_t* defaultLabel;  // 任务栏默认标题
};

extern const TaskItemInfo kTaskItems[ITEM_COUNT];

int FindTaskItemById(const std::wstring& id);                // 大小写不敏感，未找到返回 -1
std::wstring TaskItemValue(int item, const MonitorData& d);  // 带单位的值，不可用时 "--"
std::wstring ExpandTemplate(const std::wstring& tpl, const MonitorData& d);  // 展开 $占位符
const std::vector<std::wstring>& DefaultDetailTemplate();    // 悬浮详情默认模板

// ---- 历史样本（面板曲线用，环形缓冲）----
struct HistoryGraph {
    static constexpr int CAPACITY = 120;   // 1 秒间隔下保存 2 分钟

    float cpu[CAPACITY] = {};
    float down_kbps[CAPACITY] = {};
    float up_kbps[CAPACITY] = {};

    int count = 0;   // 有效样本数
    int head = 0;    // 下一个写入位置

    void Push(int cpuUsage, uint64_t downBps, uint64_t upBps);

    // 读取第 i 个最旧的样本（0 <= i < count）
    float GetCpu(int i) const;
    float GetDown(int i) const;
    float GetUp(int i) const;
};

// ---- 全局状态 ----
extern MonitorData g_data;
extern CRITICAL_SECTION g_data_cs;   // 同时保护 g_data 与 g_history
extern HistoryGraph g_history;
extern HWND g_main_hwnd;             // 主窗口（面板），用于发送更新消息

// ---- 全局回调（main.cpp 实现）----
void OnConfigChanged();      // 配置变化：重启定时器、显隐任务栏窗口
void OnExit();               // 退出程序
void UpdateTrayTooltip();    // 更新托盘图标提示文本

// ---- 工具函数 ----
std::wstring FormatSpeed(uint64_t bytesPerSec);   // 例如 "1.25 MB/s"
std::wstring FormatSizeMb(uint64_t mb);           // 例如 "14.2 GB"
std::wstring FormatTemp(int tempC);               // 例如 "42 ℃"，不可用时 "--"
std::wstring FormatUptime(uint64_t seconds);      // 例如 "3 天 5 小时"，自动选单位
std::wstring FormatTokRate(double tokS);          // 例如 "90.2 tok/s"，不可用时 "--"
std::wstring FormatTokens(uint64_t n);            // 例如 "19.75 亿" / "1131.21 万"
const wchar_t* LlmStateText(int state);           // 中文状态文本，未知时 "--"

const wchar_t* AppDisplayName();                  // "系统监控"
std::wstring AppDataDir();                        // %APPDATA%\Monitor
std::wstring CpuTempFilePath();                   // CPU 温度共享文件路径
std::wstring CpuPowerFilePath();                  // CPU 功率共享文件路径
std::wstring CpuFanFilePath();                    // CPU 风扇共享文件路径
std::wstring ExeDirPath();                        // 程序所在目录
