#include "overlay_window.h"
#include "common.h"
#include "config.h"
#include "collector.h"
#include <vector>
#include <string>
#include <algorithm>
#include <cwchar>

OverlayWindow g_overlay;

static constexpr wchar_t kOverlayClass[] = L"MonitorOverlayWindow";

// 数值按组着色（与面板数值配色一致，深色底上适当提亮）
static COLORREF OverlayValueColor(int item) {
    switch (item) {
    case ITEM_DOWN: return RGB(90, 170, 240);                       // 蓝
    case ITEM_UP: return RGB(110, 200, 130);                        // 绿
    case ITEM_CPU: case ITEM_CPU_POWER: return RGB(235, 160, 60);   // 橙
    case ITEM_CPU_TEMP: return RGB(235, 100, 80);                   // 红
    case ITEM_MEM: return RGB(180, 130, 230);                       // 紫
    case ITEM_GPU: case ITEM_GPU_POWER: case ITEM_VRAM:
        return RGB(80, 200, 200);                                   // 青
    case ITEM_GPU_TEMP: return RGB(235, 100, 80);                   // 红
    case ITEM_DISK_USAGE: case ITEM_DISK_READ: case ITEM_DISK_WRITE:
    case ITEM_CPU_FAN: case ITEM_GPU_FAN: return RGB(170, 170, 170); // 灰
    case ITEM_TOKS: return RGB(235, 160, 60);                       // 橙
    case ITEM_PREFILL: return RGB(80, 200, 200);                    // 青
    case ITEM_STATE: return RGB(110, 200, 130);                     // 绿
    default: return RGB(235, 235, 235);                             // 白
    }
}

// ============================================================
// 创建 / 销毁
// ============================================================

bool OverlayWindow::Create(HINSTANCE hInst) {
    if (m_hwnd) return true;

    static bool classRegistered = false;
    if (!classRegistered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = WndProcThunk;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kOverlayClass;
        RegisterClassW(&wc);
        classRegistered = true;
    }

    m_hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
        kOverlayClass, L"", WS_POPUP,
        0, 0, 10, 10,
        nullptr, nullptr, hInst, this);
    if (!m_hwnd) return false;

    Render();
    return true;
}

void OverlayWindow::Destroy() {
    if (m_font) { DeleteObject(m_font); m_font = nullptr; }
    if (m_memdc) { DeleteDC(m_memdc); m_memdc = nullptr; }
    if (m_dib) { DeleteObject(m_dib); m_dib = nullptr; }
    m_bits = nullptr;
    m_w = 0; m_h = 0;
    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
}

void OverlayWindow::Show(bool show) {
    if (!m_hwnd) return;
    if (show) Render();
    else ShowWindow(m_hwnd, SW_HIDE);
}

void OverlayWindow::Refresh() {
    if (!m_hwnd) return;
    Render();
}

void OverlayWindow::RepositionIfNeeded() {
    if (!m_hwnd) return;
    const AppConfig& cfg = Config::Get();
    if (!cfg.overlay_enabled) {
        if (IsVisible()) ShowWindow(m_hwnd, SW_HIDE);
        return;
    }
    // 全屏时也要压在所有窗口之上：已置顶窗口直接再设一次 TOPMOST 即可
    // 回到置顶带顶部，无需 NOTOPMOST 两步切换（闪烁来源见 DESIGN 坑 16）
    SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    Render();
}

// ============================================================
// 渲染：顶部居中的细横条，深色半透明底 + 灰标题/彩色数值
// ============================================================

