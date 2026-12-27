#include "settings_window.h"
#include "config.h"
#include "collector.h"
#include "taskbar_window.h"
#include "overlay_window.h"
#include "app_version.h"
#include <cwchar>
#include <algorithm>
#include <commdlg.h>

#pragma comment(lib, "comdlg32.lib")

SettingsWindow g_settings;

// ---- 控件 ID ----
static constexpr int ID_ENABLE = 200;
static constexpr int ID_FONT = 201;
static constexpr int ID_CHK_BASE = 210;    // 勾选框：ID_CHK_BASE + 行号
static constexpr int ID_EDIT_BASE = 230;   // 标题编辑框：ID_EDIT_BASE + 行号
static constexpr int ID_UP_BASE = 250;     // 上移按钮：ID_UP_BASE + 行号
static constexpr int ID_DOWN_BASE = 270;   // 下移按钮：ID_DOWN_BASE + 行号
static constexpr int ID_HINT1 = 300;
static constexpr int ID_HINT2 = 301;
static constexpr int ID_DETAIL = 302;
static constexpr int ID_HOVER_ENABLE = 303; // 悬浮详情弹窗显示开关
static constexpr int ID_RESTORE = 310;
static constexpr int ID_CLOSE = 311;
static constexpr int ID_BROWSE = 312;
static constexpr int ID_EXPORT = 313;
static constexpr int ID_LLM_EDIT = 314;
static constexpr int ID_OVER_ENABLE = 315;    // 额头读数条开关
static constexpr int ID_OVER_CHK_BASE = 320;  // 额头项目勾选框：ID_OVER_CHK_BASE + 规范项索引
static constexpr int ID_OVER_ALPHA = 316;     // 额头背景不透明度编辑框
static constexpr int ID_OVER_UP_BASE = 340;   // 额头上移按钮：ID_OVER_UP_BASE + 规范项索引
static constexpr int ID_OVER_DOWN_BASE = 360; // 额头下移按钮：ID_OVER_DOWN_BASE + 规范项索引
static constexpr int ID_MODE_COMBO = 317;     // 配置模式下拉框
static constexpr int ID_MODE_SAVE = 318;      // 保存为模式按钮
static constexpr int ID_MODE_DEL = 319;       // 删除模式按钮

// ---- 布局常量（96 DPI 基准像素，实际使用时按 m_scalePct 缩放）----
// 项目行双列排布（每列 ROWS_PER_COL 行），窗口加宽压矮
static constexpr int CLIENT_W = 720;
static constexpr int CLIENT_H = 830;
static constexpr int X = 16;
static constexpr int COL2_X = 370;          // 第二列起点
static constexpr int ROW_H = 26;
static constexpr int MODE_ROW_Y = 14;       // 配置模式行（新增，置顶）
static constexpr int FIRST_ROW_Y = 94;
static constexpr int ROWS_PER_COL = (ITEM_COUNT + 1) / 2;
static constexpr int ODD_Y = FIRST_ROW_Y + ROWS_PER_COL * ROW_H + 6;
static constexpr int OV_CAP_Y = 386;        // 额头读数条说明
static constexpr int OV_HINT_Y = 406;       // 额头说明灰字行
static constexpr int OV_GRID_Y = 430;       // 额头项目网格起点（4 列 × 5 行，按排序摆放）
static constexpr int OV_ROW_H = 24;
static constexpr int DETAIL_CAP_Y = 550;
static constexpr int DETAIL_EDIT_Y = 614;
static constexpr int LLM_ROW_Y = 720;
static constexpr int PATH_ROW_Y = 752;
static constexpr int BTN_Y = 786;

#define S(v) MulDiv((v), m_scalePct, 100)

// ============================================================
// 创建 / 销毁
// ============================================================

