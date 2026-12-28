#pragma once
// ============================================================
// 跨会话累计统计存储：按天聚合，保留最近 30 天
//
// 文件 %APPDATA%\Monitor\daily_stats.txt（纯 ASCII 行文本）：
//   D <日期> <磁盘读字节> <磁盘写字节> <CPU Wh> <GPU Wh> <活跃秒> <token输入> <token输出>
//   （旧版 6 字段行兼容读取，token 记 0）
//
// LLM 累计 token 单独持久化（不受 30 天清理影响，真正"安装以来"）：
//   %APPDATA%\Monitor\llm_tokens.txt：
//   L <累计输入> <累计输出> <引擎since> <引擎输入> <引擎输出>
// 后三项是引擎 totals 基线：采集端用增量积分得到累计值，
// 引擎重启（since 变化）时只重置基线、累计不清零。
//
// 启动时加载：各天记录进内存，终身累计 = 全部天记录之和，
// 超过 30 天的旧记录丢弃；运行中按采样增量累加（含当天小时桶），
// 由定时器周期回写、退出时再回写一次。
// ============================================================

#include <string>
#include <vector>
#include <cstdint>

struct DayRecord {
    std::wstring date;                 // "2026-12-27"
    uint64_t disk_read = 0;
    uint64_t disk_write = 0;
    double cpu_wh = 0;
    double gpu_wh = 0;
    uint64_t uptime = 0;               // 当天累计活跃秒
    uint64_t tok_in = 0;               // 当天累计输入 token
    uint64_t tok_out = 0;              // 当天累计输出 token
};

class StatsStore {
public:
    void Load();                       // 读文件、清理超期、汇总终身累计
    void Flush();                      // 全量回写文件

    // 累加一次采样增量（activeSec 为本次采样间隔秒；按天聚合，无小时粒度）
    void Add(uint64_t read, uint64_t write, double cpuWh, double gpuWh, uint64_t activeSec);

    uint64_t LifetimeRead() const { return m_life_read; }
    uint64_t LifetimeWrite() const { return m_life_write; }
    double LifetimeCpuWh() const { return m_life_cpu; }
    double LifetimeGpuWh() const { return m_life_gpu; }
    uint64_t LifetimeUptime() const { return m_life_uptime; }

    // LLM 累计 token（安装以来持久化，跨会话）
    uint64_t LifetimeLlmIn() const { return m_llm_in; }
    uint64_t LifetimeLlmOut() const { return m_llm_out; }
    void AddLlmTokens(uint64_t in, uint64_t out);   // 终身累计 + 当天按天聚合

    // 引擎 totals 基线（启动时从文件恢复；采集端每轮更新并随 Flush 回写）
    bool HasEngBaseline(double& since, uint64_t& in, uint64_t& out) const;
    void SetEngBaseline(double since, uint64_t in, uint64_t out);

    // 天记录按日期升序，当天在最后
    const std::vector<DayRecord>& Days() const { return m_days; }
    const DayRecord* Find(const std::wstring& date) const;
    const DayRecord* TodayRecord() const;   // 当天记录（无则 nullptr）

private:
    DayRecord& DayRef(const std::wstring& date);
    DayRecord* FindMut(const std::wstring& date);
    void LoadLlm();      // 读 llm_tokens.txt（累计值 + 引擎基线）
    void FlushLlm();     // 回写 llm_tokens.txt

    std::wstring m_today;
    std::vector<DayRecord> m_days;
    uint64_t m_life_read = 0, m_life_write = 0, m_life_uptime = 0;
    double m_life_cpu = 0, m_life_gpu = 0;

    uint64_t m_llm_in = 0, m_llm_out = 0;          // 安装以来累计 token
    bool m_eng_has_base = false;                   // 是否有引擎基线
    double m_eng_since = 0;
    uint64_t m_eng_in = 0, m_eng_out = 0;
};

extern StatsStore g_stats;
