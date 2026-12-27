#include "taskbar_window.h"
#include "common.h"
#include "config.h"
#include "collector.h"
#include <algorithm>
#include <cwchar>

TaskbarWindow g_taskbar;

// 色键抠像用的背景色（不用纯黑，避免 Win11 深色模式下的已知问题）
static constexpr COLORREF kTransparentColor = RGB(1, 1, 1);

static constexpr int kLeftPad = 10;   // 文本块左内边距
static constexpr int kSegGap = 16;    // 段与段之间的间距

// Z 序事件钩子：点击任务栏会让 Explorer 把任务栏拉回置顶带最上层，
// 压住读窗；监听重排事件立即重申置顶，避免"丢失几秒"
static HWINEVENTHOOK g_reorderHook = nullptr;
static bool g_inReassert = false;
static DWORD g_lastReassert = 0;

static void CALLBACK ReorderHook(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    if (g_inReassert) return;
    if (GetTickCount() - g_lastReassert < 500) return;   // 防自身置顶触发循环
    if (g_taskbar.IsVisible()) g_taskbar.RepositionIfNeeded();
}

static constexpr wchar_t kWndClass[] = L"MonitorTaskbarWindow";

// ============================================================
// 查找托盘通知区窗口（TrayNotifyWnd），作为右侧定位锚点
// ============================================================

static HWND FindTrayNotifyWnd(HWND parent, int depth) {
    if (!parent || depth > 4) return nullptr;

    HWND found = FindWindowExW(parent, nullptr, L"TrayNotifyWnd", nullptr);
    if (found) return found;

    // 递归搜索子层级
    HWND child = nullptr;
    while ((child = FindWindowExW(parent, child, nullptr, nullptr)) != nullptr) {
        found = FindTrayNotifyWnd(child, depth + 1);
        if (found) return found;
    }
    return nullptr;
}

// ============================================================
// 创建 / 销毁
// ============================================================

bool TaskbarWindow::Create(HINSTANCE hInst) {
    m_inst = hInst;

    static bool classRegistered = false;
    if (!classRegistered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = WndProcThunk;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kWndClass;
        RegisterClassW(&wc);
        classRegistered = true;
    }

    m_taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);

    // 顶层悬浮窗覆盖在任务栏区域上方。
    // （嵌入任务栏的子窗口在 Win11 任务栏的合成渲染下不显示，故采用悬浮方案）
    m_hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        kWndClass, AppDisplayName(),
        WS_POPUP | WS_VISIBLE,
        0, 0, 10, 10,
        nullptr, nullptr, hInst, nullptr);
    m_embedded = false;
    if (!m_hwnd) return false;

    SetLayeredWindowAttributes(m_hwnd, kTransparentColor, 255, LWA_COLORKEY);

    g_reorderHook = SetWinEventHook(EVENT_OBJECT_REORDER, EVENT_OBJECT_REORDER,
        nullptr, ReorderHook, 0, 0, WINEVENT_OUTOFCONTEXT);

    CreateFontIfNeed();
    RepositionIfNeeded();
    return true;
}

void TaskbarWindow::Destroy() {
    if (g_reorderHook) {
        UnhookWinEvent(g_reorderHook);
        g_reorderHook = nullptr;
    }
    if (m_font) {
        DeleteObject(m_font);
        m_font = nullptr;
    }
    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    m_taskbar = nullptr;
    m_trayNotify = nullptr;
    m_embedded = false;
    m_lastX = m_lastY = -9999;
    m_lastW = m_lastH = 0;
}

void TaskbarWindow::Show(bool show) {
    if (m_hwnd) ShowWindow(m_hwnd, show ? SW_SHOW : SW_HIDE);
}

