# XboxShareCap v5.0

专为 **Windows 11 LTSC（无 Xbox Game Bar）** 打造的极简绿色单文件原生 C++20 工具，100% 离线运行、零联网、零遥测。

## v5.0 核心升级

- **原生 GPU 渲染引擎（告别软件绘图掉帧）**：
  - 全面移除 GDI+ 与 CPU 位图拷贝，重写为 **Direct3D 11 + Direct2D 1.1 + DirectWrite + DirectComposition (`WS_EX_NOREDIRECTIONBITMAP`)** 零拷贝硬件翻转链（[`src/gpu_ui.h`](src/gpu_ui.h) / [`src/gpu_ui.cpp`](src/gpu_ui.cpp)）
  - 独立 `DwmFlush()` **硬件 VSync 节拍器**：动画原生锁定显示器刷新率（60 / 120 / 144 / 165 / 240Hz），静止时自动休眠（0.00% CPU）
- **苹果灵动岛 + 实时录屏状态识别**（[`src/toast.h`](src/toast.h) / [`src/toast.cpp`](src/toast.cpp)）：
  - 顶部居中液态弹性灵动岛（点击穿透，绝不抢游戏焦点、不显示多余快捷键文字）
  - **短按分享键截图**：延迟避开截帧画面，弹出灵动岛 `正在截图` → 平滑形变为 `已保存截图`
  - **长按分享键 / 浮层点击录屏**：首次触发记录录屏状态，灵动岛展开 `● 正在录屏 00:00` 后收缩为顶部紧凑呼吸计时胶囊 `● 00:14`，同时浮层磁贴自动切换为红色 **`停止录屏`** + 顶部实时计时胶囊；再次点击立即停止并弹出 `✓ 录屏已保存 · 00:14`
- **浮层时暂停前台单机游戏**（[`src/game_freeze.h`](src/game_freeze.h)）：
  - 彻底解决 GTA V 等在后台仍轮询 `XInputGetState` 的游戏在操作浮层时画面跟着乱动的问题
  - 45ms 全屏宽限延迟防 DX11 独占全屏卡死 + 共享内存看门狗防漏恢复（即便进程异常崩溃也会由 Watchdog 立即恢复）+ 系统/浏览器/NVIDIA/Steam/Discord 白名单保护；支持在设置中一键开关（默认开启）
- **Apple 黑曜石玻璃美学与细节打磨**：
  - 统一黑曜石磨砂暗玻璃 + 顶部柔光漫反射 + 珠光毛玻璃滑动焦点胶囊 + 底部极细 Apple 翡翠绿微指示条 + 纯白 Apple 控制中心音量条
  - **Xbox 键浮层**：7 磁贴（**截图** / **录屏↔停止录屏** / **Steam** / **文件** / **结束游戏**二次确认 / **电源**睡眠·休眠·关机 / **关闭**）+ 全屏暗化背景层（[`src/backdrop.h`](src/backdrop.h)）+ WASAPI 实时系统音量控制（`LB/RB/X` + 鼠标拖拽/滚轮）
  - **设置窗口**：固定尺寸零闪烁 GPU 窗口 + 原生 iOS `NavigationStack` 水平推拉转场，内置 5 个核心开关、`替代键`、`长按时长（0.4s–1.0s）` 与一键 **`预览 Xbox 浮层`**
  - **内置 PadCommander 双栏手柄文件管理器（MIT）**：基于 [geekrhapsody/padcommander](https://github.com/geekrhapsody/padcommander)（[`third_party/PadCommander-LICENSE`](third_party/PadCommander-LICENSE)），144Hz 惯性滚动、水平目录推拉转场、自然数字排序、磁盘容量条、USB 磁盘热插拔自动刷新、鼠标双击打开与返回按钮
  - **手柄微触觉反馈** + 休眠/锁屏唤醒自动恢复 + 静默看门狗崩溃自愈

## 编译方法

```bash
# Linux / MinGW-w64 交叉编译
make clean && make -j4
```

```bat
:: Windows MSVC (x64 Native Tools Command Prompt)
build_msvc.bat
```
