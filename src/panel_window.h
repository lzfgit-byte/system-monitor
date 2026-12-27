#pragma once
// ============================================================
// 桌面面板窗口
//
// 上半部分：实时数据，按 CPU/GPU/磁盘/LLM/其他 分组（组标题行 + 三列网格）
// 下半部分：设置（开机自启、刷新间隔、任务栏设置/历史统计按钮）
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

    void OnCommand(int ctrlId);
    void OnTrayMessage(LPARAM lParam);
    void ApplyConfigToControls();
    void CreateControls();
    void CreateFonts();
    void MeasureLayout();         // 创建前实测三列网格宽度

    HWND m_hwnd = nullptr;
    HINSTANCE m_inst = nullptr;
    int m_scalePct = 100;          // DPI 缩放百分比

    // 三列数据网格布局（创建时按字体实测宽度计算，绝对像素）
    int m_clientW = 0;             // 客户区宽度
    int m_clientH = 0;             // 客户区高度（按分组行数累加）
    int m_labelW = 0;              // 标签列宽（三列共用）
    int m_valW[3] = {};            // 每列数值宽（按最坏值文本实测）
    int m_colX[3] = {};            // 每列起点 X

    HFONT m_fontLabel = nullptr;   // 标签字体
    HFONT m_fontValue = nullptr;   // 数值字体

    // 设置控件
    HWND m_chkAutostart = nullptr;
    HWND m_cboInterval = nullptr;
    HWND m_btnSettings = nullptr; // 打开任务栏显示设置窗口
    HWND m_btnHistory = nullptr;  // 打开历史统计窗口
    HWND m_btnClose = nullptr;
    HWND m_btnExit = nullptr;
};

extern PanelWindow g_panel;
