#include "panel_window.h"
#include "common.h"
#include "config.h"
#include "collector.h"
#include "taskbar_window.h"
#include "settings_window.h"
#include "history_window.h"
#include <cwchar>
#include <algorithm>

PanelWindow g_panel;

// ---- 控件 ID ----
static constexpr int ID_VAL_CPU = 101;        // 数值标签 101-114
static constexpr int ID_VAL_MEM = 102;
static constexpr int ID_VAL_DOWN = 103;
static constexpr int ID_VAL_UP = 104;
static constexpr int ID_VAL_DISK_USE = 105;
static constexpr int ID_VAL_GPU_USE = 107;
static constexpr int ID_VAL_VRAM = 108;
static constexpr int ID_VAL_GPU_TEMP = 109;
static constexpr int ID_VAL_CPU_TEMP = 110;
static constexpr int ID_VAL_GPU_POWER = 111;
static constexpr int ID_VAL_GPU_FAN = 112;
static constexpr int ID_VAL_CPU_POWER = 113;
static constexpr int ID_VAL_CPU_FAN = 114;
static constexpr int ID_VAL_UPTIME = 115;          // 本次运行时长
static constexpr int ID_VAL_DISK_READ_TOTAL = 116; // 磁盘读取累计
static constexpr int ID_VAL_DISK_WRITE_TOTAL = 117;// 磁盘写入累计
static constexpr int ID_VAL_CPU_ENERGY = 118;      // CPU 能量累计
static constexpr int ID_VAL_GPU_ENERGY = 119;      // GPU 能量累计
static constexpr int ID_VAL_TOKS = 120;            // LLM 生成速度
static constexpr int ID_VAL_PREFILL = 121;         // LLM 预填充速度
static constexpr int ID_VAL_STATE = 122;           // LLM 生成状态
static constexpr int ID_VAL_TOKIN = 125;           // LLM 累计输入 token
static constexpr int ID_VAL_TOKOUT = 126;          // LLM 累计输出 token

// 任务栏显示项的勾选/排序/标题设置已移到独立设置窗口（settings_window）
static constexpr int ID_CHK_AUTOSTART = 124;
static constexpr int ID_CBO_INTERVAL = 130;
static constexpr int ID_BTN_CLOSE = 140;
static constexpr int ID_BTN_EXIT = 141;
static constexpr int ID_BTN_SETTINGS = 142;
static constexpr int ID_BTN_HISTORY = 143;
static constexpr int ID_MENU_SHOW = 150;

// ---- 布局常量（96 DPI 基准像素，实际使用时按 m_scalePct 缩放）----
static constexpr int CLIENT_H = 490;   // 8 行 × 3 列数据网格 + 曲线 + 基础设置
static constexpr int ROW_H = 24;
static constexpr int FIRST_ROW_Y = 14;
static constexpr int COLS = 3;         // 一行三列
static constexpr int GRAPH_H = 70;

// ---- 数据行：标签与数值控件 ID（行优先排列，每行 3 列）----
static const wchar_t* const kRowLabels[23] = {
    L"CPU 使用率", L"CPU 功率", L"CPU 风扇",
    L"CPU 温度", L"内存", L"下载",
    L"上传", L"磁盘占用", L"GPU 使用率",
    L"GPU 功率", L"GPU 风扇", L"GPU 显存",
    L"GPU 温度", L"生成速度", L"预填充速度",
    L"生成状态", L"累计运行时长", L"磁盘读总量",
    L"磁盘写总量", L"CPU 能量消耗", L"GPU 能量消耗",
    L"累计输入 Token", L"累计输出 Token"
};
static const int kValueIds[23] = {
    ID_VAL_CPU, ID_VAL_CPU_POWER, ID_VAL_CPU_FAN,
    ID_VAL_CPU_TEMP, ID_VAL_MEM, ID_VAL_DOWN,
    ID_VAL_UP, ID_VAL_DISK_USE, ID_VAL_GPU_USE,
    ID_VAL_GPU_POWER, ID_VAL_GPU_FAN, ID_VAL_VRAM,
    ID_VAL_GPU_TEMP, ID_VAL_TOKS, ID_VAL_PREFILL,
    ID_VAL_STATE, ID_VAL_UPTIME, ID_VAL_DISK_READ_TOTAL,
    ID_VAL_DISK_WRITE_TOTAL, ID_VAL_CPU_ENERGY, ID_VAL_GPU_ENERGY,
    ID_VAL_TOKIN, ID_VAL_TOKOUT
};

