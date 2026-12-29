#pragma once
// ============================================================
// 任务栏读数窗口
//
// 嵌入任务栏（Shell_TrayWnd）的透明子窗口，覆盖在托盘区（TrayNotifyWnd）左侧；
// SetParent 失败时退回顶层悬浮置顶。子窗口随任务栏一起被 DWM 合成，开始菜单
// 打开时不会被任务栏压住（悬浮置顶方案会被压住且窗口级操作拉不回，实测）。
// 逐像素 Alpha（UpdateLayeredWindow）实现透明：整块矩形都接收鼠标命中
// （色键方案透明像素会让鼠标穿透，右键触发范围只剩文字像素）。
// 白色文字，借鉴 TrafficMonitor 的两行紧凑样式。勾选项按用户自定义顺序每 2 个自动分一列（上/下），
// 列宽跨行取最大值保证垂直对齐；标题可自定义；奇数个时末位多余一项不显示。
// 鼠标悬停时弹出详情窗口，内容为用户自定义模板（$占位符展开）。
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
    void ReassertTopmost();       // 被任务栏压住时抬回置顶带顶部（仅在必要时）
    void RecreateFont();          // 字号变更后重建字体并重排
    void UpdateHover();           // 定时检测鼠标是否悬停在读数上，控制详情窗口
    bool IsTaskbarVisible() const; // 任务栏自身是否处于显示状态（读窗显隐的依据）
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
    void UpdateTaskbarVisibility();    // 任务栏不显示时隐藏读窗（恢复显示后再显示）
    void RebuildLayout();         // 组装文本、测量宽度、计算位置
    COLORREF ComputeTextColor() const; // 按任务栏背景亮度决定文字颜色（浅底深字/深底白字）
    void ApplyPosition(int x, int y, int w, int h);
    void Render();
    void BuildGrid();
    void CreateFontIfNeed();
    bool IsCoveredByTaskbar() const;  // Z 序判断读窗是否被任务栏压在下面

    HWND m_hwnd = nullptr;
    HINSTANCE m_inst = nullptr;
    HWND m_taskbar = nullptr;
    HWND m_trayNotify = nullptr;
    RECT m_taskbarRect = {};
    RECT m_trayRect = {};
    bool m_embedded = false;
    bool m_tbHidden = false;      // 因任务栏不显示而隐藏（任务栏恢复显示后恢复）

    int m_width = 200;
    int m_height = 30;
    int m_lastX = -9999, m_lastY = -9999, m_lastW = 0, m_lastH = 0;

    HFONT m_font = nullptr;
    std::vector<std::vector<Segment>> m_grid;    // 行 × 列 单元格
    std::vector<int> m_colW;                     // 每列宽度（跨行取最大，保证对齐）

    // 逐像素 Alpha 渲染资源（与悬浮详情窗同方案）
    HDC m_memdc = nullptr;
    HBITMAP m_dib = nullptr;
    void* m_bits = nullptr;
    // 覆盖率遮罩：不透明黑底上以白字写字，预乘结果即覆盖率，用于精确抗锯齿合成
    HDC m_maskdc = nullptr;
    HBITMAP m_maskdib = nullptr;
    void* m_maskbits = nullptr;
    int m_w = 0, m_h = 0;
};

// ============================================================
// 悬浮详情窗口：鼠标悬停在任务栏读数上时，展示用户自定义模板内容
// 逐像素 Alpha（UpdateLayeredWindow）实现深色半透明底，不拦截鼠标
// ============================================================

class HoverWindow {
public:
    bool Create(HINSTANCE hInst);
    void Destroy();
    void ShowNear(HWND anchor);       // 未显示时在锚点窗口上方渲染并显示
    void RefreshContent(HWND anchor); // 已显示时重渲染（数据更新后调用）
    void Hide();
    bool IsVisible() const { return m_hwnd && IsWindowVisible(m_hwnd); }

private:
    static LRESULT CALLBACK WndProcThunk(HWND, UINT, WPARAM, LPARAM);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);
    void Render(HWND anchor);

    HWND m_hwnd = nullptr;
    HFONT m_font = nullptr;
    HBITMAP m_dib = nullptr;
    HDC m_memdc = nullptr;
    void* m_bits = nullptr;
    int m_w = 0, m_h = 0;
};

extern TaskbarWindow g_taskbar;
extern HoverWindow g_hover;
