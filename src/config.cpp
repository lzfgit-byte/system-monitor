#include "config.h"
#include "common.h"
#include <windows.h>
#include <string>

static AppConfig g_config;

AppConfig& Config::Get() {
    return g_config;
}

std::wstring Config::ConfigPath() {
    return AppDataDir() + L"\\config.ini";
}

// ---- INI 读取 ----

static int ReadInt(LPCWSTR section, LPCWSTR key, int def) {
    return GetPrivateProfileIntW(section, key, def, Config::ConfigPath().c_str());
}

static bool ReadBool(LPCWSTR section, LPCWSTR key, bool def) {
    return ReadInt(section, key, def ? 1 : 0) != 0;
}

void Config::Load() {
    g_config.refresh_interval_ms = ReadInt(L"general", L"refresh_interval_ms", 1000);
    if (g_config.refresh_interval_ms < 200) g_config.refresh_interval_ms = 200;
    if (g_config.refresh_interval_ms > 10000) g_config.refresh_interval_ms = 10000;

    g_config.taskbar_enabled = ReadBool(L"taskbar", L"enabled", true);
    g_config.taskbar_net_down = ReadBool(L"taskbar", L"item_down", true);
    g_config.taskbar_net_up = ReadBool(L"taskbar", L"item_up", true);
    g_config.taskbar_cpu = ReadBool(L"taskbar", L"item_cpu", true);
    g_config.taskbar_mem = ReadBool(L"taskbar", L"item_mem", true);
    g_config.taskbar_disk_read = ReadBool(L"taskbar", L"item_disk_read", false);
    g_config.taskbar_disk_write = ReadBool(L"taskbar", L"item_disk_write", false);
    g_config.taskbar_gpu = ReadBool(L"taskbar", L"item_gpu", false);
    g_config.taskbar_vram = ReadBool(L"taskbar", L"item_vram", false);
    g_config.taskbar_cpu_temp = ReadBool(L"taskbar", L"item_cpu_temp", false);
    g_config.taskbar_gpu_temp = ReadBool(L"taskbar", L"item_gpu_temp", false);
    g_config.taskbar_font_size = ReadInt(L"taskbar", L"font_size", 15);
    if (g_config.taskbar_font_size < 10) g_config.taskbar_font_size = 10;
    if (g_config.taskbar_font_size > 28) g_config.taskbar_font_size = 28;

    g_config.autostart = ReadBool(L"general", L"autostart", false);
    g_config.cpu_temp_sidecar = ReadBool(L"general", L"cpu_temp_sidecar", true);
    g_config.show_panel_on_start = ReadBool(L"general", L"show_panel_on_start", true);
}

void Config::Save() {
    const std::wstring path = ConfigPath();

    WritePrivateProfileStringW(L"general", L"refresh_interval_ms",
        std::to_wstring(g_config.refresh_interval_ms).c_str(), path.c_str());
    WritePrivateProfileStringW(L"general", L"autostart",
        g_config.autostart ? L"1" : L"0", path.c_str());
    WritePrivateProfileStringW(L"general", L"cpu_temp_sidecar",
        g_config.cpu_temp_sidecar ? L"1" : L"0", path.c_str());
    WritePrivateProfileStringW(L"general", L"show_panel_on_start",
        g_config.show_panel_on_start ? L"1" : L"0", path.c_str());

    WritePrivateProfileStringW(L"taskbar", L"enabled",
        g_config.taskbar_enabled ? L"1" : L"0", path.c_str());
    WritePrivateProfileStringW(L"taskbar", L"item_down",
        g_config.taskbar_net_down ? L"1" : L"0", path.c_str());
    WritePrivateProfileStringW(L"taskbar", L"item_up",
        g_config.taskbar_net_up ? L"1" : L"0", path.c_str());
    WritePrivateProfileStringW(L"taskbar", L"item_cpu",
        g_config.taskbar_cpu ? L"1" : L"0", path.c_str());
    WritePrivateProfileStringW(L"taskbar", L"item_mem",
        g_config.taskbar_mem ? L"1" : L"0", path.c_str());
    WritePrivateProfileStringW(L"taskbar", L"item_disk_read",
        g_config.taskbar_disk_read ? L"1" : L"0", path.c_str());
    WritePrivateProfileStringW(L"taskbar", L"item_disk_write",
        g_config.taskbar_disk_write ? L"1" : L"0", path.c_str());
    WritePrivateProfileStringW(L"taskbar", L"item_gpu",
        g_config.taskbar_gpu ? L"1" : L"0", path.c_str());
    WritePrivateProfileStringW(L"taskbar", L"item_vram",
        g_config.taskbar_vram ? L"1" : L"0", path.c_str());
    WritePrivateProfileStringW(L"taskbar", L"item_cpu_temp",
        g_config.taskbar_cpu_temp ? L"1" : L"0", path.c_str());
    WritePrivateProfileStringW(L"taskbar", L"item_gpu_temp",
        g_config.taskbar_gpu_temp ? L"1" : L"0", path.c_str());
    WritePrivateProfileStringW(L"taskbar", L"font_size",
        std::to_wstring(g_config.taskbar_font_size).c_str(), path.c_str());
}

// ---- 任务栏显示项顺序与偶数约束 ----

bool AppConfig::* const Config::kItemOrder[10] = {
    &AppConfig::taskbar_net_down, &AppConfig::taskbar_net_up,
    &AppConfig::taskbar_cpu,      &AppConfig::taskbar_cpu_temp,
    &AppConfig::taskbar_mem,      &AppConfig::taskbar_disk_read,
    &AppConfig::taskbar_disk_write,
    &AppConfig::taskbar_gpu,      &AppConfig::taskbar_vram,
    &AppConfig::taskbar_gpu_temp,
};


// ---- 开机自启（注册表）----

static constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static constexpr wchar_t kRunValue[] = L"MonitorApp";

void Config::SetAutostart(bool enabled) {
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &hkey) != ERROR_SUCCESS)
        return;

    if (enabled) {
        std::wstring cmd = L"\"" + ExeDirPath() + L"\\monitor.exe\"";
        RegSetValueExW(hkey, kRunValue, 0, REG_SZ,
            reinterpret_cast<const BYTE*>(cmd.c_str()),
            static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(hkey, kRunValue);
    }
    RegCloseKey(hkey);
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