// 宽度测量用的最坏值文本：保证数值变化时不会被裁切
static const wchar_t* const kMeasureTexts[23] = {
    L"100 %", L"9999.9 W", L"99999 RPM",
    L"999 ℃", L"100 %   (128.0 GB / 128.0 GB)", L"9999.99 MB/s",
    L"9999.99 MB/s", L"100 %   (读 999.9 MB/s / 写 999.9 MB/s)", L"100 %",
    L"9999.9 W", L"99999 RPM", L"100 %   (128.0 GB / 128.0 GB)",
    L"999 ℃", L"99999.9 tok/s", L"99999.9 tok/s",
    L"状态未知", L"99999 天 23 小时", L"999999 GB",
    L"9999 GB", L"9999.99 Wh", L"9999.99 Wh",
    L"9999.99 亿", L"9999.99 亿"
};

// 刷新间隔选项（毫秒）
static constexpr int kIntervalOptions[4] = { 500, 1000, 2000, 5000 };

// ============================================================
// DPI 缩放
// ============================================================

#define S(v) MulDiv((v), m_scalePct, 100)

// ============================================================
// 创建
// ============================================================

bool PanelWindow::Create(HINSTANCE hInst) {
    m_inst = hInst;

    HDC dc0 = GetDC(nullptr);
    int dpi = dc0 ? GetDeviceCaps(dc0, LOGPIXELSY) : 96;
    if (dc0) ReleaseDC(nullptr, dc0);
    m_scalePct = static_cast<int>(static_cast<double>(dpi) / 96.0 * 100.0);

    static bool classRegistered = false;
    if (!classRegistered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = WndProcThunk;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = L"MonitorPanelWindow";
        RegisterClassW(&wc);
        classRegistered = true;
    }

    // 计算窗口尺寸（含边框标题栏）
    CreateFonts();
    MeasureLayout();

    RECT rc{ 0, 0, m_clientW, S(CLIENT_H) };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    // 不用 WS_EX_COMPOSITED：Win11 下合成样式会让子控件（按钮）残留重影
    AdjustWindowRectEx(&rc, style, FALSE, 0);

    m_hwnd = CreateWindowExW(
        0,
        L"MonitorPanelWindow", AppDisplayName(),
        style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hInst, this);

    if (!m_hwnd) return false;

    // Win11 下该窗口创建时可能不计算非客户区（表现为没有标题栏），
    // SWP_FRAMECHANGED 强制系统重算窗口框架
    SetWindowPos(m_hwnd, nullptr, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);

    CreateControls();
    ApplyConfigToControls();
    RefreshValues();

    // 窗口图标
    HICON icon = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED));
    if (icon) {
        SendMessageW(m_hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon));
        SendMessageW(m_hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
    }

    return true;
}

void PanelWindow::Show(bool show) {
    if (!m_hwnd) return;
    ShowWindow(m_hwnd, show ? SW_SHOWNORMAL : SW_HIDE);
    if (show) {
        SetForegroundWindow(m_hwnd);
        SetActiveWindow(m_hwnd);
    }
}

// ============================================================
// 字体
// ============================================================

