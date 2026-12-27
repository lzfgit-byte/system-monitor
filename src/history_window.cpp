#include "history_window.h"
#include "common.h"
#include "stats_store.h"
#include <cwchar>
#include <algorithm>

HistoryWindow g_historyWin;

// ---- 控件 ID ----
static constexpr int ID_CLOSE = 401;

// ---- 布局常量（96 DPI 基准像素，实际使用时按 m_scalePct 缩放）----
static constexpr int CLIENT_W = 720;
static constexpr int CLIENT_H = 360;
static constexpr int X = 16;
static constexpr int GRAPH_W = 688;
static constexpr int GRAPH_H = 110;
static constexpr int DISK_CAP_Y = 14;
static constexpr int DISK_GRAPH_Y = 32;
static constexpr int ENERGY_CAP_Y = 150;
static constexpr int ENERGY_GRAPH_Y = 168;
static constexpr int LIFE_Y = 288;
static constexpr int BTN_Y = 316;

#define S(v) MulDiv((v), m_scalePct, 100)

// ============================================================
// 创建 / 销毁
// ============================================================

bool HistoryWindow::Create(HINSTANCE hInst) {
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
        wc.lpszClassName = L"MonitorHistoryWindow";
        RegisterClassW(&wc);
        classRegistered = true;
    }

    RECT rc{ 0, 0, S(CLIENT_W), S(CLIENT_H) };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    AdjustWindowRectEx(&rc, style, FALSE, 0);

    m_hwnd = CreateWindowExW(
        0, L"MonitorHistoryWindow", L"历史统计",
        style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hInst, this);

    if (!m_hwnd) return false;

    // Win11 下带标题栏窗口有时创建时不分配非客户区，强制重算框架
    SetWindowPos(m_hwnd, nullptr, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);

    CreateFonts();
    CreateControls();
    return true;
}

void HistoryWindow::Destroy() {
    if (m_font) { DeleteObject(m_font); m_font = nullptr; }
    if (m_fontSmall) { DeleteObject(m_fontSmall); m_fontSmall = nullptr; }
    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
}

void HistoryWindow::Show(bool show) {
    if (!m_hwnd) return;
    ShowWindow(m_hwnd, show ? SW_SHOWNORMAL : SW_HIDE);
    if (show) {
        InvalidateRect(m_hwnd, nullptr, TRUE);
        SetForegroundWindow(m_hwnd);
        SetActiveWindow(m_hwnd);
    }
}

void HistoryWindow::RefreshCharts() {
    if (IsVisible()) InvalidateRect(m_hwnd, nullptr, TRUE);
}

// ============================================================
// 字体与控件
// ============================================================

