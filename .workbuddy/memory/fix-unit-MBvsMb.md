# Fix 记录：网速显示"MB/s 实为 Mb/s"疑云（实为 8× 重复计数）

日期：2026-12-15　涉及版本：commit 78ea051 之后的工作区修改

## 症状

- 主界面 UP 行显示 `iperf3.exe  415.13 MB/s`，同时刻 iperf3 实测 432 Mbits/sec、任务管理器 421.5 Mbps。
- 数值恰好落在 Mbit/s 量级，疑似"标签写 MB/s、实际按 Mb/s 显示"（byte/bit 混淆）。

## 排查结论：单位标签没错

1. 数据源 `MIB_IFROW.dwInOctets` / `TCP_ESTATS_DATA_ROD_v0.DataBytesIn/Out` 均为**字节**（octets），全库无任何 ×8 换算。
2. 用 400MB 下载实测计数器：curl 实收 377,868,056 B，GetIfTable 系 WLAN `dRecv` 382,917,692 B（1.01×，含协议开销）——计数器确实是字节。
3. 物理上也不可能：本机 WLAN 链路 866.7 Mbps、以太网 100 Mbps，415 MB/s = 3320 Mbps 跑不出来。

## 真正的根因：GetIfTable 按 NDIS 筛选器克隆行，求和放大 N 倍

`GetIfTable`/`GetIfTable2` 对一块物理网卡报**多行**：真实硬件行 + 每个绑定的 NDIS 筛选器驱动一行（`WLAN-QoS Packet Scheduler-0000`、`WLAN-Npcap Packet Driver (NPCAP)-0000`、`WLAN-WFP 802.3 MAC Layer LightWeight Filter-0000` 等），各行**镜像同一份计数器**。实测本机：

| 网卡 | GetIfTable 行数 | 放大倍数 |
|---|---|---|
| Wi-Fi (AX201) | 8（1 硬件 + 7 筛选器） | 8× |
| 以太网 (I225-V) | 6 | 6× |
| Tailscale | 2 | 2× |

旧 `SampleNetwork` 把所有 `oper=OPERATIONAL` 行的 `dwInOctets/dwOutOctets` **全部求和** → 流量走 Wi-Fi 时正好 8× 虚高。真值 ≈ 52 MB/s，×8 = 415，恰好撞上 432 Mbit/s 的数值区间——这就是"看起来像 bit/byte 错标"的假象来源。

**量化验证**（iperf3 打流期间 dump 计数器）：Wi-Fi 行 `out` 差值 281,713,551 B / 5 s = 56.3 MB/s（≈450 Mbps，与 iperf3 一致），而 app 显示 428–446 "MB/s"，比值 ≈ 8。

## 修复方案（src/metrics.cpp: SampleNetwork）

1. `GetIfTable` → **`GetIfTable2`**（`MIB_IF_ROW2`）：64 位 `InOctets/OutOctets`，顺带摆脱 32 位计数器回绕处理。
2. 求和时**跳过克隆行**：`row.InterfaceAndOperStatusFlags.FilterInterface` 为真的行不计。诊断 dump 证实克隆行全部 `filt=1`，真实接口（含 Tailscale 这类 `hw=0` 的虚拟网卡）`filt=0`——该标志精确区分，不能用 `HardwareInterface` 过滤（会漏掉 Tailscale）。
3. 顺带删除 32 位回绕函数 `DeltaU32`，`prevInOctets_/prevOutOctets_`（src/metrics.h）由 `unsigned long` 改 `ULONGLONG`。

### 被否决的备选方案（重要）

- **按计数器相同去重**（(MAC, in, out) 相同视为一行）：高流量下硬件行与筛选器克隆行的计数器会**微小漂移**（实测同一时刻 `out=1673603707` vs `1673539413`），去重会失效，故弃用。
- **只留 HardwareInterface 行**：Tailscale 等虚拟网卡 `hw=0`，会被误删。

## 验证

- 写了临时控制台 harness（链接同一份 metrics.cpp 逐秒打印 `FormatSpeed`）与 iperf3 对照，用后已删。
- `iperf3 -c 192.168.88.72 -t 16`：均速 439 Mbits/sec = 54.9 MB/s（52.3 MiB/s）。
  - 修复前显示：403–428 "MB/s"（8× 虚高）
  - 修复后显示：**52.35–55.24 MB/s**（与 iperf3 MBytes 列吻合）
- 结论：`MB/s` 标签正确（字节/秒，1024 进制 MiB）；`1 MB/s = 8 Mbps`，勿与运营商/任务管理器的 Mbps 直接对比数值。

## 改动文件

- `src/metrics.cpp` — SampleNetwork 换 GetIfTable2 + FilterInterface 过滤；删 DeltaU32
- `src/metrics.h` — prevInOctets_/prevOutOctets_ 改 ULONGLONG
- `README.md` — 数据源说明同步为 GetIfTable2

## 复用价值

- Windows 上 `GetIfTable`/`GetIfTable2` 的"每筛选器克隆行"是通用坑：任何按行求和的网速统计都要按 `FilterInterface` 去重，否则 N× 虚高（N = 筛选器数，随 Npcap/WFP 等安装情况变化）。
- 排查手法：临时 harness 直接链接 metrics.cpp 打印原始值 + `GetIfTable2` dump alias（`WLAN-xxx Filter-0000` 字样一眼定位克隆行）+ 已知大小下载校验计数器单位。
