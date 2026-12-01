// metrics.h - system metrics collection (CPU / memory / network)
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <string>
#include <vector>

// One active network adapter with its IPv4 address.
struct NicInfo {
    std::wstring name;           // adapter friendly name
    std::wstring ipV4;           // dotted IPv4 (never 169.*.*.* / 127.*)
};

// One-shot snapshot of all monitored metrics.
struct Metrics {
    double cpuPercent = 0.0;     // 0-100
    double memPercent = 0.0;     // 0-100
    double memUsedBytes = 0.0;
    double memTotalBytes = 0.0;
    double upBps = 0.0;          // bytes / sec
    double downBps = 0.0;        // bytes / sec
    int cpuCores = 0;            // physical cores
    int cpuThreads = 0;          // logical processors
    std::vector<NicInfo> nics;   // one entry per active adapter
};

// Samples counters once per tick and derives throughput from deltas.
class MetricsCollector {
public:
    MetricsCollector();

    // Take a sample. First call primes CPU/NET baselines (some rates are 0).
    Metrics Sample();

private:
    ULONGLONG prevIdle_ = 0;
    ULONGLONG prevKernel_ = 0;
    ULONGLONG prevUser_ = 0;
    unsigned long prevInOctets_ = 0;
    unsigned long prevOutOctets_ = 0;
    ULONGLONG prevNetTickMs_ = 0;
    bool cpuPrimed_ = false;
    bool netPrimed_ = false;
    int cpuCores_ = 0;
    int cpuThreads_ = 0;

    double SampleCpu();
    static void SampleMemory(Metrics& out);
    void SampleNetwork(Metrics& out);
    static void SampleNetworkInfo(Metrics& out);
    void QueryCpuTopology();
};

// Format bytes/sec as "B/s", "KB/s", "MB/s" or "GB/s".
std::wstring FormatSpeed(double bps);
// Format a byte count as "MB" or "GB".
std::wstring FormatBytes(double n);
