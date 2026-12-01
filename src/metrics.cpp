// metrics.cpp - Win32 counter sampling implementation
#include "metrics.h"

#include <winsock2.h>
#include <iphlpapi.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#pragma comment(lib, "iphlpapi.lib")

namespace {

ULONGLONG FileTimeToU64(const FILETIME& ft) {
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return u.QuadPart;
}

// Wrap-safe delta for the 32-bit per-interface octet counters.
unsigned long DeltaU32(unsigned long now, unsigned long prev) {
    return (now >= prev) ? (now - prev) : (0xFFFFFFFFul - prev + now + 1ul);
}

// Convert an ANSI C string to std::wstring.
std::wstring Widen(const char* s) {
    if (s == nullptr || *s == '\0') {
        return {};
    }
    const int n = MultiByteToWideChar(CP_ACP, 0, s, -1, nullptr, 0);
    if (n <= 1) {
        return {};
    }
    std::wstring w(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_ACP, 0, s, -1, w.data(), n);
    return w;
}

}  // namespace

MetricsCollector::MetricsCollector() {
    // Prime CPU baseline so the first real sample is meaningful.
    FILETIME idle{}, kernel{}, user{};
    if (GetSystemTimes(&idle, &kernel, &user)) {
        prevIdle_ = FileTimeToU64(idle);
        prevKernel_ = FileTimeToU64(kernel);
        prevUser_ = FileTimeToU64(user);
        cpuPrimed_ = true;
    }
    QueryCpuTopology();
}

void MetricsCollector::QueryCpuTopology() {
    // Logical processor count (threads).
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    cpuThreads_ = static_cast<int>(si.dwNumberOfProcessors);

    // Physical core count via the relation table.
    DWORD len = 0;
    GetLogicalProcessorInformation(nullptr, &len);
    if (len == 0) {
        cpuCores_ = cpuThreads_;
        return;
    }
    std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> buf(
        len / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION) + 1);
    if (!GetLogicalProcessorInformation(buf.data(), &len)) {
        cpuCores_ = cpuThreads_;
        return;
    }
    int cores = 0;
    const size_t count = len / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION);
    for (size_t i = 0; i < count; ++i) {
        if (buf[i].Relationship == RelationProcessorCore) {
            ++cores;
        }
    }
    cpuCores_ = (cores > 0) ? cores : cpuThreads_;
}

Metrics MetricsCollector::Sample() {
    Metrics m;
    m.cpuPercent = SampleCpu();
    SampleMemory(m);
    SampleNetwork(m);
    SampleNetworkInfo(m);
    m.cpuCores = cpuCores_;
    m.cpuThreads = cpuThreads_;
    return m;
}

double MetricsCollector::SampleCpu() {
    FILETIME idle{}, kernel{}, user{};
    if (!GetSystemTimes(&idle, &kernel, &user)) {
        return 0.0;
    }

    const ULONGLONG idleU = FileTimeToU64(idle);
    const ULONGLONG kernelU = FileTimeToU64(kernel);  // includes idle
    const ULONGLONG userU = FileTimeToU64(user);

    double percent = 0.0;
    if (cpuPrimed_) {
        const ULONGLONG idleD = idleU - prevIdle_;
        const ULONGLONG totalD = (kernelU - prevKernel_) + (userU - prevUser_);
        if (totalD > 0) {
            const ULONGLONG busyD = totalD - idleD;
            percent = 100.0 * static_cast<double>(busyD) /
                      static_cast<double>(totalD);
            percent = std::clamp(percent, 0.0, 100.0);
        }
    }

    prevIdle_ = idleU;
    prevKernel_ = kernelU;
    prevUser_ = userU;
    cpuPrimed_ = true;
    return percent;
}

void MetricsCollector::SampleMemory(Metrics& out) {
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        out.memPercent = static_cast<double>(ms.dwMemoryLoad);
        out.memTotalBytes = static_cast<double>(ms.ullTotalPhys);
        out.memUsedBytes =
            out.memTotalBytes - static_cast<double>(ms.ullAvailPhys);
    }
}