bool SettingsWindow::Create(HINSTANCE hInst) {
    m_inst = hInst;

    HDC dc0 = GetDC(nullptr);
    int dpi = dc0 ? GetDeviceCaps(dc0, LOGPIXELSY) : 96;
    if (dc0) ReleaseDC(nullptr, dc0);
    m_scalePct = static_cast<int>(static_cast<double>(dpi) / 96.0 * 100.0);

    static bool classRegistered = false;
    if (!classRegistered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = WndProcThunk;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = L"MonitorSettingsWindow";
        RegisterClassW(&wc);
        classRegistered = true;
    }

    RECT rc{ 0, 0, S(CLIENT_W), S(CLIENT_H) };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    AdjustWindowRectEx(&rc, style, FALSE, 0);

    m_hwnd = CreateWindowExW(
        0, L"MonitorSettingsWindow", L"任务栏显示设置 版本 " APP_VERSION_W,
        style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hInst, this);

    if (!m_hwnd) return false;

    // Win11 下带标题栏窗口有时创建时不计算非客户区，强制重算框架
    SetWindowPos(m_hwnd, nullptr, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);

    CreateFonts();
    CreateControls();
    RefreshFromConfig();
    return true;
}

void SettingsWindow::Destroy() {
    if (m_font) { DeleteObject(m_font); m_font = nullptr; }
    if (m_fontSmall) { DeleteObject(m_fontSmall); m_fontSmall = nullptr; }
    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
}

void SettingsWindow::Show(bool show) {
    if (!m_hwnd) return;
    ShowWindow(m_hwnd, show ? SW_SHOWNORMAL : SW_HIDE);
    if (show) {
        SetForegroundWindow(m_hwnd);
        SetActiveWindow(m_hwnd);
        // 打开时刷新：创建时的刷新发生在窗口隐藏期，控件（尤其下拉框编辑框文本）
        // 可能未同步；打开时再同步一次，避免显示陈旧状态
        RefreshFromConfig();
    }
}

// ============================================================
// 字体
// ============================================================

