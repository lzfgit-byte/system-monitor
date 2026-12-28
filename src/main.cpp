// ============================================================
// 系统监控 — 程序入口
//
// 架构：
//   - 面板窗口（主窗口）承载消息循环、托盘图标与定时器
//   - 采集线程按定时器触发收集 CPU/内存/网速/磁盘/GPU/温度
//   - 任务栏读数窗口嵌入任务栏右侧（托盘区左边）
// ============================================================

#include "common.h"
#include "config.h"
#include "collector.h"
#include "panel_window.h"
#include "taskbar_window.h"
#include "settings_window.h"
#include "history_window.h"
#include "overlay_window.h"
#include "stats_store.h"
#include "app_version.h"
#include <commctrl.h>
#include <shellapi.h>
#include <string>
#include <cwchar>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "comctl32.lib")

// ---- 定时器 ID ----
#define IDT_COLLECT    1    // 采样触发
#define IDT_REPOSITION 2    // 任务栏几何检测
#define IDT_HOVER      3    // 鼠标悬停检测（任务栏详情窗口）
#define IDT_FLUSH      4    // 累计统计周期回写

static NOTIFYICONDATAW g_tray = {};
static bool g_trayAdded = false;
static HANDLE g_sidecarProcess = nullptr;
static bool g_sidecarEverStarted = false;   // 首次提权启动是否成功
static bool g_exiting = false;

// ============================================================
// 托盘图标
// ============================================================

static void AddTrayIcon(HINSTANCE hInst) {
    ZeroMemory(&g_tray, sizeof(g_tray));
    g_tray.cbSize = sizeof(g_tray);
    g_tray.hWnd = g_panel.Hwnd();
    g_tray.uID = 1;
    g_tray.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_tray.uCallbackMessage = WM_TRAYICON;

    HICON icon = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED));
    g_tray.hIcon = icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);

    wcsncpy_s(g_tray.szTip, L"系统监控", _TRUNCATE);
    g_trayAdded = (Shell_NotifyIconW(NIM_ADD, &g_tray) == TRUE);
}

static void RemoveTrayIcon() {
    if (g_trayAdded) {
        Shell_NotifyIconW(NIM_DELETE, &g_tray);
        g_trayAdded = false;
    }
}

void UpdateTrayTooltip() {
    if (!g_trayAdded) return;

    MonitorData d = g_collector.Snapshot();
    wchar_t tip[160];

    if (d.gpu_available && d.gpu_vram_total_mb > 0) {
        swprintf(tip, 160,
            L"CPU %d%%  内存 %d%%\n下载 %s  上传 %s\nGPU %d%%  显存 %s/%s\n温度 CPU %s  GPU %s",
            d.cpu_usage, d.mem_usage,
            FormatSpeed(d.net_down_bps).c_str(), FormatSpeed(d.net_up_bps).c_str(),
            d.gpu_usage,
            FormatSizeMb(d.gpu_vram_used_mb).c_str(), FormatSizeMb(d.gpu_vram_total_mb).c_str(),
            FormatTemp(d.cpu_temp).c_str(), FormatTemp(d.gpu_temp).c_str());
    } else {
        swprintf(tip, 160,
            L"CPU %d%%  内存 %d%%\n下载 %s  上传 %s\nGPU 温度 %s",
            d.cpu_usage, d.mem_usage,
            FormatSpeed(d.net_down_bps).c_str(), FormatSpeed(d.net_up_bps).c_str(),
            FormatTemp(d.gpu_temp).c_str());
    }
    wcscat_s(tip, 160, L"\n版本 " APP_VERSION_W);

    g_tray.uFlags = NIF_TIP;
    wcsncpy_s(g_tray.szTip, tip, _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &g_tray);
}

// ============================================================
// CPU 温度辅助进程（cputemp.exe，基于 LibreHardwareMonitor）
// ============================================================

