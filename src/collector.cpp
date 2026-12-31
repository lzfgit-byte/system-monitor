#include "collector.h"
#include "config.h"
#include "stats_store.h"
#include <iphlpapi.h>
#include <winhttp.h>
#include <map>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <cmath>

#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "winhttp.lib")

Collector g_collector;

// ============================================================
// 线程生命周期
// ============================================================

static DWORD WINAPI CollectorThreadProc(LPVOID param) {
    static_cast<Collector*>(param)->ThreadProc();
    return 0;
}

void Collector::Start() {
    if (m_running) return;
    m_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);   // 自动复位事件
    m_running = true;
    m_last_collect_ms = 0;
    m_thread = CreateThread(nullptr, 0, CollectorThreadProc, this, 0, nullptr);
}

void Collector::Stop() {
    if (!m_running) return;
    m_running = false;
    if (m_event) SetEvent(m_event);   // 唤醒线程使其退出
    if (m_thread) {
        WaitForSingleObject(m_thread, 2000);
        CloseHandle(m_thread);
        m_thread = nullptr;
    }
    if (m_event) {
        CloseHandle(m_event);
        m_event = nullptr;
    }
}

void Collector::RequestSample() {
    if (m_event) SetEvent(m_event);
}

MonitorData Collector::Snapshot() {
    MonitorData d;
    EnterCriticalSection(&g_data_cs);
    d = g_data;
    LeaveCriticalSection(&g_data_cs);
    return d;
}

void Collector::ThreadProc() {
    while (m_running) {
        DWORD wr = WaitForSingleObject(m_event, 1000);
        if (wr == WAIT_OBJECT_0) {
            CollectAll();
        }
    }
}

void Collector::CollectAll() {
    MonitorData d;

    CollectCpu(d);
    CollectMemory(d);
    CollectNetwork(d);
    CollectDisk(d);
    CollectGpu(d);
    CollectCpuTemp(d);
    CollectCpuPowerFan(d);
    CollectLLM(d);

    // 跨会话累计统计：按采样间隔积分后交给统计存储（按天 + 终身）
    ULONGLONG nowMs = GetTickCount64();
    uint64_t dRead = 0, dWrite = 0, dActive = 0;
    double dCpuWh = 0, dGpuWh = 0;
    if (m_last_collect_ms == 0) {
        m_last_collect_ms = nowMs;
    } else {
        double dt = static_cast<double>(nowMs - m_last_collect_ms) / 1000.0;
        dActive = static_cast<uint64_t>(dt);
        dRead = static_cast<uint64_t>(d.disk_read_bps * dt);
        dWrite = static_cast<uint64_t>(d.disk_write_bps * dt);
        if (d.cpu_power_w >= 0) dCpuWh = d.cpu_power_w * dt / 3600.0;
        if (d.gpu_power_w >= 0) dGpuWh = d.gpu_power_w * dt / 3600.0;
        m_last_collect_ms = nowMs;
    }
    g_stats.Add(dRead, dWrite, dCpuWh, dGpuWh, dActive);
    d.uptime_seconds = g_stats.LifetimeUptime();
    d.total_disk_read_bytes = g_stats.LifetimeRead();
    d.total_disk_write_bytes = g_stats.LifetimeWrite();
    d.cpu_energy_wh = g_stats.LifetimeCpuWh();
    d.gpu_energy_wh = g_stats.LifetimeGpuWh();

    EnterCriticalSection(&g_data_cs);
    g_data = d;
    LeaveCriticalSection(&g_data_cs);

    if (g_main_hwnd) {
        PostMessageW(g_main_hwnd, WM_DATA_UPDATED, 0, 0);
    }
}

// ============================================================
// CPU 使用率
// ============================================================

// 两个 FILETIME 的差值（100ns 单位）
static __int64 FileTimeDiff(const FILETIME& from, const FILETIME& to) {
    ULARGE_INTEGER a{}, b{};
    a.LowPart = from.dwLowDateTime;
    a.HighPart = from.dwHighDateTime;
    b.LowPart = to.dwLowDateTime;
    b.HighPart = to.dwHighDateTime;
    return static_cast<__int64>(b.QuadPart - a.QuadPart);
}

