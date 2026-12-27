#pragma once
// ============================================================
// 任务栏显示设置窗口
//
// 从面板"任务栏设置"按钮打开：
//   - 任务栏显示开关、字号
//   - 全部监控项目的勾选、排序（上/下移）、自定义标题
//   - 悬浮详情模板（每行一条，$占位符引用数值）
// ============================================================

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "common.h"

class SettingsWindow {
public:
    bool Create(HINSTANCE hInst);
    void Destroy();
    void Show(bool show = true);
    void RefreshFromConfig();    // 从配置同步全部控件
    HWND Hwnd() const { return m_hwnd; }

private:
    struct Row {
        HWND chk = nullptr;      // 勾选框
        HWND name = nullptr;     // 项目名称标签
        HWND edit = nullptr;     // 标题编辑框
        HWND up = nullptr;       // 上移按钮
        HWND down = nullptr;     // 下移按钮
    };

    static LRESULT CALLBACK WndProcThunk(HWND, UINT, WPARAM, LPARAM);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void CreateControls();
    void CreateFonts();
    void SyncRow(int row);
    void UpdateOddHint();
    void OnCommand(int ctrlId, int notify);
    void MoveItem(int row, int delta);
    void PositionOverlayGrid();          // 额头条网格按排序顺序摆放勾选/上下移按钮
    void MoveOverlayItem(int item, int delta);
    void RefreshModeCombo();             // 重建模式下拉框列表并显示当前模式

    HWND m_hwnd = nullptr;
    HINSTANCE m_inst = nullptr;
    int m_scalePct = 100;
    bool m_syncing = false;      // 同步控件期间抑制 EN_CHANGE

    HFONT m_font = nullptr;      // 常规字体
    HFONT m_fontSmall = nullptr; // 说明文字小字体

    HWND m_chkEnable = nullptr;
    HWND m_chkOverEnable = nullptr;  // 额头读数条开关
    HWND m_chkHoverEnable = nullptr; // 悬浮详情弹窗显示开关
    HWND m_cboMode = nullptr;        // 配置模式下拉框（可选择切换、输入新名保存）
    HWND m_editFont = nullptr;
    HWND m_editPath = nullptr;   // 当前生效的配置文件路径（只读显示）
    HWND m_editLlm = nullptr;    // LLM 服务地址（可编辑）
    Row m_rows[ITEM_COUNT];
    std::vector<HWND> m_ovChks;  // 额头读数条项目勾选框（按规范项索引）
    std::vector<HWND> m_ovUp;    // 额头条上移按钮（按规范项索引）
    std::vector<HWND> m_ovDown;  // 额头条下移按钮（按规范项索引）
    HWND m_editOverAlpha = nullptr;   // 额头条背景不透明度（0-100）
    HWND m_lblOdd = nullptr;
    HWND m_lblHint1 = nullptr;
    HWND m_lblHint2 = nullptr;
    HWND m_lblOvHint = nullptr;   // 额头条说明灰字
    HWND m_lblModeHint = nullptr; // 配置模式说明灰字
    HWND m_editDetail = nullptr;
};

extern SettingsWindow g_settings;