static void StartCpuTempSidecar() {
    if (!Config::Get().cpu_temp_sidecar) return;

    std::wstring exe = ExeDirPath() + L"\\cputemp.exe";
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) return;

    // CreateProcessW 对 requireAdministrator 的 exe 在非提权进程下可能
    // 直接失败不弹 UAC；用 ShellExecuteExW + runas 标准触发提权
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    // 传启动者 PID + 创建时间：辅助进程据此自查存活、随主程序退出而自关闭；
    // 带创建时间是为了防主进程退出后 PID 被其它进程复用、辅助进程误判存活而残留
    std::wstring param = std::to_wstring(GetCurrentProcessId());
    FILETIME ct{}, et{}, kt{}, ut{};   // 四个输出参数都必须给有效指针
    if (GetProcessTimes(GetCurrentProcess(), &ct, &et, &kt, &ut)) {
        ULONGLONG v = (static_cast<ULONGLONG>(ct.dwHighDateTime) << 32) | ct.dwLowDateTime;
        param += L":" + std::to_wstring(v);
    }
    sei.lpParameters = param.c_str();
    sei.nShow = SW_HIDE;
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    if (ShellExecuteExW(&sei)) {
        g_sidecarProcess = sei.hProcess;
        g_sidecarEverStarted = true;
    }
}

static void StopCpuTempSidecar() {
    if (g_sidecarProcess) {
        TerminateProcess(g_sidecarProcess, 0);
        WaitForSingleObject(g_sidecarProcess, 1000);
        CloseHandle(g_sidecarProcess);
        g_sidecarProcess = nullptr;
    }
}

// 辅助进程在独立线程启动：其提权 UAC 弹窗不会阻塞主消息循环
static DWORD WINAPI SidecarThreadProc(LPVOID) {
    StartCpuTempSidecar();
    return 0;
}

