#include "config.h"
#include "common.h"
#include <windows.h>
#include <string>
#include <vector>
#include <algorithm>

static AppConfig g_config;
static std::wstring g_path;   // 当前生效的配置文件路径（空 = 用默认值）

AppConfig& Config::Get() {
    return g_config;
}

std::wstring Config::ConfigPath() {
    if (!g_path.empty()) return g_path;
    return AppDataDir() + L"\\config.ini";
}

// 引导文件：默认目录下的 config_path.txt，记录自定义配置文件路径
static std::wstring BootstrapPath() {
    return AppDataDir() + L"\\config_path.txt";
}

static std::wstring TrimWhitespace(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) ++a;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) --b;
    return s.substr(a, b - a);
}

static void EnsureDirForFile(const std::wstring& path) {
    size_t pos = path.find_last_of(L'\\');
    if (pos == std::wstring::npos) return;
    CreateDirectoryW(path.substr(0, pos).c_str(), nullptr);
}

static void SaveTo(const std::wstring& path);   // 定义在 Save 之后
static void ParseConfigFile();                  // 定义在 Load 之后

// ---- INI 读取 ----

static int ReadInt(LPCWSTR section, LPCWSTR key, int def) {
    return GetPrivateProfileIntW(section, key, def, Config::ConfigPath().c_str());
}

static bool ReadBool(LPCWSTR section, LPCWSTR key, bool def) {
    return ReadInt(section, key, def ? 1 : 0) != 0;
}

static std::wstring ReadString(LPCWSTR section, LPCWSTR key, LPCWSTR def) {
    wchar_t buf[1024] = {};
    GetPrivateProfileStringW(section, key, def, buf, 1024, Config::ConfigPath().c_str());
    return buf;
}

// 解析逗号分隔的项目 ID 列表为规范项索引
static std::vector<int> ParseIdList(const std::wstring& s) {
    std::vector<int> out;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t comma = s.find(L',', pos);
        std::wstring token = (comma == std::wstring::npos)
            ? s.substr(pos) : s.substr(pos, comma - pos);
        // 去除首尾空白
        size_t a = 0, b = token.size();
        while (a < b && (token[a] == L' ' || token[a] == L'\t')) ++a;
        while (b > a && (token[b - 1] == L' ' || token[b - 1] == L'\t')) --b;
        token = token.substr(a, b - a);
        if (!token.empty()) {
            int idx = FindTaskItemById(token);
            if (idx >= 0) out.push_back(idx);
        }
        if (comma == std::wstring::npos) break;
        pos = comma + 1;
    }
    return out;
}

// 默认勾选：下载/上传/CPU/内存
static void SetDefaultSelection(std::vector<uint8_t>& sel) {
    sel.assign(ITEM_COUNT, 0);
    sel[ITEM_DOWN] = 1;
    sel[ITEM_UP] = 1;
    sel[ITEM_CPU] = 1;
    sel[ITEM_MEM] = 1;
}

void Config::Load() {
    // 解析配置文件路径：引导文件优先（其目录必须存在，否则回退默认）
    g_path.clear();
    HANDLE hb = CreateFileW(BootstrapPath().c_str(), GENERIC_READ, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hb != INVALID_HANDLE_VALUE) {
        wchar_t buf[512] = {};
        DWORD got = 0;
        ReadFile(hb, buf, sizeof(buf) - sizeof(wchar_t), &got, nullptr);
        CloseHandle(hb);
        buf[got / sizeof(wchar_t)] = L'\0';
        std::wstring p = TrimWhitespace(buf);
        if (!p.empty()) {
            size_t pos = p.find_last_of(L'\\');
            if (pos != std::wstring::npos &&
                GetFileAttributesW(p.substr(0, pos).c_str()) != INVALID_FILE_ATTRIBUTES) {
                g_path = p;
            }
        }
    }
    if (g_path.empty()) g_path = AppDataDir() + L"\\config.ini";

    ParseConfigFile();
}