void Collector::CollectCpu(MonitorData& d) {
    // 主方案：PDH 性能计数器（与任务管理器同源）
    if (!m_cpu_pdh_tried) {
        m_cpu_pdh_tried = true;
        // Win10+ 推荐 "% Processor Utility"；旧系统用 "% Processor Time"
        if (!m_cpu_pdh.Initialize(L"\\Processor Information(_Total)\\% Processor Utility")) {
            m_cpu_pdh.Initialize(L"\\Processor Information(_Total)\\% Processor Time");
        }
    }

    double value = 0;
    if (m_cpu_pdh.IsValid() && m_cpu_pdh.QueryValue(value)) {
        if (value < 0) value = 0;
        if (value > 100) value = 100;
        d.cpu_usage = static_cast<int>(value + 0.5);
        return;
    }

    // 兜底方案：GetSystemTimes 累计时间差分
    // 使用率 = (内核时间 + 用户时间 - 空闲时间) / (内核时间 + 用户时间)
    FILETIME idle{}, kernel{}, user{};
    GetSystemTimes(&idle, &kernel, &user);

    if (m_has_prev_time) {
        __int64 i = FileTimeDiff(m_prev_idle, idle);
        __int64 k = FileTimeDiff(m_prev_kernel, kernel);
        __int64 u = FileTimeDiff(m_prev_user, user);
        if (k + u > 0) {
            __int64 usage = (k + u - i) * 100 / (k + u);
            if (usage < 0) usage = -usage;
            if (usage > 100) usage = 100;
            d.cpu_usage = static_cast<int>(usage);
        }
    }

    m_prev_idle = idle;
    m_prev_kernel = kernel;
    m_prev_user = user;
    m_has_prev_time = true;
}

// ============================================================
// 内存
// ============================================================

void Collector::CollectMemory(MonitorData& d) {
    MEMORYSTATUSEX ex{};
    ex.dwLength = sizeof(ex);
    if (GlobalMemoryStatusEx(&ex)) {
        d.mem_usage = static_cast<int>(ex.dwMemoryLoad);
        d.mem_used_mb = (ex.ullTotalPhys - ex.ullAvailPhys) / (1024ull * 1024ull);
        d.mem_total_mb = ex.ullTotalPhys / (1024ull * 1024ull);
    }
}

// ============================================================
// 网速
// ============================================================

void Collector::CollectNetwork(MonitorData& d) {
    // GetIfTable2 返回 64 位累计收发字节数（旧版 GetIfTable 是 32 位，4GB 回绕）
    MIB_IF_TABLE2* table = nullptr;
    if (GetIfTable2(&table) != NO_ERROR || !table) {
        return;   // 保持上次值
    }

    uint64_t inBytes = 0;
    uint64_t outBytes = 0;

    for (ULONG i = 0; i < table->NumEntries; ++i) {
        const MIB_IF_ROW2& row = table->Table[i];
        // 只统计处于活动状态的物理网卡：以太网(6)、Wi-Fi(71)
        if (row.OperStatus != IfOperStatusUp) continue;
        if (row.Type != IF_TYPE_ETHERNET_CSMACD && row.Type != IF_TYPE_IEEE80211) continue;
        // 跳过绑定/过滤层子接口（WFP Filter、QoS Packet Scheduler、802.3 MAC Filter 等）：
        // 它们与所绑定的物理网卡共享同一份累计收发字节，若一并求和会让网速虚高数倍
        // （本机实测：Realtek 网卡被重复计 4 次，1.4 MB/s 显示成 6.8 MB/s）
        if (row.InterfaceAndOperStatusFlags.FilterInterface) continue;
        inBytes += row.InOctets;
        outBytes += row.OutOctets;
    }

    FreeMibTable(table);

    uint64_t nowMs = GetTickCount64();

    if (m_last_sample_ms != 0) {
        uint64_t span = nowMs - m_last_sample_ms;
        if (span > 0) {
            // 累计值回退（如网卡重置）时本次速度记 0
            uint64_t deltaIn = (inBytes >= m_last_in_bytes) ? (inBytes - m_last_in_bytes) : 0;
            uint64_t deltaOut = (outBytes >= m_last_out_bytes) ? (outBytes - m_last_out_bytes) : 0;
            // 换算成每秒速度
            d.net_down_bps = static_cast<uint64_t>(static_cast<double>(deltaIn) * 1000.0 / static_cast<double>(span));
            d.net_up_bps = static_cast<uint64_t>(static_cast<double>(deltaOut) * 1000.0 / static_cast<double>(span));
        }
    }

    m_last_in_bytes = inBytes;
    m_last_out_bytes = outBytes;
    m_last_sample_ms = nowMs;
}