void TaskbarWindow::CreateFontIfNeed() {
    if (m_font) {
        DeleteObject(m_font);
        m_font = nullptr;
    }

    double scale = 1.0;
    HDC dc = GetDC(nullptr);
    if (dc) {
        scale = static_cast<double>(GetDeviceCaps(dc, LOGPIXELSY)) / 96.0;
        ReleaseDC(nullptr, dc);
    }

    int height = static_cast<int>(Config::Get().taskbar_font_size * scale);
    if (height < 8) height = 8;

    m_font = CreateFontW(
        -height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}

// ============================================================
// 布局：组装文本段、测量宽度、计算位置
// ============================================================

// 按固定顺序收集启用项，每 2 个自动分一列（第一行/第二行）：
// 下载与上传同列、CPU 与 CPU 温度同列等相关项自然成列；
// 列宽跨行取最大值，数值宽度变化时列位置保持垂直对齐。
static std::wstring ItemText(const bool AppConfig::* field, const MonitorData& d) {
    if (field == &AppConfig::taskbar_net_down) return L"↓: " + FormatSpeed(d.net_down_bps);
    if (field == &AppConfig::taskbar_net_up)   return L"↑: " + FormatSpeed(d.net_up_bps);
    if (field == &AppConfig::taskbar_cpu)      return L"CPU: " + std::to_wstring(d.cpu_usage) + L" %";
    if (field == &AppConfig::taskbar_cpu_temp) return L"CPU温: " + FormatTemp(d.cpu_temp);
    if (field == &AppConfig::taskbar_mem)      return L"内存: " + std::to_wstring(d.mem_usage) + L" %";
    if (field == &AppConfig::taskbar_disk_read)  return L"读: " + FormatSpeed(d.disk_read_bps);
    if (field == &AppConfig::taskbar_disk_write) return L"写: " + FormatSpeed(d.disk_write_bps);
    if (field == &AppConfig::taskbar_gpu)
        return d.gpu_available ? (L"GPU: " + std::to_wstring(d.gpu_usage) + L" %")
                               : std::wstring(L"GPU: --");
    if (field == &AppConfig::taskbar_vram) {
        if (d.gpu_vram_total_mb > 0) {
            wchar_t vb[64];
            swprintf(vb, 64, L"%.1f/%.1fG",
                d.gpu_vram_used_mb / 1024.0, d.gpu_vram_total_mb / 1024.0);
            return std::wstring(L"显存: ") + vb;
        }
        return L"显存: --";
    }
    return L"GPU温: " + FormatTemp(d.gpu_temp);
}

void TaskbarWindow::BuildGrid() {
    MonitorData d = g_collector.Snapshot();
    const AppConfig& cfg = Config::Get();

    m_grid.clear();

    // 固定顺序收集启用项，每 2 个成一列
    std::vector<std::wstring> cells;
    for (int i = 0; i < 10; ++i) {
        const bool AppConfig::* f = Config::kItemOrder[i];
        if (cfg.*f) cells.push_back(ItemText(f, d));
    }
    if (cells.empty()) cells.push_back(L" ");
    // 奇数个时末位多余一项不显示（只渲染配成对的偶数前缀）
    if (cells.size() % 2) cells.pop_back();
    if (cells.empty()) cells.push_back(L" ");

    const COLORREF white = RGB(255, 255, 255);
    std::vector<Segment> row0, row1;
    for (size_t i = 0; i < cells.size(); i += 2) {
        row0.push_back({ cells[i], white });
        row1.push_back({ cells[i + 1], white });
    }
    m_grid.push_back(row0);
    m_grid.push_back(row1);
}

void TaskbarWindow::ApplyPosition(int x, int y, int w, int h) {
    if (x == m_lastX && y == m_lastY && w == m_lastW && h == m_lastH) return;
    m_lastX = x;
    m_lastY = y;
    m_lastW = w;
    m_lastH = h;
    MoveWindow(m_hwnd, x, y, w, h, TRUE);
}

void TaskbarWindow::RebuildLayout() {
    EnsureTaskbar();
    if (!m_taskbar) return;

    GetWindowRect(m_taskbar, &m_taskbarRect);
    m_trayNotify = FindTrayNotifyWnd(m_taskbar, 0);
    if (m_trayNotify) {
        GetWindowRect(m_trayNotify, &m_trayRect);
    } else {
        m_trayRect = RECT{};
    }

    BuildGrid();

    // 逐列测量宽度（跨行取最大）与行高，保证行间垂直对齐
    m_colW.clear();
    for (const auto& row : m_grid)
        m_colW.resize(std::max(m_colW.size(), row.size()), 0);
    int lineHeight = 10;
    HDC dc = GetDC(m_hwnd);
    if (dc && m_font) {
        HFONT oldFont = static_cast<HFONT>(SelectObject(dc, m_font));
        for (const auto& row : m_grid) {
            for (size_t c = 0; c < row.size(); ++c) {
                SIZE ext{};
                GetTextExtentPoint32W(dc, row[c].text.c_str(), static_cast<int>(row[c].text.size()), &ext);
                m_colW[c] = std::max<int>(m_colW[c], ext.cx);
            }
        }
        TEXTMETRICW tm{};
        if (GetTextMetrics(dc, &tm)) lineHeight = tm.tmHeight + 2;
        SelectObject(dc, oldFont);
    }
    if (dc) ReleaseDC(m_hwnd, dc);

    int totalW = 0;
    for (size_t c = 0; c < m_colW.size(); ++c) totalW += m_colW[c] + kSegGap;
    m_width = std::max(totalW + kLeftPad * 2 - kSegGap, 60);

    int tbW = m_taskbarRect.right - m_taskbarRect.left;
    int tbH = m_taskbarRect.bottom - m_taskbarRect.top;
    // 高度随行数自适应，且不超过任务栏高度
    int contentH = lineHeight * static_cast<int>(m_grid.size()) + 6;
    m_height = std::min(std::max(contentH, 16), std::max(tbH - 2, 16));

    int x, y;
    if (tbH > tbW) {
        // 竖直任务栏（靠左/靠右）：简化处理，放在任务栏底端附近
        x = m_taskbarRect.left;
        if (m_taskbarRect.left > 0) x = m_taskbarRect.right - m_width;  // 任务栏在右侧
        y = m_taskbarRect.bottom - m_height - 4;
    } else {
        // 水平任务栏（默认在底部）：紧贴托盘区左侧
        int anchorX = m_trayNotify ? m_trayRect.left : (m_taskbarRect.right - 80);
        x = anchorX - m_width - 2;
        y = m_taskbarRect.top + (tbH - m_height) / 2;
    }

    if (m_embedded) {
        // 子窗口坐标相对任务栏客户区
        ApplyPosition(x - m_taskbarRect.left, y - m_taskbarRect.top, m_width, m_height);
    } else {
        ApplyPosition(x, y, m_width, m_height);
    }
}

void TaskbarWindow::EnsureTaskbar() {
    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!taskbar) {
        Show(false);
        return;
    }

    // 任务栏句柄变化（如资源管理器重启）时重建窗口
    bool needRecreate = false;
    if (!m_hwnd) {
        needRecreate = true;
    } else if (taskbar != m_taskbar || !IsWindow(m_taskbar)) {
        needRecreate = true;
    } else if (m_embedded && GetParent(m_hwnd) != m_taskbar) {
        needRecreate = true;
    }

    if (needRecreate) {
        bool wasVisible = m_hwnd ? IsWindowVisible(m_hwnd) : true;
        Destroy();
        if (Create(m_inst) && !wasVisible) Show(false);
    }
}