void SettingsWindow::CreateFonts() {
    int dpi = MulDiv(96, m_scalePct, 100);

    m_font = CreateFontW(
        -MulDiv(9, dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

    m_fontSmall = CreateFontW(
        -MulDiv(8, dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}

// ============================================================
// 控件创建
// ============================================================

void SettingsWindow::CreateControls() {
    // 配置模式行：下拉框（选择即切换；输入新名称后保存即新建/覆盖）+ 保存/删除
    HWND modeLbl = CreateWindowW(L"STATIC", L"配置模式:",
        WS_CHILD | WS_VISIBLE, S(X), S(MODE_ROW_Y + 3), S(64), S(20),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(modeLbl, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    m_cboMode = CreateWindowW(L"COMBOBOX", L"",
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWN | WS_VSCROLL,
        S(X + 68), S(MODE_ROW_Y), S(220), S(24),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_MODE_COMBO)),
        m_inst, nullptr);
    SendMessageW(m_cboMode, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    HWND modeSave = CreateWindowW(L"BUTTON", L"保存为模式",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        S(X + 296), S(MODE_ROW_Y - 1), S(92), S(26),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_MODE_SAVE)),
        m_inst, nullptr);
    SendMessageW(modeSave, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    HWND modeDel = CreateWindowW(L"BUTTON", L"删除模式",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        S(X + 394), S(MODE_ROW_Y - 1), S(76), S(26),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_MODE_DEL)),
        m_inst, nullptr);
    SendMessageW(modeDel, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    m_lblModeHint = CreateWindowW(L"STATIC",
        L"选择即切换；输入新名称后保存",
        WS_CHILD | WS_VISIBLE, S(X + 478), S(MODE_ROW_Y + 4), S(226), S(16),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(m_lblModeHint, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontSmall), TRUE);

    // 显示开关 + 字号
    m_chkEnable = CreateWindowW(L"BUTTON", L"在任务栏显示读数窗口",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        S(X), S(44), S(220), S(22),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_ENABLE)),
        m_inst, nullptr);
    SendMessageW(m_chkEnable, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    HWND fontLbl = CreateWindowW(L"STATIC", L"字号:",
        WS_CHILD | WS_VISIBLE, S(252), S(46), S(44), S(20),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(fontLbl, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    m_editFont = CreateWindowW(L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | ES_NUMBER | ES_AUTOHSCROLL,
        S(300), S(42), S(52), S(24),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_FONT)),
        m_inst, nullptr);
    SendMessageW(m_editFont, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    // 额头读数条开关（默认隐藏）
    m_chkOverEnable = CreateWindowW(L"BUTTON", L"屏幕额头读数条（置顶显示）",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        S(380), S(44), S(240), S(22),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_OVER_ENABLE)),
        m_inst, nullptr);
    SendMessageW(m_chkOverEnable, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    // 列标题（双列各重复一次）
    struct Caption { const wchar_t* text; int dx; int w; };
    static const Caption kCaptions[] = {
        { L"项目", 26, 104 },
        { L"标题（空=默认）", 134, 134 },
        { L"排序", 272, 60 },
    };
    for (int col = 0; col < 2; ++col) {
        int colX = (col == 0) ? X : COL2_X;
        for (const auto& c : kCaptions) {
            HWND h = CreateWindowW(L"STATIC", c.text,
                WS_CHILD | WS_VISIBLE, S(colX + c.dx), S(74), S(c.w), S(16),
                m_hwnd, nullptr, m_inst, nullptr);
            SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontSmall), TRUE);
        }
    }

    // 项目行：勾选 + 名称 + 标题编辑框 + 上/下移（前一半左列、后一半右列）
    for (int r = 0; r < ITEM_COUNT; ++r) {
        int colX = (r < ROWS_PER_COL) ? X : COL2_X;
        int y = FIRST_ROW_Y + (r % ROWS_PER_COL) * ROW_H;
        Row& row = m_rows[r];

        row.chk = CreateWindowW(L"BUTTON", L"",
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
            S(colX), S(y + 2), S(20), S(20),
            m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CHK_BASE + r)),
            m_inst, nullptr);

        row.name = CreateWindowW(L"STATIC", L"",
            WS_CHILD | WS_VISIBLE, S(colX + 26), S(y), S(104), S(24),
            m_hwnd, nullptr, m_inst, nullptr);
        SendMessageW(row.name, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

        row.edit = CreateWindowW(L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            S(colX + 134), S(y + 1), S(134), S(22),
            m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_EDIT_BASE + r)),
            m_inst, nullptr);
        SendMessageW(row.edit, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

        row.up = CreateWindowW(L"BUTTON", L"↑",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            S(colX + 272), S(y + 1), S(28), S(22),
            m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_UP_BASE + r)),
            m_inst, nullptr);
        SendMessageW(row.up, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

        row.down = CreateWindowW(L"BUTTON", L"↓",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            S(colX + 302), S(y + 1), S(28), S(22),
            m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_DOWN_BASE + r)),
            m_inst, nullptr);
        SendMessageW(row.down, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);
    }

    // 奇数红色提示
    m_lblOdd = CreateWindowW(L"STATIC", L"",
        WS_CHILD | WS_VISIBLE, S(X), S(ODD_Y), S(688), S(20),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(m_lblOdd, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    // 额头读数条：说明 + 背景不透明度 + 项目勾选/排序网格
    HWND ovCap = CreateWindowW(L"STATIC",
        L"额头读数条显示项目:",
        WS_CHILD | WS_VISIBLE, S(X), S(OV_CAP_Y), S(470), S(18),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(ovCap, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    HWND ovAlphaLbl = CreateWindowW(L"STATIC", L"背景不透明度:",
        WS_CHILD | WS_VISIBLE, S(500), S(OV_CAP_Y - 2), S(84), S(20),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(ovAlphaLbl, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    m_editOverAlpha = CreateWindowW(L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | ES_NUMBER | ES_AUTOHSCROLL,
        S(588), S(OV_CAP_Y - 4), S(52), S(24),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_OVER_ALPHA)),
        m_inst, nullptr);
    SendMessageW(m_editOverAlpha, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    m_lblOvHint = CreateWindowW(L"STATIC",
        L"0–100：0 全透明、100 不透明（实时生效）；勾选后在屏幕顶部居中显示、始终置顶；↑/↓ 调整显示顺序",
        WS_CHILD | WS_VISIBLE, S(X), S(OV_HINT_Y), S(688), S(16),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(m_lblOvHint, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontSmall), TRUE);

    // 勾选/上移/下移控件先建在 (0,0)，实际位置由 PositionOverlayGrid 按排序摆放
    m_ovChks.resize(ITEM_COUNT);
    m_ovUp.resize(ITEM_COUNT);
    m_ovDown.resize(ITEM_COUNT);
    for (int i = 0; i < ITEM_COUNT; ++i) {
        m_ovChks[i] = CreateWindowW(L"BUTTON", kTaskItems[i].name,
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
            0, 0, S(110), S(22),
            m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_OVER_CHK_BASE + i)),
            m_inst, nullptr);
        SendMessageW(m_ovChks[i], WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

        m_ovUp[i] = CreateWindowW(L"BUTTON", L"↑",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            0, 0, S(26), S(20),
            m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_OVER_UP_BASE + i)),
            m_inst, nullptr);
        SendMessageW(m_ovUp[i], WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

        m_ovDown[i] = CreateWindowW(L"BUTTON", L"↓",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            0, 0, S(26), S(20),
            m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_OVER_DOWN_BASE + i)),
            m_inst, nullptr);
        SendMessageW(m_ovDown[i], WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);
    }

    // 悬浮详情：显示开关 + 模板说明
    m_chkHoverEnable = CreateWindowW(L"BUTTON", L"显示悬浮内容",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        S(X), S(DETAIL_CAP_Y - 2), S(110), S(22),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_HOVER_ENABLE)),
        m_inst, nullptr);
    SendMessageW(m_chkHoverEnable, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    HWND cap = CreateWindowW(L"STATIC", L"悬浮详细内容（鼠标悬停在任务栏读数上时显示，每行一条）:",
        WS_CHILD | WS_VISIBLE, S(X + 116), S(DETAIL_CAP_Y), S(572), S(18),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(cap, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    m_lblHint1 = CreateWindowW(L"STATIC",
        L"占位符: $cpu $cputemp $cpupower $cpufan $mem $memused $memtotal $down $up",
        WS_CHILD | WS_VISIBLE, S(X), S(DETAIL_CAP_Y + 20), S(688), S(16),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(m_lblHint1, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontSmall), TRUE);

    m_lblHint2 = CreateWindowW(L"STATIC",
        L"$diskusage $diskread $diskwrite $gpu $gpupower $gpufan $vram $gputemp $toks $prefill $state $tokin $tokout",
        WS_CHILD | WS_VISIBLE, S(X), S(DETAIL_CAP_Y + 38), S(688), S(16),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(m_lblHint2, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontSmall), TRUE);

    m_editDetail = CreateWindowW(L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | ES_AUTOHSCROLL,
        S(X), S(DETAIL_EDIT_Y), S(688), S(96),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_DETAIL)),
        m_inst, nullptr);
    SendMessageW(m_editDetail, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    // LLM 服务地址（Strata 本地推理服务的 HTTP 地址；留空 = 不监控生成速度）
    HWND llmLbl = CreateWindowW(L"STATIC", L"LLM 地址:",
        WS_CHILD | WS_VISIBLE, S(X), S(LLM_ROW_Y + 4), S(64), S(20),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(llmLbl, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    m_editLlm = CreateWindowW(L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        S(84), S(LLM_ROW_Y), S(600), S(24),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_LLM_EDIT)),
        m_inst, nullptr);
    SendMessageW(m_editLlm, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    // 配置文件路径行：只读显示 + 浏览（更改保存位置）+ 导出（另存副本）
    HWND pathLbl = CreateWindowW(L"STATIC", L"配置文件:",
        WS_CHILD | WS_VISIBLE, S(X), S(PATH_ROW_Y + 4), S(64), S(20),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(pathLbl, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    m_editPath = CreateWindowW(L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | ES_READONLY | ES_AUTOHSCROLL,
        S(84), S(PATH_ROW_Y), S(400), S(24),
        m_hwnd, nullptr, m_inst, nullptr);
    SendMessageW(m_editPath, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    HWND browse = CreateWindowW(L"BUTTON", L"浏览...",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        S(492), S(PATH_ROW_Y), S(62), S(24),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BROWSE)),
        m_inst, nullptr);
    SendMessageW(browse, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    HWND exportBtn = CreateWindowW(L"BUTTON", L"导出...",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        S(560), S(PATH_ROW_Y), S(56), S(24),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_EXPORT)),
        m_inst, nullptr);
    SendMessageW(exportBtn, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    // 按钮
    HWND restore = CreateWindowW(L"BUTTON", L"恢复默认",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        S(X), S(BTN_Y), S(100), S(28),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_RESTORE)),
        m_inst, nullptr);
    SendMessageW(restore, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    HWND close = CreateWindowW(L"BUTTON", L"关闭",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        S(620), S(BTN_Y), S(84), S(28),
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CLOSE)),
        m_inst, nullptr);
    SendMessageW(close, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);
}

