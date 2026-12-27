#pragma once
// ============================================================
// 配置：INI 文件（%APPDATA%\Monitor\config.ini）+ 开机自启注册表
// ============================================================

#include <string>

struct AppConfig {
    int refresh_interval_ms = 1000;    // 采样间隔（毫秒）
    bool taskbar_enabled = true;       // 显示任务栏读数窗口
    bool taskbar_net_down = true;      // 任务栏显示下载速度
    bool taskbar_net_up = true;        // 任务栏显示上传速度
    bool taskbar_cpu = true;           // 任务栏显示 CPU 使用率
    bool taskbar_mem = true;           // 任务栏显示内存使用率
    bool taskbar_disk_read = false;    // 任务栏显示磁盘读取速度
    bool taskbar_disk_write = false;   // 任务栏显示磁盘写入速度
    bool taskbar_gpu = false;          // 任务栏显示 GPU 使用率
    bool taskbar_vram = false;         // 任务栏显示 GPU 显存
    bool taskbar_cpu_temp = false;     // 任务栏显示 CPU 温度
    bool taskbar_gpu_temp = false;     // 任务栏显示 GPU 温度
    int taskbar_font_size = 15;        // 任务栏字号（像素）
    bool autostart = false;            // 开机自动启动
    bool cpu_temp_sidecar = true;      // 启动 CPU 温度辅助进程 cputemp.exe
    bool show_panel_on_start = true;   // 启动时显示面板
};

namespace Config {

void Load();
void Save();
AppConfig& Get();

std::wstring ConfigPath();

// 任务栏显示项的固定顺序（相关项相邻，用于自动分列：
// 下载/上传同列，CPU 与 CPU 温度同列，依此类推）
extern bool AppConfig::* const kItemOrder[10];

// 开机自启：写/删 HKCU\...\Run 注册表值
void SetAutostart(bool enabled);
bool AutostartEnabled();   // 从注册表读取实际状态

}  // namespace Config
