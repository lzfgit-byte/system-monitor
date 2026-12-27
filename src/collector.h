#pragma once
// ============================================================
// 监控数据采集器
//
// 架构参考 TrafficMonitor：
//   - UI 线程的定时器只负责"触发"（SetEvent）
//   - 独立工作线程执行实际采集，避免阻塞 UI
//   - 采集完成后写全局数据快照并 PostMessage 通知界面刷新
//
// 数据来源：
//   CPU 使用率   ：PDH 性能计数器（主）/ GetSystemTimes 差分（兜底）
//   内存         ：GlobalMemoryStatusEx
//   网速         ：GetIfTable2 累计字节差分（64 位计数器，无回绕问题）
//   磁盘         ：PDH（占用率/读写速度）+ GetDiskFreeSpaceEx（容量）
//   磁盘         ：PDH（占用率/读写速度）
//   GPU          ：NVML（使用率/显存/温度/功率/风扇），PDH GPU Engine 兜底
//   CPU 温度/功率/风扇：读取 cputemp.exe 辅助进程写入的共享文件
// ============================================================

#include "common.h"
#include "pdh_query.h"
#include "nvml_helper.h"
// netioapi.h（经 iphlpapi.h 引入）在用户模式下要求预先包含以下头文件：
// ws2def.h（ADDRESS_FAMILY/SCOPE_ID）、ws2ipdef.h（启用 MIB_IF_ROW2）、ifdef.h（IFTYPE）
#include <ws2def.h>
#include <ws2ipdef.h>
#include <ifdef.h>
#include <iphlpapi.h>

class Collector {
public:
    void Start();
    void Stop();
    void RequestSample();        // 由定时器调用：请求一次采集
    MonitorData Snapshot();      // 线程安全快照
    void ThreadProc();           // 采集线程主体

private:
    void CollectAll();

    void CollectCpu(MonitorData& d);
    void CollectMemory(MonitorData& d);
    void CollectNetwork(MonitorData& d);
    void CollectDisk(MonitorData& d);
    void CollectGpu(MonitorData& d);
    void CollectCpuTemp(MonitorData& d);
    void CollectCpuPowerFan(MonitorData& d);

    HANDLE m_thread = nullptr;
    HANDLE m_event = nullptr;    // 采样请求事件（自动复位）
    volatile bool m_running = false;

    // CPU
    PdhQuery m_cpu_pdh;
    bool m_cpu_pdh_tried = false;
    FILETIME m_prev_idle{}, m_prev_kernel{}, m_prev_user{};
    bool m_has_prev_time = false;

    // 网络：上次累计字节数与采样时刻
    uint64_t m_last_in_bytes = 0;
    uint64_t m_last_out_bytes = 0;
    uint64_t m_last_sample_ms = 0;

    // 磁盘
    PdhQuery m_disk_idle_pdh;
    PdhQuery m_disk_read_pdh;
    PdhQuery m_disk_write_pdh;
    bool m_disk_pdh_tried = false;

    // GPU
    NvmlHelper m_nvml;
    bool m_nvml_tried = false;
    PdhQuery m_gpu_pdh;
    bool m_gpu_pdh_tried = false;

    // 本次运行累计统计
    ULONGLONG m_start_tick = 0;          // 启动时刻
    ULONGLONG m_last_collect_ms = 0;     // 上次采样时刻
    uint64_t m_total_read_bytes = 0;
    uint64_t m_total_write_bytes = 0;
    double m_cpu_energy_wh = 0;
    double m_gpu_energy_wh = 0;
};

extern Collector g_collector;
