#include "common.h"
#include <shlobj.h>
#include <cstdio>
#include <cwchar>

MonitorData g_data;
CRITICAL_SECTION g_data_cs;
HistoryGraph g_history;
HWND g_main_hwnd = nullptr;

// ============================================================
// HistoryGraph
// ============================================================

void HistoryGraph::Push(int cpuUsage, uint64_t downBps, uint64_t upBps) {
    cpu[head] = static_cast<float>(cpuUsage);
    down_kbps[head] = static_cast<float>(downBps / 1024.0);
    up_kbps[head] = static_cast<float>(upBps / 1024.0);
    head = (head + 1) % CAPACITY;
    if (count < CAPACITY) ++count;
}

float HistoryGraph::GetCpu(int i) const {
    int start = (count == CAPACITY) ? head : 0;
    return cpu[(start + i) % CAPACITY];
}

float HistoryGraph::GetDown(int i) const {
    int start = (count == CAPACITY) ? head : 0;
    return down_kbps[(start + i) % CAPACITY];
}

float HistoryGraph::GetUp(int i) const {
    int start = (count == CAPACITY) ? head : 0;
    return up_kbps[(start + i) % CAPACITY];
}

// ============================================================
// 工具函数
// ============================================================

std::wstring FormatSpeed(uint64_t bytesPerSec) {
    wchar_t buf[64];
    if (bytesPerSec >= 1024ull * 1024ull) {
        swprintf(buf, 64, L"%.2f MB/s", bytesPerSec / (1024.0 * 1024.0));
    } else if (bytesPerSec >= 1024ull) {
        swprintf(buf, 64, L"%.1f KB/s", bytesPerSec / 1024.0);
    } else {
        swprintf(buf, 64, L"%llu B/s", static_cast<unsigned long long>(bytesPerSec));
    }
    return buf;
}

std::wstring FormatSizeMb(uint64_t mb) {
    wchar_t buf[64];
    if (mb >= 1024ull) {
        swprintf(buf, 64, L"%.1f GB", mb / 1024.0);
    } else {
        swprintf(buf, 64, L"%.0f MB", static_cast<double>(mb));
    }
    return buf;
}

std::wstring FormatTemp(int tempC) {
    if (tempC < 0) return L"--";
    wchar_t buf[16];
    swprintf(buf, 16, L"%d ℃", tempC);
    return buf;
}

const wchar_t* AppDisplayName() {
    return L"系统监控";
}

std::wstring AppDataDir() {
    wchar_t path[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, path))) {
        std::wstring dir = path;
        dir += L"\\Monitor";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir;
    }
    return L".";
}

std::wstring CpuTempFilePath() {
    return AppDataDir() + L"\\cpu_temp.txt";
}

std::wstring CpuPowerFilePath() {
    return AppDataDir() + L"\\cpu_power.txt";
}

std::wstring CpuFanFilePath() {
    return AppDataDir() + L"\\cpu_fan.txt";
}

std::wstring ExeDirPath() {
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring full = path;
    size_t pos = full.find_last_of(L'\\');
    return (pos == std::wstring::npos) ? std::wstring(L".") : full.substr(0, pos);
}