void TaskbarWindow::ReassertTopmost() {
    if (!m_hwnd) return;
    // 已是置顶的窗口再设 HWND_TOPMOST 不会回到最上层，
    // 必须先 NOTOPMOST 再 TOPMOST 强制插回置顶带顶部
    g_inReassert = true;
    SetWindowPos(m_hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    g_lastReassert = GetTickCount();
    g_inReassert = false;
}

void TaskbarWindow::RepositionIfNeeded() {
    ReassertTopmost();
    RebuildLayout();
    InvalidateRect(m_hwnd, nullptr, TRUE);
}

void TaskbarWindow::Refresh() {
    if (!m_hwnd || !IsWindowVisible(m_hwnd)) return;
    RebuildLayout();
    InvalidateRect(m_hwnd, nullptr, TRUE);
}

// ============================================================
// 绘制
// ============================================================

void TaskbarWindow::OnPaint() {
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(m_hwnd, &ps);

    RECT rc{};
    GetClientRect(m_hwnd, &rc);

    // 背景填充为色键颜色（呈现透明效果）
    HBRUSH bg = CreateSolidBrush(kTransparentColor);
    FillRect(dc, &rc, bg);
    DeleteObject(bg);

    if (m_font) SelectObject(dc, m_font);
    SetBkMode(dc, TRANSPARENT);

    // 行高与整块垂直居中
    int lineHeight = 10;
    TEXTMETRICW tm{};
    if (GetTextMetrics(dc, &tm)) lineHeight = tm.tmHeight + 2;

    int blockH = lineHeight * static_cast<int>(m_grid.size()) - 2;
    int y = (rc.bottom - blockH) / 2;
    if (y < 0) y = 0;

    for (size_t r = 0; r < m_grid.size(); ++r) {
        const auto& row = m_grid[r];
        int lineY = y + static_cast<int>(r) * lineHeight;
        int x = kLeftPad;
        for (size_t c = 0; c < row.size(); ++c) {
            SetTextColor(dc, row[c].color);
            TextOutW(dc, x, lineY, row[c].text.c_str(), static_cast<int>(row[c].text.size()));
            x += m_colW[c] + kSegGap;
        }
    }

    EndPaint(m_hwnd, &ps);
}

// ============================================================
// 窗口过程
// ============================================================

LRESULT CALLBACK TaskbarWindow::WndProcThunk(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    // WM_NCCREATE 期间成员 m_hwnd 尚未赋值，必须用传入的真实句柄处理
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        auto* self = static_cast<TaskbarWindow*>(cs->lpCreateParams);
        if (!self) self = &g_taskbar;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    auto* self = reinterpret_cast<TaskbarWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) return self->WndProc(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT TaskbarWindow::WndProc(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT:
        OnPaint();
        return 0;

    case WM_ERASEBKGND:
        return 1;   // 背景由 OnPaint 填充，避免闪烁

    case WM_LBUTTONUP:
        // 点击读数打开面板
        if (g_main_hwnd) PostMessageW(g_main_hwnd, WM_SHOW_PANEL, 0, 0);
        return 0;

    case WM_RBUTTONUP:
        if (g_main_hwnd) PostMessageW(g_main_hwnd, WM_SHOW_PANEL, 0, 0);
        return 0;

    case WM_DISPLAYCHANGE:
        // DPI 或分辨率变化：重建字体并重新定位
        CreateFontIfNeed();
        m_lastX = m_lastY = -9999;
        RepositionIfNeeded();
        return 0;
    }

    return DefWindowProcW(m_hwnd, msg, wp, lp);
}
