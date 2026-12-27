#pragma once
// ============================================================
// 历史统计窗口：按天查询累计数据的折线图
//
// 顶部日期下拉选择某天（保留最近 30 天），显示该天合计与两条折线：
//   磁盘每小时读写（MB/h）：蓝=读 红=写
//   CPU/GPU 每小时能量（Wh/h）：橙=CPU 青=GPU
// 底部显示安装以来终身累计。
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

class HistoryWindow {
public:
    bool Create(HINSTANCE hInst);
    void Destroy();
    void Show(bool show = true);
    void RefreshFromData();    // 重建日期列表并刷新（打开时调用）
    void RefreshCharts();      // 数据更新时仅重绘（窗口可见时）
    HWND Hwnd() const { return m_hwnd; }
    bool IsVisible() const { return m_hwnd && IsWindowVisible(m_hwnd); }

private:
    static LRESULT CALLBACK WndProcThunk(HWND, UINT, WPARAM, LPARAM);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void CreateControls();
    void CreateFonts();
    void OnDayChanged();
    void DrawCharts(HDC dc);

    HWND m_hwnd = nullptr;
    HINSTANCE m_inst = nullptr;
    int m_scalePct = 100;

    HFONT m_font = nullptr;
    HFONT m_fontSmall = nullptr;

    HWND m_cboDate = nullptr;
    HWND m_lblDay = nullptr;
    HWND m_lblLife = nullptr;

    // 下拉框顺序为最新在前：m_daySel[i] = g_stats.Days() 下标
    std::vector<int> m_daySel;
    RECT m_diskRect = {};
    RECT m_energyRect = {};
};

extern HistoryWindow g_historyWin;
