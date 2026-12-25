# XboxShareCap v3.0

专为 **Windows 11 LTSC（无 Xbox Game Bar）** 打造的极简绿色单文件原生 C++20 工具，100% 离线运行、零联网、零遥测。

## 核心功能

- **NVIDIA 快捷键映射**：
  - 短按 Xbox Series 手柄分享键 → 发送 **`Alt + F1`**（NVIDIA 截图）
  - 长按分享键（约 0.6s，可在设置开关）→ 发送 **`Alt + F9`**（NVIDIA 录屏开始/停止）
- **Xbox 键（西瓜键）快捷浮层**：
  - 120Hz iOS 阻尼弹簧动效（[`src/spring.h`](src/spring.h)）+ 液态滑动高亮胶囊 + 顶部玻璃高光微材质
  - 展开时主动接管前台焦点，关闭后无缝归还焦点回游戏窗口
  - 7 个大字磁贴：**截图**、**录屏**、**Steam 大屏幕**、**文件管理**、**结束游戏**（二次确认 + UWP 子进程识别 + 系统进程防误杀）、**电源**（睡眠 / 休眠 / 关机二次确认）、**关闭浮窗**（仅隐藏浮层）
- **内置 PadCommander 双栏手柄文件管理器（MIT）**：
  - 基于 [geekrhapsody/padcommander](https://github.com/geekrhapsody/padcommander)（MIT，许可见 [`third_party/PadCommander-LICENSE`](third_party/PadCommander-LICENSE)）原生 C++20 移植
  - iOS 惯性阻尼列表滚动、平滑选中胶囊、左右栏焦点过渡、Y 键弹簧操作菜单（复制 / 移动 / 回收站 / 新建文件夹 / 此电脑 / 刷新）
- **性能与工程细节**：
  - 纯原生 C++20（`-O3 -flto`）单文件，零框架/零 GC/零网络 DLL
  - 全部浮窗与设置页采用持久化复用的 32-bit ARGB 离屏缓冲与图标位图缓存，消除每帧内存分配与图标重复解码；动画静止后自动停表，待机零空转
  - 休眠/锁屏唤醒自动双阶段恢复手柄监听 + 静默守护进程崩溃自动拉起

## 编译方法

```bash
# Linux / MinGW-w64 交叉编译
make clean && make -j4
```

```bat
:: Windows MSVC
build_msvc.bat
```
