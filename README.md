# XboxShareCap v6.0 — NIGHT CITY 2077 EDITION

专为 **Windows 11 LTSC（无 Xbox Game Bar）** 打造的赛博朋克 2077 风格单文件原生 C++20 GPU 工具，100% 离线、零联网、零遥测。

## v6.0 旗舰特性

- **赛博朋克 2077 Kiroshi Optics 视觉系统**：
  - 全面采用 45° 不对称装甲切角多边形几何（告别传统圆角卡片），深绯红黑曜石底色 + CP2077 标志性珊瑚红 `#FF344E` / 夜之城电黄 `#FCEE0A` / Kiroshi 电青 `#00F0FF` 三原色 + 悬浮角标瞄准线 + 顶部阶梯遥测铭牌（`KIROSHI // HUD`、`CYBERDECK // OS.6`、`DATA // DECK`）
  - **每次互动都有“神力”动力学反馈**：切换磁贴、点击、调节音量、切换目录均触发 GPU 扩散切角能量冲击波 + 90ms Kiroshi RGB 色散微闪 + 144Hz/240Hz 全息光束扫描，并与手柄微触觉精准同步
- **大尺寸 2077 灵动岛 + 手柄连接提示 + 实时录屏状态**：
  - 放大版顶部居中切角战术灵动岛（点击穿透、不抢焦点、无多余快捷键文字）
  - **连接手柄即时提示**：蓝牙或 USB 连上 Xbox 手柄瞬间，灵动岛展开 **`NEURAL LINK // ONLINE` · `Xbox 手柄已连接`** 并伴随手柄双拍欢迎微震
  - **截图 / 录屏实时状态机**：短按截图展示 `正在截图` → `已保存截图`；首次录屏展开 `正在录屏 00:00` 后收缩为低功耗 5Hz 顶部迷你胶囊 `◆ 00:14`，同时浮层磁贴自动切换为红色 **`停止录屏`**；再次点击停止并弹出 `录屏已保存 · 00:14`
- **PadCommander 2077 双栏文件管理（MIT）+ 开始菜单 + 真实 `.lnk` 图标**：
  - 根目录新增 **`开始菜单`**（自动合并全用户 `ProgramData\Start Menu\Programs` 与当前用户开始菜单）与合并版 **`桌面`**（同步显示用户桌面 + 公共桌面所有游戏快捷方式）
  - **真实 Windows Shell 图标 GPU 渲染**：按需通过 `SHGetFileInfoW` 提取 `.lnk` / `.exe` / `.url` 真实高清彩色图标并缓存至 Direct2D GPU 位图（零额外 DLL，144Hz 滚动零掉帧）
- **100× 底层性能优化**：
  - **1-Draw-Call GPU 平铺扫描线纹理**（`ID2D1BitmapBrush`，减少 150+ 绘制调用）+ 缓存切角底盘几何 + 缓存 WASAPI 音量 COM 端点（音量拖拽速度提升数百倍）+ 时钟/计时字符串按秒缓存 + `DwmFlush()` 原生 VSync 节拍（静止 0.00% CPU）+ Windows 11 原生 `x86-64-v2` SIMD + LTO 编译
- **浮层时暂停前台单机游戏**（[`src/game_freeze.h`](src/game_freeze.h)）：
  - 45ms 独占全屏宽限挂起 + 共享内存看门狗三重防漏恢复 + 系统/NVIDIA/Steam/浏览器白名单，彻底解决操作浮层时 GTA V 等游戏后台跟着动的问题（可在设置一键开关）

## 编译方法

```bash
# Linux / MinGW-w64 交叉编译
make clean && make -j4
```

```bat
:: Windows MSVC (x64 Native Tools Command Prompt)
build_msvc.bat
```
