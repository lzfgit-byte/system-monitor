#pragma once
// ============================================================
// 屏幕额头读数条
//
// 屏幕顶部居中位置的细横条悬浮窗：深色半透明底（逐像素 Alpha），
// 灰色标题 + 按组着色的数值；显示项目由设置窗口勾选（默认隐藏）。
// 始终置顶：全屏应用（浏览器 F11 / 视频 / 游戏）之上也保持显示。
// ============================================================

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

class OverlayWindow {
public:
    bool Create(HINSTANCE hInst);
    void Destroy();
    void Show(bool show);
    void Refresh();               // 数据更新后重绘（并重新测量宽度）
    void RepositionIfNeeded();    // 定时：重新定位 + 重申置顶
    HWND Hwnd() const { return m_hwnd; }
    bool IsVisible() const { return m_hwnd && IsWindowVisible(m_hwnd); }

private:
    static LRESULT CALLBACK WndProcThunk(HWND, UINT, WPARAM, LPARAM);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);
    void Render();

    HWND m_hwnd = nullptr;
    HFONT m_font = nullptr;
    HBITMAP m_dib = nullptr;
    HDC m_memdc = nullptr;
    void* m_bits = nullptr;
    int m_w = 0, m_h = 0;
};

extern OverlayWindow g_overlay;
