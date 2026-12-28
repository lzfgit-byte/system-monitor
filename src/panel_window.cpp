#include "panel_window.h"
#include "common.h"
#include "config.h"
#include "collector.h"
#include "taskbar_window.h"
#include "overlay_window.h"
#include "settings_window.h"
#include "history_window.h"
#include "stats_store.h"
#include "app_version.h"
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
static constexpr int ID_VAL_TODAY_TOKIN = 127;     // 今日累计输入 token
static constexpr int ID_VAL_TODAY_TOKOUT = 128;    // 今日累计输出 token
static constexpr int ID_VAL_TOTAL_ENERGY = 129;    // 总能量消耗（CPU+GPU，安装以来）

// 任务栏显示项的勾选/排序/标题设置已移到独立设置窗口（settings_window）
static constexpr int ID_CHK_AUTOSTART = 124;
static constexpr int ID_CBO_INTERVAL = 130;
static constexpr int ID_BTN_CLOSE = 140;
static constexpr int ID_BTN_EXIT = 141;
static constexpr int ID_BTN_SETTINGS = 142;
static constexpr int ID_BTN_HISTORY = 143;
static constexpr int ID_MENU_SHOW = 150;
static constexpr int ID_MENU_MODE_BASE = 160;   // 托盘"配置模式"子菜单项起始 ID

// 托盘菜单构建时的模式列表快照（菜单项 ID → 此列表下标）
static std::vector<std::wstring> g_trayModes;

// ---- 布局常量（96 DPI 基准像素，实际使用时按 m_scalePct 缩放）----
static constexpr int ROW_H = 24;        // 数据行高
static constexpr int HEADER_H = 24;     // 分组标题行高
static constexpr int GROUP_GAP = 6;     // 组与组之间的间距
static constexpr int FIRST_ROW_Y = 14;
static constexpr int COLS = 3;          // 一行三列

// ---- 数据项定义（按 CPU/GPU/磁盘/LLM/其他 分组）----
struct ItemDef {
    const wchar_t* label;      // 行标签
    int valueId;               // 数值控件 ID
    const wchar_t* measure;    // 宽度测量用最坏值文本（保证数值变化不裁切）
};
struct GroupDef {
    const wchar_t* header;     // 分组标题
    COLORREF color;            // 标题颜色（与该组数值主色一致）
    const ItemDef* items;
    int count;
};

static const ItemDef kCpuItems[] = {
    { L"CPU 使用率", ID_VAL_CPU, L"100 %" },
    { L"CPU 功率", ID_VAL_CPU_POWER, L"9999.9 W" },
    { L"CPU 风扇", ID_VAL_CPU_FAN, L"99999 RPM" },
    { L"CPU 温度", ID_VAL_CPU_TEMP, L"999 ℃" },
    { L"CPU 能量消耗", ID_VAL_CPU_ENERGY, L"9999.99 Wh" },
};
static const ItemDef kGpuItems[] = {
    { L"GPU 使用率", ID_VAL_GPU_USE, L"100 %" },
    { L"GPU 功率", ID_VAL_GPU_POWER, L"9999.9 W" },
    { L"GPU 风扇", ID_VAL_GPU_FAN, L"99999 RPM" },
    { L"GPU 显存", ID_VAL_VRAM, L"100 %   (128.0 GB / 128.0 GB)" },
    { L"GPU 温度", ID_VAL_GPU_TEMP, L"999 ℃" },
    { L"GPU 能量消耗", ID_VAL_GPU_ENERGY, L"9999.99 Wh" },
};
static const ItemDef kDiskItems[] = {
    { L"磁盘占用", ID_VAL_DISK_USE, L"100 %   (读 999.9 MB/s / 写 999.9 MB/s)" },
    { L"磁盘读总量", ID_VAL_DISK_READ_TOTAL, L"999999 GB" },
    { L"磁盘写总量", ID_VAL_DISK_WRITE_TOTAL, L"9999 GB" },
};
static const ItemDef kLlmItems[] = {
    { L"生成速度", ID_VAL_TOKS, L"99999.9 tok/s" },
    { L"预填充速度", ID_VAL_PREFILL, L"99999.9 tok/s" },
    { L"生成状态", ID_VAL_STATE, L"状态未知" },
    { L"累计输入 Token", ID_VAL_TOKIN, L"9999.99 亿" },
    { L"累计输出 Token", ID_VAL_TOKOUT, L"9999.99 亿" },
    { L"今日累计输入 Token", ID_VAL_TODAY_TOKIN, L"9999.99 亿" },
    { L"今日累计输出 Token", ID_VAL_TODAY_TOKOUT, L"9999.99 亿" },
};
static const ItemDef kOtherItems[] = {
    { L"内存", ID_VAL_MEM, L"100 %   (128.0 GB / 128.0 GB)" },
    { L"下载", ID_VAL_DOWN, L"9999.99 MB/s" },
    { L"上传", ID_VAL_UP, L"9999.99 MB/s" },
    { L"累计运行时长", ID_VAL_UPTIME, L"99999 天 23 小时" },
    { L"总能量消耗", ID_VAL_TOTAL_ENERGY, L"9999.99 kWh" },
};

