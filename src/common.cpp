#include "common.h"
#include <shlobj.h>
#include <cstdio>
#include <cwchar>
#include <cwctype>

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

std::wstring FormatUptime(uint64_t seconds) {
    wchar_t buf[64];
    if (seconds >= 86400) {
        swprintf(buf, 64, L"%llu 天 %llu 小时", seconds / 86400, (seconds % 86400) / 3600);
    } else if (seconds >= 3600) {
        swprintf(buf, 64, L"%llu 小时 %llu 分", seconds / 3600, (seconds % 3600) / 60);
    } else if (seconds >= 60) {
        swprintf(buf, 64, L"%llu 分 %llu 秒", seconds / 60, seconds % 60);
    } else {
        swprintf(buf, 64, L"%llu 秒", seconds);
    }
    return buf;
}

std::wstring FormatTokRate(double tokS) {
    if (tokS < 0) return L"--";
    wchar_t buf[48];
    swprintf(buf, 48, L"%.1f tok/s", tokS);
    return buf;
}

std::wstring FormatTokens(uint64_t n) {
    wchar_t buf[64];
    if (n >= 100000000ull) {
        swprintf(buf, 64, L"%.2f 亿", static_cast<double>(n) / 1e8);
    } else if (n >= 10000ull) {
        swprintf(buf, 64, L"%.2f 万", static_cast<double>(n) / 1e4);
    } else {
        swprintf(buf, 64, L"%llu", static_cast<unsigned long long>(n));
    }
    return buf;
}