void MetricsCollector::SampleNetwork(Metrics& out) {
    // GetIfTable returns a snapshot of all interfaces with 32-bit octet
    // counters; deltas give throughput. Wrap-safe via DeltaU32.
    ULONG bufLen = 0;
    GetIfTable(nullptr, &bufLen, FALSE);
    if (bufLen == 0) {
        return;
    }

    std::string storage(bufLen, '\0');
    auto* table = reinterpret_cast<MIB_IFTABLE*>(storage.data());
    if (GetIfTable(table, &bufLen, FALSE) != NO_ERROR) {
        return;
    }

    unsigned long inOctets = 0;
    unsigned long outOctets = 0;
    for (DWORD i = 0; i < table->dwNumEntries; ++i) {
        const MIB_IFROW& row = table->table[i];
        // Skip loopback and non-operational interfaces.
        if (row.dwType == IF_TYPE_SOFTWARE_LOOPBACK ||
            row.dwOperStatus != IF_OPER_STATUS_OPERATIONAL) {
            continue;
        }
        inOctets += row.dwInOctets;
        outOctets += row.dwOutOctets;
    }

    const ULONGLONG nowMs = GetTickCount64();
    if (netPrimed_) {
        const ULONGLONG dtMs = nowMs - prevNetTickMs_;
        if (dtMs > 0) {
            const double seconds = static_cast<double>(dtMs) / 1000.0;
            const unsigned long dIn = DeltaU32(inOctets, prevInOctets_);
            const unsigned long dOut = DeltaU32(outOctets, prevOutOctets_);
            out.downBps = static_cast<double>(dIn) / seconds;
            out.upBps = static_cast<double>(dOut) / seconds;
        }
    }

    prevInOctets_ = inOctets;
    prevOutOctets_ = outOctets;
    prevNetTickMs_ = nowMs;
    netPrimed_ = true;
}

void MetricsCollector::SampleNetworkInfo(Metrics& out) {
    // Resolve every active adapter with its IPv4 address.
    // Link-local (169.*.*.*) and loopback (127.*) addresses are ignored.
    out.nics.clear();

    ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                  GAA_FLAG_SKIP_DNS_SERVER;
    ULONG bufLen = 0;
    GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, nullptr, &bufLen);
    if (bufLen == 0) {
        return;
    }

    std::vector<char> storage(bufLen);
    auto* addrs = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data());
    if (GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, addrs, &bufLen) !=
        NO_ERROR) {
        return;
    }

    for (auto* a = addrs; a != nullptr; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp ||
            a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) {
            continue;
        }
        for (auto* u = a->FirstUnicastAddress; u != nullptr; u = u->Next) {
            if (u->Address.lpSockaddr == nullptr ||
                u->Address.lpSockaddr->sa_family != AF_INET) {
                continue;
            }
            const auto* sa =
                reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr);
            const unsigned char* b =
                reinterpret_cast<const unsigned char*>(&sa->sin_addr);
            if (b[0] == 169 || b[0] == 127) {
                continue;  // skip link-local / loopback
            }
            wchar_t ip[32] = {};
            swprintf_s(ip, L"%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
            NicInfo info;
            info.ipV4 = ip;
            info.name = (a->FriendlyName != nullptr) ? a->FriendlyName : L"";
            out.nics.push_back(std::move(info));
            break;  // first valid IPv4 per adapter
        }
    }
}

std::wstring FormatSpeed(double bps) {
    wchar_t buf[32] = {};
    if (bps < 1024.0) {
        swprintf_s(buf, L"%.0f B/s", bps);
    } else if (bps < 1024.0 * 1024.0) {
        swprintf_s(buf, L"%.1f KB/s", bps / 1024.0);
    } else if (bps < 1024.0 * 1024.0 * 1024.0) {
        swprintf_s(buf, L"%.2f MB/s", bps / (1024.0 * 1024.0));
    } else {
        swprintf_s(buf, L"%.2f GB/s", bps / (1024.0 * 1024.0 * 1024.0));
    }
    return buf;
}

std::wstring FormatBytes(double n) {
    wchar_t buf[32] = {};
    if (n >= 1024.0 * 1024.0 * 1024.0) {
        swprintf_s(buf, L"%.1fG", n / (1024.0 * 1024.0 * 1024.0));
    } else {
        swprintf_s(buf, L"%.0fM", n / (1024.0 * 1024.0));
    }
    return buf;
}
