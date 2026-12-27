#include "history_window.h"
#include "common.h"
#include "stats_store.h"
#include <cwchar>
#include <algorithm>

HistoryWindow g_historyWin;

// ---- 控件 ID ----
static constexpr int ID_CBO_DATE = 400;
static constexpr int ID_CLOSE = 401;

// ---- 布局常量（96 DPI 基准像素，实际使用时按 m_scalePct 缩放）----
static constexpr int CLIENT_W = 720;
static constexpr int CLIENT_H = 390;
static constexpr int X = 16;
static constexpr int GRAPH_W = 688;
static constexpr int GRAPH_H = 110;
static constexpr int DISK_CAP_Y = 44;
static constexpr int DISK_GRAPH_Y = 62;
static constexpr int ENERGY_CAP_Y = 180;
static constexpr int ENERGY_GRAPH_Y = 198;
static constexpr int LIFE_Y = 318;
static constexpr int BTN_Y = 346;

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
    RefreshFromData();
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
        RefreshFromData();
        SetForegroundWindow(m_hwnd);
        SetActiveWindow(m_hwnd);
    }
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
    HWND dateLbl = CreateWindowW(L"STATIC", L"日期:",
        WS_CHILD | WS_VISIBLE, S(X), S(16), S(44), S(20),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(dateLbl, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    m_cboDate = CreateWindowW(L"COMBOBOX", L"",
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
        S(64), S(12), S(110), S(200),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CBO_DATE)),
        m_inst, nullptr);
    SendMessageW(m_cboDate, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    m_lblDay = CreateWindowW(L"STATIC", L"",
        WS_CHILD | WS_VISIBLE, S(186), S(16), S(520), S(20),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(m_lblDay, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    HWND diskCap = CreateWindowW(L"STATIC", L"磁盘每小时读写（MB/h）　蓝=读　红=写",
        WS_CHILD | WS_VISIBLE, S(X), S(DISK_CAP_Y), S(GRAPH_W), S(16),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(diskCap, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontSmall), TRUE);

    m_diskRect = { S(X), S(DISK_GRAPH_Y), S(X + GRAPH_W), S(DISK_GRAPH_Y + GRAPH_H) };

    HWND energyCap = CreateWindowW(L"STATIC", L"CPU/GPU 每小时能量（Wh/h）　橙=CPU　青=GPU",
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
// 数据刷新与绘制
// ============================================================

void HistoryWindow::RefreshFromData() {
    const std::vector<DayRecord>& days = g_stats.Days();
    m_daySel.clear();
    for (int i = static_cast<int>(days.size()) - 1; i >= 0; --i) {
        m_daySel.push_back(i);   // 最新在前
    }
    SendMessageW(m_cboDate, CB_RESETCONTENT, 0, 0);
    for (int idx : m_daySel) {
        SendMessageW(m_cboDate, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(days[idx].date.c_str()));
    }
    if (!m_daySel.empty()) SendMessageW(m_cboDate, CB_SETCURSEL, 0, 0);
    InvalidateRect(m_hwnd, nullptr, TRUE);
}

void HistoryWindow::RefreshCharts() {
    if (!IsVisible()) return;
    // 天记录数变化（如跨午夜新建当天记录）时重建日期列表
    if (g_stats.Days().size() != m_daySel.size()) {
        RefreshFromData();
        return;
    }
    InvalidateRect(m_hwnd, nullptr, TRUE);
}

void HistoryWindow::OnDayChanged() {
    InvalidateRect(m_hwnd, nullptr, TRUE);
}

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

// 24 个小时点折线：小时 h 映射到 x = left + w * h / 24
static void DrawHourPoints(HDC dc, const RECT& rc, const double* vals,
    double maxVal, COLORREF color) {
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;

    HPEN pen = CreatePen(PS_SOLID, 2, color);
    HPEN oldPen = static_cast<HPEN>(SelectObject(dc, pen));

    for (int i = 0; i < 24; ++i) {
        int x = rc.left + w * i / 24;
        double v = vals[i];
        if (v < 0) v = 0;
        int y = rc.bottom - 3 - static_cast<int>(v / maxVal * (h - 6));
        if (i == 0) MoveToEx(dc, x, y, nullptr);
        else LineTo(dc, x, y);
    }

    SelectObject(dc, oldPen);
    DeleteObject(pen);
}

// 底部小时刻度：0/4/8/12/16/20/24
static void DrawHourTicks(HDC dc, const RECT& rc, HFONT font) {
    HFONT oldFont = static_cast<HFONT>(SelectObject(dc, font));
    SetTextColor(dc, RGB(130, 130, 130));
    SetBkMode(dc, TRANSPARENT);
    int w = rc.right - rc.left;
    for (int t = 0; t <= 24; t += 4) {
        int x = rc.left + w * t / 24;
        wchar_t label[8];
        swprintf(label, 8, L"%d", t);
        SIZE ext{};
        GetTextExtentPoint32W(dc, label, static_cast<int>(wcslen(label)), &ext);
        int tx = x - ext.cx / 2;
        if (tx < rc.left) tx = rc.left;
        if (tx + ext.cx > rc.right) tx = rc.right - ext.cx;
        TextOutW(dc, tx, rc.bottom - ext.cy - 2, label, static_cast<int>(wcslen(label)));
    }
    SelectObject(dc, oldFont);
}

void HistoryWindow::DrawCharts(HDC dc) {
    const std::vector<DayRecord>& days = g_stats.Days();
    if (days.empty()) {
        SetWindowTextW(m_lblDay, L"暂无历史数据");
        SetWindowTextW(m_lblLife, L"");
        return;
    }

    int sel = static_cast<int>(SendMessageW(m_cboDate, CB_GETCURSEL, 0, 0));
    if (sel < 0 || sel >= static_cast<int>(m_daySel.size())) {
        sel = static_cast<int>(m_daySel.size()) - 1;
    }
    if (m_daySel.empty()) {
        SetWindowTextW(m_lblDay, L"暂无历史数据");
        SetWindowTextW(m_lblLife, L"");
        return;
    }
    const DayRecord& rec = days[m_daySel[sel]];

    // 当天合计
    wchar_t buf[256];
    swprintf(buf, 256, L"%s　　读 %s　　写 %s　　CPU %.1f Wh　　GPU %.1f Wh　　活跃 %s",
        rec.date.c_str(),
        FormatSizeMb(rec.disk_read / (1024ull * 1024ull)).c_str(),
        FormatSizeMb(rec.disk_write / (1024ull * 1024ull)).c_str(),
        rec.cpu_wh, rec.gpu_wh,
        FormatUptime(rec.uptime).c_str());
    SetWindowTextW(m_lblDay, buf);

    // 折线数据（换算为显示单位）
    double rd[24] = {}, wr[24] = {}, ce[24] = {}, ge[24] = {};
    double maxR = 0, maxW = 0, maxC = 0, maxG = 0;
    for (int h = 0; h < 24; ++h) {
        rd[h] = rec.hour_read[h] / 1048576.0;
        wr[h] = rec.hour_write[h] / 1048576.0;
        ce[h] = rec.hour_cpu[h];
        ge[h] = rec.hour_gpu[h];
        maxR = std::max(maxR, rd[h]);
        maxW = std::max(maxW, wr[h]);
        maxC = std::max(maxC, ce[h]);
        maxG = std::max(maxG, ge[h]);
    }
    double maxDisk = std::max(maxR, maxW);
    if (maxDisk < 1) maxDisk = 1;
    maxDisk *= 1.1;
    double maxEnergy = std::max(maxC, maxG);
    if (maxEnergy < 0.1) maxEnergy = 0.1;
    maxEnergy *= 1.1;

    PrepareGraphArea(dc, m_diskRect);
    DrawHourPoints(dc, m_diskRect, rd, maxDisk, RGB(50, 130, 230));
    DrawHourPoints(dc, m_diskRect, wr, maxDisk, RGB(220, 80, 60));
    DrawHourTicks(dc, m_diskRect, m_fontSmall);

    PrepareGraphArea(dc, m_energyRect);
    DrawHourPoints(dc, m_energyRect, ce, maxEnergy, RGB(200, 120, 0));
    DrawHourPoints(dc, m_energyRect, ge, maxEnergy, RGB(0, 130, 130));
    DrawHourTicks(dc, m_energyRect, m_fontSmall);

    // 安装以来终身累计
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
        if (LOWORD(wp) == ID_CBO_DATE && HIWORD(wp) == CBN_SELCHANGE) {
            OnDayChanged();
        } else if (LOWORD(wp) == ID_CLOSE) {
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
