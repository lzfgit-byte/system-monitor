#pragma once
// ============================================================
// 桌面面板窗口
//
// 上半部分：实时数据（CPU/内存/网速/磁盘/GPU/温度）
// 中部：CPU 与网速历史曲线（最近 2 分钟）
// 下半部分：设置（任务栏显示项、开机自启、刷新间隔）
// 关闭按钮隐藏到托盘，退出按钮结束程序。
// ============================================================

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

class PanelWindow {
public:
    bool Create(HINSTANCE hInst);
    void Show(bool show = true);
    void RefreshValues();          // 数据更新后刷新显示
    HWND Hwnd() const { return m_hwnd; }

private:
    static LRESULT CALLBACK WndProcThunk(HWND, UINT, WPARAM, LPARAM);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void DrawGraphs(HDC dc);
    void OnCommand(int ctrlId);
    void OnTrayMessage(LPARAM lParam);
    void ApplyConfigToControls();
    void UpdateOddHint();         // 按当前选择刷新奇数红色提示
    void CreateControls();
    void CreateFonts();

    HWND m_hwnd = nullptr;
    HINSTANCE m_inst = nullptr;
    int m_scalePct = 100;          // DPI 缩放百分比

    HFONT m_fontLabel = nullptr;   // 标签字体
    HFONT m_fontValue = nullptr;   // 数值字体
    HFONT m_fontCaption = nullptr; // 曲线说明字体

    // 设置控件
    HWND m_chkTaskbar = nullptr;
    HWND m_chkDown = nullptr;
    HWND m_chkUp = nullptr;
    HWND m_chkCpu = nullptr;
    HWND m_chkMem = nullptr;
    HWND m_chkDiskRead = nullptr;
    HWND m_chkDiskWrite = nullptr;
    HWND m_chkGpu = nullptr;
    HWND m_chkVram = nullptr;
    HWND m_chkCpuTemp = nullptr;
    HWND m_chkGpuTemp = nullptr;
    HWND m_chkAutostart = nullptr;
    HWND m_lblOdd = nullptr;      // 奇数红色提示标签
    HWND m_cboInterval = nullptr;
    HWND m_btnClose = nullptr;
    HWND m_btnExit = nullptr;

    // 曲线区域
    RECT m_cpuGraphRect = {};
    RECT m_netGraphRect = {};
};

extern PanelWindow g_panel;
