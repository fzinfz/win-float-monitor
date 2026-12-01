# win-float-monitor

Windows 桌面浮动监控小组件：可鼠标拖动的无边框置顶窗口，实时显示 **CPU / 内存占用率** 与 **网络上行 / 下行速率**。纯 C++/Win32 + GDI 实现，无第三方依赖。

## 功能

| 指标 | 显示内容 | 数据来源 |
|------|----------|----------|
| 标题 | 日期 + 星期 3 位英文（如 `2026-11-30 MON`）+ 时钟 + X 关闭按钮 | `GetLocalTime` |
| CPU | 占用率 % + 进度条（≥75% 橙色，≥90% 红色）+ 核心/线程数（如 4C8T） | `GetSystemTimes` / `GetLogicalProcessorInformation` |
| MEM | 占用率 % + 进度条 + 总内存（如 15.6GB） | `GlobalMemoryStatusEx` |
| UP | 上行速率（B/s ~ GB/s 自适应） | `GetIfTable` Octets 差值 |
| DOWN | 下行速率 | 同上 |
| NIC | 每个活跃网卡一行：IPv4（左，列宽自适应）+ 网卡名（右，超长省略号），忽略 `169.*.*.*` 与 `127.*`，窗口高度随网卡数自适应 | `GetAdaptersAddresses` |

- 启动时检测同名进程，已存在则自动跳过（单实例）
- 无边框、置顶、不进任务栏（`WS_EX_TOOLWINDOW`）
- 鼠标左键按住任意位置拖动（`WM_NCHITTEST` → `HTCAPTION`）
- 右上角 X 按钮关闭程序（悬停手型光标），右键菜单 → Exit 备用（退出时记住窗口位置）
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


## 构建 / 运行

```bat
build.bat     :: MSVC 编译，输出 build\win-float-monitor.exe
run.bat       :: 首次会自动 build，然后启动
```

`build.bat` 已直连本机工具链（无需 VsDevCmd）：

| 组件 | 路径 |
|------|------|
| MSVC 14.52 | `d:\Program Files\Microsoft Visual Studio\18\Community\VC\Tools\MSVC\14.52.37025` |
| Windows SDK 10.0.26100.0 | `d:\Windows Kits\10` |

## 结构

```
src/config.h      # 可调参数：配色 / 布局间距 / 列宽 / 字体 / 刷新间隔
src/main.cpp      # Win32 窗口 / 拖动 / GDI 绘制 / 位置持久化
src/metrics.h     # 指标采集接口
src/metrics.cpp   # GetSystemTimes / GlobalMemoryStatusEx / GetIfTable / GetAdaptersAddresses
build.bat         # 直连 cl.exe 编译
run.bat           # 构建 + 启动
config.txt        # 窗口位置（自动生成，已 gitignore）
```

## 环境

- Windows 10/11 x64
- Visual Studio 2018+ Community（MSVC 工具链 + Windows SDK）
