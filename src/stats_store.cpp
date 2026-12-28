#define _CRT_SECURE_NO_WARNINGS

#include "stats_store.h"
#include "common.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>

StatsStore g_stats;

// 保留天数（含当天）
static constexpr int kRetainDays = 30;

static std::string WtoA(const std::wstring& w) {
    if (w.empty()) return std::string();
    std::string s(w.size(), '\0');
    WideCharToMultiByte(CP_ACP, 0, w.c_str(), static_cast<int>(w.size()),
        &s[0], static_cast<int>(s.size()), nullptr, nullptr);
    return s;
}

static std::wstring AtoW(const std::string& s) {
    if (s.empty()) return std::wstring();
    std::wstring w(s.size(), L'\0');
    MultiByteToWideChar(CP_ACP, 0, s.c_str(), static_cast<int>(s.size()),
        &w[0], static_cast<int>(w.size()));
    return w;
}

// 保留截止日：今天往前 kRetainDays-1 天（ISO 格式可直接字符串比较）
static std::wstring CutoffDate() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    FILETIME ft{};
    SystemTimeToFileTime(&st, &ft);
    ULARGE_INTEGER u{};
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    u.QuadPart -= static_cast<ULONGLONG>(kRetainDays - 1) * 86400ull * 10000000ull;
    ft.dwLowDateTime = u.LowPart;
    ft.dwHighDateTime = u.HighPart;
    SYSTEMTIME out{};
    FileTimeToSystemTime(&ft, &out);
    wchar_t buf[16];
    swprintf(buf, 16, L"%04u-%02u-%02u", out.wYear, out.wMonth, out.wDay);
    return buf;
}

void StatsStore::Load() {
    m_days.clear();
    m_life_read = m_life_write = m_life_uptime = 0;
    m_life_cpu = m_life_gpu = 0;

    std::wstring path = AppDataDir() + L"\\daily_stats.txt";
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        std::string content;
        char buf[4096];
        DWORD got = 0;
        while (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got > 0) {
            content.append(buf, got);
        }
        CloseHandle(h);

        size_t pos = 0;
        while (pos < content.size()) {
            size_t nl = content.find('\n', pos);
            std::string line = content.substr(pos,
                nl == std::string::npos ? std::string::npos : nl - pos);
            pos = (nl == std::string::npos) ? content.size() : nl + 1;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == '#') continue;

            if (line[0] == 'D') {
                char date[32] = {};
                unsigned long long r = 0, w = 0, u = 0, ti = 0, to = 0;
                double c = 0, g = 0;
                // 新版 8 字段；旧版 6 字段（无 token）按 0 处理
                int got = sscanf(line.c_str(), "D %31s %llu %llu %lf %lf %llu %llu %llu",
                    date, &r, &w, &c, &g, &u, &ti, &to);
                if (got >= 6) {
                    DayRecord rec;
                    rec.date = AtoW(date);
                    rec.disk_read = r;
                    rec.disk_write = w;
                    rec.cpu_wh = c;
                    rec.gpu_wh = g;
                    rec.uptime = u;
                    if (got >= 8) { rec.tok_in = ti; rec.tok_out = to; }
                    m_days.push_back(rec);
                }
            } else if (line[0] == 'H') {
                // 旧版本的小时行：忽略（历史统计只到天）
            }
        }
    }

    // 按日期升序（文件内应已有序，兜底排序）
    std::sort(m_days.begin(), m_days.end(),
        [](const DayRecord& a, const DayRecord& b) { return a.date < b.date; });

    // 清理超期记录并汇总终身累计
    std::wstring cutoff = CutoffDate();
    std::vector<DayRecord> kept;
    for (const auto& rec : m_days) {
        if (rec.date < cutoff) continue;
        kept.push_back(rec);
    }
    m_days.swap(kept);
    for (const auto& rec : m_days) {
        m_life_read += rec.disk_read;
        m_life_write += rec.disk_write;
        m_life_cpu += rec.cpu_wh;
        m_life_gpu += rec.gpu_wh;
        m_life_uptime += rec.uptime;
    }

    LoadLlm();
}