// ============================================================
// 配置同步
// ============================================================

void SettingsWindow::SyncRow(int row) {
    const AppConfig& cfg = Config::Get();
    if (row < 0 || row >= static_cast<int>(cfg.itemOrder.size())) return;
    int item = cfg.itemOrder[row];
    Row& r = m_rows[row];

    SendMessageW(r.chk, BM_SETCHECK, cfg.itemSelected[item] ? BST_CHECKED : BST_UNCHECKED, 0);
    SetWindowTextW(r.name, kTaskItems[item].name);
    SetWindowTextW(r.edit, cfg.itemLabels[item].c_str());
    EnableWindow(r.up, row > 0);
    EnableWindow(r.down, row + 1 < static_cast<int>(cfg.itemOrder.size()));
}

void SettingsWindow::RefreshFromConfig() {
    const AppConfig& cfg = Config::Get();
    m_syncing = true;

    RefreshModeCombo();

    SendMessageW(m_chkEnable, BM_SETCHECK, cfg.taskbar_enabled ? BST_CHECKED : BST_UNCHECKED, 0);

    SendMessageW(m_chkHoverEnable, BM_SETCHECK, cfg.hover_detail_enabled ? BST_CHECKED : BST_UNCHECKED, 0);

    SendMessageW(m_chkOverEnable, BM_SETCHECK, cfg.overlay_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    for (int i = 0; i < ITEM_COUNT; ++i) {
        uint8_t sel = (i < static_cast<int>(cfg.overlay_selected.size())) ? cfg.overlay_selected[i] : 0;
        SendMessageW(m_ovChks[i], BM_SETCHECK, sel ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    wchar_t abuf[8];
    swprintf(abuf, 8, L"%d", cfg.overlay_bg_alpha_pct);
    SetWindowTextW(m_editOverAlpha, abuf);
    PositionOverlayGrid();

    wchar_t buf[16];
    swprintf(buf, 16, L"%d", cfg.taskbar_font_size);
    SetWindowTextW(m_editFont, buf);

    for (int r = 0; r < ITEM_COUNT; ++r) SyncRow(r);

    std::wstring detail;
    for (size_t i = 0; i < cfg.detailLines.size(); ++i) {
        if (i) detail += L"\r\n";
        detail += cfg.detailLines[i];
    }
    SetWindowTextW(m_editDetail, detail.c_str());

    SetWindowTextW(m_editLlm, cfg.llm_api_url.c_str());

    SetWindowTextW(m_editPath, Config::ConfigPath().c_str());

    m_syncing = false;
    UpdateOddHint();
}

void SettingsWindow::UpdateOddHint() {
    const AppConfig& cfg = Config::Get();
    int n = 0;
    for (uint8_t s : cfg.itemSelected) {
        if (s) ++n;
    }
    SetWindowTextW(m_lblOdd,
        (n % 2) ? L"已勾选奇数项：末尾一项不会显示在任务栏上" : L"");
}

// ============================================================
// 命令处理
// ============================================================

void SettingsWindow::MoveItem(int row, int delta) {
    AppConfig& cfg = Config::Get();
    int target = row + delta;
    if (target < 0 || target >= static_cast<int>(cfg.itemOrder.size())) return;
    std::swap(cfg.itemOrder[row], cfg.itemOrder[target]);
    Config::Save();
    RefreshFromConfig();
    if (cfg.taskbar_enabled) g_taskbar.Refresh();
}

// 额头条网格按 overlay_order 摆放；勾选框/上下移按钮随槽位移动
void SettingsWindow::PositionOverlayGrid() {
    const AppConfig& cfg = Config::Get();
    for (int s = 0; s < ITEM_COUNT; ++s) {
        int item = cfg.overlay_order[s];
        int col = s / 5, row = s % 5;
        int x = S(X + col * 170);
        int y = S(OV_GRID_Y + row * OV_ROW_H);
        MoveWindow(m_ovChks[item], x, y, S(110), S(22), TRUE);
        MoveWindow(m_ovUp[item], x + S(114), y + S(1), S(26), S(20), TRUE);
        MoveWindow(m_ovDown[item], x + S(142), y + S(1), S(26), S(20), TRUE);
        EnableWindow(m_ovUp[item], s > 0);
        EnableWindow(m_ovDown[item], s + 1 < static_cast<int>(cfg.overlay_order.size()));
    }
}

void SettingsWindow::MoveOverlayItem(int item, int delta) {
    AppConfig& cfg = Config::Get();
    int pos = -1;
    for (int i = 0; i < static_cast<int>(cfg.overlay_order.size()); ++i) {
        if (cfg.overlay_order[i] == item) { pos = i; break; }
    }
    int target = pos + delta;
    if (pos < 0 || target < 0 || target >= static_cast<int>(cfg.overlay_order.size())) return;
    std::swap(cfg.overlay_order[pos], cfg.overlay_order[target]);
    Config::Save();
    RefreshFromConfig();
    if (cfg.overlay_enabled) g_overlay.Refresh();
}

// 空名称保存时自动编号：找第一个未被占用的"模式N"
static std::wstring AutoModeName() {
    std::vector<std::wstring> modes = Config::ListModes();
    for (int i = 1; ; ++i) {
        std::wstring cand = L"模式" + std::to_wstring(i);
        bool used = false;
        for (const auto& m : modes) {
            if (m == cand) { used = true; break; }
        }
        if (!used) return cand;
    }
}

// 读取下拉框当前表达的模式名。preferList=true 时先读选中列表项：
// CBN_SELCHANGE 到达时编辑框文本可能尚未同步（甚至为空），列表选择才是可靠来源；
// preferList=false（保存/删除）时先读编辑框文本（用户手动输入的新名称），
// 编辑框为空时回退到选中项
static std::wstring ComboModeName(HWND combo, bool preferList) {
    wchar_t edit[128] = {};
    GetWindowTextW(combo, edit, 128);
    wchar_t item[128] = {};
    int sel = static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0));
    if (sel >= 0) {
        SendMessageW(combo, CB_GETLBTEXT, sel, reinterpret_cast<LPARAM>(item));
    }
    if (preferList) {
        if (item[0]) return item;
        return edit;
    }
    if (edit[0]) return edit;
    return item;
}

// 重建模式下拉框：列出全部模式文件；编辑框显示当前模式名（在列表中则选中）
void SettingsWindow::RefreshModeCombo() {
    // CB_SETCURSEL 等可能触发 CBN_SELCHANGE 通知，用同步标志屏蔽级联
    bool wasSyncing = m_syncing;
    m_syncing = true;
    SendMessageW(m_cboMode, CB_RESETCONTENT, 0, 0);
    std::vector<std::wstring> modes = Config::ListModes();
    for (const auto& m : modes) {
        SendMessageW(m_cboMode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m.c_str()));
    }
    const std::wstring& active = Config::Get().activeMode;
    int sel = -1;
    for (size_t i = 0; i < modes.size(); ++i) {
        if (modes[i] == active) { sel = static_cast<int>(i); break; }
    }
    if (sel >= 0) {
        SendMessageW(m_cboMode, CB_SETCURSEL, sel, 0);
        // CB_SETCURSEL 不保证同步编辑框文本（窗口隐藏期尤其如此），显式写入
        SetWindowTextW(m_cboMode, active.c_str());
    } else {
        SetWindowTextW(m_cboMode, active.c_str());
    }
    m_syncing = wasSyncing;
}

