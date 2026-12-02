# Changelog

All notable changes to **UsbAudioBrick** are documented in this file.  
This project adheres to [Semantic Versioning (SemVer)](https://semver.org/).

## [1.1.0] - 2026-12-02

### Added
- **新增「DAC 详情」独立分页 & 顶栏 `DAC` 高亮徽章**：
  - 实时解析 `/proc/asound/card<N>/usbid`、`stream0`、`pcm0p/sub0/hw_params`，完整展示设备型号、USB VID:PID、混音器 dB 量程、实时硬件链路状态、支持采样率汇总及全部 `Playback Altsets` 格式/位深、声道数、采样率与无损 PCM 比特率（kbps）。
- **全局 ALSA `pcm.!plughw` 接管**：
  - `daemon.sh install_eq` 在 `/etc/asound.conf` 中同时挂载 `pcm.!hw` 与 `pcm.!plughw`，使通过 `plughw:1,0` 打开 USB DAC 的应用（如 `KikoeruBrick v1.4.0+`）同样享受全局 64-bit EQ 与软件音量降级。
- **守护状态文件联动字段补全**：
  - `/tmp/usbaudio_state.json` 新增只读字段 `appdir` 与 `supported_rates`，方便外部联动应用定位配置并适配 DAC 原生采样率。
- **采样率对齐的自动防削波（`eq_compute_effective_preamp_db_sr`）**：
  - 按音频流实际采样率（`44.1k / 48k / 96k` 等）精确计算高频架式滤波峰值增益，并新增宿主机多采样率单元测试。

### Changed
- **ALSA EQ 插件 DSP 热循环深度优化与音质打磨（`pcm_usbeq.c`）**：
  - 活跃频段压缩（Active Band Compaction），彻底跳过零增益或未启用频段；
  - 交错立体声（`S16_LE` / `S32_LE` / `FLOAT_LE`）分块寄存器缓存快速路径，显著降低 408 MHz 息屏播放 CPU 负载；
  - 反非规格化数（Denormal）清零防护、8ms 增益平滑斜坡（防拉链杂音）、0.96 柔和防削波软限幅及 `S16_LE` 输出 TPDF 三角抖动。
- **深度调优 7 套内置 EQ 预设曲线**：
  - 采用目标频段强化 + 掩蔽频段削减的对称塑形（峰谷跨度 `7.5~12 dB`），使平直原声、哈曼目标、低频增强、人声清晰、复古暖声、通透解析、深夜轻听的听感差异显著增强。

---

## [1.0.0] - 2026-12-01

### Added
- 首个稳定版本：事件驱动 Type-C 硬件音量同步守护（`usbaudio_daemon`）、3 种音量曲线、软件音量降级、系统级 10 段 ALSA EQ 插件（`libasound_module_pcm_usbeq.so`）、3 标签页 SDL2 图形界面、GEQ/PEQ 双模式、7+4 预设管理与 48kHz 机内试听音源。
