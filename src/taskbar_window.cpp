#include "taskbar_window.h"
#include "common.h"
#include "config.h"
#include "collector.h"
#include <algorithm>
#include <cwchar>
#include <cstdio>

TaskbarWindow g_taskbar;
HoverWindow g_hover;

// 背景 alpha：0 全透明但鼠标穿透（实测）；1 视觉与透明无异且整块矩形
// 都接收鼠标命中，右键/左键触发范围即整个读数块
static constexpr DWORD kBgAlpha = 0x01000000;

static constexpr int kLeftPad = 10;   // 文本块左内边距
static constexpr int kSegGap = 16;    // 段与段之间的间距

// Z 序事件钩子：点击任务栏会让 Explorer 把任务栏拉回置顶带最上层，
// 压住读窗；监听重排事件立即重申置顶，避免"丢失几秒"
static HWINEVENTHOOK g_reorderHook = nullptr;
static bool g_inReassert = false;
static DWORD g_lastReassert = 0;
static bool g_recreateOnReposition = false;

static void CALLBACK ReorderHook(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    if (g_inReassert) return;
    if (GetTickCount() - g_lastReassert < 500) return;   // 防自身置顶触发循环
    if (!g_taskbar.IsVisible()) return;
    // 重排事件（如打开开始菜单）后强制重建读窗，刷新 DWM 合成；否则读窗会被
    // 任务栏盖住且窗口级操作（置顶/重显/移动）都拉不回来
    g_recreateOnReposition = true;
    g_taskbar.RepositionIfNeeded();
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

    // 先按顶层悬浮窗创建（兜底用），随后尝试嵌入任务栏作为子窗口。
    m_hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        kWndClass, AppDisplayName(),
        WS_POPUP | WS_VISIBLE,
        0, 0, 10, 10,
        nullptr, nullptr, hInst, nullptr);
    m_embedded = false;
    if (!m_hwnd) return false;

    // 嵌入任务栏作为子窗口：子窗口随任务栏一起被 DWM 合成，开始菜单打开时
    // 不会被任务栏压住。悬浮置顶方案在 Win11 下会被任务栏盖住且窗口级操作
    // （置顶/重显/移动）都拉不回，只能销毁重建；嵌入从根上避免该问题。
    // SetParent 失败（个别环境）则退回悬浮置顶 + 重建兜底。
    if (m_taskbar && SetParent(m_hwnd, m_taskbar)) {
        LONG_PTR style = GetWindowLongPtrW(m_hwnd, GWL_STYLE);
        style = (style & ~WS_POPUP) | WS_CHILD;
        SetWindowLongPtrW(m_hwnd, GWL_STYLE, style);
        m_embedded = true;
    }

    g_reorderHook = SetWinEventHook(EVENT_OBJECT_REORDER, EVENT_OBJECT_REORDER,
        nullptr, ReorderHook, 0, 0, WINEVENT_OUTOFCONTEXT);

    CreateFontIfNeed();
    RepositionIfNeeded();
    g_hover.Create(hInst);
    return true;
}

void TaskbarWindow::Destroy() {
    g_hover.Destroy();
    if (g_reorderHook) {
        UnhookWinEvent(g_reorderHook);
        g_reorderHook = nullptr;
    }
    if (m_font) {
        DeleteObject(m_font);
        m_font = nullptr;
    }
    if (m_dib) {
        DeleteObject(m_dib);
        m_dib = nullptr;
    }
    if (m_memdc) {
        DeleteDC(m_memdc);
        m_memdc = nullptr;
    }
    if (m_maskdib) {
        DeleteObject(m_maskdib);
        m_maskdib = nullptr;
    }
    if (m_maskdc) {
        DeleteDC(m_maskdc);
        m_maskdc = nullptr;
    }
    m_bits = nullptr;
    m_maskbits = nullptr;
    m_w = m_h = 0;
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
    if (!show) g_hover.Hide();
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
        ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI Light");
}

// ============================================================
// 布局：组装文本段、测量宽度、计算位置
// ============================================================

