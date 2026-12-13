# BaseOS-MultiFrontend

**BaseOS-MultiFrontend** 是面向 **Anbernic H700 全系列 11 款掌机** 的轻量、极速多前端系统底座，基于上游 [pvaibhav/BaseOS](https://github.com/pvaibhav/BaseOS)（`v1.6.0-pre`）增强而来。它在保留原生极速启动与最小化 BusyBox 架构的同时，提供零修改多前端管理、多 Profile 隔离、60fps GBA BIOS 开机动画与全机型统一发布。

> BaseOS-MultiFrontend is a fast, minimal BusyBox-based OS for all **11 Anbernic H700 handhelds**, built on top of [pvaibhav/BaseOS](https://github.com/pvaibhav/BaseOS) with a multi-frontend control center, zero-patch path mapping, a 60fps GBA BIOS boot animation player, and boot/shutdown reliability improvements.

- **[完整使用与特性文档（中文）](docs/BASEOS-MULTIFRONTEND-GUIDE.md)** — 安装、多前端管理、开机动画配置、控制中心与排障
- **[下载最新全机型发行版（Releases）](https://github.com/dengzhan007/BaseOS-MultiFrontend/releases/latest)** — 完整刷写镜像 `.img.zip` 与无损 A/B 升级包 `.bosupd`
- **[构建与技术文档](CONTRIBUTING.md)** — 本地构建、测试与内核/启动链技术细节

## 核心特性 / Highlights

- **全 11 款 H700 机型统一支持**：`rg28xx`、`rg34xx`、`rg34xxsp`、`rg35xxplus`、`rg35xxh`、`rg35xxpro`、`rg35xxsp`、`rg40xxh`、`rg40xxv`、`rgcubexx`、`rgsp`。
- **零修改多前端管理**：在 `Frontends/<id>/` 下直接放入完整解压的 **linkSlot / Slot**、**NextUI**、**spruceOS** 或自定义前端，无需修改前端源码即可共存与切换；同一前端支持创建多个独立 Profile。
- **共享与隔离自动映射**：`Games/`（ROMs）、`Saves/`（电池存档）、`Bios/`、`Cheats/`、`Overlays/`、`Shaders/` 跨前端自动共享；收藏、最近游玩、前端设置、即时存档按 Profile 独立隔离，退出时按 LIFO 顺序安全卸载。
- **图形控制中心与诊断**：开机按住 **L1 或 R1** 进入多前端选择器，支持一键切换默认前端、重命名/删除 Profile 与程序包、中/英文切换、全按键与摇杆测试及 USB 存储入口。
- **60fps GBA BIOS 开机动画（`baseos-boot-anim`）**：支持双缓冲 VSync 60fps 渲染、ALSA 音频同步、SBMK 原生遮罩、`lcd3x` / `grid` / `scanlines` 着色器及 `fast_resume_only` 模式。
- **极速启动与安全关机**：融合上游 v1.6.0-pre 原生快启，新增首帧前 `/data` 只读挂载、首帧后 2s 宽限期延迟后台服务（SSH/ADB/Wi-Fi）及关机前安全卸载分区，并完整保留 **Mesa PanVK Vulkan** 驱动支持。

![BaseOS startup time across releases](assets/boot-times.svg)

## 快速开始 / Quick Start

1. **下载并刷写镜像**
   前往 [Releases 页面](https://github.com/dengzhan007/BaseOS-MultiFrontend/releases/latest) 下载对应机型的 `BaseOS-MultiFrontend-<机型>-<版本>.img.zip`，解压后刷入 **TF1**（已有 BaseOS A/B 卡可直接将 `.bosupd` 放到活动数据卡根目录重启无损升级）。首次开机将自动扩容可见分区，**刷写后请勿重新格式化 TF1**。
2. **放入一个或多个前端**
   在数据卡（插了 TF2 则优先用 TF2，否则为 TF1 的可见 `BASEOS` 分区）根目录新建 `Frontends/`，把每个完整解压后的前端放入独立子目录（保留隐藏目录与原入口）：
   - `Frontends/linkSlot/`（或 `Frontends/Slot/`）：包含完整的 `System/` 目录
   - `Frontends/NextUI/`：包含完整的 `.system/` 等目录（推荐官方 v6.15.0+）
   - `Frontends/spruceOS/`：包含完整的 `*/scripts/runtime.sh` 与隐藏目录
3. **放置游戏与存档**
   游戏 ROM 统一放根目录 `Games/`，电池存档放 `Saves/`，BIOS 放 `Bios/`（或 `BIOS/`），BaseOS 会按需映射各前端的原有目录名。
4. **开机快捷键**
   - **不按组合键**：直接启动已设定的默认前端
   - **按住 L1 或 R1（任选其一）**：进入 **前端选择器 / 控制中心**
   - **按住 MENU**：进入 **USB 大容量存储模式**（插线直连电脑传文件）

### 前端选择器按键

| 按键 | 功能 |
|---|---|
| 方向键 上 / 下 | 切换前端 / 配置 Profile |
| **A** | 临时启动所选前端（不改默认项） |
| **START** | 设为默认前端并立即启动 |
| **SELECT** | 启用 / 停用当前条目 |
| **Y** / **R1** | 重命名当前 Profile / 重命名前端程序包 |
| **L1** / **X** | 删除当前 Profile / 删除整个前端程序包（均保留 `Games/` 与 `Saves/`） |

> 完整目录结构、多 Profile 规则、开机动画 `boot_intro.conf` 配置与故障排查，请参阅 **[BaseOS-MultiFrontend 使用与特性文档](docs/BASEOS-MULTIFRONTEND-GUIDE.md)**。

## 系统配置（`baseos.conf`）

在 TF1 可见分区根目录编辑 `baseos.conf` 后重启生效（即使前端在 TF2 上，该文件仍保存在 TF1 且跨升级保留）：

```ini
hostname=my-handheld
mdns=true
ssh_password=root
headphone_pop_fix=false
```

- **`hostname`**：局域网主机名，默认为机型标识（如 `rg34xxsp`）。
- **`mdns`**：是否开启 `<hostname>.local` 访问，默认 `true`。
- **`ssh_password`**：SSH/SFTP 密码，留空默认 `root`（明文存储，请勿使用重要密码）。
- **`headphone_pop_fix`**：设为 `true` 尝试启用耳机退出爆音修复（默认 `false`；扬声器爆音修复始终开启）。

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