// 从当前生效路径（ConfigPath()）解析全部配置项
static void ParseConfigFile() {
    g_config.refresh_interval_ms = ReadInt(L"general", L"refresh_interval_ms", 1000);
    if (g_config.refresh_interval_ms < 200) g_config.refresh_interval_ms = 200;
    if (g_config.refresh_interval_ms > 10000) g_config.refresh_interval_ms = 10000;

    g_config.taskbar_enabled = ReadBool(L"taskbar", L"enabled", true);
    g_config.taskbar_font_size = ReadInt(L"taskbar", L"font_size", 15);
    if (g_config.taskbar_font_size < 10) g_config.taskbar_font_size = 10;
    if (g_config.taskbar_font_size > 28) g_config.taskbar_font_size = 28;

    g_config.autostart = ReadBool(L"general", L"autostart", false);
    g_config.cpu_temp_sidecar = ReadBool(L"general", L"cpu_temp_sidecar", true);
    g_config.show_panel_on_start = ReadBool(L"general", L"show_panel_on_start", true);
    g_config.llm_api_url = ReadString(L"llm", L"api_url", L"http://127.0.0.1:8080");

    // ---- 任务栏显示项：顺序 + 勾选 ----
    std::wstring orderStr = ReadString(L"taskbar", L"order", L"");
    std::vector<int> order;
    std::vector<uint8_t> sel;

    if (!orderStr.empty()) {
        // 新格式
        order = ParseIdList(orderStr);
        std::wstring shownStr = ReadString(L"taskbar", L"shown", L"");
        SetDefaultSelection(sel);
        if (!shownStr.empty()) {
            sel.assign(ITEM_COUNT, 0);
            for (int idx : ParseIdList(shownStr)) sel[idx] = 1;
        }
    } else {
        // 旧格式迁移：item_* 布尔勾选
        struct LegacyKey { const wchar_t* id; const wchar_t* key; bool def; };
        static const LegacyKey kLegacy[] = {
            { L"down",      L"item_down",      true },
            { L"up",        L"item_up",        true },
            { L"cpu",       L"item_cpu",       true },
            { L"cputemp",   L"item_cpu_temp",  false },
            { L"mem",       L"item_mem",       true },
            { L"diskread",  L"item_disk_read", false },
            { L"diskwrite", L"item_disk_write", false },
            { L"gpu",       L"item_gpu",       false },
            { L"vram",      L"item_vram",      false },
            { L"gputemp",   L"item_gpu_temp",  false },
        };
        sel.assign(ITEM_COUNT, 0);
        for (const auto& lk : kLegacy) {
            int idx = FindTaskItemById(lk.id);
            if (idx >= 0 && ReadBool(L"taskbar", lk.key, lk.def)) sel[idx] = 1;
        }
        // 已勾选项排前面（保持旧版展示顺序），未勾选项随后补上
        for (const auto& lk : kLegacy) {
            int idx = FindTaskItemById(lk.id);
            if (idx >= 0 && sel[idx]) order.push_back(idx);
        }
    }

    // 规范化顺序：去重、过滤非法项，缺失项按规范顺序补齐（保证全部项目都可排序）
    g_config.itemOrder.clear();
    std::vector<bool> seen(ITEM_COUNT, false);
    for (int idx : order) {
        if (idx >= 0 && idx < ITEM_COUNT && !seen[idx]) {
            seen[idx] = true;
            g_config.itemOrder.push_back(idx);
        }
    }
    for (int i = 0; i < ITEM_COUNT; ++i) {
        if (!seen[i]) g_config.itemOrder.push_back(i);
    }
    if (sel.size() != ITEM_COUNT) SetDefaultSelection(sel);
    g_config.itemSelected = sel;

    // ---- 自定义标题 ----
    g_config.itemLabels.assign(ITEM_COUNT, L"");
    for (int i = 0; i < ITEM_COUNT; ++i) {
        g_config.itemLabels[i] = ReadString(L"labels", kTaskItems[i].id, L"");
    }

    // ---- 悬浮详情模板 ----
    g_config.hover_detail_enabled = ReadBool(L"detail", L"enabled", true);
    int n = ReadInt(L"detail", L"lines", -1);
    if (n < 0) {
        g_config.detailLines = DefaultDetailTemplate();
    } else {
        if (n > 32) n = 32;
        g_config.detailLines.clear();
        for (int i = 1; i <= n; ++i) {
            std::wstring key = L"line_" + std::to_wstring(i);
            g_config.detailLines.push_back(ReadString(L"detail", key.c_str(), L""));
        }
    }

    // ---- 额头读数条 ----
    g_config.overlay_enabled = ReadBool(L"overlay", L"enabled", false);
    g_config.overlay_selected.assign(ITEM_COUNT, 0);
    std::wstring ovShown = ReadString(L"overlay", L"shown", L"");
    if (!ovShown.empty()) {
        for (int idx : ParseIdList(ovShown)) {
            if (idx >= 0 && idx < ITEM_COUNT) g_config.overlay_selected[idx] = 1;
        }
    } else {
        // 首次加载默认勾选 CPU 温度/GPU 温度/显存等（贴近截图样式）
        static const wchar_t* const kDefOv[] = { L"cpu", L"cputemp", L"gpu", L"gputemp", L"vram" };
        for (const wchar_t* id : kDefOv) {
            int idx = FindTaskItemById(id);
            if (idx >= 0) g_config.overlay_selected[idx] = 1;
        }
    }
    // 显示顺序：缺省按规范顺序；非法/重复项过滤后补齐
    g_config.overlay_order.clear();
    std::vector<bool> seenOv(ITEM_COUNT, false);
    std::wstring ovOrder = ReadString(L"overlay", L"order", L"");
    if (!ovOrder.empty()) {
        for (int idx : ParseIdList(ovOrder)) {
            if (idx >= 0 && idx < ITEM_COUNT && !seenOv[idx]) {
                seenOv[idx] = true;
                g_config.overlay_order.push_back(idx);
            }
        }
    }
    for (int i = 0; i < ITEM_COUNT; ++i) {
        if (!seenOv[i]) g_config.overlay_order.push_back(i);
    }
    g_config.overlay_bg_alpha_pct = ReadInt(L"overlay", L"alpha_pct", 70);
    if (g_config.overlay_bg_alpha_pct < 0) g_config.overlay_bg_alpha_pct = 0;
    if (g_config.overlay_bg_alpha_pct > 100) g_config.overlay_bg_alpha_pct = 100;

    // 最近一次加载/保存的模式名（仅生效配置文件里有意义；模式文件里的会被覆盖）
    g_config.activeMode = ReadString(L"general", L"active_mode", L"");

    // 旧格式或首次启动：立即回写新格式（完成迁移）
    if (orderStr.empty()) Config::Save();
}

