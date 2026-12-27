#pragma once
// ============================================================
// NVIDIA 管理库（NVML）封装
// 动态加载 nvml.dll（或 nvmi.dll），无 NVIDIA 显卡或加载失败时
// 所有查询返回 false，不影响程序运行。
// ============================================================

#include <cstdint>

struct NvmlUtilization {
    unsigned gpu = 0;       // GPU 核心使用率 %
    unsigned memory = 0;    // 显存控制器使用率 %
};

struct NvmlMemoryInfo {
    uint64_t total = 0;     // 显存总量 字节
    uint64_t free = 0;      // 显存空闲 字节
    uint64_t used = 0;      // 显存已用 字节
};

class NvmlHelper {
public:
    ~NvmlHelper();

    bool Initialize();
    bool IsReady() const { return m_device != nullptr; }

    bool QueryUtilization(NvmlUtilization& out);
    bool QueryMemoryInfo(NvmlMemoryInfo& out);
    bool QueryTemperature(int& tempC);
    bool QueryPowerUsage(double& watts);   // 功耗（瓦）
    bool QueryFanSpeed(int& rpm);          // 风扇转速（RPM）

    void Shutdown();

private:
    void* m_lib = nullptr;       // HMODULE
    void* m_device = nullptr;    // nvmlDevice_t（本身为指针类型）

    int (*m_fnInit)() = nullptr;
    int (*m_fnShutdown)() = nullptr;
    int (*m_fnGetCount)(unsigned*) = nullptr;
    int (*m_fnGetHandle)(unsigned, void**) = nullptr;
    int (*m_fnGetUtilization)(void*, NvmlUtilization*) = nullptr;
    int (*m_fnGetMemory)(void*, NvmlMemoryInfo*) = nullptr;
    int (*m_fnGetTemperature)(void*, int, unsigned*) = nullptr;
    int (*m_fnGetPower)(void*, unsigned*) = nullptr;      // 毫瓦
    int (*m_fnGetFanSpeed)(void*, unsigned*) = nullptr;   // RPM
};