// 文字颜色跟随任务栏背景亮度：沿任务栏条中线采多个点（跳过自身读数区域），
// 取中值亮度；浅底用深色字、深底用白字，浅色任务栏下也看得清。
COLORREF TaskbarWindow::ComputeTextColor() const {
    const COLORREF white = RGB(255, 255, 255);
    if (IsRectEmpty(&m_taskbarRect)) return white;

    RECT self{};
    GetWindowRect(m_hwnd, &self);

    HDC dc = GetDC(nullptr);
    if (!dc) return white;

    static constexpr int kSamples = 16;
    int lum[kSamples];
    int cnt = 0;
    int y = (m_taskbarRect.top + m_taskbarRect.bottom) / 2;
    for (int i = 0; i < kSamples; ++i) {
        POINT pt;
        pt.x = m_taskbarRect.left +
            (2 * i + 1) * (m_taskbarRect.right - m_taskbarRect.left) / (2 * kSamples);
        pt.y = y;
        if (PtInRect(&self, pt)) continue;   // 自身读区的像素不代表任务栏背景
        COLORREF c = GetPixel(dc, pt.x, pt.y);
        lum[cnt++] = (GetRValue(c) * 299 + GetGValue(c) * 587 + GetBValue(c) * 114) / 1000;
    }
    ReleaseDC(nullptr, dc);

    if (cnt == 0) return white;
    std::sort(lum, lum + cnt);
    return lum[cnt / 2] > 127 ? RGB(24, 24, 24) : white;
}

// 按用户自定义顺序收集勾选项，每 2 个自动分一列（第一行/第二行）；
// 标题使用用户自定义文本（留空则用默认标题）；
// 列宽跨行取最大值，数值宽度变化时列位置保持垂直对齐。
void TaskbarWindow::BuildGrid() {
    MonitorData d = g_collector.Snapshot();
    const AppConfig& cfg = Config::Get();

    m_grid.clear();

    std::vector<std::wstring> cells;
    for (int idx : cfg.itemOrder) {
        if (idx < 0 || idx >= ITEM_COUNT || !cfg.itemSelected[idx]) continue;
        const std::wstring& label = cfg.itemLabels[idx].empty()
            ? kTaskItems[idx].defaultLabel : cfg.itemLabels[idx];
        cells.push_back(label + L": " + TaskItemValue(idx, d));
    }
    if (cells.empty()) cells.push_back(L" ");
    // 奇数个时末位多余一项不显示（只渲染配成对的偶数前缀）
    if (cells.size() % 2) cells.pop_back();
    if (cells.empty()) cells.push_back(L" ");

    const COLORREF fg = ComputeTextColor();
    std::vector<Segment> row0, row1;
    for (size_t i = 0; i < cells.size(); i += 2) {
        row0.push_back({ cells[i], fg });
        row1.push_back({ cells[i + 1], fg });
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

// Z 序探测：EnumWindows 自顶向下枚举顶层窗口（索引越小越靠上），比较读窗与
// 任务栏的索引即可判断读窗是否被任务栏压在下面。注意不能用 WindowFromPoint：
// 色键透明像素会让它穿透读窗返回后面的任务栏（实测），Z 序比较才可靠。
struct ZOrderProbe {
    HWND self = nullptr;
    HWND taskbar = nullptr;
    int selfIdx = -1;
    int tbIdx = -1;
    int pos = 0;
};

static BOOL CALLBACK ZOrderProbeProc(HWND h, LPARAM lp) {
    auto* p = reinterpret_cast<ZOrderProbe*>(lp);
    if (h == p->self) p->selfIdx = p->pos;
    if (h == p->taskbar) p->tbIdx = p->pos;
    ++p->pos;
    return TRUE;
}

bool TaskbarWindow::IsCoveredByTaskbar() const {
    HWND tb = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!m_hwnd || !tb) return false;
    ZOrderProbe p;
    p.self = m_hwnd;
    p.taskbar = tb;
    EnumWindows(ZOrderProbeProc, reinterpret_cast<LPARAM>(&p));
    return p.tbIdx >= 0 && p.selfIdx >= 0 && p.tbIdx < p.selfIdx;
}

void TaskbarWindow::ReassertTopmost() {
    if (!m_hwnd) return;
    if (m_embedded) return;   // 子窗口随任务栏合成，无需重申置顶
    // 本机实测 EnumWindows 不枚举 Shell_TrayWnd，基于它的"是否被任务栏压住"
    // 判定恒为假、守卫永远提前返回，读窗被任务栏压住后再也拉不回置顶带（打开
    // 开始菜单时读数消失即此因）。改为无条件重申置顶：已置顶窗口直接再设一次
    // TOPMOST 即回到置顶带顶部，不做 NOTOPMOST→TOPMOST 来回切换（那才是闪烁源）。
    g_inReassert = true;
    SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    g_lastReassert = GetTickCount();
    g_inReassert = false;
}

// 读窗显隐以任务栏是否真的显示为准：
// 1. 任务栏窗口可见且矩形与所在显示器相交（覆盖自动隐藏折叠态）；
// 2. 任务栏中心点没有被 Z 序更高的可见顶层窗口盖住（全屏应用遮挡任务栏）。
// 最大化的普通窗口矩形不含任务栏中心点（只到工作区底边），不会误判；
// Z 序在任务栏之下的常驻壳层窗口（输入体验、手写面板等）也不算遮挡。
struct TaskbarOcclusionProbe {
    HWND taskbar = nullptr;
    POINT center = {};
    bool covered = false;
};

// 壳层/输入宿主进程（开始菜单、输入体验、搜索、小组件等）：它们的宿主窗口
// 常常是全屏且可命中，但在任务栏区域视觉透明。开始菜单打开时这些窗口会排到
// 任务栏之上，几何探测会误判遮挡导致读窗被藏。排除它们，只认真正盖住任务栏的
// 全屏应用（游戏、播放器、浏览器全屏等）。
static bool IsShellHostWindow(HWND h) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid == 0) return false;
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return false;
    wchar_t path[MAX_PATH] = {};
    DWORD len = MAX_PATH;
    bool shell = false;
    if (QueryFullProcessImageNameW(proc, 0, path, &len)) {
        const wchar_t* name = wcsrchr(path, L'\\');
        name = name ? name + 1 : path;
        shell = wcscmp(name, L"TextInputHost.exe") == 0
             || wcscmp(name, L"StartMenuExperienceHost.exe") == 0
             || wcscmp(name, L"ShellExperienceHost.exe") == 0
             || wcscmp(name, L"SearchHost.exe") == 0
             || wcscmp(name, L"Widgets.exe") == 0;
    }
    CloseHandle(proc);
    return shell;
}