const wchar_t* LlmStateText(int state) {
    switch (state) {
    case LLM_STATE_IDLE:       return L"空闲";
    case LLM_STATE_GENERATING: return L"生成中";
    case LLM_STATE_READING:    return L"读取中";
    case LLM_STATE_LOADING:    return L"载入中";
    case LLM_STATE_UNLOADING:  return L"释放中";
    case LLM_STATE_OTHER:      return L"状态未知";
    default:                   return L"--";
    }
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

// ============================================================
// 任务栏显示项与模板占位符
// ============================================================

const TaskItemInfo kTaskItems[ITEM_COUNT] = {
    { L"down",      L"下载速度",    L"↓" },
    { L"up",        L"上传速度",    L"↑" },
    { L"cpu",       L"CPU 使用率",  L"CPU" },
    { L"cpupower",  L"CPU 功率",    L"CPU功率" },
    { L"cpufan",    L"CPU 风扇",    L"CPU风扇" },
    { L"cputemp",   L"CPU 温度",    L"CPU温" },
    { L"mem",       L"内存",        L"内存" },
    { L"diskusage", L"磁盘占用",    L"磁盘" },
    { L"diskread",  L"磁盘读取",    L"读" },
    { L"diskwrite", L"磁盘写入",    L"写" },
    { L"gpu",       L"GPU 使用率",  L"GPU" },
    { L"gpupower",  L"GPU 功率",    L"GPU功率" },
    { L"gpufan",    L"GPU 风扇",    L"GPU风扇" },
    { L"vram",      L"GPU 显存",    L"显存" },
    { L"gputemp",   L"GPU 温度",    L"GPU温" },
    { L"toks",      L"生成速度",    L"生成" },
    { L"prefill",   L"预填充速度",  L"预填充" },
    { L"state",     L"生成状态",    L"状态" },
    { L"tokin",     L"累计输入 Token", L"入Token" },
    { L"tokout",    L"累计输出 Token", L"出Token" },
};

int FindTaskItemById(const std::wstring& id) {
    std::wstring lower;
    lower.reserve(id.size());
    for (wchar_t c : id) lower.push_back(static_cast<wchar_t>(towlower(c)));
    for (int i = 0; i < ITEM_COUNT; ++i) {
        std::wstring cur = kTaskItems[i].id;
        for (wchar_t& c : cur) c = static_cast<wchar_t>(towlower(c));
        if (cur == lower) return i;
    }
    return -1;
}

std::wstring TaskItemValue(int item, const MonitorData& d) {
    wchar_t buf[96];
    switch (item) {
    case ITEM_DOWN:  return FormatSpeed(d.net_down_bps);
    case ITEM_UP:    return FormatSpeed(d.net_up_bps);
    case ITEM_CPU:
        swprintf(buf, 96, L"%d %%", d.cpu_usage);
        return buf;
    case ITEM_CPU_POWER:
        if (d.cpu_power_w >= 0) swprintf(buf, 96, L"%.1f W", d.cpu_power_w);
        else wcscpy_s(buf, L"--");
        return buf;
    case ITEM_CPU_FAN:
        if (d.cpu_fan_rpm >= 0) swprintf(buf, 96, L"%d RPM", d.cpu_fan_rpm);
        else wcscpy_s(buf, L"--");
        return buf;
    case ITEM_CPU_TEMP: return FormatTemp(d.cpu_temp);
    case ITEM_MEM:
        swprintf(buf, 96, L"%d %%", d.mem_usage);
        return buf;
    case ITEM_DISK_USAGE:
        swprintf(buf, 96, L"%d %%", d.disk_usage);
        return buf;
    case ITEM_DISK_READ:  return FormatSpeed(d.disk_read_bps);
    case ITEM_DISK_WRITE: return FormatSpeed(d.disk_write_bps);
    case ITEM_GPU:
        if (d.gpu_available) swprintf(buf, 96, L"%d %%", d.gpu_usage);
        else wcscpy_s(buf, L"--");
        return buf;
    case ITEM_GPU_POWER:
        if (d.gpu_power_w >= 0) swprintf(buf, 96, L"%.1f W", d.gpu_power_w);
        else wcscpy_s(buf, L"--");
        return buf;
    case ITEM_GPU_FAN:
        if (d.gpu_fan_rpm >= 0) swprintf(buf, 96, L"%d RPM", d.gpu_fan_rpm);
        else wcscpy_s(buf, L"--");
        return buf;
    case ITEM_VRAM:
        // 显存以占用百分比显示（与 CPU/内存使用率口径一致）
        if (d.gpu_vram_total_mb > 0)
            swprintf(buf, 96, L"%d %%", static_cast<int>(d.gpu_vram_used_mb * 100 / d.gpu_vram_total_mb));
        else wcscpy_s(buf, L"--");
        return buf;
    case ITEM_GPU_TEMP: return FormatTemp(d.gpu_temp);
    case ITEM_TOKS:    return FormatTokRate(d.llm_tok_s);
    case ITEM_PREFILL: return FormatTokRate(d.llm_prefill_tok_s);
    case ITEM_STATE:   return LlmStateText(d.llm_state);
    case ITEM_TOKIN:
        if (d.llm_totals_ok) return FormatTokens(d.llm_total_in);
        return L"--";
    case ITEM_TOKOUT:
        if (d.llm_totals_ok) return FormatTokens(d.llm_total_out);
        return L"--";
    }
    return L"--";
}

std::wstring ExpandTemplate(const std::wstring& tpl, const MonitorData& d) {
    std::wstring out;
    size_t i = 0;
    while (i < tpl.size()) {
        if (tpl[i] != L'$') {
            out.push_back(tpl[i]);
            ++i;
            continue;
        }
        // "$$" 转义为单个 "$"
        if (i + 1 < tpl.size() && tpl[i + 1] == L'$') {
            out.push_back(L'$');
            i += 2;
            continue;
        }
        // 读取占位符标识符（字母/数字/下划线），贪婪匹配避免 $cpu 抢占 $cpupower 前缀
        size_t j = i + 1;
        while (j < tpl.size() && (iswalnum(tpl[j]) || tpl[j] == L'_')) ++j;
        if (j == i + 1) {
            out.push_back(tpl[i]);   // "$" 后无标识符，原样保留
            ++i;
            continue;
        }
        std::wstring name = tpl.substr(i + 1, j - i - 1);
        for (wchar_t& c : name) c = static_cast<wchar_t>(towlower(c));

        std::wstring val;
        if (name == L"memused")       val = FormatSizeMb(d.mem_used_mb);
        else if (name == L"memtotal") val = FormatSizeMb(d.mem_total_mb);
        else {
            int idx = FindTaskItemById(name);
            if (idx >= 0) val = TaskItemValue(idx, d);
        }
        if (val.empty()) {
            out.append(tpl, i, j - i);   // 未知占位符原样保留
        } else {
            out.append(val);
        }
        i = j;
    }
    return out;
}

const std::vector<std::wstring>& DefaultDetailTemplate() {
    static const std::vector<std::wstring> lines = {
        L"CPU: $cpu   温度 $cputemp   功率 $cpupower   风扇 $cpufan",
        L"内存: $mem   (已用 $memused / 共 $memtotal)",
        L"网络: ↓ $down   ↑ $up",
        L"磁盘: $diskusage   读 $diskread   写 $diskwrite",
        L"GPU: $gpu   温度 $gputemp   功率 $gpupower   风扇 $gpufan   显存 $vram",
        L"LLM: $state   生成 $toks   预填充 $prefill",
        L"LLM 累计: 输入 $tokin   输出 $tokout",
    };
    return lines;
}