// ============================================================
// 磁盘
// ============================================================

void Collector::CollectDisk(MonitorData& d) {
    if (!m_disk_pdh_tried) {
        m_disk_pdh_tried = true;
        m_disk_idle_pdh.Initialize(L"\\PhysicalDisk(_Total)\\% Idle Time");
        m_disk_read_pdh.Initialize(L"\\PhysicalDisk(_Total)\\Disk Read Bytes/sec");
        m_disk_write_pdh.Initialize(L"\\PhysicalDisk(_Total)\\Disk Write Bytes/sec");
    }

    double idle = 0;
    if (m_disk_idle_pdh.IsValid() && m_disk_idle_pdh.QueryValue(idle)) {
        // NVMe/RAID 多队列磁盘的空闲时间可能超过 100%，需要钳制
        if (idle > 100) idle = 100;
        if (idle < 0) idle = 0;
        d.disk_usage = static_cast<int>(100.0 - idle + 0.5);
    }

    double r = 0;
    double w = 0;
    if (m_disk_read_pdh.IsValid() && m_disk_read_pdh.QueryValue(r) && r > 0) {
        d.disk_read_bps = static_cast<uint64_t>(r);
    }
    if (m_disk_write_pdh.IsValid() && m_disk_write_pdh.QueryValue(w) && w > 0) {
        d.disk_write_bps = static_cast<uint64_t>(w);
    }
}

// ============================================================
// GPU（NVML 主方案，PDH 兜底）
// ============================================================

void Collector::CollectGpu(MonitorData& d) {
    if (!m_nvml_tried) {
        m_nvml_tried = true;
        m_nvml.Initialize();
    }

    bool ok = false;

    NvmlUtilization util{};
    if (m_nvml.QueryUtilization(util)) {
        ok = true;
        d.gpu_usage = static_cast<int>(util.gpu);
        if (d.gpu_usage > 100) d.gpu_usage = 100;
    }

    NvmlMemoryInfo mem{};
    if (m_nvml.QueryMemoryInfo(mem)) {
        d.gpu_vram_used_mb = mem.used / (1024ull * 1024ull);
        d.gpu_vram_total_mb = mem.total / (1024ull * 1024ull);
    }

    int temp = -1;
    if (m_nvml.QueryTemperature(temp)) {
        d.gpu_temp = temp;
    }

    // 功率与风扇转速（NVML 原生支持）
    double powerW = 0;
    if (m_nvml.QueryPowerUsage(powerW)) {
        d.gpu_power_w = powerW;
    }

    int fanRpm = -1;
    if (m_nvml.QueryFanSpeed(fanRpm)) {
        d.gpu_fan_rpm = fanRpm;
    }

    // 无 NVML 时兜底：PDH GPU Engine 计数器（近似值，同任务管理器算法）
    if (!ok) {
        if (!m_gpu_pdh_tried) {
            m_gpu_pdh_tried = true;
            m_gpu_pdh.Initialize(L"\\GPU Engine(*)\\Utilization Percentage");
        }
        if (m_gpu_pdh.IsValid()) {
            std::vector<CounterItem> items;
            if (m_gpu_pdh.QueryValues(items) && !items.empty()) {
                // 实例名形如 eng_<pid>_<luid>_<引擎类型>，按引擎类型分组求和取最大
                std::map<std::wstring, double> byType;
                for (const auto& it : items) {
                    size_t pos = it.name.rfind(L'_');
                    std::wstring type = (pos == std::wstring::npos) ? it.name : it.name.substr(pos + 1);
                    byType[type] += it.value;
                }
                double maxv = 0;
                for (const auto& kv : byType) {
                    if (kv.second > maxv) maxv = kv.second;
                }
                if (maxv > 0) {
                    d.gpu_usage = static_cast<int>(maxv + 0.5);
                    if (d.gpu_usage > 100) d.gpu_usage = 100;
                    ok = true;
                }
            }
        }
    }

    d.gpu_available = ok;
}