// 自顶向下枚举（索引越小越靠上）；到达任务栏即停，任务栏之下的窗口不遮挡它
static BOOL CALLBACK TaskbarOcclusionProbeProc(HWND h, LPARAM lp) {
    auto* p = reinterpret_cast<TaskbarOcclusionProbe*>(lp);
    if (h == p->taskbar) return FALSE;
    if (!IsWindowVisible(h)) return TRUE;

    // 跳过自身窗口：读窗/详情悬浮在任务栏区域上方但不算遮挡任务栏
    wchar_t cls[64] = {};
    if (GetClassNameW(h, cls, 64)) {
        if (!wcscmp(cls, kWndClass) || !wcscmp(cls, L"MonitorHoverWindow") ||
            !wcscmp(cls, L"MonitorPanelWindow") || !wcscmp(cls, L"MonitorSettingsWindow") ||
            !wcscmp(cls, L"MonitorHistoryWindow"))
            return TRUE;
        // 跳过桌面窗口：Progman/WorkerW 永远全屏且位于任务栏之下。本机实测
        // EnumWindows 不枚举任务栏，"停在任务栏"失效，桌面窗会被误算成遮挡
        if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW"))
            return TRUE;
    }

    RECT r{};
    GetWindowRect(h, &r);
    if (PtInRect(&r, p->center)) {
        // 壳层宿主窗口在任务栏区域视觉透明，不算遮挡（继续枚举其它窗口）
        if (!IsShellHostWindow(h)) {
            p->covered = true;
            return FALSE;   // 已找到盖住任务栏中心的非壳层窗口，停止枚举
        }
    }
    return TRUE;
}

