# XboxShareCap v4.0

专为 **Windows 11 LTSC（无 Xbox Game Bar）** 打造的极简绿色单文件原生 C++20 工具，100% 离线运行、零联网、零遥测。

## 核心功能

- **NVIDIA 快捷键映射 + 触觉反馈**：
  - 短按 Xbox Series 手柄分享键 → 触发快门微震动并发送 **`Alt + F1`**（NVIDIA 截图）
  - 长按分享键（约 0.6s，可开关）→ 触发双拍微震动并发送 **`Alt + F9`**（NVIDIA 录屏开始/停止）
  - 若按下分享键时浮层正处于打开状态，会自动先隐藏并归还焦点给游戏再截图，绝不误截自身界面
- **Xbox 键（西瓜键）快捷浮层**：
  - 120Hz iOS 阻尼弹簧物理动效（[`src/spring.h`](src/spring.h)）+ 液态滑动高亮胶囊 + 顶部玻璃高光微材质
  - **实时系统音量控制胶囊**（零额外 DLL WASAPI [`src/audio_control.h`](src/audio_control.h)）：展开浮层后可随时用 **`LB / RB`** 调节音量、**`X`** 一键静音，或直接用鼠标滚轮/拖拽调节
  - 展开时主动接管前台焦点，点浮层外部或关闭后无缝归还焦点回游戏窗口
  - 7 个大字磁贴：**截图**、**录屏**、**Steam 大屏幕**、**文件管理**、**结束游戏**（二次确认 + UWP 子进程识别 + 系统进程防误杀）、**电源**（睡眠 / 休眠 / 关机二次确认）、**关闭浮窗**
- **内置 PadCommander 双栏手柄文件管理器（MIT）**：
  - 基于 [geekrhapsody/padcommander](https://github.com/geekrhapsody/padcommander)（MIT，许可见 [`third_party/PadCommander-LICENSE`](third_party/PadCommander-LICENSE)）原生 C++20 移植
  - iOS 惯性阻尼列表滚动、进入/返回目录水平推拉转场、自然数字排序（`Game 2` 在 `Game 10` 前）、磁盘容量进度条、`桌面 / 下载 / 文档` 快捷入口、自动记忆左右栏上次目录
- **手柄微触觉反馈（类 Taptic Engine）**：
  - 零线程定时器驱动 `XInputSetState`，导航、确认、快门、双拍录屏、危险警示均有细腻区分，可在设置一键开关
- **极致性能与零维护**：
  - 纯原生 C++20（`-O3 -flto`）单文件，仅依赖 11 个 Windows 基础系统 DLL，零网络 DLL
  - 持久化复用 32-bit ARGB 离屏缓冲 + 图标位图缓存 + 共享 GDI+ 资源缓存（显式生命周期），动画静止自动停表
  - 休眠/锁屏唤醒双阶段自动恢复监听 + 静默守护进程崩溃自愈 + 任务栏重建自动恢复托盘

## 编译方法

```bash
# Linux / MinGW-w64 交叉编译
make clean && make -j4
```

```bat
:: Windows MSVC
build_msvc.bat
```