static const GroupDef kGroups[] = {
    { L"CPU 相关", RGB(200, 120, 0), kCpuItems, 5 },
    { L"GPU 相关", RGB(0, 130, 130), kGpuItems, 6 },
    { L"磁盘相关", RGB(60, 60, 60), kDiskItems, 3 },
    { L"LLM 相关", RGB(140, 80, 180), kLlmItems, 7 },
    { L"其他", RGB(90, 90, 90), kOtherItems, 5 },
};
static constexpr int GROUP_COUNT = 5;
static constexpr int ID_HEADER_BASE = 170;   // 分组标题控件 ID 起点
static constexpr int ID_VER_LABEL = 199;     // 版本号小字标签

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

    RECT rc{ 0, 0, m_clientW, m_clientH };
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
}

// ============================================================
// 控件创建
// ============================================================

void PanelWindow::CreateControls() {
    const int leftPad = S(16);

    // 数据网格：按 CPU/GPU/磁盘/LLM/其他 分组，每组一个标题行，
    // 组内项目按行优先三列排布
    int y = S(FIRST_ROW_Y);
    for (int g = 0; g < GROUP_COUNT; ++g) {
        const GroupDef& grp = kGroups[g];

        HWND hdr = CreateWindowW(L"STATIC", grp.header,
            WS_CHILD | WS_VISIBLE, leftPad, y, m_clientW - leftPad * 2, S(HEADER_H),
            m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_HEADER_BASE + g)),
            m_inst, nullptr);
        SendMessageW(hdr, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontValue), TRUE);
        y += S(HEADER_H);

        int rows = (grp.count + COLS - 1) / COLS;
        for (int i = 0; i < grp.count; ++i) {
            int r = i / COLS;
            int c = i % COLS;
            int yy = y + r * S(ROW_H);
            int x = m_colX[c];
            const ItemDef& it = grp.items[i];

            HWND lbl = CreateWindowW(L"STATIC", it.label,
                WS_CHILD | WS_VISIBLE, x, yy, m_labelW, S(ROW_H),
                m_hwnd, nullptr, m_inst, nullptr);
            SendMessageW(lbl, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontLabel), TRUE);

            HWND val = CreateWindowW(L"STATIC", L"--",
                WS_CHILD | WS_VISIBLE, x + m_labelW + S(8), yy, m_valW[c], S(ROW_H),
                m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(it.valueId)),
                m_inst, nullptr);
            SendMessageW(val, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontValue), TRUE);
        }
        y += rows * S(ROW_H) + S(GROUP_GAP);
    }

    // 分隔线
    int sepY = y + S(2);
    HWND sep = CreateWindowW(L"STATIC", L"",
        WS_CHILD | WS_VISIBLE | SS_ETCHEDHORZ,
        leftPad, sepY, m_clientW - leftPad * 2, 2, m_hwnd, nullptr, m_inst, nullptr);
    (void)sep;

    // 设置区
    int setY = sepY + S(10);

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

    // 版本号小字（灰色），放在按钮行内、历史统计右侧，便于确认当前安装版本
    HWND ver = CreateWindowW(L"STATIC", L"版本 " APP_VERSION_W,
        WS_CHILD | WS_VISIBLE, leftPad + S(236), btnY + S(6), S(200), S(16),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_VER_LABEL)),
        m_inst, nullptr);
    SendMessageW(ver, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontLabel), TRUE);
}