bool TaskbarWindow::IsTaskbarVisible() const {
    HWND tb = m_taskbar && IsWindow(m_taskbar) ? m_taskbar : FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!tb || !IsWindowVisible(tb)) return false;

    RECT r{};
    GetWindowRect(tb, &r);
    if (IsRectEmpty(&r)) return false;

    // 矩形必须与任务栏所在显示器相交；折叠/隐藏态的窗口矩形在屏幕外，
    // 相交判定为假。取不到显示器信息时按显示处理，避免误藏。
    HMONITOR mon = MonitorFromWindow(tb, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{ sizeof(mi) };
    if (!GetMonitorInfoW(mon, &mi)) return true;
    RECT inter{};
    if (!IntersectRect(&inter, &r, &mi.rcMonitor)) return false;

    // 任务栏中心点被更高 Z 序的可见窗口盖住 = 任务栏实际看不到
    TaskbarOcclusionProbe probe;
    probe.taskbar = tb;
    probe.center.x = (r.left + r.right) / 2;
    probe.center.y = (r.top + r.bottom) / 2;
    EnumWindows(TaskbarOcclusionProbeProc, reinterpret_cast<LPARAM>(&probe));
    return !probe.covered;
}

void TaskbarWindow::UpdateTaskbarVisibility() {
    if (!m_hwnd) return;
    if (!IsTaskbarVisible()) {
        m_tbHidden = true;
        if (IsWindowVisible(m_hwnd)) Show(false);   // 同时隐藏悬浮详情窗
    } else if (m_tbHidden) {
        m_tbHidden = false;
        if (Config::Get().taskbar_enabled) Show(true);
    }
}

void TaskbarWindow::RepositionIfNeeded() {
    UpdateTaskbarVisibility();
    if (m_tbHidden) return;     // 任务栏不显示期间保持隐藏，不重申置顶、不重排
    if (g_recreateOnReposition && !m_embedded) {
        // 悬浮兜底：重排事件（如打开开始菜单）后读窗会被任务栏盖住，且窗口级
        // 操作都拉不回来；销毁重建窗口强制刷新 DWM 合成。嵌入方案无此问题。
        g_recreateOnReposition = false;
        HINSTANCE hInst = m_inst;
        Destroy();
        Create(hInst);          // Create 内部会再走一次 RepositionIfNeeded 完成渲染
        return;
    }
    g_recreateOnReposition = false;
    ReassertTopmost();
    RebuildLayout();
    Render();
    if (g_hover.IsVisible()) g_hover.RefreshContent(m_hwnd);
}

void TaskbarWindow::Refresh() {
    if (!m_hwnd || !IsWindowVisible(m_hwnd)) return;
    RebuildLayout();
    Render();
    if (g_hover.IsVisible()) g_hover.RefreshContent(m_hwnd);
}

void TaskbarWindow::RecreateFont() {
    CreateFontIfNeed();
    m_lastX = m_lastY = -9999;
    RepositionIfNeeded();
}

// 鼠标悬停检测（定时轮询）：色键透明像素不接收鼠标消息，
// 因此用光标位置与窗口矩形判断，悬停在整个读数区域内都触发详情
void TaskbarWindow::UpdateHover() {
    const AppConfig& cfg = Config::Get();
    if (!m_hwnd || !IsWindowVisible(m_hwnd) || !cfg.taskbar_enabled ||
        !cfg.hover_detail_enabled || cfg.detailLines.empty()) {
        g_hover.Hide();
        return;
    }
    POINT pt{};
    GetCursorPos(&pt);
    RECT rc{};
    GetWindowRect(m_hwnd, &rc);
    if (PtInRect(&rc, pt)) g_hover.ShowNear(m_hwnd);
    else g_hover.Hide();
}

// ============================================================
// 绘制：逐像素 Alpha（UpdateLayeredWindow）
// ============================================================