void PanelWindow::CreateFonts() {
    int dpi = MulDiv(96, m_scalePct, 100);

    m_fontLabel = CreateFontW(
        -MulDiv(9, dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

    m_fontValue = CreateFontW(
        -MulDiv(9, dpi, 72), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

    m_fontCaption = CreateFontW(
        -MulDiv(8, dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}

// ============================================================
// 控件创建
// ============================================================

void PanelWindow::CreateControls() {
    const int leftPad = S(16);

    // 数据网格：一行三列；列 X、标签宽、数值宽在 MeasureLayout 中实测
    for (int i = 0; i < 23; ++i) {
        int r = i / COLS;
        int c = i % COLS;
        int y = S(FIRST_ROW_Y + r * ROW_H);
        int x = m_colX[c];

        HWND lbl = CreateWindowW(L"STATIC", kRowLabels[i],
            WS_CHILD | WS_VISIBLE, x, y, m_labelW, S(ROW_H),
            m_hwnd, nullptr, m_inst, nullptr);
        SendMessageW(lbl, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontLabel), TRUE);

        HWND val = CreateWindowW(L"STATIC", L"--",
            WS_CHILD | WS_VISIBLE, x + m_labelW + S(8), y, m_valW[c], S(ROW_H),
            m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kValueIds[i])),
            m_inst, nullptr);
        SendMessageW(val, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontValue), TRUE);
    }

    // 分隔线
    int sepY = S(FIRST_ROW_Y + 8 * ROW_H + 4);
    HWND sep = CreateWindowW(L"STATIC", L"",
        WS_CHILD | WS_VISIBLE | SS_ETCHEDHORZ,
        leftPad, sepY, m_clientW - leftPad * 2, 2, m_hwnd, nullptr, m_inst, nullptr);
    (void)sep;

    // 曲线说明与曲线区（占满客户区宽度）
    int cpuCapY = S(sepY + 8);
    HWND cpuCap = CreateWindowW(L"STATIC", L"CPU 使用率（最近 2 分钟）",
        WS_CHILD | WS_VISIBLE, leftPad, cpuCapY, m_graphW, S(16),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(cpuCap, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontCaption), TRUE);

    m_cpuGraphRect = { leftPad, cpuCapY + S(18), leftPad + m_graphW, cpuCapY + S(18 + GRAPH_H) };

    int netCapY = cpuCapY + S(18 + GRAPH_H + 8);
    HWND netCap = CreateWindowW(L"STATIC", L"网速（最近 2 分钟，↓下载 ↑上传）",
        WS_CHILD | WS_VISIBLE, leftPad, netCapY, m_graphW, S(16),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(netCap, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontCaption), TRUE);

    m_netGraphRect = { leftPad, netCapY + S(18), leftPad + m_graphW, netCapY + S(18 + GRAPH_H) };

    // 设置区
    int setY = netCapY + S(18 + GRAPH_H + 10);

    m_chkAutostart = CreateWindowW(L"BUTTON", L"开机自动启动",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        leftPad, setY, S(180), S(22),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CHK_AUTOSTART)),
        m_inst, nullptr);
    SendMessageW(m_chkAutostart, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontLabel), TRUE);

    HWND intLabel = CreateWindowW(L"STATIC", L"刷新间隔:",
        WS_CHILD | WS_VISIBLE, leftPad + S(194), setY + S(2), S(80), S(20),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(intLabel, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontLabel), TRUE);

    m_cboInterval = CreateWindowW(L"COMBOBOX", L"",
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
        leftPad + S(272), setY - S(2), S(100), S(120),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CBO_INTERVAL)),
        m_inst, nullptr);
    SendMessageW(m_cboInterval, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontLabel), TRUE);
    SendMessageW(m_cboInterval, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"0.5 秒"));
    SendMessageW(m_cboInterval, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"1 秒"));
    SendMessageW(m_cboInterval, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"2 秒"));
    SendMessageW(m_cboInterval, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"5 秒"));

    // 按钮：设置在左，隐藏/退出右对齐
    int btnY = setY + S(34);
    const int rightPad = S(16);
    m_btnSettings = CreateWindowW(L"BUTTON", L"任务栏设置",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        leftPad, btnY, S(110), S(28),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BTN_SETTINGS)),
        m_inst, nullptr);
    SendMessageW(m_btnSettings, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontLabel), TRUE);

    m_btnHistory = CreateWindowW(L"BUTTON", L"历史统计",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        leftPad + S(116), btnY, S(110), S(28),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BTN_HISTORY)),
        m_inst, nullptr);
    SendMessageW(m_btnHistory, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontLabel), TRUE);

    m_btnExit = CreateWindowW(L"BUTTON", L"退出",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        m_clientW - rightPad - S(84), btnY, S(84), S(28),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BTN_EXIT)),
        m_inst, nullptr);
    SendMessageW(m_btnExit, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontLabel), TRUE);

    m_btnClose = CreateWindowW(L"BUTTON", L"隐藏到托盘",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        m_clientW - rightPad - S(84) - S(6) - S(84), btnY, S(84), S(28),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BTN_CLOSE)),
        m_inst, nullptr);
    SendMessageW(m_btnClose, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontLabel), TRUE);
}