void SettingsWindow::OnCommand(int ctrlId, int notify) {
    AppConfig& cfg = Config::Get();

    // 配置模式：下拉框选择即切换
    if (ctrlId == ID_MODE_COMBO && notify == CBN_SELCHANGE && !m_syncing) {
        std::wstring name = ComboModeName(m_cboMode, true);
        if (Config::SwitchMode(name)) OnModeSwitched();
        return;
    }

    // 当前配置保存为模式（同名覆盖；名称为空时自动编号）
    if (ctrlId == ID_MODE_SAVE) {
        std::wstring name = ComboModeName(m_cboMode, false);
        size_t a = 0, b = name.size();
        while (a < b && (name[a] == L' ' || name[a] == L'\t')) ++a;
        while (b > a && (name[b - 1] == L' ' || name[b - 1] == L'\t')) --b;
        name = name.substr(a, b - a);
        if (name.empty()) name = AutoModeName();
        Config::SaveMode(name);
        RefreshModeCombo();
        return;
    }

    // 删除与下拉框文本同名的模式
    if (ctrlId == ID_MODE_DEL) {
        std::wstring name = ComboModeName(m_cboMode, false);
        Config::DeleteMode(name);
        RefreshModeCombo();
        return;
    }

    if (ctrlId == ID_ENABLE) {
        cfg.taskbar_enabled = (SendMessageW(m_chkEnable, BM_GETCHECK, 0, 0) == BST_CHECKED);
        Config::Save();
        OnConfigChanged();
        return;
    }

    // 额头读数条开关
    if (ctrlId == ID_OVER_ENABLE) {
        cfg.overlay_enabled = (SendMessageW(m_chkOverEnable, BM_GETCHECK, 0, 0) == BST_CHECKED);
        Config::Save();
        OnConfigChanged();
        return;
    }

    // 悬浮详情弹窗显示/隐藏（关闭时立即隐藏当前已显示的弹窗）
    if (ctrlId == ID_HOVER_ENABLE) {
        cfg.hover_detail_enabled = (SendMessageW(m_chkHoverEnable, BM_GETCHECK, 0, 0) == BST_CHECKED);
        Config::Save();
        if (!cfg.hover_detail_enabled) g_hover.Hide();
        return;
    }

    // 额头读数条项目勾选
    if (ctrlId >= ID_OVER_CHK_BASE && ctrlId < ID_OVER_CHK_BASE + ITEM_COUNT) {
        int idx = ctrlId - ID_OVER_CHK_BASE;
        cfg.overlay_selected[idx] =
            (SendMessageW(m_ovChks[idx], BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
        Config::Save();
        if (cfg.overlay_enabled) g_overlay.Refresh();
        return;
    }

    // 额头背景不透明度
    if (ctrlId == ID_OVER_ALPHA && notify == EN_CHANGE && !m_syncing) {
        wchar_t buf[8] = {};
        GetWindowTextW(m_editOverAlpha, buf, 8);
        int v = _wtoi(buf);
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        cfg.overlay_bg_alpha_pct = v;
        Config::Save();
        if (cfg.overlay_enabled) g_overlay.Refresh();
        return;
    }

    // 额头条排序
    if (ctrlId >= ID_OVER_UP_BASE && ctrlId < ID_OVER_UP_BASE + ITEM_COUNT) {
        MoveOverlayItem(ctrlId - ID_OVER_UP_BASE, -1);
        return;
    }
    if (ctrlId >= ID_OVER_DOWN_BASE && ctrlId < ID_OVER_DOWN_BASE + ITEM_COUNT) {
        MoveOverlayItem(ctrlId - ID_OVER_DOWN_BASE, +1);
        return;
    }

    if (ctrlId == ID_FONT && notify == EN_CHANGE && !m_syncing) {
        wchar_t buf[16] = {};
        GetWindowTextW(m_editFont, buf, 16);
        int v = _wtoi(buf);
        if (v >= 10 && v <= 28) {
            cfg.taskbar_font_size = v;
            Config::Save();
            g_taskbar.RecreateFont();
        }
        return;
    }

    // 项目勾选
    if (ctrlId >= ID_CHK_BASE && ctrlId < ID_CHK_BASE + ITEM_COUNT) {
        int row = ctrlId - ID_CHK_BASE;
        if (row < static_cast<int>(cfg.itemOrder.size())) {
            int item = cfg.itemOrder[row];
            cfg.itemSelected[item] =
                (SendMessageW(m_rows[row].chk, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
            Config::Save();
            UpdateOddHint();
            if (cfg.taskbar_enabled) g_taskbar.Refresh();
        }
        return;
    }

    // 自定义标题
    if (ctrlId >= ID_EDIT_BASE && ctrlId < ID_EDIT_BASE + ITEM_COUNT &&
        notify == EN_CHANGE && !m_syncing) {
        int row = ctrlId - ID_EDIT_BASE;
        if (row < static_cast<int>(cfg.itemOrder.size())) {
            int item = cfg.itemOrder[row];
            wchar_t buf[128] = {};
            GetWindowTextW(m_rows[row].edit, buf, 128);
            cfg.itemLabels[item] = buf;
            Config::Save();
            if (cfg.taskbar_enabled) g_taskbar.Refresh();
        }
        return;
    }

    // 排序
    if (ctrlId >= ID_UP_BASE && ctrlId < ID_UP_BASE + ITEM_COUNT) {
        MoveItem(ctrlId - ID_UP_BASE, -1);
        return;
    }
    if (ctrlId >= ID_DOWN_BASE && ctrlId < ID_DOWN_BASE + ITEM_COUNT) {
        MoveItem(ctrlId - ID_DOWN_BASE, +1);
        return;
    }

    // 悬浮详情模板
    if (ctrlId == ID_DETAIL && notify == EN_CHANGE && !m_syncing) {
        int len = GetWindowTextLengthW(m_editDetail);
        std::wstring text(static_cast<size_t>(len) + 1, L'\0');
        GetWindowTextW(m_editDetail, &text[0], len + 1);

        // 统一行尾后按行拆分
        std::wstring norm;
        norm.reserve(text.size());
        for (wchar_t c : text) {
            if (c != L'\r') norm.push_back(c);
        }
        cfg.detailLines.clear();
        size_t start = 0;
        while (true) {
            size_t pos = norm.find(L'\n', start);
            if (pos == std::wstring::npos) {
                cfg.detailLines.push_back(norm.substr(start));
                break;
            }
            cfg.detailLines.push_back(norm.substr(start, pos - start));
            start = pos + 1;
        }
        if (cfg.detailLines.size() > 32) cfg.detailLines.resize(32);
        Config::Save();
        if (g_hover.IsVisible()) g_hover.RefreshContent(g_taskbar.Hwnd());
        return;
    }

    // LLM 服务地址
    if (ctrlId == ID_LLM_EDIT && notify == EN_CHANGE && !m_syncing) {
        wchar_t buf[512] = {};
        GetWindowTextW(m_editLlm, buf, 512);
        // 去除首尾空白
        size_t a = 0, b = wcslen(buf);
        while (a < b && (buf[a] == L' ' || buf[a] == L'\t')) ++a;
        while (b > a && (buf[b - 1] == L' ' || buf[b - 1] == L'\t')) --b;
        cfg.llm_api_url.assign(buf + a, b - a);
        Config::Save();   // 采集线程每轮读取配置，立即生效
        return;
    }

    if (ctrlId == ID_BROWSE || ctrlId == ID_EXPORT) {
        wchar_t file[MAX_PATH] = {};
        lstrcpynW(file, ctrlId == ID_BROWSE ? L"config.ini" : L"config_export.ini", MAX_PATH);
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = m_hwnd;
        ofn.lpstrFilter = L"配置文件 (*.ini)\0*.ini\0所有文件 (*.*)\0*.*\0\0";
        ofn.lpstrFile = file;
        ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
        if (GetSaveFileNameW(&ofn)) {
            if (ctrlId == ID_BROWSE) {
                Config::SetPath(file);   // 写引导文件并立即保存到新的位置
                RefreshFromConfig();
            } else {
                Config::SaveAs(file);   // 导出副本，不改变生效路径
            }
        }
        return;
    }

    if (ctrlId == ID_RESTORE) {
        Config::ResetTaskbarItems();
        Config::Save();
        RefreshFromConfig();
        OnConfigChanged();
        return;
    }

    if (ctrlId == ID_CLOSE) {
        ShowWindow(m_hwnd, SW_HIDE);
        return;
    }
}

// ============================================================
// 窗口过程
// ============================================================

LRESULT CALLBACK SettingsWindow::WndProcThunk(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    auto* self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) return self->WndProc(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT SettingsWindow::WndProc(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        return 1;

    case WM_COMMAND:
        OnCommand(LOWORD(wp), HIWORD(wp));
        return 0;

    case WM_CLOSE:
        ShowWindow(m_hwnd, SW_HIDE);
        return 0;

    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wp);
        HWND ctrl = reinterpret_cast<HWND>(lp);
        if (ctrl == m_lblOdd) {
            SetTextColor(dc, RGB(210, 30, 30));   // 奇数提示红字
        } else if (ctrl == m_lblHint1 || ctrl == m_lblHint2 ||
                   ctrl == m_lblOvHint || ctrl == m_lblModeHint) {
            SetTextColor(dc, RGB(120, 120, 120)); // 说明灰字
        } else {
            SetTextColor(dc, RGB(0, 0, 0));
        }
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
    }
    }

    return DefWindowProcW(m_hwnd, msg, wp, lp);
}
