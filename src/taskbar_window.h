#pragma once
// ============================================================
// 任务栏读数窗口
//
// 顶层透明悬浮窗覆盖在任务栏托盘区（TrayNotifyWnd）左侧
// （嵌入子窗口在 Win11 任务栏合成渲染下不显示，实测）。
// 背景用色键抠像实现透明；白色文字，借鉴 TrafficMonitor 的
// 两行紧凑样式。启用项按固定顺序每 2 个自动分一列（上/下），
// 列宽跨行取最大值保证垂直对齐；可自由勾选，奇数个时末位多余一项不显示。
// ============================================================

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <vector>
#include <string>

class TaskbarWindow {
public:
    bool Create(HINSTANCE hInst);
    void Destroy();
    void Show(bool show);
    void Refresh();               // 数据更新后重绘（并重新计算宽度）
    void RepositionIfNeeded();    // 定时检测任务栏几何变化
    void ReassertTopmost();       // 强制回到置顶带最上层（NOTOPMOST→TOPMOST）
    HWND Hwnd() const { return m_hwnd; }
    bool IsVisible() const { return m_hwnd && IsWindowVisible(m_hwnd); }

private:
    struct Segment {
        std::wstring text;
        COLORREF color;
    };

    static LRESULT CALLBACK WndProcThunk(HWND, UINT, WPARAM, LPARAM);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void EnsureTaskbar();         // 任务栏句柄失效时重建窗口
    void RebuildLayout();         // 组装文本、测量宽度、计算位置
    void ApplyPosition(int x, int y, int w, int h);
    void OnPaint();
    void BuildGrid();
    void CreateFontIfNeed();

    HWND m_hwnd = nullptr;
    HINSTANCE m_inst = nullptr;
    HWND m_taskbar = nullptr;
    HWND m_trayNotify = nullptr;
    RECT m_taskbarRect = {};
    RECT m_trayRect = {};
    bool m_embedded = false;

    int m_width = 200;
    int m_height = 30;
    int m_lastX = -9999, m_lastY = -9999, m_lastW = 0, m_lastH = 0;

    HFONT m_font = nullptr;
    std::vector<std::vector<Segment>> m_grid;    // 行 × 列 单元格
    std::vector<int> m_colW;                     // 每列宽度（跨行取最大，保证对齐）
};

extern TaskbarWindow g_taskbar;
