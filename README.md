# UsbAudioBrick — Trimui Brick (Stock OS) Type-C 音频音量同步与系统级 10 段 ALSA EQ

专为 **Trimui Brick 原厂系统（Stock OS）** 打造的轻量级 Type-C USB 音频增强工具，包含两部分：
1. **事件驱动后台音量同步守护（`usbaudio_daemon`）**：插上任意 Type-C 耳机或小尾巴 DAC 即可自动识别，通过监听系统音量变化实时同步硬件音量（支持无硬件音量 DAC 的软件音量降级）。
2. **系统级 10 段 ALSA EQ 插件（`libasound_module_pcm_usbeq.so`）与 SDL2 图形界面（`usbaudio_ui`）**：基于 ALSA `extplug` 在全局 `pcm.!hw` 与 `pcm.!plughw` 挂载 10 段参量/图示均衡器（64-bit double DSP + 8ms 增益斜坡 + 软限幅 + S16 TPDF 抖动），支持 GEQ/PEQ 双模式、USB DAC 硬件详情、实时频响曲线绘制、机内 48kHz 试听音源、预设管理与 `/etc/asound.conf` 无损备份还原，并深度联动 [KikoeruBrick](https://github.com/Shizzle904/KikoeruBrick)（`v1.4.0+`）。

---

## 📸 界面预览

| 状态控制 | 10 段 EQ 频响曲线 |
| :---: | :---: |
| ![状态控制](docs/preview_ctrl.png) | ![10 段 EQ 频响曲线](docs/preview_eq.png) |

---

## 核心特性

### 1. Type-C / USB DAC 事件驱动音量同步
- **零轮询事件驱动**：守护进程订阅 `hw:0`（`digital volume`）控制事件并通过 `inotify` 监听 `/dev/snd` 热插拔，按下机身实体音量键或调节快捷菜单时即时响应。
- **自动匹配硬件 Mixer**：按 `PCM`、`Headphone`、`Speaker`、`Master`、`Headset`、`DAC`、`Digital`、`Line` 优先级自动匹配 USB 声卡控制项，并在系统音量为 `0` 或静音时同步关闭播放开关（Switch Off）。
- **3 种音量映射曲线**：
  - `匹配扬声器 (-45~0dB)`：对齐原机外放体感响度范围，避免插入高敏耳塞时最小音量过响。
  - `耳机全量程 dB`：将系统 `1~20` 级线性映射到 USB DAC 自身完整的硬件 dB 范围。
  - `硬件线性百分比`：按硬件 Mixer 原始整型范围 `0%~100%` 线性映射。
- **软件音量降级（Software Fallback）**：遇到不暴露硬件 Playback Volume 控件的 Type-C 耳机/转接线时，自动切换为软件音量模式，通过共享内存由 ALSA EQ 插件完成 `-45 dB ~ 0 dB` 增益衰减。
- **USB DAC / 线控 HID 实体按键捕获**：守护进程通过 `inotify` 自动发现并独占接管 USB 音频 HID 输入设备（`/dev/input/event*`），支持 `KEY_VOLUMEUP`/`KEY_VOLUMEDOWN`/`KEY_MUTE` 同步调节系统音量与原生 OSD，以及 `KEY_PLAYPAUSE`（`M` 键）多击控制（**单击播放/暂停、双击下一曲、三击上一曲**）并按前台优先级自动联动 `SonataBrick`、 `KikoeruBrick` 等播放器。

### 2. 系统级 10 段 ALSA EQ 插件与无损备份还原
- **全局生效（`pcm.!hw` + `pcm.!plughw`）**：插件安装至 `/usr/lib/alsa-lib/libasound_module_pcm_usbeq.so`，并在 `/etc/asound.conf` 中同时接管 `pcm.!hw` 与 `pcm.!plughw`（`type usbeq`），对所有通过 ALSA `hw:1+` 或 `plughw:1+` 播放的应用（如 MainUI、各类模拟器、[KikoeruBrick](https://github.com/Shizzle904/KikoeruBrick)、Vibe 等）均全局生效，内置声卡 `card 0` 直接透传零开销。
- **高性能低功耗 DSP 与音质打磨**：支持活跃频段压缩（Active Band Compaction）、交错立体声分块寄存器快速路径（`S16_LE` / `S32_LE` / `FLOAT_LE`）、反非规格化数（Denormal）清零、8ms 增益平滑斜坡（消除切预设/调软件音量咔哒声）、0.96 软削波限幅、16-bit 输出 TPDF 三角抖动及按实际采样率对齐的自动 Preamp 防削波。
- **共享内存热更新**：UI、守护进程与联动应用通过 `/tmp/usbeq_params.bin` 原子版本号同步参数，调节频段或切换预设零延迟生效；守护状态文件 `/tmp/usbaudio_state.json` 同步暴露 `appdir` 与 DAC 支持采样率列表 `supported_rates`。
- **安全备份与卸载**：首次安装时自动将原 `/etc/asound.conf` 备份至 `/etc/asound.conf.orig`（避免重复覆盖）。随时可在 UI 内或通过 `./scripts/daemon.sh uninstall_eq` 一键还原原始 `/etc/asound.conf` 并移除插件文件，只保留纯音量同步或完全恢复出厂状态。

### 3. 四标签页 SDL2 界面与内置 48kHz 试听音源
- **状态控制（Tab 1）**：实时显示 Type-C 设备连接状态、声卡索引与名称、系统 `0/20` 与硬件数值/dB 映射、守护进程 PID 与 RSS 内存；支持启停守护、切换开机自启（`/mnt/SDCARD/System/starts/usbaudio_boot.sh`）、开关全局 EQ、切换音量曲线、安装/卸载 ALSA EQ 插件及切换试听音源；顶栏接入外部 DAC 时高亮显示 `DAC` 徽章。
- **DAC 详情（Tab 2）**：实时解析 `/proc/asound/card<N>/` 展示设备型号、USB VID:PID、硬件混音器 dB 量程、实时 `hw_params` 工作链路、支持采样率汇总、USB HID 实体按键捕获状态与最近按键，以及按 `Playback Altset` 逐组列出的全部格式/位深、声道数、采样率与无损 PCM 比特率（kbps）。
- **多段 EQ（Tab 3）**：实时绘制 `20 Hz ~ 20 kHz` 对数频响曲线与 10 段竖向滑块（默认频点 `31 / 62 / 125 / 250 / 500 / 1k / 2k / 4k / 8k / 16k Hz`），支持 **GEQ 图示模式** 与 **PEQ 参数模式**（增益 `-12.0 ~ +12.0 dB`、频率 `20 ~ 20000 Hz`、Q 值 `0.3 ~ 10.0`、滤波器类型 `PK` 峰值 / `LS` 低架 / `HS` 高架、Preamp `-15.0 ~ +6.0 dB` 或自动防削波）。
- **预设与日志（Tab 4）**：提供 **7 套深度调优内置预设**（平直原声 Flat、哈曼目标 Harman IEM、低频增强 Bass Boost、人声清晰 Vocal / ASMR、复古暖声 Retro Warm、通透解析 Bright Detail、深夜轻听 Late Night）与 **4 个自定义槽位**（`自定义 1 ~ 4`），底部实时滚动查看 `/tmp/usbaudio_daemon.log` 守护运行日志。
- **内置 48kHz 实时试听音源**：支持在「关闭 / 谐波和弦 / 粉红噪声」间切换（48kHz S16 立体声），无需退出应用即可直接听出音量曲线与 EQ 调整效果。

---

## 按键映射（已按 `src/main.c` 实机绑定核对）

### 全局按键
| 按键 | 功能 |
| :--- | :--- |
| `L1` / `R1` | 切换顶部标签页（状态控制 / DAC 详情 / 多段 EQ / 预设与日志） |
| `Select` | 熄屏 / 唤醒屏幕 |
| `Menu` | 打开 / 关闭功能菜单（刷新状态、返回桌面保持后台同步、停止后台并退出、关闭菜单） |
| `B` | 返回桌面（退出 UI，后台守护与全局 EQ 持续生效）；在弹窗中为取消/关闭 |

### 「状态控制」页
| 按键 | 功能 |
| :--- | :--- |
| `↑` / `↓` | 上下选择控制项 |
| `A` | 执行或切换当前选中项 |
| `X` | 立即刷新设备与音量状态 |

### 「多段 EQ」页
| 按键 | 功能 |
| :--- | :--- |
| `←` / `→` | 选择频段（第 1 ~ 10 段） |
| `↑` / `↓` | 增减当前选中参数的数值 |
| `A` | 开启 / 直通关闭（Bypass）全局 EQ |
| `X` | 切换 **GEQ 图示模式** / **PEQ 参数模式** |
| `Y` | 循环切换机内 48kHz 实时试听音源（关闭 / 和弦 / 粉噪） |
| `L2` / `R2` | 切换待调参数（GEQ：增益 ↔ Preamp；PEQ：增益 / 频率 / Q 值 / 类型 / Preamp） |
| `Start` | 若当前焦点在手动 Preamp 则切回自动防削波；否则打开「保存到自定义槽位」弹窗 |

### 「预设与日志」页
| 按键 | 功能 |
| :--- | :--- |
| `↑` / `↓` / `←` / `→` | 在 2 列预设网格中移动光标 |
| `A` | 应用当前选中的预设 |
| `Start` | 将当前 EQ 保存到自定义槽位（选中自定义槽位直接覆盖保存；选中内置预设弹出槽位选择） |
| `Y` | 将选中的自定义槽位重置为平直（内置预设不可直接修改） |
| `X` | 刷新守护运行日志 |
| `L2` | 清空守护运行日志 |

---

## Trimui Brick Stock OS 安装与字体说明

### 安装步骤
1. 从 Release 下载 `UsbAudioBrick_v1.1.0.zip` 并解压。
2. 将解压得到的 `UsbAudio` 目录完整复制到 TF 卡的 `/mnt/SDCARD/Apps/UsbAudio/`（确保其中包含 `usbaudio_ui`、`bin/usbaudio_daemon`、`lib/libasound_module_pcm_usbeq.so`、`launch.sh`、`config.json`、`buttons.ini`、`icon.png`、`scripts/daemon.sh`）。
3. 在 Trimui Brick 原厂系统的「应用」列表中找到并打开 **Type-C 音频与EQ (USB Audio EQ)**：
   - 首次启动会自动挂载 ALSA EQ 插件并拉起 `usbaudio_daemon` 后台守护。
   - 如需每次开机自动生效，请在「状态控制」页开启 **开机自动启动与挂载 EQ**（会生成 `/mnt/SDCARD/System/starts/usbaudio_boot.sh`）。

### 字体回退机制（中文显示）
UI 启动时（见 `src/ui_gfx.c`）按以下顺序自动查找字体，**默认无需额外配置即可利用设备现有字体**：
1. `./fonts/font.otf`（应用目录下可选自定义主字体）
2. `/mnt/SDCARD/Apps/Vibe/fonts/font.otf`
3. `/mnt/SDCARD/Apps/FileManager/res/DroidSansFallback.ttf`
4. `/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc`
5. `/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc`
6. `/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf`

同时支持通过 `./fonts/fb_*.ttf` 加载额外回退字体。若你的设备精简过系统字体导致中文显示方框，只需在 `/mnt/SDCARD/Apps/UsbAudio/fonts/` 下放入任意支持中文的字体并命名为 `font.otf` 即可。

### 卸载方法
- 在应用内「状态控制」页点击 **ALSA 全局 EQ 插件: 已安装 (按 A 管理)** 确认卸载，或在终端执行：
  ```sh
  /mnt/SDCARD/Apps/UsbAudio/scripts/daemon.sh stop
  /mnt/SDCARD/Apps/UsbAudio/scripts/daemon.sh uninstall_eq
  rm -f /mnt/SDCARD/System/starts/usbaudio_boot.sh
  ```
- 之后可安全删除 `/mnt/SDCARD/Apps/UsbAudio` 目录。

---

## 本地 Docker 编译说明

在项目根目录执行以下命令，即可使用官方交叉编译工具链镜像完成 AArch64 二进制构建、宿主机 DSP 单元测试（`test_eq`）及 `dist/UsbAudio` 打包：

```bash
docker run --rm -v "$PWD:/work" ghcr.io/loveretro/tg5040-toolchain:latest bash /work/docker-build.sh
```

编译产物将输出到 `dist/UsbAudio/` 与 `dist/UsbAudio.zip`。

---

## 第三方开源致谢

本项目在实现过程中使用了以下第三方开源库与参考资料，完整许可声明请参阅 [`THIRD_PARTY_LICENSES.md`](THIRD_PARTY_LICENSES.md)：

- **[cJSON](https://github.com/DaveGamble/cJSON)** (v1.7.19) — MIT License
- **[stb_image](https://github.com/nothings/stb)** (v2.34) — MIT / Public Domain (Unlicense)
- **SDL2 & SDL2_ttf** — zlib License（运行时动态链接系统库）
- **alsa-lib (`libasound`)** — LGPL-2.1-or-later（运行时动态链接系统库）
- **[LoveRetro/tg5040-toolchain](https://github.com/LoveRetro/tg5040-toolchain)** — 构建期交叉编译容器环境
- **[Ponjen/Vibe](https://github.com/Ponjen/Vibe-A-Vibecoded-Music-Player-for-the-TrimUI-Brick)** — UI 绘制、设备输入与启动架构参考
- **[hugorosario/BrickTools](https://github.com/hugorosario/BrickTools)** — Stock OS 系统路径与后台服务共存参考
- **RBJ Audio EQ Cookbook** & **Paul Kellet Pink Noise Filter** — Biquad EQ 系数与粉噪滤波算法

---

## 🔗 Trimui Brick 配套自制应用推荐

| 项目 | 简介 | 许可协议 |
| :--- | :--- | :--- |
| **[KikoeruBrick](https://github.com/Shizzle904/KikoeruBrick)** | Trimui Brick 原生 Kikoeru (ASMR) 播放器：6 页签浏览、离线下载管理、LRC/VTT/SRT 字幕同步、暗夜床头模式与 VU 律动灯光 | GPL-3.0 |
| **[TailscaleBrick](https://github.com/Shizzle904/TailscaleBrick)** | Trimui Brick 原生 Tailscale 异地组网客户端：内置离线二维码扫码登录、Headscale 支持、后台常驻与节点测速（配合 KikoeruBrick 可异地直连家中 NAS） | CC BY-NC-SA 4.0 |
| **[UsbAudioBrick](https://github.com/Shizzle904/UsbAudioBrick)** *(本项目)* | Trimui Brick Type-C / USB DAC 音频增强工具：事件驱动音量同步、无硬件音量小尾巴软件音量回退与系统级 10 段 ALSA GEQ/PEQ（接小尾巴听感更佳） | CC BY-NC-SA 4.0 |

---

## 开源协议 (License)

本项目原创代码、文档、脚本及图标资源基于 **[Creative Commons Attribution-NonCommercial-ShareAlike 4.0 International (CC BY-NC-SA 4.0)](LICENSE)** 协议开源：
- 您可以自由复制、分发、修改本项目原创内容用于**非商业用途**；
- 必须保留原作者署名、注明修改说明，并沿用相同的 **CC BY-NC-SA 4.0** 协议进行分享；
- 仓库内包含或运行时链接的第三方开源组件仍受其各自协议约束，详见 [`THIRD_PARTY_LICENSES.md`](THIRD_PARTY_LICENSES.md)。
