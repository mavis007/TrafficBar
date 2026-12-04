# TrafficBar

**让网速、CPU/GPU 温度功耗、电池状态直接显示在 Windows 11 任务栏上。**

一个用 C++/MFC 写的轻量任务栏监控条，透明背景、逐像素抗锯齿，直接贴在任务栏托盘区左侧。
为 Win11 的 XAML 任务栏专门做了适配，不依赖 WebView2，内存占用约 60～80 MB。

[English](README.en.md) | 中文

![截图](docs/screenshot.png)

```
↑7K/s     CPU 37W    GPU 22W    整机 59W
↓14K/s    CPU 53°C   GPU 41°C   电池 AC
```

---

## 为什么会有这个项目

市面上不少任务栏监控工具在 Win11 上会「显示正常但不刷新」或者干脆显示不出来，
根本原因是 **Win11 的任务栏变成了 XAML 合成（Windows.UI.Composition）**：
普通 GDI 窗口即使 `SetParent` 到 `Shell_TrayWnd` 成功了，`WM_PAINT` 也照常触发，
但屏幕上什么都看不到 —— 内容被 XAML 层盖住了。

这个项目把踩过的坑都验证并记录了下来，包括：

- 必须加 `WS_EX_LAYERED`，否则窗口被吞；
- 色键抠像会让文字糊一圈粉边，改用 `UpdateLayeredWindow` 做逐像素 alpha；
- 定位判据不能用托盘区左边距（会被自己的窗口带跑，形成左右震荡），要用托盘区宽度；
- `CDialogEx::Create` 内部已经触发过 `OnInitDialog`，之后绝不能再挪窗口。

细节都写在源码注释里，搜索「踩过」「坑」可以看到。

---

## 功能

| 显示项 | 说明 |
|---|---|
| 上行 / 下行网速 | 自动 K/M/G 进位，过滤 WFP/QoS/虚拟网卡避免重复计算 |
| CPU 功耗 / 温度 | 来自 LibreHardwareMonitor，读 MSR |
| GPU 功耗 / 温度 | 支持 NVIDIA / AMD / Intel |
| 整机功耗 | 脱电时用电池实测放电功率；插电时用 CPU+GPU 相加近似 |
| 电池 | 接着电显示 `AC`，脱电显示剩余续航（如 `2h15`） |

- 温度色阶：`≥70°C` 转橙、`≥85°C` 转红
- 背景逐像素透明，直接透出任务栏原本的颜色和壁纸（亮色/暗色主题自动适配）
- **右键菜单**：显示项分别开关、刷新间隔（1/2/5 秒）、**字体大小**（手填数值字号 8–24）、**行间距**（手填像素 −12–20）、开机自启动、关于、退出
- **布局自适应**：关掉的显示项不占位置，窗口宽度跟着内容和字号走（列宽随字号成比例缩放，不会串列）
- **采样在后台线程**，硬件驱动卡顿不会冻结界面
- 设置保存到 exe 同目录的 `config.ini`
- 单实例运行

---

## 系统要求

- Windows 11（Win10 理论上可用，未验证）
- **需要管理员权限**：嵌入任务栏和读取硬件传感器都需要
- **PawnIO 驱动**：LibreHardwareMonitor 0.9.5 起改用 PawnIO 读 MSR。
  **发布包已附带驱动**（`PawnIO.sys`，83 KB），首次启动时程序会询问是否自动安装，
  点「是」即可，无需另外下载。也可以自行 `winget install -e --id namazso.PawnIO`
- 无需额外安装 .NET 运行时（.NET Framework 4.7.2 系统自带）

---

## 直接使用

`dist/` 目录是开箱即用的版本：

```
dist/
├── TrafficBar.exe
├── TrafficBar.exe.config
└── bin/                    ← 24 个依赖 DLL，别删
```

双击 `TrafficBar.exe` 即可（会弹一次 UAC）。

程序启动后是个托盘图标 + 任务栏上的监控条。托盘图标默认可能被收进「^」折叠区，
想让它常驻：**设置 → 个性化 → 任务栏 → 其他系统托盘图标 → 打开 TrafficBar**。

