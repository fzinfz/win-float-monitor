// metrics.h - system metrics collection (CPU / memory / network)
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <array>
#include <map>
#include <string>
#include <vector>

// One active network adapter with its IPv4 address.
struct NicInfo {
    std::wstring name;           // SSID for Wi-Fi, else adapter friendly name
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
    double topDownBps = 0.0;     // fastest per-process TCP download rate
    std::wstring topDownProcess; // executable name for topDownBps
    double topUpBps = 0.0;       // fastest per-process TCP upload rate
    std::wstring topUpProcess;   // executable name for topUpBps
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
    struct TcpConnectionKey {
        DWORD pid = 0;
        int addressFamily = 0;
        std::array<unsigned char, 16> localAddress{};
        DWORD localScopeId = 0;
        DWORD localPort = 0;
        std::array<unsigned char, 16> remoteAddress{};
        DWORD remoteScopeId = 0;
        DWORD remotePort = 0;

        bool operator<(const TcpConnectionKey& other) const;
    };

    ULONGLONG prevIdle_ = 0;
    ULONGLONG prevKernel_ = 0;
    ULONGLONG prevUser_ = 0;
    ULONGLONG prevInOctets_ = 0;
    ULONGLONG prevOutOctets_ = 0;
    ULONGLONG prevNetTickMs_ = 0;
    ULONGLONG prevProcessNetTickMs_ = 0;
    struct TcpBytes {
        ULONGLONG in = 0;
        ULONGLONG out = 0;
    };
    std::map<TcpConnectionKey, TcpBytes> prevTcpBytes_;
    bool elevated_ = false;  // per-process TCP stats need an elevated token
    bool cpuPrimed_ = false;
    bool netPrimed_ = false;
    int cpuCores_ = 0;
    int cpuThreads_ = 0;

    double SampleCpu();
    static void SampleMemory(Metrics& out);
    void SampleNetwork(Metrics& out);
    void SampleProcessNetwork(Metrics& out);
    static void SampleNetworkInfo(Metrics& out);
    void QueryCpuTopology();
};

// True when this process runs with an elevated (administrator) token.
// Per-process TCP stats (SetPerTcpConnectionEStats) require elevation.
bool IsProcessElevated();

// Format bytes/sec as bits: "b/s", "Kb/s", "Mb/s" or "Gb/s" (SI 1000, integer).
std::wstring FormatSpeed(double bps);
// Format a byte count as "MB" or "GB".
std::wstring FormatBytes(double n);