// 看门狗：辅助进程曾启动成功但后来退出（崩溃/被用户关掉）时自动重启；
// 首次 UAC 被拒绝（从未启动成功）时不反复弹窗，等用户重启程序
static void EnsureSidecarRunning() {
    if (!Config::Get().cpu_temp_sidecar) return;
    if (g_sidecarProcess) {
        if (WaitForSingleObject(g_sidecarProcess, 0) != WAIT_OBJECT_0) return;  // 仍在运行
        CloseHandle(g_sidecarProcess);
        g_sidecarProcess = nullptr;
    }
    if (!g_sidecarEverStarted) return;
    HANDLE t = CreateThread(nullptr, 0, SidecarThreadProc, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
}

static HANDLE g_sidecarThread = nullptr;

// ============================================================
// 全局回调
// ============================================================

void OnConfigChanged() {
    const AppConfig& cfg = Config::Get();

    // 重启采样定时器（同 ID 会自动替换间隔）
    if (g_main_hwnd) {
        SetTimer(g_main_hwnd, IDT_COLLECT, cfg.refresh_interval_ms, nullptr);
    }

    // 任务栏窗口显隐（以任务栏自身显示状态为准；任务栏隐藏时读窗保持隐藏）
    if (cfg.taskbar_enabled) {
        if (!g_taskbar.Hwnd()) {
            g_taskbar.Create(GetModuleHandle(nullptr));
        } else if (g_taskbar.IsTaskbarVisible()) {
            g_taskbar.Show(true);
            g_taskbar.Refresh();
        }
    } else {
        g_taskbar.Show(false);
    }

    // 额头读数条显隐
    if (cfg.overlay_enabled) {
        if (!g_overlay.Hwnd()) {
            g_overlay.Create(GetModuleHandle(nullptr));
        } else {
            g_overlay.Show(true);
            g_overlay.Refresh();
        }
    } else {
        g_overlay.Show(false);
    }
}

void OnExit() {
    if (g_exiting) return;
    g_exiting = true;
    PostQuitMessage(0);
}

// 模式切换后整体刷新：显隐/重绘读窗与额头条、字号重建、设置窗口同步
void OnModeSwitched() {
    OnConfigChanged();
    if (g_taskbar.Hwnd()) g_taskbar.RecreateFont();
    if (g_settings.Hwnd() && IsWindowVisible(g_settings.Hwnd())) {
        g_settings.RefreshFromConfig();
    }
}

// ============================================================
// 入口
// ============================================================

// 命令行是否带 /boot 标记（开机自启启动）
static bool HasBootFlag(PWSTR cmdLine) {
    if (!cmdLine) return false;
    std::wstring cmd = cmdLine;
    size_t i = 0;
    while (i < cmd.size()) {
        size_t j = i;
        while (j < cmd.size() && cmd[j] != L' ') ++j;
        if (_wcsicmp(cmd.substr(i, j - i).c_str(), L"/boot") == 0) return true;
        i = j + 1;
    }
    return false;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR lpCmdLine, int) {
    SetProcessDPIAware();

    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    // 单实例：已有实例运行时直接退出
    HANDLE singleInstance = CreateMutexW(nullptr, FALSE, L"Local\\MonitorAppSingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        return 0;
    }

    Config::Load();

    // 开机自启（Run 键带 /boot）启动时面板隐藏到托盘；旧版命令补写标记
    bool bootStart = HasBootFlag(lpCmdLine);
    std::wstring runCmd = Config::AutostartCommand();
    if (!runCmd.empty() && runCmd.find(L"/boot") == std::wstring::npos) {
        Config::SetAutostart(true);
    }

    InitializeCriticalSection(&g_data_cs);

    // 跨会话累计统计（加载历史天记录、清理超 30 天数据）
    g_stats.Load();

    // 面板（主窗口）
    if (!g_panel.Create(hInst)) {
        wchar_t buf[128];
        swprintf(buf, 128, L"面板窗口创建失败，GetLastError = %lu", GetLastError());
        MessageBoxW(nullptr, buf, L"系统监控", MB_ICONERROR);
        return 1;
    }
    g_main_hwnd = g_panel.Hwnd();

    // 任务栏显示设置窗口（默认隐藏，从面板按钮打开）
    g_settings.Create(hInst);

    // 历史统计窗口（默认隐藏，从面板按钮打开）
    g_historyWin.Create(hInst);

    // 任务栏读数窗口
    if (Config::Get().taskbar_enabled) {
        g_taskbar.Create(hInst);
    }

    // 屏幕额头读数条（默认隐藏；勾选开关后才创建）
    if (Config::Get().overlay_enabled) {
        g_overlay.Create(hInst);
    }

    // 托盘图标
    AddTrayIcon(hInst);

    // 定时器：采样触发 + 任务栏几何检测
    SetTimer(g_main_hwnd, IDT_COLLECT, Config::Get().refresh_interval_ms, nullptr);
    SetTimer(g_main_hwnd, IDT_REPOSITION, 2000, nullptr);
    SetTimer(g_main_hwnd, IDT_HOVER, 100, nullptr);
    SetTimer(g_main_hwnd, IDT_FLUSH, 10000, nullptr);

    // 启动采集线程并立即采一次
    g_collector.Start();
    g_collector.RequestSample();

    // CPU 温度辅助进程
    g_sidecarThread = CreateThread(nullptr, 0, SidecarThreadProc, nullptr, 0, nullptr);

    // 手动启动按设置显示面板；开机自启（/boot）隐藏到托盘
    if (Config::Get().show_panel_on_start && !bootStart) {
        g_panel.Show(true);
    }

    // 消息循环
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.hwnd == g_main_hwnd && msg.message == WM_TIMER) {
            if (msg.wParam == IDT_COLLECT) {
                g_collector.RequestSample();
        } else if (msg.wParam == IDT_REPOSITION) {
            g_taskbar.RepositionIfNeeded();
            g_overlay.RepositionIfNeeded();
            EnsureSidecarRunning();
        } else if (msg.wParam == IDT_HOVER) {
            g_taskbar.UpdateHover();
        } else if (msg.wParam == IDT_FLUSH) {
            g_stats.Flush();
        }
            continue;   // 定时消息已处理，无需 TranslateMessage
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    // 清理
    if (g_sidecarThread) {
        WaitForSingleObject(g_sidecarThread, 2000);
        CloseHandle(g_sidecarThread);
        g_sidecarThread = nullptr;
    }
    StopCpuTempSidecar();
    RemoveTrayIcon();
    g_taskbar.Destroy();
    g_overlay.Destroy();
    g_settings.Destroy();
    g_historyWin.Destroy();
    g_stats.Flush();
    g_collector.Stop();
    Config::Save();
    DeleteCriticalSection(&g_data_cs);
    if (singleInstance) CloseHandle(singleInstance);

    return static_cast<int>(msg.wParam);
}
