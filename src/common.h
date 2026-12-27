#pragma once
// ============================================================
// 公共定义：监控数据结构、自定义消息、工具函数
// ============================================================

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <string>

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
};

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

const wchar_t* AppDisplayName();                  // "系统监控"
std::wstring AppDataDir();                        // %APPDATA%\Monitor
std::wstring CpuTempFilePath();                   // CPU 温度共享文件路径
std::wstring CpuPowerFilePath();                  // CPU 功率共享文件路径
std::wstring CpuFanFilePath();                    // CPU 风扇共享文件路径
std::wstring ExeDirPath();                        // 程序所在目录
