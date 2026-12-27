<div align="center">

# XBOXSHARECAP // 2077

**专为 Windows 11 LTSC（无 Xbox Game Bar）打造的赛博朋克 2077 风格原生手柄增强中控台**

*单文件 `0.68 MB` · 纯原生 C++20 / Direct2D 144Hz GPU 渲染 · 100% 离线零遥测 · 绿色免安装*

[![Release](https://img.shields.io/badge/Release-v6.3.1-FCEE0A?style=flat-square&logo=github&logoColor=000)](https://github.com/ihpwhath/XboxShareCap/releases/latest)
[![Platform](https://img.shields.io/badge/Windows%2011-LTSC%20%2F%20x64-00F0FF?style=flat-square&logo=windows11&logoColor=000)](#快速上手)
[![Engine](https://img.shields.io/badge/GPU-Direct2D%20%2B%20DirectComposition-FF344E?style=flat-square)](#核心特性)
[![Size](https://img.shields.io/badge/Single%20EXE-0.68%20MB%20Offline-180A10?style=flat-square)](#快速上手)
[![License](https://img.shields.io/badge/License-MIT-22C55E?style=flat-square)](LICENSE)

<br />

[**⬇️ 前往 Releases 下载最新版 XboxShareCap.exe**](https://github.com/ihpwhath/XboxShareCap/releases/latest)　·　[**🎮 手柄按键说明**](#-手柄按键一览)　·　[**☕ 赞赏支持**](#-请作者喝杯咖啡)

<br />

<img src="docs/preview_v6_2077.png" alt="XboxShareCap v6.3 Night City 2077 UI 预览" width="100%" />

</div>

---

## 为什么做这个工具？

在 **Windows 11 LTSC** 等精简系统上，没有预装 Xbox Game Bar 与微软商店全家桶，**Xbox Series 手柄中间的「分享键」和「西瓜键」按下去毫无反应**。

**XboxShareCap** 用纯原生 C++20 重新写了一套无需任何运行库、不联网、不注入游戏的轻量级方案：把分享键无缝对接 NVIDIA 截图 / 录屏，并为你带来一套 **144Hz / 240Hz GPU 硬解的赛博朋克 2077 风格手柄浮层、大尺寸灵动岛与内置双栏文件管理器**，躺着拿手柄就能控音量、切游戏、管开始菜单、关机休眠。

---

## ✨ 核心特性

- **⚡ 赛博朋克 2077 Kiroshi HUD 视觉与动力学反馈**
  - 原生 **Direct3D 11 + Direct2D 1.1 + DirectComposition (`WS_EX_NOREDIRECTIONBITMAP`)** 渲染，配合 `DwmFlush()` 原生 VSync 同步显示器刷新率（60 / 120 / 144 / 240Hz），静止待机 **0.00% CPU**。
  - 45° 不对称装甲切角几何 + 深绯红黑曜石底色 + CP2077 标志性珊瑚红 `#FF344E` / 夜之城电黄 `#FCEE0A` / Kiroshi 电青 `#00F0FF` 三原色 + 22 格斜切音量能量条。
  - 每次切换磁贴、点击、调音量与切换目录都会触发 **GPU 扩散切角能量冲击波 + 90ms Kiroshi RGB 色散微闪 + 全息光束扫描**，并与手柄微触觉精准同步。

- **🏝️ 大尺寸 2077 战术灵动岛（点击穿透、不抢焦点）**
  - **手柄连接即时通知**：蓝牙或 USB 连上 Xbox 手柄瞬间，顶部展开 `NEURAL LINK // ONLINE · Xbox 手柄已连接` 并伴随双拍欢迎微震。
  - **截图 / 录屏实时状态机**：短按分享键展示 `正在截图` → `已保存截图`；开始录屏展开 `正在录屏 00:00` 后自动收缩为低功耗 5Hz 顶部迷你胶囊 `◆ 00:14`，同时浮层磁贴同步切换为红色 **`停止录屏`**；再次点击即停止并提示 `录屏已保存 · 00:14`。

- **🗂️ 内置 PadCommander 2077 双栏文件管理（MIT）**
  - 专为手柄打造的悬浮双栏浏览器，根目录内置合并版 **`开始菜单`**（自动汇总所有用户与当前用户的快捷方式）、合并版 **`桌面`**、下载、文档及全部本地磁盘。
  - **真实 `.lnk` / `.exe` / `.url` 彩色图标 GPU 渲染**：通过系统 `SHGetFileInfoW` 按需提取高清图标并缓存到 Direct2D GPU 位图，快速滚动依然丝滑。

- **🛡️ 模态冻结隔离（v6.3）**
  - **为什么不用焦点隔离**：大多数游戏用 XInput 读手柄，而 XInput 没有前台独占模式，后台照样能轮询到手柄输入；靠抢焦点、RawInput、GameInput、DirectInput 都拦不住（v6.2 已实测无效）。
  - **浮层打开即冻结游戏**：按下西瓜键呼出 **Kiroshi 浮层** 或打开 **PadCommander 双栏文件管理** 时，前台游戏进程会被挂起冻结，手柄输入只作用于浮层；关闭浮层后自动恢复游戏。零注入、零驱动，仍是绿色单文件。冻结期间游戏画面与声音会停住，联机游戏冻久了可能掉线；以管理员权限运行或带强反作弊保护的游戏可能拒绝冻结，此时浮层照常打开但游戏不会被拦住。
  - **防冻死保护**：冻结时会在 `%TEMP%` 写一份恢复记录；若本软件崩溃或被强杀，下次启动会自动把游戏恢复（恢复前会核对进程创建时间与文件名，不会误恢复别的进程）。正常退出、关机、睡眠唤醒也会自动恢复。
  - **动画更顺**：游戏冻结后不再抢 GPU/CPU，浮层动画更流畅；同时把 v6.2 每 16ms 在界面线程跑的隔离维护降到约 4Hz，输入隔离初始化延到入场动画结束后、DirectInput 设备改为缓存复用，不再卡住动画帧。冻结只针对全屏/无边框游戏，桌面窗口应用不会被冻。
  - **真静默开机自启动**：三重自启保障（`HKCU\Run` + `StartupApproved` 自动解锁 + 启动文件夹快捷方式回退 + 管理员权限自动注册登录计划任务），开机静默驻留托盘不弹窗；移动 `.exe` 位置自动自愈路径。

---

## 🚀 快速上手

1. 前往 [**Releases 页面**](https://github.com/ihpwhath/XboxShareCap/releases/latest) 下载单文件 **`XboxShareCap.exe`**（无需安装，放任意文件夹即可）。
2. 双击运行，首次启动自动打开 **Cyberdeck 设置面板**：可按需开启 **长按分享键录屏**、**开机自动启动**、**灵动岛提示**、**手柄触觉反馈**，完成后点击「隐藏到托盘」即可常驻后台。
3. 截图与录屏通过触发 **NVIDIA App / GeForce Experience** 游戏内覆盖层快捷键实现（默认 `Alt+F1` 截图、`Alt+F9` 录屏），请确保 NVIDIA 覆盖层处于开启状态。

> **v6.3.1 文件校验（Personal Xbox Icon Edition）**
> - 文件大小：`710,656 bytes`（约 `0.68 MiB`）
> - `SHA-256`：`754273dbb41b9c692729ff8396a481ada4f81aa8aea4991430d00ab3496f7f60`

---

## 🎮 手柄按键一览

| 使用场景 | 按键 | 功能说明 |
| :--- | :--- | :--- |
| **全局后台** | **分享键（短按）** | 触发 NVIDIA 截图，灵动岛实时反馈 |
| **全局后台** | **分享键（长按）** | 开始 / 停止 NVIDIA 录屏，同步更新灵动岛与浮层状态 |
| **全局后台** | **西瓜键（Xbox / Guide）** | 呼出 / 收起 Kiroshi 2077 悬浮中控台 |
| **Kiroshi HUD** | **方向键 / 左摇杆** | 选择功能磁贴（截图 / 录屏 / Steam 大屏幕 / 文件管理 / 结束游戏 / 电源 / 关闭） |
| **Kiroshi HUD** | **`A` / `B`** | `A` 确认执行 · `B` 返回上级或关闭浮窗 |
| **Kiroshi HUD** | **`LB` / `RB` / `X`** | `LB`/`RB` 调节系统音量（±5%）· `X` 一键静音 |
| **PadCommander** | **上 / 下 · 左 / 右 · `LB` / `RB`** | 上下浏览条目 · 左右或肩键切换双栏面板 |
| **PadCommander** | **`A` / `B` / `X` / `Y`** | `A` 进入目录或启动程序 · `B` 返回上级 · `X` 标记 · `Y` 文件操作菜单 |

---

## 🛠️ 从源码编译

源码全部位于 [`src/`](src/)，零外部第三方依赖，支持 Linux MinGW-w64 交叉编译或 Windows 原生 MSVC 编译：

```bash
# Linux / MinGW-w64 交叉编译（推荐，启用 -O3 -march=x86-64-v2 -flto=auto）
make clean && make -j4
```

```bat
:: Windows 原生 MSVC（在 x64 Native Tools Command Prompt 中运行）
build_msvc.bat
```

<details>
<summary>查看编译产物的 14 个原生系统 DLL 导入表（零网络库、零额外运行库）</summary>

`ADVAPI32.dll` · `d2d1.dll` · `d3d11.dll` · `dcomp.dll` · `dwmapi.dll` · `DWrite.dll` · `GDI32.dll` · `HID.DLL` · `KERNEL32.dll` · `msvcrt.dll` · `ole32.dll` · `SHELL32.dll` · `USER32.dll` · `WTSAPI32.dll`

</details>

---

## ☕ 请作者喝杯咖啡

**XboxShareCap** 完全免费、开源且不含任何广告或捆绑。如果这个小工具刚好解决了你在 Windows 11 LTSC 上的 Xbox 手柄痛点，或者让你觉得这个 2077 界面还不错，欢迎请作者喝杯咖啡，感谢支持！

<div align="center">

<img src="docs/sponsor_wechat.png" width="240" alt="微信赞赏码" />

<sub>微信扫一扫 · 金额随意 · 祝你游戏愉快 🎮</sub>

</div>

---

## 📄 开源协议与致谢

- 本项目以 [**MIT License**](LICENSE) 开源发布。
- 内置手柄双栏文件管理器基于 MIT 开源项目 [PadCommander](https://github.com/geekrhapsody/padcommander) 原生 C++20 重写适配，详见 [`third_party/PadCommander-LICENSE`](third_party/PadCommander-LICENSE)。