// 实测三列网格宽度：标签列取最宽标签，数值列取最坏值文本宽度，
// 保证数值随时间变化时不会被裁切
void PanelWindow::MeasureLayout() {
    HDC dc = GetDC(nullptr);
    HFONT oldL = static_cast<HFONT>(SelectObject(dc, m_fontLabel));
    HFONT oldV = static_cast<HFONT>(SelectObject(dc, m_fontValue));
    SIZE ext{};

    int labelW = 0;
    for (int i = 0; i < 23; ++i) {
        GetTextExtentPoint32W(dc, kRowLabels[i], static_cast<int>(wcslen(kRowLabels[i])), &ext);
        labelW = std::max(labelW, static_cast<int>(ext.cx));
    }
    int valW[COLS] = {};
    for (int i = 0; i < 23; ++i) {
        GetTextExtentPoint32W(dc, kMeasureTexts[i], static_cast<int>(wcslen(kMeasureTexts[i])), &ext);
        valW[i % COLS] = std::max(valW[i % COLS], static_cast<int>(ext.cx));
    }

    SelectObject(dc, oldL);
    SelectObject(dc, oldV);
    ReleaseDC(nullptr, dc);

    m_labelW = labelW + S(6);
    for (int c = 0; c < COLS; ++c) m_valW[c] = valW[c] + S(6);

    const int colGap = S(18);
    int x = S(16);
    for (int c = 0; c < COLS; ++c) {
        m_colX[c] = x;
        x += m_labelW + S(8) + m_valW[c] + colGap;
    }
    m_clientW = x - colGap + S(16);
    m_graphW = m_clientW - S(32);
}

// ============================================================
// 配置同步到控件
// ============================================================

void PanelWindow::ApplyConfigToControls() {
    const AppConfig& cfg = Config::Get();

    SendMessageW(m_chkAutostart, BM_SETCHECK, Config::AutostartEnabled() ? BST_CHECKED : BST_UNCHECKED, 0);

    int sel = 1;
    for (int i = 0; i < 4; ++i) {
        if (kIntervalOptions[i] == cfg.refresh_interval_ms) { sel = i; break; }
    }
    SendMessageW(m_cboInterval, CB_SETCURSEL, sel, 0);
}

// ============================================================
// 数值刷新
// ============================================================