// ============================================================
// CPU 温度/功率/风扇（读取辅助进程写入的共享文件）
// ============================================================

// 读取辅助进程写入的数值；只信任 5 秒内更新的数据（辅助进程每秒写一次）
static bool ReadSharedValue(const std::wstring& path, double& out) {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
        return false;   // 文件不存在
    }

    FILETIME nowFt{};
    GetSystemTimeAsFileTime(&nowFt);
    ULARGE_INTEGER now{}, written{};
    now.LowPart = nowFt.dwLowDateTime;
    now.HighPart = nowFt.dwHighDateTime;
    written.LowPart = fad.ftLastWriteTime.dwLowDateTime;
    written.HighPart = fad.ftLastWriteTime.dwHighDateTime;

    if (now.QuadPart < written.QuadPart || now.QuadPart - written.QuadPart > 50000000ull) {
        return false;   // 数据过期
    }

    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    char buf[64] = {};
    DWORD read = 0;
    bool ok = false;
    if (ReadFile(h, buf, sizeof(buf) - 1, &read, nullptr) && read > 0) {
        out = strtod(buf, nullptr);
        ok = true;
    }
    CloseHandle(h);
    return ok;
}

void Collector::CollectCpuTemp(MonitorData& d) {
    double t = 0;
    if (ReadSharedValue(CpuTempFilePath(), t) && t > -100 && t < 200) {
        d.cpu_temp = static_cast<int>(t + 0.5);
    }
}

void Collector::CollectCpuPowerFan(MonitorData& d) {
    double p = 0;
    if (ReadSharedValue(CpuPowerFilePath(), p) && p >= 0.5 && p < 1000) {
        d.cpu_power_w = p;
    }

    double f = 0;
    if (ReadSharedValue(CpuFanFilePath(), f) && f > 0 && f < 30000) {
        d.cpu_fan_rpm = static_cast<int>(f + 0.5);
    }
}

// ============================================================
// LLM 生成速度（轮询 Strata 本地服务的 /metrics 端点）
// ============================================================
//
// 只取 metrics.live 里的 tok_s / prefill_tok_s_mean / state，
// 以及 metrics.requests[0] 的兜底速度。不保存任何请求正文。
// 服务未启动或字段缺失时保持 -1（界面显示 "--"）。