void TaskbarWindow::Render() {
    if (!m_hwnd) return;
    int w = std::max(m_width, 4);
    int h = std::max(m_height, 4);

    // 尺寸变化时重建 DIB
    if (m_dib && (w != m_w || h != m_h)) {
        DeleteObject(m_dib);
        m_dib = nullptr;
        if (m_memdc) { DeleteDC(m_memdc); m_memdc = nullptr; }
        if (m_maskdib) { DeleteObject(m_maskdib); m_maskdib = nullptr; }
        if (m_maskdc) { DeleteDC(m_maskdc); m_maskdc = nullptr; }
    }
    if (!m_dib) {
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = w;
        bmi.bmiHeader.biHeight = -h;    // 上到下，便于逐行填充
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        m_dib = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &m_bits, nullptr, 0);
        m_maskdib = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &m_maskbits, nullptr, 0);
        if (!m_dib || !m_maskdib) return;
        m_memdc = CreateCompatibleDC(nullptr);
        SelectObject(m_memdc, m_dib);
        m_maskdc = CreateCompatibleDC(nullptr);
        SelectObject(m_maskdc, m_maskdib);
        m_w = w;
        m_h = h;
    }

    // 覆盖率遮罩：透明黑底（alpha=0）上以白字写字。GDI 对黑底的预乘结果
    // RGB=255*c/255=c 即覆盖率本身，与字体颜色、alpha 字节写法无关，
    // 取到精确的抗锯齿覆盖率（不透明底会让 GDI 写成二值，丢失灰度）
    DWORD* mask = static_cast<DWORD*>(m_maskbits);
    for (int i = 0; i < w * h; ++i) mask[i] = 0x00000000;
    SelectObject(m_maskdc, m_font);
    SetBkMode(m_maskdc, TRANSPARENT);
    SetTextColor(m_maskdc, RGB(255, 255, 255));

    // 行高与整块垂直居中
    int lineHeight = 10;
    TEXTMETRICW tm{};
    if (GetTextMetrics(m_maskdc, &tm)) lineHeight = tm.tmHeight + 2;

    int blockH = lineHeight * static_cast<int>(m_grid.size()) - 2;
    int y = (h - blockH) / 2;
    if (y < 0) y = 0;

    // 读数全部使用同一前景色（随背景亮度自适应：浅底深字/深底白字）
    const COLORREF fg = (m_grid.empty() || m_grid[0].empty())
        ? RGB(255, 255, 255) : m_grid[0][0].color;
    const BYTE fr = static_cast<BYTE>(GetRValue(fg));
    const BYTE fg2 = static_cast<BYTE>(GetGValue(fg));
    const BYTE fb = static_cast<BYTE>(GetBValue(fg));

    for (size_t r = 0; r < m_grid.size(); ++r) {
        const auto& row = m_grid[r];
        int lineY = y + static_cast<int>(r) * lineHeight;
        int x = kLeftPad;
        for (size_t c = 0; c < row.size(); ++c) {
            TextOutW(m_maskdc, x, lineY, row[c].text.c_str(), static_cast<int>(row[c].text.size()));
            x += m_colW[c] + kSegGap;
        }
    }

    // 合成到显示 DIB：DWM 对 AC_SRC_ALPHA 按预乘语义合成，因此写
    // 预乘颜色（fg*c/255）+ alpha=覆盖率 c，边缘即为平滑抗锯齿渐变；
    // 无笔画处保持 alpha=1 的近透明底（视觉透明且整块矩形接收鼠标命中）
    DWORD* px = static_cast<DWORD*>(m_bits);
    for (int i = 0; i < w * h; ++i) {
        DWORD p = mask[i];
        int c = std::max({ static_cast<int>(p & 0xFF),
                           static_cast<int>((p >> 8) & 0xFF),
                           static_cast<int>((p >> 16) & 0xFF) });
        px[i] = c > 0
            ? (DWORD)((c << 24)
                      | ((fb * c / 255) << 16)
                      | ((fg2 * c / 255) << 8)
                      | (fr * c / 255))
            : kBgAlpha;
    }

    // 定位与内容一次更新（位置由 UpdateLayeredWindow 设置）
    POINT ptl{ static_cast<LONG>(m_lastX), static_cast<LONG>(m_lastY) };
    POINT ptSrc{ 0, 0 };
    SIZE sz{ w, h };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(m_hwnd, nullptr, &ptl, &sz, m_memdc, &ptSrc, 0, &bf, ULW_ALPHA);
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
    case WM_ERASEBKGND:
        return 1;   // 内容由 UpdateLayeredWindow 更新，无需擦背景

    case WM_LBUTTONUP:
        // 点击读数打开面板
        if (g_main_hwnd) PostMessageW(g_main_hwnd, WM_SHOW_PANEL, 0, 0);
        return 0;

    case WM_RBUTTONUP:
        // 右键读数：弹出与托盘右键相同的菜单
        if (g_main_hwnd) PostMessageW(g_main_hwnd, WM_SHOW_TRAYMENU, 0, 0);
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