void PanelWindow::RefreshValues() {
    MonitorData d = g_collector.Snapshot();
    wchar_t buf[160];

    swprintf(buf, 160, L"%d %%", d.cpu_usage);
    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_CPU), buf);

    swprintf(buf, 160, L"%d %%   (%s / %s)", d.mem_usage,
        FormatSizeMb(d.mem_used_mb).c_str(), FormatSizeMb(d.mem_total_mb).c_str());
    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_MEM), buf);

    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_DOWN), FormatSpeed(d.net_down_bps).c_str());
    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_UP), FormatSpeed(d.net_up_bps).c_str());

    swprintf(buf, 160, L"%d %%   (读 %s / 写 %s)", d.disk_usage,
        FormatSpeed(d.disk_read_bps).c_str(), FormatSpeed(d.disk_write_bps).c_str());
    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_DISK_USE), buf);

    if (d.gpu_available) {
        swprintf(buf, 160, L"%d %%", d.gpu_usage);
    } else {
        wcscpy_s(buf, L"--");
    }
    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_GPU_USE), buf);

    if (d.gpu_vram_total_mb > 0) {
        // 百分比为主，括号内保留已用/总量明细（与内存行口径一致）
        int pct = static_cast<int>(d.gpu_vram_used_mb * 100 / d.gpu_vram_total_mb);
        swprintf(buf, 160, L"%d %%   (%s / %s)", pct,
            FormatSizeMb(d.gpu_vram_used_mb).c_str(), FormatSizeMb(d.gpu_vram_total_mb).c_str());
    } else {
        wcscpy_s(buf, L"--");
    }
    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_VRAM), buf);

    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_GPU_TEMP), FormatTemp(d.gpu_temp).c_str());
    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_CPU_TEMP), FormatTemp(d.cpu_temp).c_str());

    if (d.gpu_power_w >= 0) {
        swprintf(buf, 160, L"%.1f W", d.gpu_power_w);
    } else {
        wcscpy_s(buf, L"--");
    }
    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_GPU_POWER), buf);

    if (d.gpu_fan_rpm >= 0) {
        swprintf(buf, 160, L"%d RPM", d.gpu_fan_rpm);
    } else {
        wcscpy_s(buf, L"--");
    }
    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_GPU_FAN), buf);

    if (d.cpu_power_w >= 0) {
        swprintf(buf, 160, L"%.1f W", d.cpu_power_w);
    } else {
        wcscpy_s(buf, L"--");
    }
    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_CPU_POWER), buf);

    if (d.cpu_fan_rpm >= 0) {
        swprintf(buf, 160, L"%d RPM", d.cpu_fan_rpm);
    } else {
        wcscpy_s(buf, L"--");
    }
    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_CPU_FAN), buf);

    // LLM 推理速度（Strata 本地服务）
    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_TOKS), FormatTokRate(d.llm_tok_s).c_str());
    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_PREFILL), FormatTokRate(d.llm_prefill_tok_s).c_str());
    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_STATE), LlmStateText(d.llm_state));

    // LLM 累计 token（安装以来持久化）
    if (d.llm_totals_ok) {
        SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_TOKIN), FormatTokens(d.llm_total_in).c_str());
        SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_TOKOUT), FormatTokens(d.llm_total_out).c_str());
    } else {
        SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_TOKIN), L"--");
        SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_TOKOUT), L"--");
    }

    // 本次运行累计统计
    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_UPTIME), FormatUptime(d.uptime_seconds).c_str());

    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_DISK_READ_TOTAL),
        FormatSizeMb(d.total_disk_read_bytes / (1024ull * 1024ull)).c_str());
    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_DISK_WRITE_TOTAL),
        FormatSizeMb(d.total_disk_write_bytes / (1024ull * 1024ull)).c_str());

    swprintf(buf, 160, L"%.2f Wh", d.cpu_energy_wh);
    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_CPU_ENERGY), buf);
    swprintf(buf, 160, L"%.2f Wh", d.gpu_energy_wh);
    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_GPU_ENERGY), buf);

    // 重绘曲线区域
    InvalidateRect(m_hwnd, &m_cpuGraphRect, FALSE);
    InvalidateRect(m_hwnd, &m_netGraphRect, FALSE);
}

// ============================================================
// 曲线绘制
// ============================================================