void Config::Save() {
    SaveTo(ConfigPath());
}

void Config::SaveAs(const std::wstring& path) {
    if (!path.empty()) SaveTo(path);
}

void Config::SetPath(const std::wstring& path) {
    if (path.empty()) return;
    g_path = path;
    EnsureDirForFile(g_path);
    // 写引导文件（记住自定义路径）
    HANDLE hb = CreateFileW(BootstrapPath().c_str(), GENERIC_WRITE, 0,
        nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hb != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hb, g_path.c_str(),
            static_cast<DWORD>(g_path.size() * sizeof(wchar_t)), &written, nullptr);
        CloseHandle(hb);
    }
    SaveTo(g_path);
}

static void SaveTo(const std::wstring& path) {
    WritePrivateProfileStringW(L"general", L"refresh_interval_ms",
        std::to_wstring(g_config.refresh_interval_ms).c_str(), path.c_str());
    WritePrivateProfileStringW(L"general", L"autostart",
        g_config.autostart ? L"1" : L"0", path.c_str());
    WritePrivateProfileStringW(L"general", L"cpu_temp_sidecar",
        g_config.cpu_temp_sidecar ? L"1" : L"0", path.c_str());
    WritePrivateProfileStringW(L"general", L"show_panel_on_start",
        g_config.show_panel_on_start ? L"1" : L"0", path.c_str());
    WritePrivateProfileStringW(L"general", L"active_mode",
        g_config.activeMode.c_str(), path.c_str());
    WritePrivateProfileStringW(L"llm", L"api_url",
        g_config.llm_api_url.c_str(), path.c_str());

    WritePrivateProfileStringW(L"taskbar", L"enabled",
        g_config.taskbar_enabled ? L"1" : L"0", path.c_str());
    WritePrivateProfileStringW(L"taskbar", L"font_size",
        std::to_wstring(g_config.taskbar_font_size).c_str(), path.c_str());

    // 顺序与勾选：逗号分隔的项目 ID 列表
    std::wstring orderStr, shownStr;
    for (int idx : g_config.itemOrder) {
        if (idx < 0 || idx >= ITEM_COUNT) continue;
        if (!orderStr.empty()) orderStr += L",";
        orderStr += kTaskItems[idx].id;
        if (g_config.itemSelected[idx]) {
            if (!shownStr.empty()) shownStr += L",";
            shownStr += kTaskItems[idx].id;
        }
    }
    WritePrivateProfileStringW(L"taskbar", L"order", orderStr.c_str(), path.c_str());
    WritePrivateProfileStringW(L"taskbar", L"shown", shownStr.c_str(), path.c_str());

    // 额头读数条
    WritePrivateProfileStringW(L"overlay", L"enabled",
        g_config.overlay_enabled ? L"1" : L"0", path.c_str());
    std::wstring ovStr;
    for (int i = 0; i < ITEM_COUNT; ++i) {
        if (!g_config.overlay_selected[i]) continue;
        if (!ovStr.empty()) ovStr += L",";
        ovStr += kTaskItems[i].id;
    }
    WritePrivateProfileStringW(L"overlay", L"shown", ovStr.c_str(), path.c_str());
    std::wstring ovOrderStr;
    for (int idx : g_config.overlay_order) {
        if (idx < 0 || idx >= ITEM_COUNT) continue;
        if (!ovOrderStr.empty()) ovOrderStr += L",";
        ovOrderStr += kTaskItems[idx].id;
    }
    WritePrivateProfileStringW(L"overlay", L"order", ovOrderStr.c_str(), path.c_str());
    WritePrivateProfileStringW(L"overlay", L"alpha_pct",
        std::to_wstring(g_config.overlay_bg_alpha_pct).c_str(), path.c_str());

    // 自定义标题
    for (int i = 0; i < ITEM_COUNT; ++i) {
        WritePrivateProfileStringW(L"labels", kTaskItems[i].id,
            g_config.itemLabels[i].c_str(), path.c_str());
    }

    // 悬浮详情模板
    WritePrivateProfileStringW(L"detail", L"enabled",
        g_config.hover_detail_enabled ? L"1" : L"0", path.c_str());
    int n = static_cast<int>(g_config.detailLines.size());
    if (n > 32) n = 32;
    WritePrivateProfileStringW(L"detail", L"lines", std::to_wstring(n).c_str(), path.c_str());
    for (int i = 0; i < n; ++i) {
        std::wstring key = L"line_" + std::to_wstring(i + 1);
        WritePrivateProfileStringW(L"detail", key.c_str(),
            g_config.detailLines[i].c_str(), path.c_str());
    }

    // 清除旧版本的 item_* 勾选键（已迁移到 order/shown）
    static const wchar_t* const kLegacyKeys[] = {
        L"item_down", L"item_up", L"item_cpu", L"item_mem",
        L"item_disk_read", L"item_disk_write", L"item_gpu",
        L"item_vram", L"item_cpu_temp", L"item_gpu_temp",
    };
    for (const wchar_t* k : kLegacyKeys) {
        WritePrivateProfileStringW(L"taskbar", k, nullptr, path.c_str());
    }
}

