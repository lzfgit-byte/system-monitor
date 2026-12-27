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
static constexpr int CLIENT_H = 480;
static constexpr int X = 16;
static constexpr int GRAPH_W = 688;
static constexpr int GRAPH_H = 110;
static constexpr int DISK_CAP_Y = 14;
static constexpr int DISK_GRAPH_Y = 32;
static constexpr int ENERGY_CAP_Y = 150;
static constexpr int ENERGY_GRAPH_Y = 168;
static constexpr int TOKEN_CAP_Y = 286;
static constexpr int TOKEN_GRAPH_Y = 304;
static constexpr int LIFE_Y = 424;
static constexpr int BTN_Y = 452;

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
    HWND diskCap = CreateWindowW(L"STATIC", L"磁盘每日读写（GB/天）　蓝=读　红=写",
        WS_CHILD | WS_VISIBLE, S(X), S(DISK_CAP_Y), S(GRAPH_W), S(16),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(diskCap, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontSmall), TRUE);

    m_diskRect = { S(X), S(DISK_GRAPH_Y), S(X + GRAPH_W), S(DISK_GRAPH_Y + GRAPH_H) };

    HWND energyCap = CreateWindowW(L"STATIC", L"CPU/GPU 每日能量（Wh/天）　橙=CPU　青=GPU",
        WS_CHILD | WS_VISIBLE, S(X), S(ENERGY_CAP_Y), S(GRAPH_W), S(16),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(energyCap, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontSmall), TRUE);

    m_energyRect = { S(X), S(ENERGY_GRAPH_Y), S(X + GRAPH_W), S(ENERGY_GRAPH_Y + GRAPH_H) };

    HWND tokenCap = CreateWindowW(L"STATIC", L"LLM 每日 token（输入/输出）　紫=输入　绿=输出",
        WS_CHILD | WS_VISIBLE, S(X), S(TOKEN_CAP_Y), S(GRAPH_W), S(16),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(tokenCap, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontSmall), TRUE);

    m_tokenRect = { S(X), S(TOKEN_GRAPH_Y), S(X + GRAPH_W), S(TOKEN_GRAPH_Y + GRAPH_H) };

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

// 柱顶标注的紧凑格式：≥1 万用"万"，≥100 取整，≥1 一位小数，
// <1 两位小数（GB 单位下小值不失真），0 显示 0
static std::wstring BarLabel(double v) {
    if (v < 0) v = 0;
    wchar_t buf[32];
    if (v >= 10000) swprintf(buf, 32, L"%.1f万", v / 10000.0);
    else if (v >= 100) swprintf(buf, 32, L"%.0f", v);
    else if (v >= 1) swprintf(buf, 32, L"%.1f", v);
    else if (v > 0) swprintf(buf, 32, L"%.2f", v);
    else swprintf(buf, 32, L"0");
    return buf;
}

