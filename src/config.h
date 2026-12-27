#pragma once
// ============================================================
// 配置：INI 文件（%APPDATA%\Monitor\config.ini）+ 开机自启注册表
// ============================================================

#include <string>
#include <vector>
#include "common.h"

struct AppConfig {
    int refresh_interval_ms = 1000;    // 采样间隔（毫秒）
    bool taskbar_enabled = true;       // 显示任务栏读数窗口
    int taskbar_font_size = 15;        // 任务栏字号（像素）
    bool autostart = false;            // 开机自动启动
    bool cpu_temp_sidecar = true;      // 启动 CPU 温度辅助进程 cputemp.exe
    bool show_panel_on_start = true;   // 启动时显示面板
    std::wstring llm_api_url = L"http://127.0.0.1:8080"; // LLM 服务地址（留空 = 不监控）

    // 任务栏显示项自定义（索引均为规范项 0..ITEM_COUNT-1）
    std::vector<int> itemOrder;            // 展示顺序：全部项目，用户可任意排序
    std::vector<uint8_t> itemSelected;     // 是否勾选显示（按规范项索引）
    std::vector<std::wstring> itemLabels;  // 自定义标题（按规范项索引，空 = 默认标题）
    std::vector<std::wstring> detailLines; // 悬浮详情模板（每行一条，$占位符引用数值）

    // 屏幕额头读数条：默认隐藏；顶部居中的细横条，始终置顶
    bool overlay_enabled = false;
    std::vector<uint8_t> overlay_selected;   // 勾选显示的项目（按规范项索引）
    std::vector<int> overlay_order;          // 显示顺序（规范项索引，可排序）
    int overlay_bg_alpha_pct = 70;           // 背景不透明度 0-100（0 全透明、100 不透明）
};

namespace Config {

void Load();
void Save();
AppConfig& Get();

std::wstring ConfigPath();

// 把当前配置另存到指定路径（导出副本，不改变生效路径）
void SaveAs(const std::wstring& path);

// 更改配置文件保存位置：写引导文件 config_path.txt 并立即保存到新的路径
void SetPath(const std::wstring& path);

// 恢复任务栏显示默认值：顺序、勾选、标题、悬浮模板
void ResetTaskbarItems();

// 开机自启：写/删 HKCU\...\Run 注册表值
void SetAutostart(bool enabled);
bool AutostartEnabled();   // 从注册表读取实际状态

}  // namespace Config