namespace {

// 在 JSON 文本的 [from, end) 范围内查找一个键的数值（宽松扫描：找到键后读其后的数字）。
// metrics 结构固定且字段名唯一，无需完整解析器。
bool FindNumberField(const std::string& json, size_t from, size_t end,
                     const std::string& key, double& out) {
    size_t pos = from;
    const std::string quoted = "\"" + key + "\"";
    while ((pos = json.find(quoted, pos)) != std::string::npos && pos < end) {
        pos += quoted.size();
        // 跳过空白，期望冒号
        while (pos < end && (json[pos] == ' ' || json[pos] == '\t' ||
                             json[pos] == '\r' || json[pos] == '\n')) ++pos;
        if (pos >= end || json[pos] != ':') continue;   // 只是字符串值，不是键
        ++pos;
        while (pos < end && (json[pos] == ' ' || json[pos] == '\t' ||
                             json[pos] == '\r' || json[pos] == '\n')) ++pos;
        if (pos < end && json[pos] == 'n') { ++pos; continue; }       // null
        char* endp = nullptr;
        double v = strtod(json.c_str() + pos, &endp);
        if (endp != json.c_str() + pos) {
            out = v;
            return true;
        }
        pos = static_cast<size_t>(endp - json.c_str());
    }
    return false;
}

// 查找一个键的字符串值（如 state）
bool FindStringField(const std::string& json, size_t from, size_t end,
                     const std::string& key, std::string& out) {
    size_t pos = from;
    const std::string quoted = "\"" + key + "\"";
    while ((pos = json.find(quoted, pos)) != std::string::npos && pos < end) {
        pos += quoted.size();
        while (pos < end && (json[pos] == ' ' || json[pos] == '\t' ||
                             json[pos] == '\r' || json[pos] == '\n')) ++pos;
        if (pos >= end || json[pos] != ':') continue;   // 只是字符串值，不是键
        ++pos;
        while (pos < end && (json[pos] == ' ' || json[pos] == '\t' ||
                             json[pos] == '\r' || json[pos] == '\n')) ++pos;
        if (pos < end && json[pos] == '"') {
            ++pos;
            size_t start = pos;
            while (pos < end && json[pos] != '"') ++pos;
            out.assign(json, start, pos - start);
            return true;
        }
    }
    return false;
}

// pos 指向一个 JSON 值的开头；返回该值结束后的位置。
// 对象/数组按深度配对（字符串内的引号与括号跳过），避免把值内部字符当结构。
size_t FindValueEnd(const std::string& s, size_t pos) {
    size_t i = pos;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
    if (i >= s.size()) return s.size();
    char c = s[i];
    if (c == '"') {
        ++i;
        while (i < s.size() && s[i] != '"') {
            if (s[i] == '\\') ++i;
            ++i;
        }
        return i + 1;
    }
    if (c == '{' || c == '[') {
        int depth = 0;
        while (i < s.size()) {
            char ch = s[i];
            if (ch == '"') {
                ++i;
                while (i < s.size() && s[i] != '"') {
                    if (s[i] == '\\') ++i;
                    ++i;
                }
                ++i;
                continue;
            }
            if (ch == '{' || ch == '[') ++depth;
            else if (ch == '}' || ch == ']') {
                --depth;
                if (depth == 0) return i + 1;
            }
            ++i;
        }
        return s.size();
    }
    while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']' &&
           s[i] != ' ' && s[i] != '\t' && s[i] != '\r' && s[i] != '\n') ++i;
    return i;
}

int MapLlmState(const std::string& s) {
    if (s == "idle") return LLM_STATE_IDLE;
    if (s == "generating") return LLM_STATE_GENERATING;
    if (s == "reading" || s == "prefill") return LLM_STATE_READING;
    if (s == "loading") return LLM_STATE_LOADING;
    if (s == "unloading") return LLM_STATE_UNLOADING;
    return LLM_STATE_OTHER;
}

// 同步 GET 一个 URL，返回响应正文；失败返回空串。
bool HttpGet(const std::wstring& url, std::string& body) {
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {};
    wchar_t path[512] = {};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 512;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) return false;
    if (uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS) return false;

    HINTERNET session = WinHttpOpen(L"MonitorApp/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return false;

    INTERNET_PORT port = uc.nPort;
    if (port == 0) port = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? 443 : 80;

    HINTERNET connect = WinHttpConnect(session, host, port, 0);
    if (!connect) { WinHttpCloseHandle(session); return false; }

    HINTERNET request = WinHttpOpenRequest(connect, L"GET", path,
        nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    if (!request) { WinHttpCloseHandle(connect); WinHttpCloseHandle(session); return false; }

    WinHttpSetTimeouts(request, 1500, 1500, 1500, 3000);

    bool ok = false;
    if (WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(request, nullptr)) {
        DWORD status = 0, size = sizeof(status);
        if (WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) &&
            status == 200) {
            for (;;) {
                DWORD avail = 0;
                if (!WinHttpQueryDataAvailable(request, &avail)) break;
                if (avail == 0) break;
                char buf[4096];
                DWORD read = 0;
                if (avail > sizeof(buf)) avail = static_cast<DWORD>(sizeof(buf));
                if (!WinHttpReadData(request, buf, avail, &read) || read == 0) break;
                body.append(buf, read);
                if (body.size() > 256 * 1024) break;   // 上限 256 KB
            }
            ok = !body.empty();
        }
    }

    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    return ok;
}

}  // namespace