void OverlayWindow::Render() {
    const AppConfig& cfg = Config::Get();

    // 按用户排序顺序收集勾选项
    std::vector<int> items;
    for (int idx : cfg.overlay_order) {
        if (idx >= 0 && idx < ITEM_COUNT && idx < static_cast<int>(cfg.overlay_selected.size()) &&
            cfg.overlay_selected[idx]) {
            items.push_back(idx);
        }
    }
    if (!cfg.overlay_enabled || items.empty()) {
        if (IsVisible()) ShowWindow(m_hwnd, SW_HIDE);
        return;
    }

    MonitorData d = g_collector.Snapshot();

    // DPI 缩放与字体
    double scale = 1.0;
    HDC dc0 = GetDC(nullptr);
    if (dc0) {
        scale = static_cast<double>(GetDeviceCaps(dc0, LOGPIXELSY)) / 96.0;
        ReleaseDC(nullptr, dc0);
    }
    int fontH = static_cast<int>(12 * scale);
    if (fontH < 8) fontH = 8;
    if (m_font) { DeleteObject(m_font); m_font = nullptr; }
    m_font = CreateFontW(
        -fontH, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

    int padX = static_cast<int>(12 * scale);
    int padY = static_cast<int>(4 * scale);
    int labGap = static_cast<int>(6 * scale);   // 标题与数值间距
    int segGap = static_cast<int>(14 * scale);  // 段与段间距

    // 逐段测量：标题宽度 + 数值宽度
    std::vector<std::wstring> labels, values;
    std::vector<SIZE> labelExt, valueExt;
    int lineH = 10;
    HDC dc = GetDC(nullptr);
    HFONT oldFont = static_cast<HFONT>(SelectObject(dc, m_font));
    TEXTMETRICW tm{};
    if (GetTextMetrics(dc, &tm)) lineH = tm.tmHeight + 2;
    for (int idx : items) {
        labels.push_back(kTaskItems[idx].defaultLabel);
        values.push_back(TaskItemValue(idx, d));
        SIZE le{}, ve{};
        GetTextExtentPoint32W(dc, labels.back().c_str(),
            static_cast<int>(labels.back().size()), &le);
        GetTextExtentPoint32W(dc, values.back().c_str(),
            static_cast<int>(values.back().size()), &ve);
        labelExt.push_back(le);
        valueExt.push_back(ve);
    }
    SelectObject(dc, oldFont);
    ReleaseDC(nullptr, dc);

    int w = padX * 2;
    for (size_t i = 0; i < items.size(); ++i) {
        w += labelExt[i].cx + labGap + valueExt[i].cx + segGap;
    }
    int h = lineH + padY * 2;
    if (w < 40) w = 40;
    if (h < 16) h = 16;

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

    // 填充半透明底（32 位 DIB：DWORD = A<<24|R<<16|G<<8|B），不透明度可配置
    int alphaPct = cfg.overlay_bg_alpha_pct;
    if (alphaPct < 0) alphaPct = 0;
    if (alphaPct > 100) alphaPct = 100;
    const BYTE a = static_cast<BYTE>((alphaPct * 255 + 50) / 100);
    DWORD* px = static_cast<DWORD*>(m_bits);
    const DWORD bg = (a << 24) | (30 << 16) | (30 << 8) | 32;
    const DWORD border = (a << 24) | (16 << 16) | (16 << 8) | 18;
    for (int i = 0; i < w * h; ++i) px[i] = bg;
    for (int x = 0; x < w; ++x) { px[x] = border; px[(h - 1) * w + x] = border; }

    // 绘制文字：标题灰色、数值按组着色
    SelectObject(m_memdc, m_font);
    SetBkMode(m_memdc, TRANSPARENT);
    const COLORREF labelColor = RGB(150, 150, 150);
    int x = padX;
    for (size_t i = 0; i < items.size(); ++i) {
        SetTextColor(m_memdc, labelColor);
        TextOutW(m_memdc, x, padY, labels[i].c_str(), static_cast<int>(labels[i].size()));
        x += labelExt[i].cx + labGap;
        SetTextColor(m_memdc, OverlayValueColor(items[i]));
        TextOutW(m_memdc, x, padY, values[i].c_str(), static_cast<int>(values[i].size()));
        x += valueExt[i].cx + segGap;
    }

    // 实测 GDI 往 32 位 DIB 写字时 alpha 字节可能留 0，笔画会成透明洞；
    // 按 RGB 签名区分笔画像素（底/边框颜色固定），补 alpha=255
    for (int i = 0; i < w * h; ++i) {
        DWORD rgb = px[i] & 0x00FFFFFF;
        if (rgb != ((30u << 16) | (30u << 8) | 32) &&
            rgb != ((16u << 16) | (16u << 8) | 18)) {
            px[i] |= 0xFF000000;
        }
    }

    // 定位：主屏幕顶部居中
    RECT mon{};
    MONITORINFO mi{ sizeof(mi) };
    HMONITOR hm = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    if (GetMonitorInfoW(hm, &mi)) mon = mi.rcMonitor;
    else { mon.left = 0; mon.top = 0; mon.right = GetSystemMetrics(SM_CXSCREEN); mon.bottom = GetSystemMetrics(SM_CYSCREEN); }
    int px2 = mon.left + ((mon.right - mon.left) - w) / 2;
    if (px2 < mon.left) px2 = mon.left;
    if (px2 + w > mon.right) px2 = mon.right - w;
    int py = mon.top;

    SetWindowPos(m_hwnd, HWND_TOPMOST, px2, py, w, h, SWP_NOACTIVATE);

    POINT ptl{ static_cast<LONG>(px2), static_cast<LONG>(py) };
    POINT ptSrc{ 0, 0 };
    SIZE sz{ w, h };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(m_hwnd, nullptr, &ptl, &sz, m_memdc, &ptSrc, 0, &bf, ULW_ALPHA);
    ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
}

// ============================================================
// 窗口过程
// ============================================================

LRESULT CALLBACK OverlayWindow::WndProcThunk(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    auto* self = reinterpret_cast<OverlayWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) return self->WndProc(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT OverlayWindow::WndProc(UINT msg, WPARAM wp, LPARAM lp) {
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
