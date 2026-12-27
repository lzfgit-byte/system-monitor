#include "nvml_helper.h"
#include <windows.h>

// NVML 常量
static constexpr int NVML_SUCCESS = 0;
static constexpr int NVML_TEMPERATURE_GPU = 0;

NvmlHelper::~NvmlHelper() {
    Shutdown();
}

bool NvmlHelper::Initialize() {
    if (m_device) return true;

    HMODULE lib = LoadLibraryExW(L"nvml.dll", nullptr, 0);
    if (!lib) lib = LoadLibraryExW(L"nvmi.dll", nullptr, 0);
    if (!lib) return false;

    auto proc = [&](const char* name) -> FARPROC {
        return GetProcAddress(lib, name);
    };

    m_fnInit = reinterpret_cast<int (*)()>(proc("nvmlInit_v2"));
    if (!m_fnInit) m_fnInit = reinterpret_cast<int (*)()>(proc("nvmlInit"));

    m_fnShutdown = reinterpret_cast<int (*)()>(proc("nvmlShutdown"));

    m_fnGetCount = reinterpret_cast<int (*)(unsigned*)>(proc("nvmlDeviceGetCount_v2"));
    if (!m_fnGetCount) m_fnGetCount = reinterpret_cast<int (*)(unsigned*)>(proc("nvmlDeviceGetCount"));

    m_fnGetHandle = reinterpret_cast<int (*)(unsigned, void**)>(proc("nvmlDeviceGetHandleByIndex_v2"));
    if (!m_fnGetHandle) m_fnGetHandle = reinterpret_cast<int (*)(unsigned, void**)>(proc("nvmlDeviceGetHandleByIndex"));

    m_fnGetUtilization = reinterpret_cast<int (*)(void*, NvmlUtilization*)>(proc("nvmlDeviceGetUtilizationRates"));
    m_fnGetMemory = reinterpret_cast<int (*)(void*, NvmlMemoryInfo*)>(proc("nvmlDeviceGetMemoryInfo"));
    m_fnGetTemperature = reinterpret_cast<int (*)(void*, int, unsigned*)>(proc("nvmlDeviceGetTemperature"));
    m_fnGetPower = reinterpret_cast<int (*)(void*, unsigned*)>(proc("nvmlDeviceGetPowerUsage"));
    m_fnGetFanSpeed = reinterpret_cast<int (*)(void*, unsigned*)>(proc("nvmlDeviceGetFanSpeed"));

    bool inited = false;
    auto fail = [&]() {
        if (inited && m_fnShutdown) m_fnShutdown();
        FreeLibrary(lib);
        m_fnInit = nullptr;
        m_fnShutdown = nullptr;
        m_fnGetCount = nullptr;
        m_fnGetHandle = nullptr;
        m_fnGetUtilization = nullptr;
        m_fnGetMemory = nullptr;
        m_fnGetTemperature = nullptr;
        m_fnGetPower = nullptr;
        m_fnGetFanSpeed = nullptr;
        return false;
    };

    if (!m_fnInit || !m_fnGetCount || !m_fnGetHandle || !m_fnGetUtilization || !m_fnGetMemory)
        return fail();

    if (m_fnInit() != NVML_SUCCESS)
        return fail();
    inited = true;

    unsigned count = 0;
    if (m_fnGetCount(&count) != NVML_SUCCESS || count == 0)
        return fail();

    // 取第一块 NVIDIA 显卡（独显通常就是它）
    if (m_fnGetHandle(0, &m_device) != NVML_SUCCESS || !m_device)
        return fail();

    m_lib = lib;
    return true;
}

bool NvmlHelper::QueryUtilization(NvmlUtilization& out) {
    if (!m_device || !m_fnGetUtilization) return false;
    return m_fnGetUtilization(m_device, &out) == NVML_SUCCESS;
}

bool NvmlHelper::QueryMemoryInfo(NvmlMemoryInfo& out) {
    if (!m_device || !m_fnGetMemory) return false;
    return m_fnGetMemory(m_device, &out) == NVML_SUCCESS;
}

bool NvmlHelper::QueryTemperature(int& tempC) {
    if (!m_device || !m_fnGetTemperature) return false;
    unsigned t = 0;
    if (m_fnGetTemperature(m_device, NVML_TEMPERATURE_GPU, &t) != NVML_SUCCESS)
        return false;
    tempC = static_cast<int>(t);
    return true;
}

bool NvmlHelper::QueryPowerUsage(double& watts) {
    if (!m_device || !m_fnGetPower) return false;
    unsigned mw = 0;
    if (m_fnGetPower(m_device, &mw) != NVML_SUCCESS) return false;
    watts = static_cast<double>(mw) / 1000.0;
    return true;
}

bool NvmlHelper::QueryFanSpeed(int& rpm) {
    if (!m_device || !m_fnGetFanSpeed) return false;
    unsigned r = 0;
    if (m_fnGetFanSpeed(m_device, &r) != NVML_SUCCESS) return false;
    rpm = static_cast<int>(r);
    return true;
}

void NvmlHelper::Shutdown() {
    if (m_lib) {
        if (m_fnShutdown) m_fnShutdown();
        FreeLibrary(static_cast<HMODULE>(m_lib));
        m_lib = nullptr;
    }
    m_device = nullptr;
    m_fnInit = nullptr;
    m_fnShutdown = nullptr;
    m_fnGetCount = nullptr;
    m_fnGetHandle = nullptr;
    m_fnGetUtilization = nullptr;
    m_fnGetMemory = nullptr;
    m_fnGetTemperature = nullptr;
    m_fnGetPower = nullptr;
    m_fnGetFanSpeed = nullptr;
}
