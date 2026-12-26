// metrics.cpp - Win32 counter sampling implementation
#include "metrics.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <tlhelp32.h>
#include <wlanapi.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "advapi32.lib")  // OpenProcessToken / GetTokenInformation
#pragma comment(lib, "wlanapi.lib")  // WlanOpenHandle / WlanQueryInterface

namespace {

ULONGLONG FileTimeToU64(const FILETIME& ft) {
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return u.QuadPart;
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

std::wstring ProcessNameForPid(DWORD pid) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return {};
    }
    std::wstring name;
    PROCESSENTRY32W pe{sizeof(pe)};
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == pid) {
                name = pe.szExeFile;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return name;
}

// "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}" — matches AdapterName style.
std::wstring GuidToString(const GUID& g) {
    wchar_t buf[64] = {};
    swprintf_s(buf,
               L"{%08lX-%04hX-%04hX-%02hhX%02hhX-%02hhX%02hhX%02hhX%02hhX%02hhX%02hhX}",
               g.Data1, g.Data2, g.Data3, g.Data4[0], g.Data4[1], g.Data4[2],
               g.Data4[3], g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return buf;
}

// SSID of every currently connected Wi-Fi interface, keyed by interface GUID.
std::map<std::wstring, std::wstring> QueryWifiSsids() {
    std::map<std::wstring, std::wstring> byGuid;
    HANDLE client = nullptr;
    DWORD negotiated = 0;
    if (WlanOpenHandle(2, nullptr, &negotiated, &client) != ERROR_SUCCESS) {
        return byGuid;
    }

    WLAN_INTERFACE_INFO_LIST* list = nullptr;
    if (WlanEnumInterfaces(client, nullptr, &list) == ERROR_SUCCESS) {
        for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
            const GUID& guid = list->InterfaceInfo[i].InterfaceGuid;
            WLAN_CONNECTION_ATTRIBUTES* conn = nullptr;
            DWORD size = 0;
            if (WlanQueryInterface(client, &guid,
                                   wlan_intf_opcode_current_connection, nullptr,
                                   &size, reinterpret_cast<PVOID*>(&conn),
                                   nullptr) != ERROR_SUCCESS ||
                conn == nullptr) {
                continue;
            }
            std::wstring ssid;
            if (conn->isState == wlan_interface_state_connected) {
                const DOT11_SSID& raw =
                    conn->wlanAssociationAttributes.dot11Ssid;
                if (raw.uSSIDLength > 0) {
                    const int n = MultiByteToWideChar(
                        CP_UTF8, 0, reinterpret_cast<const char*>(raw.ucSSID),
                        static_cast<int>(raw.uSSIDLength), nullptr, 0);
                    if (n > 0) {
                        ssid.resize(static_cast<size_t>(n));
                        MultiByteToWideChar(
                            CP_UTF8, 0,
                            reinterpret_cast<const char*>(raw.ucSSID),
                            static_cast<int>(raw.uSSIDLength), ssid.data(), n);
                    }
                }
                if (ssid.empty() && conn->strProfileName[0] != L'\0') {
                    ssid = conn->strProfileName;  // hidden SSID
                }
            }
            WlanFreeMemory(conn);
            if (!ssid.empty()) {
                byGuid[GuidToString(guid)] = ssid;
            }
        }
        WlanFreeMemory(list);
    }
    WlanCloseHandle(client, nullptr);
    return byGuid;
}

}  // namespace

// True when this process runs with an elevated (administrator) token.
// SetPerTcpConnectionEStats on other processes' connections requires it.
bool IsProcessElevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    const BOOL ok = GetTokenInformation(token, TokenElevation, &elevation,
                                        sizeof(elevation), &size);
    CloseHandle(token);
    return ok && elevation.TokenIsElevated != 0;
}

bool MetricsCollector::TcpConnectionKey::operator<(
    const TcpConnectionKey& other) const {
    return std::tie(pid, addressFamily, localAddress, localScopeId, localPort,
                    remoteAddress, remoteScopeId, remotePort) <
           std::tie(other.pid, other.addressFamily, other.localAddress,
                    other.localScopeId, other.localPort, other.remoteAddress,
                    other.remoteScopeId, other.remotePort);
}