// ============================================================
// 悬浮详情窗口实现
// ============================================================

static constexpr wchar_t kHoverClass[] = L"MonitorHoverWindow";

bool HoverWindow::Create(HINSTANCE hInst) {
    if (m_hwnd) return true;

    static bool classRegistered = false;
    if (!classRegistered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = WndProcThunk;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kHoverClass;
        RegisterClassW(&wc);
        classRegistered = true;
    }

    m_hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
        kHoverClass, L"", WS_POPUP,
        0, 0, 10, 10, nullptr, nullptr, hInst, this);
    return m_hwnd != nullptr;
}

void HoverWindow::Destroy() {
    if (m_font) { DeleteObject(m_font); m_font = nullptr; }
    if (m_memdc) { DeleteDC(m_memdc); m_memdc = nullptr; }
    if (m_dib) { DeleteObject(m_dib); m_dib = nullptr; }
    m_bits = nullptr;
    m_w = m_h = 0;
    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
}

void HoverWindow::Hide() {
    if (m_hwnd && IsWindowVisible(m_hwnd)) ShowWindow(m_hwnd, SW_HIDE);
}

void HoverWindow::ShowNear(HWND anchor) {
    if (IsVisible()) return;   // 已显示时内容更新交给 RefreshContent
    Render(anchor);
}

void HoverWindow::RefreshContent(HWND anchor) {
    if (!IsVisible()) return;
    Render(anchor);
}

LRESULT CALLBACK HoverWindow::WndProcThunk(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    auto* self = reinterpret_cast<HoverWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) return self->WndProc(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT HoverWindow::WndProc(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT:
        return 0;   // 内容由 UpdateLayeredWindow 更新
    case WM_ERASEBKGND:
        return 1;
    case WM_NCHITTEST:
        return HTTRANSPARENT;   // 不拦截鼠标
    }
    return DefWindowProcW(m_hwnd, msg, wp, lp);
}