// 分组柱状图：每天两根柱并排，柱顶标注实际数值。
// 天数多时标注可能互相重叠，自动上移错开避让。
static void DrawDayBars(HDC dc, const RECT& rc, const double* valsA, const double* valsB,
    int n, double maxVal, COLORREF colorA, COLORREF colorB, HFONT font, int scalePct) {
    const int w = rc.right - rc.left;
    const int baseline = rc.bottom - MulDiv(16, scalePct, 100);  // 底部日期刻度带
    const int plotTop = rc.top + MulDiv(14, scalePct, 100);      // 顶部数值标注带
    int plotH = baseline - plotTop;
    if (plotH < 10) plotH = 10;

    const int slotW = std::max(1, w / n);
    const int gap = std::max(2, std::min(MulDiv(8, scalePct, 100), slotW / 4));
    const int barW = std::max(2, std::min(MulDiv(14, scalePct, 100), (slotW - gap) / 2));
    const int groupW = 2 * barW + gap;

    HFONT oldFont = static_cast<HFONT>(SelectObject(dc, font));
    SetBkMode(dc, TRANSPARENT);
    SIZE ext{};
    GetTextExtentPoint32W(dc, L"0.0", 3, &ext);
    const int textH = ext.cy;

    struct Label { int x = 0, y = 0, cx = 0; COLORREF color = 0; std::wstring text; };
    std::vector<Label> labels;
    labels.reserve(static_cast<size_t>(2) * n);

    HBRUSH brushA = CreateSolidBrush(colorA);
    HBRUSH brushB = CreateSolidBrush(colorB);

    for (int i = 0; i < n; ++i) {
        const int slotLeft = rc.left + slotW * i;
        const int groupX = slotLeft + (slotW - groupW) / 2;
        for (int s = 0; s < 2; ++s) {
            const double v = (s == 0) ? valsA[i] : valsB[i];
            const double vv = (v < 0) ? 0 : v;
            const int barX = groupX + s * (barW + gap);
            int barTop = baseline - static_cast<int>(vv / maxVal * plotH);
            if (vv > 0 && barTop >= baseline) barTop = baseline - 1;  // 极小值保底 1 px
            if (vv > 0) {
                RECT r{ barX, barTop, barX + barW, baseline };
                HBRUSH b = (s == 0) ? brushA : brushB;
                HBRUSH ob = static_cast<HBRUSH>(SelectObject(dc, b));
                FillRect(dc, &r, b);
                SelectObject(dc, ob);
            }

            // 标注：柱顶上方居中，水平钳制在绘图区内
            Label lb;
            lb.text = BarLabel(vv);
            SIZE le{};
            GetTextExtentPoint32W(dc, lb.text.c_str(),
                static_cast<int>(lb.text.size()), &le);
            lb.cx = le.cx;
            lb.color = (s == 0) ? colorA : colorB;
            lb.x = barX + barW / 2 - lb.cx / 2;
            if (lb.x < rc.left + 1) lb.x = rc.left + 1;
            if (lb.x + lb.cx > rc.right - 1) lb.x = rc.right - 1 - lb.cx;
            lb.y = barTop - textH - 2;
            labels.push_back(lb);
        }
    }

    DeleteObject(brushA);
    DeleteObject(brushB);

    // 避让：标注重叠时逐层上移（最多 8 次），保证都读得清
    std::vector<Label> placed;
    placed.reserve(labels.size());
    for (const Label& lb : labels) {
        int y = lb.y;
        for (int tries = 0; tries < 8 && y > rc.top + 1; ++tries) {
            bool hit = false;
            for (const Label& pl : placed) {
                if (lb.x < pl.x + pl.cx + 1 && lb.x + lb.cx + 1 > pl.x &&
                    y < pl.y + textH + 1 && y + textH + 1 > pl.y) { hit = true; break; }
            }
            if (!hit) break;
            y -= textH + 2;
        }
        Label fixed = lb;
        fixed.y = y;
        placed.push_back(fixed);
    }

    for (const Label& lb : placed) {
        SetTextColor(dc, lb.color);
        TextOutW(dc, lb.x, lb.y, lb.text.c_str(), static_cast<int>(lb.text.size()));
    }

    SelectObject(dc, oldFont);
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
        // 柱状图为分类轴：刻度对齐该天槽的中心
        int x = rc.left + w * (2 * idx + 1) / (2 * n);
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
    double rd[30] = {}, wr[30] = {}, ce[30] = {}, ge[30] = {}, ti[30] = {}, to[30] = {};
    double maxR = 0, maxW = 0, maxC = 0, maxG = 0, maxT = 0;
    for (int i = 0; i < n; ++i) {
        rd[i] = days[i].disk_read / 1073741824.0;
        wr[i] = days[i].disk_write / 1073741824.0;
        ce[i] = days[i].cpu_wh;
        ge[i] = days[i].gpu_wh;
        ti[i] = static_cast<double>(days[i].tok_in);
        to[i] = static_cast<double>(days[i].tok_out);
        maxR = std::max(maxR, rd[i]);
        maxW = std::max(maxW, wr[i]);
        maxC = std::max(maxC, ce[i]);
        maxG = std::max(maxG, ge[i]);
        maxT = std::max(maxT, std::max(ti[i], to[i]));
    }
    double maxDisk = std::max(maxR, maxW);
    if (maxDisk < 0.1) maxDisk = 0.1;
    maxDisk *= 1.1;
    double maxEnergy = std::max(maxC, maxG);
    if (maxEnergy < 0.1) maxEnergy = 0.1;
    maxEnergy *= 1.1;
    double maxTok = maxT;
    if (maxTok < 1) maxTok = 1;
    maxTok *= 1.1;

    PrepareGraphArea(dc, m_diskRect);
    DrawDayBars(dc, m_diskRect, rd, wr, n, maxDisk,
        RGB(50, 130, 230), RGB(220, 80, 60), m_fontSmall, m_scalePct);
    DrawDayTicks(dc, m_diskRect, days, n, m_fontSmall);

    PrepareGraphArea(dc, m_energyRect);
    DrawDayBars(dc, m_energyRect, ce, ge, n, maxEnergy,
        RGB(200, 120, 0), RGB(0, 130, 130), m_fontSmall, m_scalePct);
    DrawDayTicks(dc, m_energyRect, days, n, m_fontSmall);

    PrepareGraphArea(dc, m_tokenRect);
    DrawDayBars(dc, m_tokenRect, ti, to, n, maxTok,
        RGB(150, 80, 200), RGB(60, 160, 60), m_fontSmall, m_scalePct);
    DrawDayTicks(dc, m_tokenRect, days, n, m_fontSmall);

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