void Config::ResetTaskbarItems() {
    g_config.itemOrder.clear();
    for (int i = 0; i < ITEM_COUNT; ++i) g_config.itemOrder.push_back(i);
    SetDefaultSelection(g_config.itemSelected);
    g_config.itemLabels.assign(ITEM_COUNT, L"");
    g_config.detailLines = DefaultDetailTemplate();
}

// ============================================================
// 配置模式（快照）
// ============================================================

std::wstring Config::ModesDir() {
    std::wstring path = ConfigPath();
    size_t pos = path.find_last_of(L'\\');
    if (pos == std::wstring::npos) return L"modes";
    return path.substr(0, pos) + L"\\modes";
}

// 模式名清洗：去掉路径非法字符与首尾空白，限长
static std::wstring SanitizeModeName(const std::wstring& raw) {
    std::wstring s;
    s.reserve(raw.size());
    for (wchar_t c : raw) {
        if (c == L'\\' || c == L'/' || c == L':' || c == L'*' || c == L'?' ||
            c == L'"' || c == L'<' || c == L'>' || c == L'|') {
            c = L'_';
        }
        s.push_back(c);
    }
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t')) ++a;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t')) --b;
    s = s.substr(a, b - a);
    if (s.size() > 64) s.resize(64);
    return s;
}

