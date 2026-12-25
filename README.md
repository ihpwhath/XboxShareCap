# XboxShareCap — Windows 11 LTSC Xbox 分享键截图/录屏小工具

专为无 Xbox Game Bar 的 **Windows 11 LTSC (24H2)** 设计的轻量单文件绿色工具：

- **单文件免安装**：纯 Win32 / C++20 编译，不依赖 .NET、Electron、FFmpeg 或任何 Xbox 组件
- **零联网 / 零遥测**：PE 导入表不含任何网络 DLL（无 `ws2_32` / `winhttp` / `wininet`）
- **双监听引擎 + 可选兜底**：
  - 主引擎：Windows 11 24H2 系统内置 `GameInput.dll`（事件驱动零轮询，USB / 无线接收器 / 蓝牙全支持）
  - 副引擎：Raw Input HID（监听 Consumer Usage `0x0C / 0x00B2`，蓝牙直连下无需 `GameInputSvc` 也能读分享键）
  - 可选兜底：XInput `View + Menu` 组合键或 `Xbox 西瓜键`（默认关闭，精简版 LTSC 移除了 `GameInputSvc` 时可一键切换）
- **截图与录屏**：
  - 短按分享键：DXGI 桌面复制（失败自动回退 GDI）→ WIC 无损保存 PNG
  - 长按分享键（约 0.6 秒）：Media Foundation 硬件/软件 H.264 + WASAPI 系统声音环回 AAC → 原生封装 MP4
- **Xbox 键快捷浮层（类 Game Bar）**：
  - 按手柄 **Xbox 键（Home 键）** 弹出深色半透明大圆角浮层（`UpdateLayeredWindow` + `WS_EX_NOACTIVATE`，全屏/无边框游戏下不抢焦点）
  - 实时显示时间日期与录屏计时，提供 **6 个矢量快捷按钮**：`截图`、`开始/停止录屏`、`文件管理`、`截图目录`、`结束游戏`、`退出程序`
  - **手柄友好文件管理器（电视/躺玩大字模式）**：在 Xbox 键浮层点击「文件管理」打开，深色大字大图标双列卡片，支持方向键/左摇杆连发选文件、`A` 打开文件夹或启动游戏 `.exe`、`B` 返回/关闭、`X` 上一级、`Y` 回到此电脑（磁盘容量条 + 桌面/截图/下载快捷入口）、`LB/RB` 翻页
  - **结束当前游戏进程**：内置二次确认页（显示目标进程名与 PID，默认聚焦「取消」防误触），支持 UWP/商店游戏子进程识别与系统关键进程防误杀保护
  - 全程支持手柄方向键/左摇杆选择、`A` 确认、`B` / `Esc` / 右键返回或关闭，再按一次 Xbox 键即可收起
- **深色圆角缩略图浮窗通知**：
  - 替换系统默认气泡，采用深色磨砂圆角浮窗（`WS_EX_NOACTIVATE` 全屏游戏不抢焦点），带真实 16:9 截图/录屏缩略图、视频播放角标与时长、鼠标悬停暂停倒计时、左键直接打开文件、右键关闭
- **极简深色设置界面**：启动默认展示精简常用开关（保存位置、长按录屏、开机自启、浮窗通知）与简洁手柄状态栏，系统声音/帧率/兜底键/底层状态收纳在可折叠的「高级设置」中
- **高可靠运行**：
  - 开机自启动可选（默认关闭，写入 `HKCU\...\Run` 并带 `--minimized` 静默到托盘）
  - 休眠/睡眠唤醒及锁屏解锁自动重新初始化监听（`WM_POWERBROADCAST` + `WM_WTSSESSION_CHANGE` + `WM_DEVICECHANGE`），休眠前自动安全收尾正在录制的 MP4
  - 内置单文件自守护进程（Watchdog）：异常崩溃后自动静默拉起继续监听，点击“退出”则完全退出不残留

## 编译方法

### 1. Linux / MSYS2（MinGW-w64）

```bash
make
```

### 2. Windows（Visual Studio 2022 x64 Native Tools Command Prompt）

```bat
build_msvc.bat
```

## 命令行参数

- 无参数：启动守护进程并打开设置界面（默认行为）
- `--minimized`：启动守护进程并静默最小化到托盘（开机自启使用）
- `--no-watchdog`：直接运行主进程，不启用守护进程（调试用）