// 实测三列网格宽度：标签列取最宽标签，数值列取最坏值文本宽度，
// 保证数值随时间变化时不会被裁切；客户区高度按分组行数累加
void PanelWindow::MeasureLayout() {
    HDC dc = GetDC(nullptr);
    HFONT oldL = static_cast<HFONT>(SelectObject(dc, m_fontLabel));
    HFONT oldV = static_cast<HFONT>(SelectObject(dc, m_fontValue));
    SIZE ext{};

    int labelW = 0;
    int valW[COLS] = {};
    for (int g = 0; g < GROUP_COUNT; ++g) {
        const GroupDef& grp = kGroups[g];
        for (int i = 0; i < grp.count; ++i) {
            GetTextExtentPoint32W(dc, grp.items[i].label,
                static_cast<int>(wcslen(grp.items[i].label)), &ext);
            labelW = std::max(labelW, static_cast<int>(ext.cx));
            int c = i % COLS;
            GetTextExtentPoint32W(dc, grp.items[i].measure,
                static_cast<int>(wcslen(grp.items[i].measure)), &ext);
            valW[c] = std::max(valW[c], static_cast<int>(ext.cx));
        }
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

    // 客户区高度：分组标题行 + 数据行 + 组间距 + 设置区
    int h = FIRST_ROW_Y;
    for (int g = 0; g < GROUP_COUNT; ++g) {
        int rows = (kGroups[g].count + COLS - 1) / COLS;
        h += HEADER_H + rows * ROW_H + GROUP_GAP;
    }
    h += 2 + 10 + 22 + 12 + 28 + 16;   // 分隔线+间距+自启行+间距+按钮行+底边距
    m_clientH = h;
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

    // 今日累计 token（按天聚合；当天无记录显示 0）
    const DayRecord* today = g_stats.TodayRecord();
    if (today) {
        SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_TODAY_TOKIN), FormatTokens(today->tok_in).c_str());
        SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_TODAY_TOKOUT), FormatTokens(today->tok_out).c_str());
    } else {
        SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_TODAY_TOKIN), L"0");
        SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_TODAY_TOKOUT), L"0");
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

    // 总能量消耗 = CPU + GPU 能量累计（安装以来）；过大换算 kWh
    double totalWh = d.cpu_energy_wh + d.gpu_energy_wh;
    if (totalWh >= 10000) {
        swprintf(buf, 160, L"%.2f kWh", totalWh / 1000.0);
    } else {
        swprintf(buf, 160, L"%.2f Wh", totalWh);
    }
    SetWindowTextW(GetDlgItem(m_hwnd, ID_VAL_TOTAL_ENERGY), buf);
}

// ============================================================
// 命令处理
// ============================================================

void PanelWindow::OnCommand(int ctrlId) {
    AppConfig& cfg = Config::Get();

    // 托盘"配置模式"子菜单项：切换为对应模式
    if (ctrlId >= ID_MENU_MODE_BASE &&
        ctrlId < ID_MENU_MODE_BASE + static_cast<int>(g_trayModes.size())) {
        const std::wstring& name = g_trayModes[ctrlId - ID_MENU_MODE_BASE];
        if (Config::SwitchMode(name)) OnModeSwitched();
        return;
    }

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

// 托盘右键菜单：显示面板 / 配置模式子菜单 / 退出。
// 任务栏读数窗口右键（WM_SHOW_TRAYMENU）复用同一菜单。
static void ShowTrayContextMenu(HWND anchor) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, ID_MENU_SHOW, L"显示面板");

    // 配置模式子菜单：快速切换（当前模式打勾）；无模式时不显示
    g_trayModes = Config::ListModes();
    if (!g_trayModes.empty()) {
        HMENU sub = CreatePopupMenu();
        for (size_t i = 0; i < g_trayModes.size(); ++i) {
            UINT flags = MF_STRING;
            if (g_trayModes[i] == Config::Get().activeMode) flags |= MF_CHECKED;
            AppendMenuW(sub, flags, ID_MENU_MODE_BASE + static_cast<int>(i),
                g_trayModes[i].c_str());
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub), L"配置模式");
    }

    AppendMenuW(menu, MF_STRING, ID_BTN_EXIT, L"退出");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(anchor);   // 菜单才能正确消失
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, anchor, nullptr);
    DestroyMenu(menu);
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
        ShowTrayContextMenu(m_hwnd);
        break;
    }
    }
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
        if (g_overlay.IsVisible()) g_overlay.Refresh();
        g_historyWin.RefreshCharts();
        UpdateTrayTooltip();
        return 0;

    case WM_SHOW_PANEL:
        Show(true);
        return 0;

    case WM_SHOW_TRAYMENU:
        ShowTrayContextMenu(m_hwnd);
        return 0;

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
        // 分组标题：用该组主色
        if (id >= ID_HEADER_BASE && id < ID_HEADER_BASE + GROUP_COUNT) {
            SetTextColor(dc, kGroups[id - ID_HEADER_BASE].color);
            return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
        }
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
        case ID_VER_LABEL: SetTextColor(dc, RGB(120, 120, 120)); break;      // 版本小字灰
        default: SetTextColor(dc, RGB(0, 0, 0)); break;
        }
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
    }
    }

    return DefWindowProcW(m_hwnd, msg, wp, lp);
}