static std::wstring ModePath(const std::wstring& name) {
    return Config::ModesDir() + L"\\" + name + L".ini";
}

std::vector<std::wstring> Config::ListModes() {
    std::vector<std::wstring> out;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((ModesDir() + L"\\*.ini").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring name = fd.cFileName;
        size_t dot = name.find_last_of(L'.');
        if (dot != std::wstring::npos) name = name.substr(0, dot);
        if (!name.empty()) out.push_back(name);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(out.begin(), out.end());
    return out;
}

bool Config::SaveMode(const std::wstring& rawName) {
    std::wstring name = SanitizeModeName(rawName);
    if (name.empty()) return false;
    CreateDirectoryW(ModesDir().c_str(), nullptr);
    g_config.activeMode = name;
    SaveTo(ModePath(name));   // 模式文件内 active_mode 记自己的名字
    Config::Save();           // 生效配置同步记录当前模式
    return true;
}

bool Config::SwitchMode(const std::wstring& rawName) {
    std::wstring name = SanitizeModeName(rawName);
    if (name.empty()) return false;
    std::wstring path = ModePath(name);
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return false;

    // 临时把读取路径指向模式文件，解析后恢复生效路径
    std::wstring live = g_path;
    g_path = path;
    ParseConfigFile();
    g_path = live;

    g_config.activeMode = name;
    Config::Save();   // 模式内容回写生效配置文件
    return true;
}

bool Config::DeleteMode(const std::wstring& rawName) {
    std::wstring name = SanitizeModeName(rawName);
    if (name.empty()) return false;
    if (!DeleteFileW(ModePath(name).c_str())) return false;
    if (g_config.activeMode == name) {
        g_config.activeMode.clear();
        Config::Save();
    }
    return true;
}

// ---- 开机自启（注册表）----

static constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static constexpr wchar_t kRunValue[] = L"MonitorApp";

void Config::SetAutostart(bool enabled) {
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &hkey) != ERROR_SUCCESS)
        return;

    if (enabled) {
        // /boot 标记：开机自启启动时面板隐藏到托盘（手动启动不受影响）
        std::wstring cmd = L"\"" + ExeDirPath() + L"\\monitor.exe\" /boot";
        RegSetValueExW(hkey, kRunValue, 0, REG_SZ,
            reinterpret_cast<const BYTE*>(cmd.c_str()),
            static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(hkey, kRunValue);
    }
    RegCloseKey(hkey);
}

std::wstring Config::AutostartCommand() {
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &hkey) != ERROR_SUCCESS)
        return std::wstring();

    wchar_t buf[MAX_PATH] = {};
    DWORD size = sizeof(buf);
    DWORD type = 0;
    LONG r = RegQueryValueExW(hkey, kRunValue, nullptr, &type,
        reinterpret_cast<BYTE*>(buf), &size);
    RegCloseKey(hkey);
    if (r != ERROR_SUCCESS) return std::wstring();
    return std::wstring(buf);
}

bool Config::AutostartEnabled() {
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &hkey) != ERROR_SUCCESS)
        return false;

    wchar_t buf[MAX_PATH] = {};
    DWORD size = sizeof(buf);
    DWORD type = 0;
    LONG r = RegQueryValueExW(hkey, kRunValue, nullptr, &type,
        reinterpret_cast<BYTE*>(buf), &size);
    RegCloseKey(hkey);
    return r == ERROR_SUCCESS;
}
