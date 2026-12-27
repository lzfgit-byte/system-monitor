#pragma once
// ============================================================
// Windows 性能计数器（PDH）查询封装
// 计数器路径使用英文名（PdhAddEnglishCounter 与系统语言无关）
// ============================================================

#include <string>
#include <vector>

struct CounterItem {
    std::wstring name;
    double value = 0;
};

class PdhQuery {
public:
    PdhQuery() = default;
    explicit PdhQuery(const std::wstring& counterPath);
    ~PdhQuery();

    PdhQuery(const PdhQuery&) = delete;
    PdhQuery& operator=(const PdhQuery&) = delete;

    bool Initialize(const std::wstring& counterPath);
    bool IsValid() const { return m_valid; }

    // 单值查询（_Total 或单个实例）
    bool QueryValue(double& value);

    // 通配符实例查询（如 "\GPU Engine(*)\..."），返回各实例的值
    bool QueryValues(std::vector<CounterItem>& values);

private:
    void* m_query = nullptr;     // HQUERY
    void* m_counter = nullptr;   // HCOUNTER
    bool m_valid = false;
};