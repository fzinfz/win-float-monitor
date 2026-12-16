# install-autostart.bat 修复记录（登录自启 schtasks）

日期：2026-12-16
症状：双击 `install-autostart.bat` 后"似乎不工作"——任务没建好、登录时不自启、或立即启动被静默跳过。

## 根因（3 个，均已修复）

### 1. 电池供电时任务静默不启动（登录后看不到监控的最可能原因）
`schtasks` 创建的任务默认勾选 **"仅在使用交流电源时启动任务"**（`DisallowStartIfOnBatteries` 默认 `true`，微软文档确认；`schtasks` 命令行无法清除该设置）。笔记本未插电登录时，onlogon 触发器直接不执行，表现为"装了但登录没反应"。
修复（`install-autostart.bat:52-55`）：注册任务后用 PowerShell ScheduledTasks 模块清掉电池限制，同时设 `StopIfGoingOnBatteries=false`（切换到电池时不终止已运行的任务）：

```powershell
$t.Settings.DisallowStartIfOnBatteries=$false
$t.Settings.StopIfGoingOnBatteries=$false
Set-ScheduledTask -TaskName 'WinFloatMonitor' -Settings $t.Settings
```

### 2. 单实例守卫把"立即启动"吞掉（安装完看不到任何变化的原因）
程序启动时若存在同名进程就直接退出（`src/main.cpp:118` `AnotherInstanceRunning()`，`wWinMain` 入口 `src/main.cpp:776`）。监控已在运行（非提升实例）时，`schtasks /run` 拉起的提升实例立即自杀——表面看就是"没生效"。旧脚本只在注释里让用户手动 Exit 再重新 run。
修复（`install-autostart.bat:60-68`）：启动前先 `taskkill /im win-float-monitor.exe`（**不带 /f**，走 WM_CLOSE → WM_DESTROY → `SaveConfig`，`src/main.cpp:758`，窗口位置照常保存）关闭旧实例，再 `schtasks /run`，最后用 `tasklist | find` 校验进程确实起来了，输出 `[OK]` / `[WARN]`（`install-autostart.bat:70-79`）。

### 3. `net session` 提权探测不可靠（可能造成 UAC 弹窗死循环）
`net session` 依赖 Server（LanmanServer）服务：服务停止时，非管理员**和**已提升的管理员都返回失败，脚本会无限自我提权，UAC 反复弹窗，任务永远建不出来。
修复（`install-autostart.bat:28-41`）：
- 换用 `fltmc` 探测（要求管理员权限、不依赖任何服务，Win10/11 自带）；
- 重新拉起时传 `elevated` 参数（`%~1`），命中后直接跳过探测——即使探测失灵也不可能形成 UAC 死循环；
- UAC 取消/失败现在打印 `[FAIL] elevation cancelled or blocked.`，不再静默关窗。

## 其他改动
- exe 存在性检查移到 UAC 弹窗**之前**（`install-autostart.bat:15-25`）：build 缺失直接 `[FAIL]`，不白弹一次 UAC。
- 保留 `/tr "\"%EXE%\""` 转义写法：这是微软 KB 针对含空格路径的标准做法，排查确认**不是**问题点，未改动。
- 任务名 `WinFloatMonitor`、`/sc onlogon /rl highest`、撤销命令均未变。

## 验证情况
- 静态检查通过：CRLF 换行、无 BOM、括号块平衡（bat 若是 LF/BOM 会破坏 cmd 的块解析，曾专门核对）。
- **未能端到端实测**：本环境沙箱黑名单拦截 `schtasks.exe`，且真实运行会弹 UAC、重启监控窗口。需人工验证：
  1. 双击 → UAC 确认 → 应输出 `[OK] task "WinFloatMonitor" registered` 和 `[OK] win-float-monitor.exe is running elevated now.`；
  2. 注销/重启后确认登录自动启动（不再弹 UAC）；
  3. 笔记本**拔掉电源**登录一次，验证根因 1 的修复。

## 使用 / 回滚
- 安装：双击 `install-autostart.bat`（全程只需一次 UAC）。
- 撤销：`schtasks /delete /tn "WinFloatMonitor" /f`。