// 绘制白色底、网格线、边框
static void PrepareGraphArea(HDC dc, const RECT& rc) {
    HBRUSH white = static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
    FillRect(dc, &rc, white);

    // 网格线（3 条横线 + 中竖线）
    HPEN gridPen = CreatePen(PS_DOT, 1, RGB(215, 215, 215));
    HPEN oldPen = static_cast<HPEN>(SelectObject(dc, gridPen));
    int h = rc.bottom - rc.top;
    int w = rc.right - rc.left;
    for (int i = 1; i <= 3; ++i) {
        int y = rc.top + h * i / 4;
        MoveToEx(dc, rc.left, y, nullptr);
        LineTo(dc, rc.right, y);
    }
    {
        int x = rc.left + w / 2;
        MoveToEx(dc, x, rc.top, nullptr);
        LineTo(dc, x, rc.bottom);
    }
    SelectObject(dc, oldPen);
    DeleteObject(gridPen);

    // 边框
    HPEN borderPen = CreatePen(PS_SOLID, 1, RGB(160, 160, 160));
    oldPen = static_cast<HPEN>(SelectObject(dc, borderPen));
    MoveToEx(dc, rc.left, rc.top, nullptr);
    LineTo(dc, rc.right, rc.top);
    LineTo(dc, rc.right, rc.bottom);
    LineTo(dc, rc.left, rc.bottom);
    LineTo(dc, rc.left, rc.top);
    SelectObject(dc, oldPen);
    DeleteObject(borderPen);
}

static void DrawNoData(HDC dc, const RECT& rc, HFONT captionFont) {
    HFONT oldFont = static_cast<HFONT>(SelectObject(dc, captionFont));
    SetTextColor(dc, RGB(130, 130, 130));
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, L"正在收集数据...", -1, const_cast<RECT*>(&rc),
        DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, oldFont);
}

static void DrawSeries(HDC dc, const RECT& rc, const float* data, int count,
    double maxVal, COLORREF color) {
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;

    HPEN pen = CreatePen(PS_SOLID, 2, color);
    HPEN oldPen = static_cast<HPEN>(SelectObject(dc, pen));

    // 最新样本固定在右侧，曲线向左生长
    for (int i = 0; i < count; ++i) {
        int x = rc.right - 3 - (count - 1 - i) * (w - 6) / (HistoryGraph::CAPACITY - 1);
        double v = data[i];
        if (v < 0) v = 0;
        int y = rc.bottom - 3 - static_cast<int>(v / maxVal * (h - 6));
        if (i == 0) MoveToEx(dc, x, y, nullptr);
        else LineTo(dc, x, y);
    }

    SelectObject(dc, oldPen);
    DeleteObject(pen);
}

static void DrawGraphInfo(HDC dc, const RECT& rc, HFONT captionFont, const wchar_t* text) {
    HFONT oldFont = static_cast<HFONT>(SelectObject(dc, captionFont));
    SetTextColor(dc, RGB(90, 90, 90));
    SetBkMode(dc, TRANSPARENT);

    SIZE ext{};
    GetTextExtentPoint32W(dc, text, static_cast<int>(wcslen(text)), &ext);
    int x = rc.right - ext.cx - 6;
    int y = rc.top + 3;
    TextOutW(dc, x, y, text, static_cast<int>(wcslen(text)));
    SelectObject(dc, oldFont);
}

void PanelWindow::DrawGraphs(HDC dc) {
    // 在临界区内拷贝历史数据
    static float cpu[HistoryGraph::CAPACITY];
    static float down[HistoryGraph::CAPACITY];
    static float up[HistoryGraph::CAPACITY];
    int count = 0;

    EnterCriticalSection(&g_data_cs);
    count = g_history.count;
    for (int i = 0; i < count; ++i) {
        cpu[i] = g_history.GetCpu(i);
        down[i] = g_history.GetDown(i);
        up[i] = g_history.GetUp(i);
    }
    LeaveCriticalSection(&g_data_cs);

    // CPU 曲线（0-100% 固定刻度）
    PrepareGraphArea(dc, m_cpuGraphRect);
    if (count < 2) {
        DrawNoData(dc, m_cpuGraphRect, m_fontCaption);
    } else {
        DrawSeries(dc, m_cpuGraphRect, cpu, count, 100.0, RGB(220, 80, 60));
        wchar_t info[64];
        swprintf(info, 64, L"当前 %.0f%%", cpu[count - 1]);
        DrawGraphInfo(dc, m_cpuGraphRect, m_fontCaption, info);
    }

    // 网速曲线（自动刻度，下限 64 KB/s 防止抖动）
    PrepareGraphArea(dc, m_netGraphRect);
    if (count < 2) {
        DrawNoData(dc, m_netGraphRect, m_fontCaption);
    } else {
        double maxVal = 0;
        for (int i = 0; i < count; ++i) {
            if (down[i] > maxVal) maxVal = down[i];
            if (up[i] > maxVal) maxVal = up[i];
        }
        if (maxVal < 64) maxVal = 64;
        maxVal *= 1.1;

        DrawSeries(dc, m_netGraphRect, down, count, maxVal, RGB(50, 130, 230));
        DrawSeries(dc, m_netGraphRect, up, count, maxVal, RGB(50, 170, 90));

        wchar_t info[96];
        swprintf(info, 96, L"↓ %.0f KB/s  ↑ %.0f KB/s  峰值 %.0f KB/s",
            down[count - 1], up[count - 1], maxVal / 1.1);
        DrawGraphInfo(dc, m_netGraphRect, m_fontCaption, info);
    }
}

