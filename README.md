# XboxShareCap v2.0

专为 **Windows 11 LTSC（无 Xbox Game Bar）** 打造的极简绿色单文件工具，100% 离线运行、零联网、零遥测。

## 核心功能

- **NVIDIA 快捷键映射**：
  - 短按 Xbox Series 手柄分享键 → 发送 **`Alt + F1`**（NVIDIA 截图）
  - 长按分享键（约 0.6s，可在设置开关）→ 发送 **`Alt + F9`**（NVIDIA 录屏开始/停止）
- **Xbox 键（西瓜键）快捷浮层**：
  - 按 Xbox 键弹出深灰 + Xbox 绿高对比浮层，实时时钟 + 6 个大按钮：
    - **截图**（`Alt + F1`）
    - **录屏**（`Alt + F9`）
    - **Steam 大屏幕**（启动 Steam Big Picture 模式）
    - **文件管理**（打开内置 **PadCommander** 双栏手柄文件管理器）
    - **结束游戏**（二次确认保护，自动识别 UWP/Store 游戏子进程并拦截系统关键进程）
    - **关闭浮窗**（仅隐藏浮层，不退出后台程序）
  - 再按一次 Xbox 键或按 `B` / `Esc` 关闭浮层
- **集成 PadCommander 双栏手柄文件管理器（MIT）**：
  - 基于 [geekrhapsody/padcommander](https://github.com/geekrhapsody/padcommander)（MIT 许可证，见 [`third_party/PadCommander-LICENSE`](third_party/PadCommander-LICENSE)）原生 C++20 移植集成
  - 左/右双栏浏览磁盘与文件夹，支持 `上下` 移动、`左右` 切栏、`A` 打开/启动 `.exe`、`B` 上一级/关闭、`X` 多选标记、`Y` 操作菜单（复制到对栏 / 移动到对栏 / 移到回收站 / 新建文件夹 / 此电脑 / 刷新）、`LB/RB` 翻页，同时支持鼠标与键盘
- **轻量、稳定、免维护**：
  - 纯原生 Win32 + GDI+，单个绿色 `.exe`，不依赖 Xbox 全家桶
  - 托盘后台驻留，退出程序位于设置界面与托盘右键菜单
  - 开机自动启动可选（默认关闭）
  - 睡眠/休眠唤醒与锁屏解锁后自动恢复手柄监听
  - 内置轻量守护进程（Watchdog），工作进程异常崩溃时自动拉起恢复监听

## 编译方法

### Linux / MinGW-w64 交叉编译（推荐）

```bash
make clean && make -j4
```

### Windows MSVC（Developer Command Prompt for VS）

```bat
build_msvc.bat
```

## 开源许可

- 内置双栏手柄文件管理器移植自 [PadCommander](https://github.com/geekrhapsody/padcommander)（MIT License），完整许可声明见 [`third_party/PadCommander-LICENSE`](third_party/PadCommander-LICENSE)。