// LLM 累计 token 与引擎基线：单行 L 记录
void StatsStore::LoadLlm() {
    m_llm_in = m_llm_out = 0;
    m_eng_has_base = false;

    std::wstring path = AppDataDir() + L"\\llm_tokens.txt";
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;

    char line[256] = {};
    DWORD got = 0;
    ReadFile(h, line, sizeof(line) - 1, &got, nullptr);
    CloseHandle(h);
    line[got] = '\0';

    unsigned long long ci = 0, co = 0, ei = 0, eo = 0;
    double es = 0;
    if (sscanf(line, "L %llu %llu %lf %llu %llu", &ci, &co, &es, &ei, &eo) == 5) {
        m_llm_in = ci;
        m_llm_out = co;
        m_eng_has_base = true;
        m_eng_since = es;
        m_eng_in = ei;
        m_eng_out = eo;
    }
}

bool StatsStore::HasEngBaseline(double& since, uint64_t& in, uint64_t& out) const {
    if (!m_eng_has_base) return false;
    since = m_eng_since;
    in = m_eng_in;
    out = m_eng_out;
    return true;
}

void StatsStore::SetEngBaseline(double since, uint64_t in, uint64_t out) {
    m_eng_has_base = true;
    m_eng_since = since;
    m_eng_in = in;
    m_eng_out = out;
}

void StatsStore::Flush() {
    std::string out = "# daily stats, retained 30 days\n";
    char line[256];
    for (const auto& rec : m_days) {
        std::string d = WtoA(rec.date);
        snprintf(line, sizeof(line), "D %s %llu %llu %.3f %.3f %llu %llu %llu\n",
            d.c_str(), rec.disk_read, rec.disk_write, rec.cpu_wh, rec.gpu_wh,
            rec.uptime, rec.tok_in, rec.tok_out);
        out += line;
    }

    std::wstring path = AppDataDir() + L"\\daily_stats.txt";
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0,
        nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(h, out.data(), static_cast<DWORD>(out.size()), &written, nullptr);
        CloseHandle(h);
    }

    FlushLlm();
}

void StatsStore::FlushLlm() {
    char line[256];
    snprintf(line, sizeof(line), "L %llu %llu %.3f %llu %llu\n",
        m_llm_in, m_llm_out, m_eng_since, m_eng_in, m_eng_out);

    std::wstring path = AppDataDir() + L"\\llm_tokens.txt";
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0,
        nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(h, line, static_cast<DWORD>(strlen(line)), &written, nullptr);
        CloseHandle(h);
    }
}

const DayRecord* StatsStore::Find(const std::wstring& date) const {
    for (const auto& rec : m_days) {
        if (rec.date == date) return &rec;
    }
    return nullptr;
}

DayRecord* StatsStore::FindMut(const std::wstring& date) {
    for (auto& rec : m_days) {
        if (rec.date == date) return &rec;
    }
    return nullptr;
}

DayRecord& StatsStore::DayRef(const std::wstring& date) {
    for (auto& rec : m_days) {
        if (rec.date == date) return rec;
    }
    m_days.push_back(DayRecord());          // 当天是最新日期，追加即保持升序
    m_days.back().date = date;
    return m_days.back();
}

// 今天的日期字符串（ISO 格式，与文件记录一致）
static std::wstring TodayDateStr() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char dateBuf[16];
    snprintf(dateBuf, sizeof(dateBuf), "%04d-%02d-%02d", st.wYear, st.wMonth, st.wDay);
    return AtoW(dateBuf);
}

void StatsStore::Add(uint64_t read, uint64_t write, double cpuWh, double gpuWh, uint64_t activeSec) {
    std::wstring day = TodayDateStr();

    DayRecord& rec = DayRef(day);
    rec.disk_read += read;
    rec.disk_write += write;
    rec.cpu_wh += cpuWh;
    rec.gpu_wh += gpuWh;
    rec.uptime += activeSec;

    m_life_read += read;
    m_life_write += write;
    m_life_cpu += cpuWh;
    m_life_gpu += gpuWh;
    m_life_uptime += activeSec;
}

// token 增量：终身累计（llm_tokens.txt）+ 当天按天聚合（daily_stats.txt）
void StatsStore::AddLlmTokens(uint64_t in, uint64_t out) {
    m_llm_in += in;
    m_llm_out += out;
    DayRecord& rec = DayRef(TodayDateStr());
    rec.tok_in += in;
    rec.tok_out += out;
}

const DayRecord* StatsStore::TodayRecord() const {
    return Find(TodayDateStr());
}
