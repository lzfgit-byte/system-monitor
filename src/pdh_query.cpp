#include "pdh_query.h"
#include <Pdh.h>
#include <PdhMsg.h>
#include <cstdlib>

#pragma comment(lib, "pdh.lib")

PdhQuery::PdhQuery(const std::wstring& counterPath) {
    Initialize(counterPath);
}

PdhQuery::~PdhQuery() {
    if (m_query) {
        PdhCloseQuery(static_cast<HQUERY>(m_query));
        m_query = nullptr;
        m_counter = nullptr;
        m_valid = false;
    }
}

bool PdhQuery::Initialize(const std::wstring& counterPath) {
    if (m_valid) return true;

    HQUERY query = nullptr;
    if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS)
        return false;

    HCOUNTER counter = nullptr;
    // 优先用英文计数器名（与系统显示语言无关）；失败再试本地化名称
    PDH_STATUS st = PdhAddEnglishCounterW(query, counterPath.c_str(), 0, &counter);
    if (st != ERROR_SUCCESS) {
        st = PdhAddCounterW(query, counterPath.c_str(), 0, &counter);
    }
    if (st != ERROR_SUCCESS) {
        PdhCloseQuery(query);
        return false;
    }

    // 预热：PDH 至少需要采集两次才能算出速率类计数器的值
    PdhCollectQueryData(query);

    m_query = query;
    m_counter = counter;
    m_valid = true;
    return true;
}

bool PdhQuery::QueryValue(double& value) {
    if (!m_valid) return false;

    HQUERY query = static_cast<HQUERY>(m_query);
    HCOUNTER counter = static_cast<HCOUNTER>(m_counter);

    if (PdhCollectQueryData(query) != ERROR_SUCCESS)
        return false;

    PDH_FMT_COUNTERVALUE cv = {};
    DWORD len = 0;
    if (PdhGetFormattedCounterValue(counter, PDH_FMT_DOUBLE, &len, &cv) != ERROR_SUCCESS)
        return false;

    value = cv.doubleValue;
    return true;
}

bool PdhQuery::QueryValues(std::vector<CounterItem>& values) {
    if (!m_valid) return false;

    HQUERY query = static_cast<HQUERY>(m_query);
    HCOUNTER counter = static_cast<HCOUNTER>(m_counter);

    if (PdhCollectQueryData(query) != ERROR_SUCCESS)
        return false;

    values.clear();

    DWORD bufSize = 0;
    DWORD itemCount = 0;
    PDH_FMT_COUNTERVALUE_ITEM* items = nullptr;

    PDH_STATUS st = PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bufSize, &itemCount, items);
    if (st == PDH_MORE_DATA) {
        items = static_cast<PDH_FMT_COUNTERVALUE_ITEM*>(malloc(bufSize));
        if (!items) return false;

        st = PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bufSize, &itemCount, items);
        if (st != ERROR_SUCCESS) {
            free(items);
            return false;
        }

        for (DWORD i = 0; i < itemCount; ++i) {
            CounterItem item;
            item.value = items[i].FmtValue.doubleValue;
            // W 版接口的 szName 已是宽字符
            item.name = items[i].szName;
            values.push_back(std::move(item));
        }
        free(items);
        return true;
    }

    return st == ERROR_SUCCESS;
}