MetricsCollector::MetricsCollector() {
    elevated_ = IsProcessElevated();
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
    SampleProcessNetwork(m);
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
    // GetIfTable2 returns one row per interface with 64-bit octet counters.
    // One physical NIC shows up as several rows: the real interface plus one
    // clone per bound NDIS filter driver (QoS Packet Scheduler, Npcap, WFP
    // ...), each mirroring the same octet counters. Summing every row counts
    // traffic once per filter and inflates the rate (8x on some machines), so
    // skip the FilterInterface rows and only sum the real interfaces.
    PMIB_IF_TABLE2 table = nullptr;
    if (GetIfTable2(&table) != NO_ERROR) {
        return;
    }

    ULONGLONG inOctets = 0;
    ULONGLONG outOctets = 0;
    for (ULONG i = 0; i < table->NumEntries; ++i) {
        const MIB_IF_ROW2& row = table->Table[i];
        // Skip loopback, non-operational interfaces and NDIS filter clones.
        if (row.Type == IF_TYPE_SOFTWARE_LOOPBACK ||
            row.OperStatus != IfOperStatusUp ||
            row.InterfaceAndOperStatusFlags.FilterInterface) {
            continue;
        }
        inOctets += row.InOctets;
        outOctets += row.OutOctets;
    }
    FreeMibTable(table);

    const ULONGLONG nowMs = GetTickCount64();
    if (netPrimed_) {
        const ULONGLONG dtMs = nowMs - prevNetTickMs_;
        if (dtMs > 0) {
            const double seconds = static_cast<double>(dtMs) / 1000.0;
            // 64-bit counters: plain deltas are wrap-safe in practice.
            out.downBps =
                static_cast<double>(inOctets - prevInOctets_) / seconds;
            out.upBps = static_cast<double>(outOctets - prevOutOctets_) / seconds;
        }
    }

    prevInOctets_ = inOctets;
    prevOutOctets_ = outOctets;
    prevNetTickMs_ = nowMs;
    netPrimed_ = true;
}

