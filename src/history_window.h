#pragma once
// ============================================================
// 历史统计窗口：最近 30 天的每日柱状图
//
// 横轴为日期（升序，最多 30 天），三幅分组柱状图（柱顶标注实际数值）：
//   磁盘每日读写（GB/天）：蓝=读 红=写
//   CPU/GPU 每日能量（Wh/天）：橙=CPU 青=GPU
//   LLM 每日 token：紫=输入 绿=输出
// 底部显示安装以来终身累计。统计粒度只到天（无小时级）。
// ============================================================

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

class HistoryWindow {
public:
    bool Create(HINSTANCE hInst);
    void Destroy();
    void Show(bool show = true);
    void RefreshCharts();      // 数据更新/打开时重绘
    HWND Hwnd() const { return m_hwnd; }
    bool IsVisible() const { return m_hwnd && IsWindowVisible(m_hwnd); }

private:
    static LRESULT CALLBACK WndProcThunk(HWND, UINT, WPARAM, LPARAM);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void CreateControls();
    void CreateFonts();
    void DrawCharts(HDC dc);

    HWND m_hwnd = nullptr;
    HINSTANCE m_inst = nullptr;
    int m_scalePct = 100;

    HFONT m_font = nullptr;
    HFONT m_fontSmall = nullptr;

    HWND m_lblLife = nullptr;
    RECT m_diskRect = {};
    RECT m_energyRect = {};
    RECT m_tokenRect = {};
};

extern HistoryWindow g_historyWin;