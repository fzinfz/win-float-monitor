# win-float-monitor

Windows 桌面浮动监控小组件，可鼠标拖动的无边框置顶窗口
- 每秒刷新 **CPU / 内存占用率** + **网络上行 / 下行速率** + **多网卡IP**
- **UP/DOWN** 速率 ≥ 阈值时，标签替换为top 1进程名（非管理员运行不显示）
- 无线网卡：显示SSID
- 纯 C++/Win32 + GDI 实现，无第三方依赖

![screenshot](https://i.imgur.com/yRKYWG0.png)

## 构建 / 运行

```bat
build.bat         # 直连 cl.exe MSVC编译，输出 build\win-float-monitor.exe
run.bat           # 首次会自动 build，然后启动
install-autostart.bat  # 创建管理员登录自启任务（schtasks，需一次 UAC）
config.txt        # 窗口位置 + UP/DOWN 阈值 + 替换开关（自动生成，已 gitignore）
```

`build.bat` 已直连本机工具链（无需 VsDevCmd）：

| 组件 | 路径 |
|------|------|
| MSVC 14.52 | `Microsoft Visual Studio\18\Community\VC\Tools\MSVC\14.52.37025` |
| Windows SDK 10.0.26100.0 | `Windows Kits\10` |

## 功能

| 指标 | 显示内容 | 数据来源 |
|------|----------|----------|
| 标题 | 日期 + 星期 3 位英文（左，如 `2026-11-30 MON`）+ 时钟居中（`HH:MM:SS`）+ 💾 保存 + ⚙ 设置 + X 关闭按钮 | `GetLocalTime` |
| CPU | 占用率 % + 进度条（≥75% 橙色，≥90% 红色）+ 核心/线程数（如 4C8T） | `GetSystemTimes` / `GetLogicalProcessorInformation` |
| MEM | 占用率 % + 进度条 + 总内存（如 15.6GB） | `GlobalMemoryStatusEx` |
| UP | 上行速率（b/s ~ Gb/s 自适应）；速率 ≥ 阈值时标签替换为 top 上行进程名，未替换时显示 `UP < 阈值`（见下节） | `GetIfTable2` Octets 差值（跳过 NDIS 筛选器克隆行）+ TCP ESTATS 按进程统计 |
| DOWN | 下行速率；速率 ≥ 阈值时标签替换为 top 下行进程名，未替换时显示 `DOWN < 阈值` | 同上 |
| NIC | 每个活跃网卡一行：IPv4（左，列宽自适应）+ 网卡名（右，超长省略号），忽略 `169.*.*.*` 与 `127.*`，窗口高度随网卡数自适应 | `GetAdaptersAddresses` |

- 启动时检测同名进程，已存在则自动跳过（单实例）
- 无边框、置顶、不进任务栏（`WS_EX_TOOLWINDOW`）
- 鼠标左键按住任意位置拖动（`WM_NCHITTEST` → `HTCAPTION`）
- 右上角 X 按钮关闭程序（悬停手型光标），右键菜单 → Exit 备用（退出时记住窗口位置）
- 右上角 💾 保存按钮：立即把当前屏幕坐标写入 config.txt，时钟位置短暂显示 `Saved` 3 秒
- 右上角 ⚙ 设置按钮：UP/DOWN 替换阈值（Mb/s，可分别设置）与 `Replace UP/DOWN with top process` 开关，保存到 config.txt
- Windows 11 圆角（`DwmSetWindowAttribute`）
- GDI 双缓冲绘制，1 秒刷新（含IP）
- 全布局按 DPI 等比缩放（96 DPI 设计单位 + `S()` 运行时缩放），跨 DPI 显示器拖动时 `WM_DPICHANGED` 自适应，高 DPI 下文字不截断
- 间距/尺寸/配色/字体全部集中在 **`src/config.h`**（独立配置文件），改数值重编译即可调整

```cpp
// src/config.h —— 所有可调参数都在这里，改完 build.bat 重编译即可
constexpr int kRowH = 20;        // 行距          ← 想更紧就调小
constexpr int kGap = 6;          // 段间距
constexpr int kBottomPad = 4;    // 底边距
constexpr int kHeaderTop = 5;    // 标题上边距
constexpr int kPanelPadY = 5;    // 面板内边距
constexpr int kBarW = 110;       // 进度条宽/高
constexpr int kBarH = 7;
constexpr UINT kRefreshMs = 1000;  // 刷新间隔(ms)
// 另有列宽(kLabelW/kNetLabelW/kPctW/kDetailW/kColGap)、
// 配色(kBg/kPanel/kFg/...)、字体(kFontUiPt/kFontValPt/字体名)
```

## UP/DOWN top 进程名替换（需管理员权限）

**行为**：上/下行速率 ≥ 各自阈值时，UP/DOWN 标签替换为对应的 top 进程名（如 `chrome.exe`）；低于阈值时标签显示 `UP < 10 Mb/s` / `DOWN < 10 Mb/s`（即当前阈值，Mb/s 整数显示）。阈值可在右上角 ⚙ 设置窗口**分别**调整（Mb/s，整数），也可用 `Replace UP/DOWN with top process` 开关整体关闭（关闭后为纯 `UP`/`DOWN` 标签）。**非管理员实例中该功能不可用**：UP/DOWN 显示为纯标签，不带 `<阈值>` 后缀。

**为什么需要管理员权限（技术细节）**：

- 按进程统计网速依赖 TCP ESTATS：对每条连接调用 `SetPerTcpConnectionEStats`（`TcpConnectionEstatsData`，`EnableCollection=TRUE`）后，再用 `GetPerTcpConnectionEStats` 读 `TCP_ESTATS_DATA_ROD_v0` 的 `DataBytesIn` / `DataBytesOut` 累计收/发字节。
- 对**其它进程**拥有的连接启用/读取 ESTATS 需要提升的（elevated）管理员令牌。普通权限下对全部 `ESTABLISHED` 连接都会返回 `ERROR_ACCESS_DENIED (5)`，拿不到任何 per-process 字节数（已实测）。
- 没有等价的非管理员替代来源：PDH 的 Process IO 计数器只统计文件 I/O；ETW 内核网络跟踪同样要求管理员。
- 程序用 `OpenProcessToken` + `GetTokenInformation(TokenElevation)`（`IsProcessElevated()`，`src/metrics.cpp`）判断当前令牌；非提权时 `SampleProcessNetwork` 直接早退，不做每秒注定失败的 ESTATS 调用。

**统计实现**（`src/metrics.cpp` `SampleProcessNetwork`）：

1. `GetExtendedTcpTable(..., TCP_TABLE_OWNER_PID_ALL, ...)` 枚举 IPv4/IPv6 `ESTABLISHED` 连接，得到 owning PID 与五元组；
2. 逐连接启用 ESTATS 并读取累计收/发字节；
3. 按连接保存上次累计值，相邻两次采样（1s）做差分、按 PID 聚合（收/发分开）——差分方式使重连不会产生速率尖峰；
4. 聚合字节最多的 PID 即 top 进程，`CreateToolhelp32Snapshot` 进程快照解析 exe 名（`ProcessNameForPid`）；
5. 进程速率 = Δ字节 / Δ秒；与 `GetIfTable2` 的总速率一起，分别和 `upThresholdBps` / `downThresholdBps` 比较，决定标签是否替换。

**以管理员权限自动运行**（推荐 `install-autostart.bat`，双击后 UAC 确认一次）：

```bat
schtasks /create /tn "WinFloatMonitor" /tr "\"<exe路径>\"" /sc onlogon /rl highest /f
```

登录时由计划任务以最高权限启动，**不再弹 UAC**。撤销：`schtasks /delete /tn "WinFloatMonitor" /f`。也可手动右键 exe →「以管理员身份运行」；普通权限手动启动时替换功能不可用（属预期）。

**config.txt 键**（💾 保存按钮 / ⚙ 设置窗口点击 OK / 退出时写入）：

- `x=` / `y=`：窗口屏幕坐标
- `upThresholdBps=` / `downThresholdBps=`：UP/DOWN 阈值，字节/秒（设置窗口按 Mb/s 整数编辑）
- `showTopProcess=`：`1` = 启用替换，`0` = 关闭

## 源码结构

```
src/config.h      # 可调参数：配色 / 布局间距 / 列宽 / 字体 / 刷新间隔
src/main.cpp      # Win32 窗口 / 拖动 / GDI 绘制 / 设置窗口 / 配置持久化
src/metrics.h     # 指标采集接口
src/metrics.cpp   # GetSystemTimes / GlobalMemoryStatusEx / GetIfTable2 / GetAdaptersAddresses / TCP ESTATS 按进程统计
```

## 环境

- Windows 10/11 x64
- Visual Studio 2018+ Community（MSVC 工具链 + Windows SDK）