// ============================================================
// 命令处理
// ============================================================

void PanelWindow::OnCommand(int ctrlId) {
    AppConfig& cfg = Config::Get();

    switch (ctrlId) {
    case ID_BTN_SETTINGS:
        g_settings.Show(true);
        break;

    case ID_BTN_HISTORY:
        g_historyWin.Show(true);
        break;

    case ID_CHK_AUTOSTART: {
        bool on = (SendMessageW(m_chkAutostart, BM_GETCHECK, 0, 0) == BST_CHECKED);
        cfg.autostart = on;
        Config::SetAutostart(on);
        Config::Save();
        break;
    }

    case ID_CBO_INTERVAL: {
        int sel = static_cast<int>(SendMessageW(m_cboInterval, CB_GETCURSEL, 0, 0));
        if (sel >= 0 && sel < 4) {
            cfg.refresh_interval_ms = kIntervalOptions[sel];
            Config::Save();
            OnConfigChanged();
        }
        break;
    }

    case ID_BTN_CLOSE:
        ShowWindow(m_hwnd, SW_HIDE);
        break;

    case ID_BTN_EXIT:
    case ID_MENU_SHOW:
        if (ctrlId == ID_MENU_SHOW) {
            Show(true);
        } else {
            OnExit();
        }
        break;
    }
}

void PanelWindow::OnTrayMessage(LPARAM lParam) {
    switch (LOWORD(lParam)) {
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
        // 切换面板显示/隐藏
        if (IsWindowVisible(m_hwnd)) {
            ShowWindow(m_hwnd, SW_HIDE);
        } else {
            Show(true);
        }
        break;

    case WM_RBUTTONUP: {
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, ID_MENU_SHOW, L"显示面板");
        AppendMenuW(menu, MF_STRING, ID_BTN_EXIT, L"退出");

        POINT pt{};
        GetCursorPos(&pt);
        SetForegroundWindow(m_hwnd);   // 菜单才能正确消失
        TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, m_hwnd, nullptr);
        DestroyMenu(menu);
        break;
    }
    }
}

// 矩形 a 是否完全落在矩形 b 内
static bool RectInsideRect(const RECT& a, const RECT& b) {
    return a.left >= b.left && a.top >= b.top &&
        a.right <= b.right && a.bottom <= b.bottom;
}

// ============================================================
// 窗口过程
// ============================================================

