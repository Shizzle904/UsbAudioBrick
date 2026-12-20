> [!IMPORTANT]
> **本仓库已归档，停止维护。** UsbAudioBrick 已并入 [BrickToDAP](https://github.com/Shizzle904/BrickToDAP)，后续更新只在那里发布。BrickToDAP 目前只提供整合覆盖包，独立 APP 打包未验证。这里的代码和历史 release 保持原样。
>
> **Archived and no longer maintained.** UsbAudioBrick is now part of [BrickToDAP](https://github.com/Shizzle904/BrickToDAP). Only an integrated overlay is released there; standalone app packaging is unverified. The code and past releases here stay as they are.

# UsbAudioBrick — Trimui Brick (Stock OS) Type-C 音频音量同步与系统级 10 段 ALSA EQ

专为 **Trimui Brick 原厂系统（Stock OS）** 打造的轻量级 Type-C / USB DAC 音频增强工具，由三部分组成：
1. **全声卡顺序兼容的后台音量同步与 HID 守护（`usbaudio_daemon`）**：插着小尾巴冷启动（`card 0`）或开机后热插拔（`card 1`）均可自动精准识别，通过监听 TrimUI `libshmvar.so` 与 `hw:audiocodec` 实现毫秒级硬件音量同步、防冷启动爆音及 USB 线控 HID 按键捕获。
2. **高位深直通 + 系统级 10 段 ALSA EQ 插件（`libasound_module_pcm_usbeq.so`）**：挂载全局 `pcm.!hw` 与 `pcm.!plughw`，支持 `S32_LE / S24_3LE / S16_LE`（最高 `384 kHz`）无降级直通、原生 DSD 透传、64-bit GEQ/PEQ 与无损 `/etc/asound.conf` 备份还原。
3. **四标签页 SDL2 图形界面（`usbaudio_ui`）**：提供状态控制、精准匹配 DSD64~256 档位的 DAC 硬件详情、实时 10 段频响曲线调节（含 48kHz 试听音源）及预设日志管理，深度联动 [SonataBrick](https://github.com/Shizzle904/SonataBrick) 与 [KikoeruBrick](https://github.com/Shizzle904/KikoeruBrick)。

---

## 📸 界面预览

| 状态控制 | 10 段 EQ 频响曲线 |
| :---: | :---: |
| ![状态控制](docs/preview_ctrl.png) | ![10 段 EQ 频响曲线](docs/preview_eq.png) |

---

## ✨ 核心特性

### 1. 全声卡顺序音量同步 & USB HID 线控捕获（`usbaudio_daemon`）
- **冷启动 `card 0` 与热插拔 `card 1` 全兼容**：通过 `/proc/asound/card0..7/{usbid,stream0}` 精准识别 USB 声卡、按名称绑定 `hw:audiocodec`，并通过运行时 `dlopen("/usr/trimui/lib/libshmvar.so")` 双向监听系统共享内存音量，彻底解决插着小尾巴开机时音量键失效与冷启动满音量风险。
- **自动匹配硬件 Mixer & 3 种音量映射曲线**：优先匹配 `PCM / Headphone / Speaker / Master / DAC` 控件；提供「匹配扬声器 (`-45~0 dB`)」「耳机全量程 dB」「硬件线性百分比」三档曲线；无硬件音量控件的转接线自动降级为软件音量衰减。
- **USB DAC / 线控 HID 实体按键捕获**：通过 `inotify` 自动独占接管 USB 音频 HID 按键，支持音量键同步系统音量与原生 OSD，以及 `PLAY/PAUSE` 多击控制（**单击播放/暂停、双击下一曲、三击上一曲**），按前台优先级自动联动 `SonataBrick` 与 `KikoeruBrick`。
- **与 `usbdevfs` 原生 DSD256 独占模式协同**：识别 `/tmp/usbaudio_usbdsd.lock`，在播放器独占 USB 接口直驱 Native DSD 时保持连接状态并实时下发最新音量供 UAC2 Feature Unit 联动调节。

### 2. 高位深直通与系统级 10 段 ALSA EQ 插件（`libasound_module_pcm_usbeq.so`）
- **高位深无降级 & DSD 透传**：`extplug` 优先协商 `S32_LE / S24_3LE`（最高 `384 kHz`），通过 `snd_pcm_extplug_set_param_link` 锁定硬件格式避免隐式降级至 16-bit；EQ 旁路时零削波零损耗直通，原生 DSD 格式自动透传；内置 `audiocodec` 声卡直接透传零开销。
- **64-bit 高精度低功耗 DSP**：支持活跃频段压缩、交错立体声快速路径、Denormal 防护、8ms 增益斜坡（无切预设爆音）、0.96 软限幅、S16 TPDF 抖动与采样率对齐自动 Preamp 防削波；通过 `/tmp/usbeq_params.bin` 共享内存实现热更新。
- **无损备份还原**：首次挂载自动备份原 `/etc/asound.conf` 至 `/etc/asound.conf.orig`，随时可在 UI 或脚本中一键卸载还原。

### 3. 四标签页 SDL2 界面（`usbaudio_ui`）
- **状态控制**：实时查看连接状态、声卡索引、系统 `0/20` → 硬件 dB 映射、守护 PID/RSS，支持一键启停守护、开机自启、开关全局 EQ、切换音量曲线、安装/卸载插件与切换 48kHz 试听音源。
- **DAC 详情**：实时展示设备型号、VID:PID、混音器 dB 量程、实时 `hw_params`、USB HID 按键状态及全部 `Playback Altsets`；内置 **UAC2 Raw DSD 描述符解析**，可将内核 `SPECIAL` 精准识别为 `DSD_U32_BE (USB)` / `DSD_U16_BE (USB)`，并自动按容器位宽与时钟频率**精准匹配支持的 Native DSD64 / DSD128 / DSD256 档位、DoP 上限及立体声 Mbps 码率**。
- **多段 EQ & 预设日志**：实时绘制 `20 Hz ~ 20 kHz` 频响曲线与 10 段滑块，支持 GEQ / PEQ（`PK/LS/HS`、Q 值、自动/手动 Preamp）、7 套深度调优内置预设 + 4 个自定义槽位与实时日志浏览。

---

<details>
<summary>🎮 <strong>展开查看：完整按键映射表</strong></summary>

| 场景 | 按键 | 功能 |
| :--- | :--- | :--- |
| **全局按键** | `L1` / `R1` | 切换顶部标签页（状态控制 / DAC 详情 / 多段 EQ / 预设与日志） |
| | `Select` / `Menu` / `B` | 熄屏唤醒 / 打开功能菜单 / 返回桌面（保持后台同步与 EQ 生效） |
| **状态控制页** | `↑ ↓` / `A` / `X` | 选择控制项 / 执行或切换 / 立即刷新设备与音量状态 |
| **DAC 详情页** | `↑ ↓` / `A` / `X` | 滚动查看全部 Playback Altsets / 刷新硬件状态 |
| **多段 EQ 页** | `← →` / `↑ ↓` / `A` / `X` | 选频段 / 调数值 / 开关全局 EQ / 切换 GEQ 与 PEQ 模式 |
| | `Y` / `L2 R2` / `Start` | 切换 48kHz 试听音源 / 切换待调参数 / 切回自动 Preamp 或保存预设 |
| **预设与日志页** | `方向键` / `A` / `Start` / `Y` | 2 列预设网格选定 / 应用预设 / 保存自定义槽位 / 重置自定义槽位 |
| | `X` / `L2` | 刷新守护日志 / 清空守护日志 |

</details>

---

## 📦 Trimui Brick Stock OS 安装指南

1. 下载 Release 压缩包 `UsbAudioBrick_v2.0.1.zip` 并解压，将 `UsbAudio` 目录完整复制到 TF 卡 `/mnt/SDCARD/Apps/UsbAudio/`。
2. 在原厂系统「应用」列表打开 **Type-C 音频与EQ (USB Audio EQ)**，首次启动自动挂载 ALSA EQ 插件并拉起 `usbaudio_daemon`。
3. 如需每次开机自动生效，在「状态控制」页开启 **开机自动启动与挂载 EQ**（生成 `/mnt/SDCARD/System/starts/usbaudio_boot.sh`）。

<details>
<summary>🔤 <strong>展开查看：字体回退、卸载方法与本地 Docker 编译</strong></summary>

### 字体回退机制
按 `./fonts/font.otf` → `/mnt/SDCARD/Apps/Vibe/fonts/font.otf` → `/mnt/SDCARD/Apps/FileManager/res/DroidSansFallback.ttf` → 系统 Noto CJK / DejaVu 顺序自动加载，支持 `./fonts/fb_*.ttf` 回退字库。

### 安全卸载
在「状态控制」页点击 **ALSA 全局 EQ 插件: 已安装 (按 A 管理)** 确认卸载，或在终端执行：
```sh
/mnt/SDCARD/Apps/UsbAudio/scripts/daemon.sh stop
/mnt/SDCARD/Apps/UsbAudio/scripts/daemon.sh uninstall_eq
rm -f /mnt/SDCARD/System/starts/usbaudio_boot.sh
```

### 本地 Docker 交叉编译
```bash
docker run --rm -v "$PWD:/work" ghcr.io/loveretro/tg5040-toolchain:latest bash /work/docker-build.sh
```
编译产物输出至 `dist/UsbAudio/` 与 `dist/UsbAudio.zip`（含宿主机 `test_eq` 单元测试）。

</details>

---

## 🙏 第三方开源致谢

完整许可声明请参阅 [`THIRD_PARTY_LICENSES.md`](THIRD_PARTY_LICENSES.md)：
- [cJSON](https://github.com/DaveGamble/cJSON)（MIT）、[stb_image](https://github.com/nothings/stb)（MIT）、SDL2 & SDL2_ttf（zlib）、alsa-lib（LGPL-2.1-or-later）、[LoveRetro/tg5040-toolchain](https://github.com/LoveRetro/tg5040-toolchain)、[Ponjen/Vibe](https://github.com/Ponjen/Vibe-A-Vibecoded-Music-Player-for-the-TrimUI-Brick)、[hugorosario/BrickTools](https://github.com/hugorosario/BrickTools)、RBJ Audio EQ Cookbook & Paul Kellet Pink Noise Filter。

---

## 🔗 Trimui Brick 配套自制应用推荐

| 项目 | 简介 | 许可协议 |
| :--- | :--- | :--- |
| **[UsbAudioBrick](https://github.com/Shizzle904/UsbAudioBrick)** *(本项目)* | Trimui Brick Type-C / USB DAC 音频增强工具：`libshmvar` 全声卡顺序音量同步、HID 线控捕获、系统级 10 段 ALSA EQ 与精准 DSD DAC 详情 | CC BY-NC-SA 4.0 |
| **[SonataBrick](https://github.com/Shizzle904/SonataBrick)** | Trimui Brick 原生高解析本地音乐播放器：SoC 11 算法超采样、Native DSD64/128/256 直驱、CPU 降压、自适应灯效与 MTP 传歌 | GPL-3.0 |
| **[KikoeruBrick](https://github.com/Shizzle904/KikoeruBrick)** | Trimui Brick 原生 Kikoeru (ASMR) 播放器：离线下载、双语字幕、SoC 超采样/Native DSD256、暗夜床头模式与 VU 律动灯光 | GPL-3.0 |
| **[TailscaleBrick](https://github.com/Shizzle904/TailscaleBrick)** | Trimui Brick 原生 Tailscale 异地组网客户端：离线二维码扫码登录、Headscale 支持、后台常驻与节点测速 | CC BY-NC-SA 4.0 |

---

## 📄 许可协议 (License)

本项目原创代码、文档、脚本及图标资源基于 **[Creative Commons Attribution-NonCommercial-ShareAlike 4.0 International (CC BY-NC-SA 4.0)](LICENSE)** 协议开源；仓库内包含或运行时链接的第三方开源组件仍受其各自协议约束，详见 [`THIRD_PARTY_LICENSES.md`](THIRD_PARTY_LICENSES.md)。