void HistoryWindow::CreateFonts() {
    int dpi = MulDiv(96, m_scalePct, 100);

    m_font = CreateFontW(
        -MulDiv(9, dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

    m_fontSmall = CreateFontW(
        -MulDiv(8, dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}

void HistoryWindow::CreateControls() {
    HWND diskCap = CreateWindowW(L"STATIC", L"磁盘每日读写（MB/天）　蓝=读　红=写",
        WS_CHILD | WS_VISIBLE, S(X), S(DISK_CAP_Y), S(GRAPH_W), S(16),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(diskCap, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontSmall), TRUE);

    m_diskRect = { S(X), S(DISK_GRAPH_Y), S(X + GRAPH_W), S(DISK_GRAPH_Y + GRAPH_H) };

    HWND energyCap = CreateWindowW(L"STATIC", L"CPU/GPU 每日能量（Wh/天）　橙=CPU　青=GPU",
        WS_CHILD | WS_VISIBLE, S(X), S(ENERGY_CAP_Y), S(GRAPH_W), S(16),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(energyCap, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontSmall), TRUE);

    m_energyRect = { S(X), S(ENERGY_GRAPH_Y), S(X + GRAPH_W), S(ENERGY_GRAPH_Y + GRAPH_H) };

    m_lblLife = CreateWindowW(L"STATIC", L"",
        WS_CHILD | WS_VISIBLE, S(X), S(LIFE_Y), S(GRAPH_W), S(20),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(m_lblLife, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    HWND close = CreateWindowW(L"BUTTON", L"关闭",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        S(620), S(BTN_Y), S(84), S(28),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CLOSE)),
        m_inst, nullptr);
    SendMessageW(close, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);
}

// ============================================================
// 绘制
// ============================================================

// 白底 + 点线网格 + 边框（与面板曲线同风格）
static void PrepareGraphArea(HDC dc, const RECT& rc) {
    HBRUSH white = static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
    FillRect(dc, &rc, white);

    HPEN gridPen = CreatePen(PS_DOT, 1, RGB(215, 215, 215));
    HPEN oldPen = static_cast<HPEN>(SelectObject(dc, gridPen));
    int h = rc.bottom - rc.top;
    for (int i = 1; i <= 3; ++i) {
        int y = rc.top + h * i / 4;
        MoveToEx(dc, rc.left, y, nullptr);
        LineTo(dc, rc.right, y);
    }
    SelectObject(dc, oldPen);
    DeleteObject(gridPen);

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

// 每日折线：第 i 天映射到 x = left + w * i / (n-1)
static void DrawDayPoints(HDC dc, const RECT& rc, const double* vals,
    int n, double maxVal, COLORREF color) {
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;

    HPEN pen = CreatePen(PS_SOLID, 2, color);
    HPEN oldPen = static_cast<HPEN>(SelectObject(dc, pen));

    for (int i = 0; i < n; ++i) {
        int x = (n > 1) ? rc.left + w * i / (n - 1) : rc.left + w / 2;
        double v = vals[i];
        if (v < 0) v = 0;
        int y = rc.bottom - 3 - static_cast<int>(v / maxVal * (h - 6));
        if (i == 0) MoveToEx(dc, x, y, nullptr);
        else LineTo(dc, x, y);
        // 数据点标记：天粒度数据稀疏，圆点保证单天/断档也可见
        HBRUSH dot = CreateSolidBrush(color);
        HBRUSH oldDot = static_cast<HBRUSH>(SelectObject(dc, dot));
        RECT dr{ x - 2, y - 2, x + 2, y + 2 };
        FillRect(dc, &dr, dot);
        SelectObject(dc, oldDot);
        DeleteObject(dot);
    }

    SelectObject(dc, oldPen);
    DeleteObject(pen);
}

// 底部日期刻度：首/四分位/中/四分之三/尾，显示 MM-DD
static void DrawDayTicks(HDC dc, const RECT& rc, const std::vector<DayRecord>& days,
    int n, HFONT font) {
    HFONT oldFont = static_cast<HFONT>(SelectObject(dc, font));
    SetTextColor(dc, RGB(130, 130, 130));
    SetBkMode(dc, TRANSPARENT);
    int w = rc.right - rc.left;

    int ticks[5] = { 0, n / 4, n / 2, (n * 3) / 4, n - 1 };
    for (int t = 0; t < 5; ++t) {
        int idx = ticks[t];
        if (idx < 0 || idx >= n) continue;
        int x = (n > 1) ? rc.left + w * idx / (n - 1) : rc.left + w / 2;
        // 日期形如 2026-12-27，取 MM-DD
        std::wstring label = (days[idx].date.size() >= 10)
            ? days[idx].date.substr(5, 5) : days[idx].date;
        SIZE ext{};
        GetTextExtentPoint32W(dc, label.c_str(), static_cast<int>(label.size()), &ext);
        int tx = x - ext.cx / 2;
        if (tx < rc.left) tx = rc.left;
        if (tx + ext.cx > rc.right) tx = rc.right - ext.cx;
        TextOutW(dc, tx, rc.bottom - ext.cy - 2, label.c_str(), static_cast<int>(label.size()));
    }
    SelectObject(dc, oldFont);
}

void HistoryWindow::DrawCharts(HDC dc) {
    const std::vector<DayRecord>& days = g_stats.Days();
    if (days.empty()) {
        SetWindowTextW(m_lblLife, L"暂无历史数据");
        return;
    }
    int n = static_cast<int>(days.size());
    if (n > 30) n = 30;

    // 每日数据（换算为显示单位）
    double rd[30] = {}, wr[30] = {}, ce[30] = {}, ge[30] = {};
    double maxR = 0, maxW = 0, maxC = 0, maxG = 0;
    for (int i = 0; i < n; ++i) {
        rd[i] = days[i].disk_read / 1048576.0;
        wr[i] = days[i].disk_write / 1048576.0;
        ce[i] = days[i].cpu_wh;
        ge[i] = days[i].gpu_wh;
        maxR = std::max(maxR, rd[i]);
        maxW = std::max(maxW, wr[i]);
        maxC = std::max(maxC, ce[i]);
        maxG = std::max(maxG, ge[i]);
    }
    double maxDisk = std::max(maxR, maxW);
    if (maxDisk < 1) maxDisk = 1;
    maxDisk *= 1.1;
    double maxEnergy = std::max(maxC, maxG);
    if (maxEnergy < 0.1) maxEnergy = 0.1;
    maxEnergy *= 1.1;

    PrepareGraphArea(dc, m_diskRect);
    DrawDayPoints(dc, m_diskRect, rd, n, maxDisk, RGB(50, 130, 230));
    DrawDayPoints(dc, m_diskRect, wr, n, maxDisk, RGB(220, 80, 60));
    DrawDayTicks(dc, m_diskRect, days, n, m_fontSmall);

    PrepareGraphArea(dc, m_energyRect);
    DrawDayPoints(dc, m_energyRect, ce, n, maxEnergy, RGB(200, 120, 0));
    DrawDayPoints(dc, m_energyRect, ge, n, maxEnergy, RGB(0, 130, 130));
    DrawDayTicks(dc, m_energyRect, days, n, m_fontSmall);

    // 安装以来终身累计
    wchar_t buf[256];
    swprintf(buf, 256,
        L"安装以来　　读 %s　　写 %s　　CPU %.2f Wh　　GPU %.2f Wh　　累计运行 %s",
        FormatSizeMb(g_stats.LifetimeRead() / (1024ull * 1024ull)).c_str(),
        FormatSizeMb(g_stats.LifetimeWrite() / (1024ull * 1024ull)).c_str(),
        g_stats.LifetimeCpuWh(), g_stats.LifetimeGpuWh(),
        FormatUptime(g_stats.LifetimeUptime()).c_str());
    SetWindowTextW(m_lblLife, buf);
}

// ============================================================
// 窗口过程
// ============================================================

LRESULT CALLBACK HistoryWindow::WndProcThunk(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    auto* self = reinterpret_cast<HistoryWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) return self->WndProc(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT HistoryWindow::WndProc(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        return 1;

    case WM_COMMAND:
        if (LOWORD(wp) == ID_CLOSE) {
            ShowWindow(m_hwnd, SW_HIDE);
        }
        return 0;

    case WM_CLOSE:
        ShowWindow(m_hwnd, SW_HIDE);
        return 0;

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(m_hwnd, &ps);
        DrawCharts(dc);
        EndPaint(m_hwnd, &ps);
        return 0;
    }
    }

    return DefWindowProcW(m_hwnd, msg, wp, lp);
}