void MetricsCollector::SampleProcessNetwork(Metrics& out) {
    if (!elevated_) {
        return;  // SetPerTcpConnectionEStats fails with ACCESS_DENIED otherwise
    }
    const ULONGLONG nowMs = GetTickCount64();
    std::map<TcpConnectionKey, TcpBytes> current;
    std::map<DWORD, ULONGLONG> receivedByPid;
    std::map<DWORD, ULONGLONG> sentByPid;

    // Enable TCP data estimation and snapshot cumulative received/sent bytes.
    // Deltas are tracked per connection so reconnects cannot create spikes.
    auto record = [&](const TcpConnectionKey& key, auto row) {
        TCP_ESTATS_DATA_RW_v0 enable{};
        enable.EnableCollection = TRUE;
        DWORD status = 0;
        if constexpr (std::is_same_v<decltype(row), MIB_TCPROW>) {
            status = SetPerTcpConnectionEStats(
                &row, TcpConnectionEstatsData,
                reinterpret_cast<PUCHAR>(&enable), 0, sizeof(enable), 0);
        } else {
            status = SetPerTcp6ConnectionEStats(
                &row, TcpConnectionEstatsData,
                reinterpret_cast<PUCHAR>(&enable), 0, sizeof(enable), 0);
        }
        if (status != NO_ERROR) {
            return;
        }

        TCP_ESTATS_DATA_ROD_v0 data{};
        if constexpr (std::is_same_v<decltype(row), MIB_TCPROW>) {
            status = GetPerTcpConnectionEStats(
                &row, TcpConnectionEstatsData, nullptr, 0, 0, nullptr, 0, 0,
                reinterpret_cast<PUCHAR>(&data), 0, sizeof(data));
        } else {
            status = GetPerTcp6ConnectionEStats(
                &row, TcpConnectionEstatsData, nullptr, 0, 0, nullptr, 0, 0,
                reinterpret_cast<PUCHAR>(&data), 0, sizeof(data));
        }
        if (status != NO_ERROR) {
            return;
        }

        current[key] = {data.DataBytesIn, data.DataBytesOut};
        const auto previous = prevTcpBytes_.find(key);
        if (previous != prevTcpBytes_.end()) {
            if (data.DataBytesIn >= previous->second.in) {
                receivedByPid[key.pid] += data.DataBytesIn - previous->second.in;
            }
            if (data.DataBytesOut >= previous->second.out) {
                sentByPid[key.pid] += data.DataBytesOut - previous->second.out;
            }
        }
    };

    ULONG size = 0;
    if (GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET,
                            TCP_TABLE_OWNER_PID_ALL, 0) ==
        ERROR_INSUFFICIENT_BUFFER) {
        std::vector<BYTE> storage(size);
        auto* table = reinterpret_cast<MIB_TCPTABLE_OWNER_PID*>(storage.data());
        if (GetExtendedTcpTable(table, &size, FALSE, AF_INET,
                                TCP_TABLE_OWNER_PID_ALL, 0) == NO_ERROR) {
            for (DWORD i = 0; i < table->dwNumEntries; ++i) {
                const auto& source = table->table[i];
                if (source.dwState != MIB_TCP_STATE_ESTAB) {
                    continue;
                }
                TcpConnectionKey key;
                key.pid = source.dwOwningPid;
                key.addressFamily = AF_INET;
                key.localPort = source.dwLocalPort;
                key.remotePort = source.dwRemotePort;
                memcpy(key.localAddress.data(), &source.dwLocalAddr,
                       sizeof(source.dwLocalAddr));
                memcpy(key.remoteAddress.data(), &source.dwRemoteAddr,
                       sizeof(source.dwRemoteAddr));
                MIB_TCPROW row{};
                row.dwState = source.dwState;
                row.dwLocalAddr = source.dwLocalAddr;
                row.dwLocalPort = source.dwLocalPort;
                row.dwRemoteAddr = source.dwRemoteAddr;
                row.dwRemotePort = source.dwRemotePort;
                record(key, row);
            }
        }
    }

    size = 0;
    if (GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET6,
                            TCP_TABLE_OWNER_PID_ALL, 0) ==
        ERROR_INSUFFICIENT_BUFFER) {
        std::vector<BYTE> storage(size);
        auto* table = reinterpret_cast<MIB_TCP6TABLE_OWNER_PID*>(storage.data());
        if (GetExtendedTcpTable(table, &size, FALSE, AF_INET6,
                                TCP_TABLE_OWNER_PID_ALL, 0) == NO_ERROR) {
            for (DWORD i = 0; i < table->dwNumEntries; ++i) {
                const auto& source = table->table[i];
                if (source.dwState != MIB_TCP_STATE_ESTAB) {
                    continue;
                }
                TcpConnectionKey key;
                key.pid = source.dwOwningPid;
                key.addressFamily = AF_INET6;
                key.localScopeId = source.dwLocalScopeId;
                key.localPort = source.dwLocalPort;
                key.remoteScopeId = source.dwRemoteScopeId;
                key.remotePort = source.dwRemotePort;
                memcpy(key.localAddress.data(), source.ucLocalAddr,
                       key.localAddress.size());
                memcpy(key.remoteAddress.data(), source.ucRemoteAddr,
                       key.remoteAddress.size());
                MIB_TCP6ROW row{};
                row.State = static_cast<MIB_TCP_STATE>(source.dwState);
                row.dwLocalScopeId = source.dwLocalScopeId;
                row.dwLocalPort = source.dwLocalPort;
                row.dwRemoteScopeId = source.dwRemoteScopeId;
                row.dwRemotePort = source.dwRemotePort;
                memcpy(&row.LocalAddr, source.ucLocalAddr,
                       sizeof(row.LocalAddr));
                memcpy(&row.RemoteAddr, source.ucRemoteAddr,
                       sizeof(row.RemoteAddr));
                record(key, row);
            }
        }
    }

    prevTcpBytes_.swap(current);
    if (prevProcessNetTickMs_ != 0 && nowMs > prevProcessNetTickMs_) {
        const double seconds =
            static_cast<double>(nowMs - prevProcessNetTickMs_) / 1000.0;
        auto pickTop = [&](const std::map<DWORD, ULONGLONG>& byPid, double& bps,
                           std::wstring& name) {
            DWORD topPid = 0;
            ULONGLONG topBytes = 0;
            for (const auto& [pid, bytes] : byPid) {
                if (bytes > topBytes) {
                    topPid = pid;
                    topBytes = bytes;
                }
            }
            if (topPid != 0) {
                bps = static_cast<double>(topBytes) / seconds;
                name = ProcessNameForPid(topPid);
            }
        };
        pickTop(receivedByPid, out.topDownBps, out.topDownProcess);
        pickTop(sentByPid, out.topUpBps, out.topUpProcess);
    }
    prevProcessNetTickMs_ = nowMs;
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

    // Wi-Fi adapters show the connected SSID instead of the NIC name.
    const std::map<std::wstring, std::wstring> wifiSsids = QueryWifiSsids();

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
            if (a->IfType == IF_TYPE_IEEE80211) {
                GUID guid{};
                if (ConvertInterfaceLuidToGuid(&a->Luid, &guid) == NO_ERROR) {
                    const auto it = wifiSsids.find(GuidToString(guid));
                    if (it != wifiSsids.end()) {
                        info.name = L"* " + it->second;
                    }
                }
            }
            out.nics.push_back(std::move(info));
            break;  // first valid IPv4 per adapter
        }
    }
}

std::wstring FormatSpeed(double bps) {
    wchar_t buf[32] = {};
    const double bits = bps * 8.0;
    if (bits < 1000.0) {
        swprintf_s(buf, L"%.0f b/s", bits);
    } else if (bits < 1000.0 * 1000.0) {
        swprintf_s(buf, L"%.0f Kb/s", bits / 1000.0);
    } else if (bits < 1000.0 * 1000.0 * 1000.0) {
        swprintf_s(buf, L"%.0f Mb/s", bits / (1000.0 * 1000.0));
    } else {
        swprintf_s(buf, L"%.0f Gb/s", bits / (1000.0 * 1000.0 * 1000.0));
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