LRESULT CALLBACK PanelWindow::WndProcThunk(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    // WM_NCCREATE 期间成员 m_hwnd 尚未赋值，必须用传入的真实句柄处理
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        auto* self = static_cast<PanelWindow*>(cs->lpCreateParams);
        if (self) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    auto* self = reinterpret_cast<PanelWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) return self->WndProc(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT PanelWindow::WndProc(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        return 1;   // WM_CREATE 返回非零表示创建成功

    case WM_DATA_UPDATED:
        RefreshValues();
        if (g_taskbar.IsVisible()) g_taskbar.Refresh();
        g_historyWin.RefreshCharts();
        UpdateTrayTooltip();
        return 0;

    case WM_SHOW_PANEL:
        Show(true);
        return 0;

    case WM_ERASEBKGND: {
        // 曲线区由 WM_PAINT 整体填白：跳过擦除避免每秒刷新闪烁；
        // 其余区域走默认擦除（子控件文字刷新需要底色）
        RECT up{};
        GetUpdateRect(m_hwnd, &up, FALSE);
        if (RectInsideRect(up, m_cpuGraphRect) || RectInsideRect(up, m_netGraphRect)) {
            return 1;
        }
        return DefWindowProcW(m_hwnd, WM_ERASEBKGND, wp, lp);
    }

    case WM_TRAYICON:
        OnTrayMessage(lp);
        return 0;

    case WM_COMMAND:
        if (LOWORD(wp) == ID_CBO_INTERVAL && HIWORD(wp) == CBN_SELCHANGE) {
            OnCommand(ID_CBO_INTERVAL);
        } else {
            OnCommand(LOWORD(wp));
        }
        return 0;

    case WM_CLOSE:
        // 关闭按钮 = 隐藏到托盘；退出请用"退出"按钮或托盘右键菜单
        ShowWindow(m_hwnd, SW_HIDE);
        return 0;

    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wp);
        int id = GetDlgCtrlID(reinterpret_cast<HWND>(lp));
        switch (id) {
        case ID_VAL_CPU: SetTextColor(dc, RGB(200, 120, 0)); break;      // 橙
        case ID_VAL_MEM: SetTextColor(dc, RGB(140, 80, 180)); break;     // 紫
        case ID_VAL_DOWN: SetTextColor(dc, RGB(30, 120, 200)); break;    // 蓝
        case ID_VAL_UP: SetTextColor(dc, RGB(40, 150, 80)); break;       // 绿
        case ID_VAL_DISK_USE: SetTextColor(dc, RGB(60, 60, 60)); break;
        case ID_VAL_GPU_USE: SetTextColor(dc, RGB(0, 130, 130)); break;  // 青
        case ID_VAL_VRAM: SetTextColor(dc, RGB(0, 130, 130)); break;
        case ID_VAL_GPU_TEMP: SetTextColor(dc, RGB(190, 60, 50)); break; // 红
        case ID_VAL_CPU_TEMP: SetTextColor(dc, RGB(190, 60, 50)); break;
        case ID_VAL_GPU_POWER: SetTextColor(dc, RGB(0, 130, 130)); break;   // 青（与 GPU 一致）
        case ID_VAL_GPU_FAN: SetTextColor(dc, RGB(60, 60, 60)); break;      // 灰
        case ID_VAL_CPU_POWER: SetTextColor(dc, RGB(200, 120, 0)); break;   // 橙（与 CPU 一致）
        case ID_VAL_CPU_FAN: SetTextColor(dc, RGB(60, 60, 60)); break;      // 灰
        case ID_VAL_UPTIME: SetTextColor(dc, RGB(90, 90, 90)); break;
        case ID_VAL_DISK_READ_TOTAL: SetTextColor(dc, RGB(60, 60, 60)); break;
        case ID_VAL_DISK_WRITE_TOTAL: SetTextColor(dc, RGB(60, 60, 60)); break;
        case ID_VAL_CPU_ENERGY: SetTextColor(dc, RGB(200, 120, 0)); break;   // 橙（与 CPU 功率一致）
        case ID_VAL_GPU_ENERGY: SetTextColor(dc, RGB(0, 130, 130)); break;   // 青（与 GPU 功率一致）
        default: SetTextColor(dc, RGB(0, 0, 0)); break;
        }
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
    }

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(m_hwnd, &ps);
        DrawGraphs(dc);
        EndPaint(m_hwnd, &ps);
        return 0;
    }
    }

    return DefWindowProcW(m_hwnd, msg, wp, lp);
}
