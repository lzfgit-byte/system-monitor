// CPU 温度/功率/风扇辅助进程：每秒读取并写入共享文件
// 主程序 (monitor.exe) 读取 %APPDATA%\Monitor\cpu_temp.txt、cpu_power.txt、cpu_fan.txt
using System;
using System.IO;
using System.Threading;
using System.Text;
using LibreHardwareMonitor.Hardware;

string dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "Monitor");
Directory.CreateDirectory(dir);
string tempPath = Path.Combine(dir, "cpu_temp.txt");
string powerPath = Path.Combine(dir, "cpu_power.txt");
string fanPath = Path.Combine(dir, "cpu_fan.txt");
string errPath = Path.Combine(dir, "cputemp_error.log");

// 启用主板：CPU 风扇转速来自主板 SuperIO 传感器
var computer = new Computer { IsCpuEnabled = true, IsMotherboardEnabled = true };
try
{
    computer.Open();
}
catch (Exception ex)
{
    try { File.WriteAllText(errPath, ex.ToString()); } catch { }
    Console.Error.WriteLine("LHM 打开失败: " + ex.Message);
    return 1;
}

// --probe：枚举全部硬件/传感器写入 probe.log，用于诊断读不到的值
if (args.Length > 0 && args[0] == "--probe") {
    var sb = new System.Text.StringBuilder();
    try {
        foreach (var hardware in computer.Hardware)
        foreach (var hw in Flatten(hardware)) {
            sb.AppendLine($"{hw.HardwareType} | {hw.Name}");
            hw.Update();
            foreach (var sensor in hw.Sensors) {
                sb.AppendLine($"  {sensor.SensorType} | {sensor.Name} = {sensor.Value?.ToString() ?? "null"}");
            }
        }
    } catch (Exception ex) {
        sb.AppendLine("ERR: " + ex.Message);
    }
    File.WriteAllText(Path.Combine(dir, "probe.log"), sb.ToString());
    return 0;
}

// 递归展开硬件树：主板对象的 Sensors 恒为空，真正的传感器挂在
// SubHardware（SuperIOHardware 等子设备）上
static IEnumerable<IHardware> Flatten(IHardware root)
{
    yield return root;
    foreach (var sub in root.SubHardware)
    {
        foreach (var child in Flatten(sub)) yield return child;
    }
}

// 启动者（monitor.exe）的 PID + 创建时间：它消失后辅助进程自行退出。辅助进程是提权
// 进程，中等完整性级别的主程序/安装程序无法用 TerminateProcess/taskkill 杀它，
// 残留会锁住 DLL 导致升级安装 DeleteFile 失败（错误代码 5），故自杀兜底。
// 创建时间一并校验：主进程退出后 PID 可能被其它进程复用，只查 PID 存在会误判
// "启动者还活着"而永久残留
int parentPid = 0;
ulong parentCt = 0;
foreach (var a in args)
{
    int colon = a.IndexOf(':');
    if (colon > 0 && int.TryParse(a.Substring(0, colon), out int p) &&
        ulong.TryParse(a.Substring(colon + 1), out ulong ct))
    {
        parentPid = p;
        parentCt = ct;
        break;
    }
    if (int.TryParse(a, out int p2)) { parentPid = p2; break; }
}

static bool LauncherAlive(int pid, ulong expectedCt)
{
    if (pid <= 0) return true;
    try
    {
        using var proc = System.Diagnostics.Process.GetProcessById(pid);
        if (proc.HasExited) return false;
        if (expectedCt == 0) return true;   // 旧格式参数：无创建时间，只查 PID
        // PID 可能被复用：创建时间不一致说明当前进程不是启动者实例
        return proc.StartTime == System.DateTime.FromFileTimeUtc((long)expectedCt).ToLocalTime();
    }
    catch { return false; }
}

while (true)
{
    if (!LauncherAlive(parentPid, parentCt)) return 0;   // 启动者已退出：自行关闭，不残留

    float temp = -1;
    float power = -1;
    float fan = -1;

    try
    {
        foreach (var hardware in computer.Hardware)
        foreach (var hw in Flatten(hardware))
        {
            hw.Update();

            if (hw.HardwareType == HardwareType.Cpu)
            {
                float? tctl = null;
                float coreSum = 0;
                int coreCount = 0;

                foreach (var sensor in hw.Sensors)
                {
                    if (sensor.Value is null) continue;
                    float v = sensor.Value.Value;

                    if (sensor.SensorType == SensorType.Temperature)
                    {
                        // AMD 封装温度（Tctl/Tdie）优先
                        if (sensor.Name.Contains("Tctl") || sensor.Name.Contains("Tdie"))
                        {
                            tctl ??= v;
                        }
                        // 各核心温度用于兜底平均
                        else if (sensor.Name.StartsWith("Core"))
                        {
                            coreSum += v;
                            coreCount++;
                        }
                    }
                    else if (sensor.SensorType == SensorType.Power && sensor.Name.Contains("Package"))
                    {
                        // AMD 封装功率（PPT）
                        power = v;
                    }
                }

                if (tctl is not null) temp = tctl.Value;
                else if (coreCount > 0) temp = coreSum / coreCount;
            }
            // 风扇传感器挂在 SuperIO 子硬件上（HardwareType 是 SuperIO 而非 Motherboard）
            else if (hw.HardwareType == HardwareType.Motherboard || hw.HardwareType == HardwareType.SuperIO)
            {
                // CPU 风扇转速：优先取名字含 "CPU" 的风扇传感器，
                // 没有则退回全板转速最高的风扇
                float best = -1;
                float max = -1;
                foreach (var sensor in hw.Sensors)
                {
                    if (sensor.SensorType != SensorType.Fan || sensor.Value is null) continue;
                    float v = sensor.Value.Value;
                    if (v > max) max = v;
                    if (sensor.Name.Contains("CPU") && v > best) best = v;
                }
                fan = best > 0 ? best : max;
            }
        }
    }
    catch
    {
        // 单次读取失败忽略，下一轮重试
    }

    // 只写合理值（无权限时传感器返回 0，跳过即可让主程序显示 "--"）
    if (temp >= 5 && temp < 150)
    {
        try { File.WriteAllText(tempPath, temp.ToString("F1")); } catch { }
    }
    if (power >= 0.5 && power < 1000)
    {
        try { File.WriteAllText(powerPath, power.ToString("F1")); } catch { }
    }
    if (fan > 0 && fan <= 30000)
    {
        try { File.WriteAllText(fanPath, fan.ToString("F0")); } catch { }
    }

    Thread.Sleep(1000);
}