void Collector::CollectLLM(MonitorData& d) {
    std::wstring base = Config::Get().llm_api_url;
    if (base.empty()) return;   // 留空 = 不监控

    // 容错：没写协议头时补 http://
    if (base.rfind(L"http://", 0) != 0 && base.rfind(L"https://", 0) != 0) {
        base.insert(0, L"http://");
    }

    std::string body;
    if (!HttpGet(base + L"/metrics", body)) return;   // 服务未启动：显示 "--"

    // 定位 live 对象后在其作用域内查找，避免匹配其它位置的同名键
    const std::string liveKey = "\"live\"";
    size_t found = body.find(liveKey);
    if (found == std::string::npos) return;
    size_t livePos = found + liveKey.size();

    std::string state;
    if (!FindStringField(body, livePos, body.size(), "state", state)) return;

    double tok = -1, prefill = -1, lastDecode = -1;
    bool hasTok = FindNumberField(body, livePos, body.size(), "tok_s", tok);
    bool hasPrefill = FindNumberField(body, livePos, body.size(), "prefill_tok_s_mean", prefill);
    // 空闲回退：最近一条完成请求的解码速度（requests[0] 为最新）
    bool hasLast = FindNumberField(body, 0, body.size(), "decode_tok_s", lastDecode);

    d.llm_available = true;
    d.llm_state = MapLlmState(state);

    // 累计 token：totals 为引擎启动以来的累计计数器；
    // 与持久化基线做增量积分得到"安装以来"的累计值，跨会话不清零
    const std::string totalsKey = "\"totals\"";
    size_t tpos = body.find(totalsKey);
    if (tpos != std::string::npos) {
        tpos += totalsKey.size();
        while (tpos < body.size() && (body[tpos] == ' ' || body[tpos] == '\t' ||
                                      body[tpos] == '\r' || body[tpos] == '\n')) ++tpos;
        if (tpos < body.size() && body[tpos] == ':') {
            ++tpos;
            size_t tend = FindValueEnd(body, tpos);
            double since = 0, tin = 0, tout = 0;
            if (FindNumberField(body, tpos, tend, "since", since) &&
                FindNumberField(body, tpos, tend, "prompt_tokens", tin) &&
                FindNumberField(body, tpos, tend, "output_tokens", tout)) {
                double bSince = 0;
                uint64_t bIn = 0, bOut = 0;
                uint64_t curIn = static_cast<uint64_t>(tin > 0 ? tin : 0);
                uint64_t curOut = static_cast<uint64_t>(tout > 0 ? tout : 0);
                if (g_stats.HasEngBaseline(bSince, bIn, bOut) && std::abs(since - bSince) < 1.0) {
                    // 引擎未重启：积分自上次基线以来的增量
                    uint64_t dIn = curIn > bIn ? curIn - bIn : 0;
                    uint64_t dOut = curOut > bOut ? curOut - bOut : 0;
                    if (dIn || dOut) g_stats.AddLlmTokens(dIn, dOut);
                }
                // 引擎重启（since 变化）只重置基线，累计不清零
                g_stats.SetEngBaseline(since, curIn, curOut);
                d.llm_totals_ok = true;
                d.llm_total_in = g_stats.LifetimeLlmIn();
                d.llm_total_out = g_stats.LifetimeLlmOut();
            }
        }
    }

    // 生成速度：生成中严格取实时值；空闲显示上一条请求的速度；其它状态 --
    if (d.llm_state == LLM_STATE_GENERATING) {
        d.llm_tok_s = (hasTok && tok >= 0) ? tok : -1;
    } else if (d.llm_state == LLM_STATE_IDLE) {
        d.llm_tok_s = (hasLast && lastDecode >= 0) ? lastDecode : -1;
    } else {
        d.llm_tok_s = -1;
    }

    // 预填充速度：仅读取（预填充）与生成中有意义
    if ((d.llm_state == LLM_STATE_READING || d.llm_state == LLM_STATE_GENERATING)
        && hasPrefill && prefill >= 0) {
        d.llm_prefill_tok_s = prefill;
    } else {
        d.llm_prefill_tok_s = -1;
    }
}
