# BaseOS-MultiFrontend

**BaseOS-MultiFrontend** 是面向 **Anbernic H700 全系列 11 款掌机** 的轻量、极速多前端系统底座，基于上游 [pvaibhav/BaseOS](https://github.com/pvaibhav/BaseOS)（`v1.7.2`）增强而来。它在保留原生极速启动与最小化 BusyBox 架构的同时，提供零修改多前端管理、多 Profile 隔离、跨前端存档/金手指共享、自定义开机快捷键、60fps GBA BIOS 开机动画、独立三灯控制接口与全机型统一发布。

> BaseOS-MultiFrontend is a fast, minimal BusyBox-based OS for all **11 Anbernic H700 handhelds**, built on top of [pvaibhav/BaseOS](https://github.com/pvaibhav/BaseOS) with a multi-frontend control center, zero-patch path mapping, bundled Saves/Cheats sharing, customizable boot selector hotkeys, a 60fps GBA BIOS boot animation player, an independent 3-LED control CLI (`baseos-led`), and boot/shutdown reliability improvements.

- **[完整使用与特性文档（中文）](docs/BASEOS-MULTIFRONTEND-GUIDE.md)** — 安装、多前端管理、自定义启动快捷键、开机动画配置、`baseos-led` 调用方式、更新日志与排障
- **[下载最新全机型发行版（Releases）](https://github.com/dengzhan007/BaseOS-MultiFrontend/releases/latest)** — 完整刷写镜像 `.img.zip` 与无损 A/B 升级包 `.bosupd`
- **[构建与技术文档](CONTRIBUTING.md)** — 本地构建、测试与内核/启动链技术细节

## 核心特性 / Highlights

- **全 11 款 H700 机型统一支持**：`rg28xx`、`rg34xx`、`rg34xxsp`、`rg35xxplus`、`rg35xxh`、`rg35xxpro`、`rg35xxsp`、`rg40xxh`、`rg40xxv`、`rgcubexx`、`rgsp`。
- **零修改多前端管理与可靠目录发现**：首次刷卡与插卡自动创建 `Frontends/` 与全部共享目录，直接放入完整解压的 **linkSlot / Slot**、**NextUI**、**spruceOS** 或自定义前端即可共存与切换；采用目录名签名缓存（`frontend-compat-api=6`），Windows/FAT32 拷贝保留旧时间戳的前端文件夹也能自动识别，目录未变时零开销跳过。
- **共享与隔离自动映射**：`Games/`（ROMs）、`Saves/`（电池存档）、`Bios/`、`Cheats/`、`Overlays/`、`Shaders/` 跨前端自动共享；前端程序包内自带的 `Saves/`、`Cheats/` 与 `System/Cheats/` 启动前自动做一次非破坏性种子合并（`seed_once`）再嵌套挂载到共享目录；收藏、最近游玩、前端设置、即时存档按 Profile 独立隔离，退出时按 LIFO 顺序安全卸载。
- **图形控制中心、自定义启动快捷键与全摇杆测试**：默认开机按住 **L1 或 R1** 进入多前端选择器（支持在控制中心或 `baseos.conf` 中自定义 `selector_key`），支持一键切换默认前端、重命名/删除 Profile 与程序包、中/英文切换、H700 双/单摇杆与 L3/R3 滞回死区按键测试及 USB 存储模式（支持拔线或长按 **START** 自动安全重启）。
- **60fps 开机动画与背光同步（`baseos-boot-anim`）**：native loader 早期压黑背光并由 `baseos-boot-anim` 在第 0 帧前统一亮屏，支持双缓冲 VSync 60fps 渲染、ALSA 音频同步、SBMK 原生遮罩、`lcd3x` / `grid` / `scanlines` 着色器及 `fast_resume_only` 模式。
- **独立三灯控制接口（`/usr/sbin/baseos-led`）**：向前端作者与脚本开放电源绿灯（`work`）、低电量红灯（`lowpwr`）与 AXP2202 橙色充电灯（`chg`）三路独立控制，三灯均支持 `on` / `off` / `blink-slow` / `blink-fast` / `breathe` / `auto` / `status`（绿灯与红灯支持自定义呼吸/闪烁周期 `period_ms` 且可并发驱动），详阅 [LED 控制文档](docs/BASEOS-MULTIFRONTEND-GUIDE.md#6-led-指示灯控制接口baseos-led)。
- **极速启动与安全关机**：融合上游 v1.7.2 正式版极速启动（静态 C `baseos-init`、热文件排序 `usr-lib.sqfs`、SPL 1512 MHz / 早期亮屏 / L1 I-Cache、短按电源键开机与 SD 卡热切换修复）（含每机 DRAM DQ 位延迟训练缓存、USB 音频全机型支持、软件 PWM 震动、`ewdb` 调试桥、无黑屏直通重启/关机、PortMaster 基础契约 `baseos-udevd`/GNU Bash 5.2/`/data/cache` 与实验性在线刷新率调节），支持 512ms 充电模式长按开机、首帧前 `/data` 只读挂载、首帧后 2s 宽限期延迟后台服务（SSH/ADB/Wi-Fi）及关机前安全卸载分区，并完整保留 **Mesa PanVK Vulkan** 驱动支持。

![BaseOS startup time across releases](docs/assets/boot-times.svg)

## 近期更新 / Recent Changes（v1.6.0.5）

- **跨前端共享内置存档与金手指（`v1.6.0.5`）**：对前端自带的 `Saves/`、`Cheats/` 与嵌套 `System/Cheats/` 执行一次非破坏性种子合并（`seed_once`）后再绑定挂载到数据卡共享目录，并修复 POSIX `sh` 下 `copy_tree_missing` 递归目录变量覆盖问题。
- **旧时间戳前端文件夹自动识别（`v1.6.0.5`）**：`.baseos/compat.scan-state` 升级至 `frontend-compat-api=6` 并记录 `Frontends/*` 排序目录名签名，解决 Windows/FAT32 拷贝旧修改时间文件夹漏扫的问题，同时保持平时开机零重扫。
- **H700 摇杆与 L3/R3 诊断测试修复（`v1.6.0.5`）**：自动探测 H700 偏移轴布局（`ABS_Z`/`ABS_RX` 左摇杆、`ABS_RY`/`ABS_RZ` 右摇杆，兼容标准手柄），加入 35%/21% 滞回死区，并将 `BTN_TR2`/`BTN_MODE` 正确映射为 L3/R3。
- **自定义启动快捷键、自动建目录与 USB 存储自动退出（`v1.6.0.4`）**：新增 `selector_key` 启动快捷键录制与预设切换；首次刷卡及空白 TF2 挂载自动创建 `Frontends/` 与全部共享目录；USB 存储模式支持拔线或长按 **START** 自动安全退出并重启。
- 完整更新记录见 [更新日志（Changelog）](docs/BASEOS-MULTIFRONTEND-GUIDE.md#10-更新日志changelog)。

## 快速开始 / Quick Start

1. **下载并刷写镜像**
   前往 [Releases 页面](https://github.com/dengzhan007/BaseOS-MultiFrontend/releases/latest) 下载对应机型的 `BaseOS-MultiFrontend-<机型>-<版本>.img.zip`，解压后刷入 **TF1**（已有 BaseOS A/B 卡可直接将 `.bosupd` 放到活动数据卡根目录重启无损升级）。首次开机将自动扩容可见分区并建好 `Frontends/` 与全部共享目录，**刷写后请勿重新格式化 TF1**。
2. **放入一个或多个前端**
   在数据卡（插了 TF2 则优先用 TF2，否则为 TF1 的可见 `BASEOS` 分区）根目录的 `Frontends/` 下，把每个完整解压后的前端放入独立子目录（保留隐藏目录与原入口）：
   - `Frontends/linkSlot/`（或 `Frontends/Slot/`）：包含完整的 `System/` 目录
   - `Frontends/NextUI/`：包含完整的 `.system/` 等目录（推荐官方 v6.15.0+）
   - `Frontends/spruceOS/`：包含完整的 `*/scripts/runtime.sh` 与隐藏目录
3. **放置游戏与存档**
   游戏 ROM 统一放根目录 `Games/`，电池存档放 `Saves/`，BIOS 放 `Bios/`（或 `BIOS/`），金手指放 `Cheats/`，BaseOS 会按需映射各前端的原有目录名，并将前端自带的存档与金手指安全合并共享。
4. **开机快捷键**
   - **不按组合键**：直接启动已设定的默认前端
   - **按住 L1 或 R1（默认，可在控制中心自定义 `selector_key`）**：进入 **前端选择器 / 控制中心**
   - **按住 MENU**：进入 **USB 大容量存储模式**（传完文件拔线或长按 **START** 约 1.5 秒自动安全重启）

### 前端选择器按键

| 按键 | 功能 |
|---|---|
| 方向键 上 / 下 | 切换前端 / 配置 Profile / 设置项 |
| **A** | 临时启动所选前端（不改默认项），或在“启动快捷键”行进入录制 |
| **START** | 设为默认前端并立即启动（在“启动快捷键”行恢复默认 `L1,R1`） |
| **SELECT** | 启用 / 停用当前条目 |
| **Y** / **R1** | 重命名当前 Profile / 重命名前端程序包 |
| **L1** / **X** | 删除当前 Profile / 删除整个前端程序包（均保留 `Games/` 与 `Saves/`） |

> 完整目录结构、多 Profile 规则、自定义启动快捷键、开机动画 `boot_intro.conf` 配置、`baseos-led` 接口文档与故障排查，请参阅 **[BaseOS-MultiFrontend 使用与特性文档](docs/BASEOS-MULTIFRONTEND-GUIDE.md)**。

## 系统配置（`baseos.conf`）

在 TF1 可见分区根目录编辑 `baseos.conf` 后重启生效（即使前端在 TF2 上，该文件仍保存在 TF1 且跨升级保留）：

```ini
hostname=my-handheld
mdns=true
ssh_password=root
headphone_pop_fix=false
selector_key=L1,R1
```

- **`hostname`**：局域网主机名，默认为机型标识（如 `rg34xxsp`）。
- **`mdns`**：是否开启 `<hostname>.local` 访问，默认 `true`。
- **`ssh_password`**：SSH/SFTP 密码，留空默认 `root`（明文存储，请勿使用重要密码）。
- **`headphone_pop_fix`**：设为 `true` 尝试启用耳机退出爆音修复（默认 `false`；扬声器爆音修复始终开启）。
- **`selector_key`**：开机进入前端选择器的物理 GPIO 快捷键，默认 `L1,R1`（支持 1–4 个逗号分隔按键，如 `L1,R1`、`START`、`Y`；自动拒绝保留给 USB 存储模式的 `MENU` 键与非 GPIO 摇杆输入；亦可直接在控制中心录制保存）。

## 支持机型 / Supported Devices

| 机型标识 | 掌机型号 | Wi-Fi / 蓝牙 |
|---|---|---|
| `rg28xx` | Anbernic RG28XX | 无 |
| `rg34xx` | Anbernic RG34XX | 支持 |
| `rg34xxsp` | Anbernic RG34XX SP | 支持 |
| `rg35xxplus` | Anbernic RG35XX Plus / 2024 | 支持 |
| `rg35xxh` | Anbernic RG35XX H | 支持 |
| `rg35xxpro` | Anbernic RG35XX Pro | 支持 |
| `rg35xxsp` | Anbernic RG35XX SP | 支持 |
| `rg40xxh` | Anbernic RG40XX H | 支持 |
| `rg40xxv` | Anbernic RG40XX V | 支持 |
| `rgcubexx` | Anbernic RG CubeXX | 支持 |
| `rgsp` | Anbernic RG SP | 支持 |

## 文档索引 / Documentation

- [BaseOS-MultiFrontend 使用与特性文档（推荐阅读）](docs/BASEOS-MULTIFRONTEND-GUIDE.md)
- [多前端详细路径映射与配置说明](docs/RG34XX-MULTI-FRONTEND-USER-GUIDE.md)
- [多前端兼容性与测试说明](docs/RG34XX-MULTI-FRONTEND-TEST.md)
- [启动链与分区说明](docs/00-boot-chain-and-partitions.md)
- [根文件系统与初始化](docs/01-rootfs-and-init.md)
- [镜像构建与刷写](docs/02-image-build-and-flash.md)
- [电源、音频与网络](docs/05-runtime-power-network.md)
- [分区布局与 A/B 升级机制](docs/07-partition-layout-and-updates.md)
- [USB ADB 与 OTG](docs/08-usb-adb-and-otg.md)
- [Mesa PanVK Vulkan 支持](docs/13-vulkan.md)
- [贡献与本地构建指南（CONTRIBUTING）](CONTRIBUTING.md)

## 致谢 / Credits

本项目基于 [pvaibhav/BaseOS](https://github.com/pvaibhav/BaseOS) 构建，保留并适配了原厂 H700 启动链、内核、硬件驱动与社区前端生态（[NextUI](https://nextui.loveretro.games)、[Slot](https://slot-cfw.fyi)、[LUCKLUCK-SLOT](https://github.com/RetroGame66/LUCKLUCK-SLOT)、[spruceOS](https://spruceui.github.io)）。

## License

BaseOS 本体基于 MIT 协议发布，详见 [LICENSE](LICENSE)。系统镜像中打包的第三方组件沿用其各自原始协议，详见 [THIRD-PARTY-LICENSES.md](THIRD-PARTY-LICENSES.md)。