void HoverWindow::Render(HWND anchor) {
    const AppConfig& cfg = Config::Get();
    if (!cfg.hover_detail_enabled || cfg.detailLines.empty() || !anchor) {
        Hide();
        return;
    }
    MonitorData d = g_collector.Snapshot();

    // 展开模板行（行内也支持 \n 换行；$占位符替换为实时数值）
    std::vector<std::wstring> lines;
    for (const auto& ln : cfg.detailLines) {
        size_t start = 0;
        while (true) {
            size_t pos = ln.find(L'\n', start);
            if (pos == std::wstring::npos) {
                lines.push_back(ExpandTemplate(ln.substr(start), d));
                break;
            }
            lines.push_back(ExpandTemplate(ln.substr(start, pos - start), d));
            start = pos + 1;
        }
    }
    if (lines.empty()) {
        Hide();
        return;
    }

    // DPI 缩放与字体
    double scale = 1.0;
    HDC dc0 = GetDC(nullptr);
    if (dc0) {
        scale = static_cast<double>(GetDeviceCaps(dc0, LOGPIXELSY)) / 96.0;
        ReleaseDC(nullptr, dc0);
    }
    int fontH = static_cast<int>(13 * scale);
    if (fontH < 8) fontH = 8;
    if (m_font) { DeleteObject(m_font); m_font = nullptr; }
    // 详情文字用仿宋、常规粗细；深色半透明底上 ClearType 显粗，改用灰度抗锯齿
    m_font = CreateFontW(
        -fontH, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"FangSong");

    int padX = static_cast<int>(14 * scale);
    int padY = static_cast<int>(8 * scale);
    int gap = static_cast<int>(3 * scale);

    // 测量文本宽高
    int maxW = 0;
    int lineH = 10;
    HDC dc = GetDC(nullptr);
    HFONT oldFont = static_cast<HFONT>(SelectObject(dc, m_font));
    TEXTMETRICW tm{};
    if (GetTextMetrics(dc, &tm)) lineH = tm.tmHeight + gap;
    for (const auto& ln : lines) {
        SIZE ext{};
        GetTextExtentPoint32W(dc, ln.c_str(), static_cast<int>(ln.size()), &ext);
        maxW = std::max(maxW, static_cast<int>(ext.cx));
    }
    SelectObject(dc, oldFont);
    ReleaseDC(nullptr, dc);

    int w = maxW + padX * 2;
    int h = lineH * static_cast<int>(lines.size()) + padY * 2 - gap;
    if (w < 40) w = 40;
    if (h < 20) h = 20;

    // 尺寸变化时重建 DIB
    if (m_dib && (w != m_w || h != m_h)) {
        DeleteObject(m_dib);
        m_dib = nullptr;
        if (m_memdc) { DeleteDC(m_memdc); m_memdc = nullptr; }
    }
    if (!m_dib) {
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = w;
        bmi.bmiHeader.biHeight = -h;    // 上到下，便于逐行填充
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        m_dib = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &m_bits, nullptr, 0);
        if (!m_dib) return;
        m_memdc = CreateCompatibleDC(nullptr);
        SelectObject(m_memdc, m_dib);
        m_w = w;
        m_h = h;
    }

    // 填充深色半透明背景 + 边框（32 位 DIB：DWORD = A<<24|R<<16|G<<8|B）
    DWORD* px = static_cast<DWORD*>(m_bits);
    const DWORD bg = (208u << 24) | (38u << 16) | (36u << 8) | 33u;
    const DWORD border = (208u << 24) | (98u << 16) | (94u << 8) | 88u;
    for (int i = 0; i < w * h; ++i) px[i] = bg;
    for (int x = 0; x < w; ++x) { px[x] = border; px[(h - 1) * w + x] = border; }
    for (int y = 0; y < h; ++y) { px[y * w] = border; px[y * w + w - 1] = border; }

    // 绘制白色文本
    SelectObject(m_memdc, m_font);
    SetBkMode(m_memdc, TRANSPARENT);
    SetTextColor(m_memdc, RGB(240, 240, 240));
    for (int i = 0; i < static_cast<int>(lines.size()); ++i) {
        TextOutW(m_memdc, padX, padY + i * lineH,
            lines[i].c_str(), static_cast<int>(lines[i].size()));
    }
    // 实测 GDI 写字 alpha 留 0 会让笔画成透明洞；补 alpha=255（底色 alpha 固定 208 不受影响）
    for (int i = 0; i < w * h; ++i) {
        if ((px[i] & 0xFF000000) != (208u << 24)) px[i] |= 0xFF000000;
    }

    // 定位：右对齐读数窗口、位于其上方；上方空间不足时改放下方
    RECT ar{};
    GetWindowRect(anchor, &ar);
    int x = ar.right - w;
    int y = ar.top - h - 6;
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    if (x < work.left) x = work.left;
    if (x + w > work.right) x = work.right - w;
    if (y < work.top) y = ar.bottom + 6;
    if (y + h > work.bottom) y = work.bottom - h;

    SetWindowPos(m_hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);

    POINT ptl{ static_cast<LONG>(x), static_cast<LONG>(y) };
    POINT ptSrc{ 0, 0 };
    SIZE sz{ w, h };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(m_hwnd, nullptr, &ptl, &sz, m_memdc, &ptSrc, 0, &bf, ULW_ALPHA);
    ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
}