### 开机自启（不弹 UAC）

推荐用计划任务，登录时自动启动且不需要确认：

```bat
schtasks /Create /TN "TrafficBar" /TR "\"完整路径\TrafficBar.exe\"" /SC ONLOGON /RL HIGHEST /F
```

---

## 从源码编译

需要 **Visual Studio 2022/2026 + 桌面 C++ 工作负载 + MFC**。

1. 用 VS 打开 `TrafficBar.vcxproj`
2. 配置选 `Release | x64`，直接生成
3. 产物在 `Bin\x64\Release\`

编译前请把 `src/*.cpp` 的版权头里 `<YOUR NAME>` 换成你自己的名字（GPL 要求标明作者）。

---

## 项目结构

```
src/                    源码
├── TrafficBar.cpp/h    应用入口：单实例、依赖目录、启动主窗口
├── TaskBarDlg.cpp/h    核心：嵌入任务栏、逐像素 alpha 绘制、定位防抖、托盘
├── NetSampler.cpp/h    网速采样（GetIfTable2 64 位计数器差分）
├── BatterySampler.cpp/h 电池状态、充放电功率、剩余续航
└── HardwareSampler.cpp/h CPU/GPU 温度功耗（加载 OpenHardwareMonitorApi）
res/trafficbar.ico      应用与托盘图标
docs/screenshot.png     截图
dist/                   编译好的可执行版本
dist/PawnIO.sys         驱动文件（GPL-2.0，首次运行时可自动安装）
```

### 依赖为什么放在 bin 子目录

程序依赖 24 个 DLL，平铺在主目录太乱，所以按「程序 + 依赖文件夹」组织。
让子目录生效有两个必要条件，缺一不可：

1. **原生 DLL**：进程启动时调 `SetDllDirectory("<exe目录>\bin")`
2. **托管程序集**：`.NET` 的 `LibreHardwareMonitorLib` 等不受原生搜索路径影响，
   必须在 `TrafficBar.exe.config` 里写 `<probing privatePath="bin"/>`

---

## 已知问题

### 1. 任务栏上不显示 / 启动后闪一下就没

先检查 exe 有没有被贴上「低完整性」标签：

```bat
icacls "TrafficBar.exe" | findstr /i Mandatory
```

有输出（`Mandatory Label\Low Mandatory Level`）就说明被污染了 ——
**OneDrive / Dropbox 等同步盘会给文件打这个标签**，导致进程也是低完整性，
`SetParent` 会被拒绝（`err=5`）。

修复：

```bat
icacls "." /setintegritylevel Medium /T /C
```

根治办法是别把程序放在同步盘里，或者像 `trafficbar.bat` 那样在启动前自动修一次。

### 2. 温度/功耗显示 `--`

**最常见的原因是没装 PawnIO 驱动。** 检查一下：

```bat
sc query PawnIO
```

提示「指定的服务未安装」就是缺驱动。程序首次启动时会自动检测并询问是否安装
（驱动随包附带），如果当时点了「取消」，可以手动装：

```bat
winget install -e --id namazso.PawnIO
```

装完**重启程序**即可。缺驱动时的特征是：日志里 `HW cpu=0.0C/0.0W`，
采集不会报错但读数是 0 —— 因为 LibreHardwareMonitor 拿不到 MSR 访问权限。

> 如果杀毒软件拦截了自动安装（程序注册内核驱动属于敏感行为），
> 请改用上面的 `winget` 命令安装，效果完全一样。

其他可能：

- 确认 `bin\` 里的 DLL 没被杀毒软件删掉（`RAMSPDToolkit-NDD.dll`、
  `DiskInfoToolkit.dll` 这类读硬件的组件容易被误判）。被删的话把整个目录加白名单，
  再从仓库重新取。
- 看一下同目录的 `debug.log`，里面会记录硬件模块初始化失败的具体原因和硬件读数。

### 3. 整机功耗显示 `--`

插电且电池充满时，电池既不放电也不充电，这个数测不到 —— 属于正常现象。

---

## 更新日志

最新发布见 [Releases](https://github.com/mavis007/TrafficBar/releases)。

### v1.0.7 — 驱动改名避开 OneDrive 误判

- 随包驱动文件名 `PawnIO.sys` → **`PawnIO.dat`**。OneDrive 会把 `.sys` 内核驱动判成恶意文件、
  拒绝同步并连带移除同目录文件（项目的 `src` 目录曾因此整个丢失）；改扩展名不改内容，
  安装时再复制成 `PawnIO.sys`
- 兼容旧布局：程序目录里仍是 `.sys` 也能正常识别

### v1.0.6 — 字号与行间距可调

- **字体大小**：右键菜单手填数值字号（8–24），标签取 72%、网速取 93% 自动跟随
- **行间距**：手填像素值（−12 到 20），0 为标准，负数更紧凑、正数拉开
- 列宽随字号成比例缩放，大小字号下都不会串列
- 两项设置写入 `config.ini`

### v1.0.5 — 稳定性与可配置性

- **采样移出 UI 线程**：`LibreHardwareMonitor` 遍历硬件树耗时不可控，原先跑在消息循环里，
  驱动异常时窗口会假死。现在改由独立线程采样，UI 线程只读快照
- **硬件采样加 SEH 保护**：连续异常 3 次自动停用硬件部分，退化为只显示网速，不会拖垮进程
- **右键菜单完整化**：显示项分别开关（网速 / CPU / GPU / 整机 / 电池）、刷新间隔（1 / 2 / 5 秒）、关于
- **布局自适应**：关掉的显示项不占位置，窗口宽度跟着内容走（只留网速+CPU 时约 136px，全开约 274px）
- **设置持久化**到 `config.ini`
- 新增 GitHub Actions 自动构建

### v1.0.4 — 硬件树诊断

- 首次采集时把 LibreHardwareMonitor 枚举到的硬件树写进 `debug.log`，用于定位读不到数据的平台
- 修复诊断日志把频率传感器误判成温度的问题（曾输出 4756°C 这类假值）

### v1.0.3 — 随包附带驱动

- `dist/PawnIO.dat` 随包附带（83 KB，GPL-2.0）
- 首次启动检测到驱动缺失时弹窗询问，同意后自动完成安装：复制驱动 → 注册内核服务 → 写卸载信息
- 附带 2.0.1 而不是最新的 2.2.0：后者的签名在 `.cat` 文件里，单独分发 `.sys` 会被系统拒绝加载

### v1.0.2 — PawnIO 检测

- 启动时检测 PawnIO 驱动，缺失时在日志里直接给出安装命令
- 读数 ≤ 0 统一按无效处理，避免缺驱动时显示误导性的 `0°C / 0W`

### v1.0.1 — AMD APU 支持

- 修复传感器值为 `null` 时抛异常导致**整轮采集作废**的问题（AMD 平台常见）
- 遍历 `SubHardware`，找到挂在 CPU 下的 APU 核显
- 新增每 30 秒一次的读数诊断日志（`HW cpu=..C/..W gpu=..C/..W`）
- 应用图标改为鲸鱼 + 递增柱状图

### v1.0.0 — 首个版本

- 任务栏嵌入、逐像素透明背景
- 五项数据：上下行网速、CPU 与 GPU 温度功耗、整机功耗、电池
- 托盘图标、单实例运行

---

## 第三方组件

| 组件 | 许可证 | 用途 |
|---|---|---|
| [LibreHardwareMonitor](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor) | MPL-2.0 | 读取 CPU/GPU 温度与功耗 |
| [OpenHardwareMonitorApi](https://github.com/zhongyang219/TrafficMonitor) | GPL-3.0 | LibreHardwareMonitor 的 C++ 接口封装（来自 TrafficMonitor 项目，修复了功耗复位缺失的问题） |

`bin/` 下的 DLL 均为上述组件的运行时分发文件。

---

## 许可证

[GPL-3.0](LICENSE)

本程序是自由软件：你可以再分发和/或修改它，遵循自由软件基金会发布的
GNU 通用公共许可证（第 3 版或更新版本）。本程序不提供任何担保。
