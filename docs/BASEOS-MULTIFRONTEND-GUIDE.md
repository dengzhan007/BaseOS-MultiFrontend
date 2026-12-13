# BaseOS-MultiFrontend 使用与特性文档

> **当前版本：** `v1.6.0.1`（基于上游 [BaseOS](https://github.com/pvaibhav/BaseOS) v1.6.0-pre 增强）
> **支持机型：** 全 11 款 Anbernic H700 掌机（`rg28xx`、`rg34xx`、`rg34xxsp`、`rg35xxplus`、`rg35xxh`、`rg35xxpro`、`rg35xxsp`、`rg40xxh`、`rg40xxv`、`rgcubexx`、`rgsp`）
> **发行版下载：** [BaseOS-MultiFrontend Releases](https://github.com/dengzhan007/BaseOS-MultiFrontend/releases/latest)

## 1. 版本定位与核心增强

BaseOS-MultiFrontend 保留了上游 BaseOS 轻量、极速、基于 BusyBox 的系统底座设计，并在不修改第三方前端源码的前提下，面向全 11 款 H700 掌机补充了多前端管理、60fps 开机动画、启动与关机可靠性优化等特性：

| 维度 | 上游 BaseOS | BaseOS-MultiFrontend |
|---|---|---|
| 前端管理 | 默认单前端启动 | 支持 `Frontends/<id>/` 多前端共存、热切与开机选择器 |
| 多配置 Profile | 由前端自行处理 | 同一前端可建立多个独立 Profile，隔离收藏/设置/即时存档 |
| 目录兼容与共享 | 依赖前端自带目录结构 | 自动结构发现 + 零修改路径映射，统一共享 `Games/`、`Saves/`、`Bios/` 等 |
| 控制中心与诊断 | 基础诊断页 | 全 11 款机型适配的图形控制中心（中/英文切换、按键/摇杆测试、USB 存储入口） |
| 开机动画 | 仅支持静态启动图与 WAV 音效 | 内置 `baseos-boot-anim` 60fps GBA BIOS 开机动画与 ALSA 音频播放器，支持着色器与 SBMK 遮罩 |
| 启动与关机优化 | v1.6.0-pre 原生快启 | 首帧前 `/data` 只读挂载规避 TF 卡写停顿、首帧后 2s 宽限期延迟后台服务、关机前安全卸载分区 |
| Vulkan 图形支持 | v1.6.0-pre Mesa PanVK | 完整保留 Mesa PanVK（基于原厂 Mali kbase 驱动输出到 fbdev） |
| 发布构建 | 单机或上游流程 | 统一的全 11 机型 `.img.zip` 刷机镜像与 `.bosupd` A/B 升级包工作流 |

## 2. 安装与 A/B 升级

### 2.1 下载对应机型产物

前往 [Releases 页面](https://github.com/dengzhan007/BaseOS-MultiFrontend/releases/latest) 下载与你掌机型号完全一致的文件（切勿跨机型刷写或升级）：

- `BaseOS-MultiFrontend-<机型>-<版本>.img.zip`：首次安装使用的完整刷写镜像。
- `BaseOS-MultiFrontend-<机型>-<版本>.bosupd`：已有 BaseOS A/B 系统卡使用的无损升级包。

支持机型标识对照：

- `rg28xx`（Anbernic RG28XX，无 Wi-Fi/蓝牙）
- `rg34xx`（Anbernic RG34XX）
- `rg34xxsp`（Anbernic RG34XX SP）
- `rg35xxplus`（Anbernic RG35XX Plus / RG35XX 2024）
- `rg35xxh`（Anbernic RG35XX H）
- `rg35xxpro`（Anbernic RG35XX Pro）
- `rg35xxsp`（Anbernic RG35XX SP）
- `rg40xxh`（Anbernic RG40XX H）
- `rg40xxv`（Anbernic RG40XX V）
- `rgcubexx`（Anbernic RG CubeXX）
- `rgsp`（Anbernic RG SP）

### 2.2 首次安装（刷写完整镜像）

1. 解压 `.img.zip` 得到 `.img` 文件。
2. 使用 balenaEtcher、Rufus 或 `dd` 将 `.img` 写入 **TF1**（刷写会清空整张 TF1 卡，请提前备份）。
3. 将 TF1 插回掌机开机。首次启动会自动扩容可见的 `BASEOS` 数据分区，等待完成后再关机。
4. **刷写后不要重新格式化 TF1**。之后即可将前端和 ROM 放入 TF1 的可见分区，或插入一张格式化为 FAT32（NextUI 亦支持 exFAT）的 TF2 数据卡（检测到可用 TF2 时优先使用 TF2）。

### 2.3 无损 A/B 升级（`.bosupd`）

适用于已刷入 BaseOS 七分区 A/B 镜像的设备（不能用于从原厂系统直接升级）：

1. 将对应机型的 `.bosupd` 复制到当前活动数据卡根目录（插了 TF2 放 TF2 根目录，否则放 TF1 可见分区根目录）。
2. 安全弹出 TF 卡后插回掌机开机。
3. BaseOS 会在启动阶段自动校验并刷入备用槽位，完成后自动重启并删除 `.bosupd`。升级期间请勿断电或拔卡；如果升级失败，根目录会保留 `.bosupd.failed` 及日志。

## 3. 多前端安装与目录规则

### 3.1 推荐目录结构

在数据卡根目录新建 `Frontends/`，每个前端独立放在 `Frontends/<自定义名称>/` 下，**保留完整解压目录及隐藏文件夹**（例如 `.system/`）：

```text
<数据卡根目录>/
├── Frontends/
│   ├── linkSlot/          # 包含完整的 System/ 等目录
│   ├── NextUI/            # 包含完整的 .system/ 等目录
│   └── spruceOS/          # 包含完整的 */scripts/runtime.sh 及隐藏目录
├── Games/                 # 跨前端共享游戏 ROM
├── Saves/                 # 跨前端共享电池存档
├── Bios/                  # 跨前端共享 BIOS（或 BIOS/）
├── Cheats/                # 跨前端共享金手指
├── Overlays/              # 跨前端共享遮罩
├── Shaders/               # 跨前端共享着色器
└── .baseos/               # BaseOS 自动维护的兼容与 Profile 元数据（勿手动误删）
```

> 仍完全兼容传统的“单前端直接放卡根目录”布局，BaseOS 会通过同一套结构识别器自动发现并启动。

### 3.2 常见前端放置说明

- **linkSlot / Slot / LUCKLUCK-SLOT**：完整解压到 `Frontends/linkSlot/`（保留 `System/`）。兼容层按 AArch64 ELF 特征自动识别入口，不依赖固定文件名。游戏放在 `Games/GB/`、`Games/GBC/`、`Games/GBA/`，BIOS 放在 `BIOS/` 或 `Bios/`。
- **NextUI（v6.15.0+）**：先在电脑解压 `-base.zip` 或 `-all.zip`，将完整目录（含隐藏 `.system/`）放入 `Frontends/NextUI/`。
- **spruceOS**：完整解压（含隐藏目录）放入 `Frontends/spruceOS/`，兼容层自动识别 `*/scripts/runtime.sh` 并建立卡根路径别名。
- **自定义前端**：支持包根目录 `launch.sh`、`.system/h700/paks/<pkg>.pak/launch.sh`、`*/scripts/runtime.sh` 以及 `System/` 下的 AArch64 ELF。

### 3.3 共享与按 Profile 隔离总表

同一套前端程序可以创建多个独立 Profile，启动时由 BaseOS 按需挂载路径别名，退出前端后按 LIFO（后进先出）顺序安全卸载清理，不会搬动或覆盖你的原始文件：

| 目录类别 | 是否跨前端/Profile 共享 | 说明 |
|---|---|---|
| `Games/`（ROMs） | 共享 | 自动映射不同前端的 `Roms/`、`ROMs/`、`roms/` 等目录名 |
| `Saves/`（电池存档） | 共享 | 跨前端延续游戏存档 |
| `Bios/`、`Cheats/`、`Overlays/`、`Shaders/` | 默认共享 | 可通过 Profile 映射配置设为私有 |
| 收藏、最近游玩、前端设置、即时存档 | 按 Profile 隔离 | 互不覆盖，删除单个 Profile 不影响程序和 `Games/`、`Saves/` |

更细粒度的 `*_target`、`share_*`、`shared_map` 高级路径映射规则，参见 [多前端详细路径映射与技术说明](RG34XX-MULTI-FRONTEND-USER-GUIDE.md#5-路径映射规则)。

## 4. 开机快捷键与控制中心

### 4.1 开机组合键

| 开机操作 | 效果 |
|---|---|
| 不按任何组合键 | 直接启动已设定的默认前端 |
| 按住 **L1 或 R1**（任选其一，不要同时按） | 进入 **前端选择器 / 控制中心** |
| 按住 **MENU**（优先级最高） | 进入 **USB 大容量存储模式**，连接电脑读写 TF 卡 |

### 4.2 前端选择器按键

| 按键 | 功能 |
|---|---|
| 方向键 上 / 下 | 选择前端或 Profile |
| **A** | 临时启动所选前端（不修改默认启动项） |
| **START** | 将所选条目设为默认前端并立即启动 |
| **SELECT** | 启用 / 停用当前条目 |
| **Y** | 重命名当前配置 Profile |
| **R1** | 重命名当前前端程序包 |
| **L1** | 删除当前配置 Profile（保留程序包与 `Games/`、`Saves/`） |
| **X** | 删除整个前端程序包（保留 `Games/`、`Saves/`） |

控制中心同时内置**诊断与维护页面**：可在页面内按 **L1** 切换中/英文，支持全按键与摇杆实时测试、系统信息查看以及一键重启进入 USB 存储模式。

## 5. 开机动画（`baseos-boot-anim`）

BaseOS-MultiFrontend 内置轻量级 C 实现的 60fps 开机动画与 ALSA 音频播放器 `baseos-boot-anim`，在系统初始化与前端拉起期间并行播放，大幅平滑冷启动与 Fast-Resume 视觉体验。

- **自动发现位置**：开机阶段自动扫描前端目录中的 `Config/boot_intro.conf`（支持卡根或 `Frontends/*/linkSlot/Config/boot_intro.conf`）。
- **核心能力**：
  - 60fps 双缓冲 VSync 渲染（经 L1 行缓冲与去重、遮罩快路径及调度优先级优化，在 H700 4 核上稳定满帧）；
  - 支持 **SBMK** 屏幕原生分辨率实时遮罩；
  - 支持内置着色器：`none`、`lcd3x`、`grid`、`scanlines`；
  - 支持仅在 Fast-Resume 恢复游戏时播放（`fast_resume_only=1`）；
  - 支持音量跟随系统或固定音量（`volume_mode=fixed`、`volume=0..100`）；
  - 动画画面结束后立即发出 `/run/boot-anim.video-done` 信号，允许前端尽早接管显示，同时不截断音频尾音；超时保护 7 秒。

示例 `Config/boot_intro.conf`：

```ini
mode=gba_bios
fast_resume_only=0
shader=lcd3x
volume_mode=fixed
volume=60
```

如未使用 `baseos-boot-anim`，仍可在 TF1 的 `BASEOS` 分区根目录放置短 WAV 文件 `startup_sound.wav` 播放传统开机音效。

## 6. 系统配置（`baseos.conf`）

在 TF1 可见分区根目录编辑 `baseos.conf` 后重启生效（即使前端在 TF2 上，该文件仍保存在 TF1 且跨系统升级保留）：

```ini
hostname=my-handheld
mdns=true
ssh_password=root
headphone_pop_fix=false
```

- **`hostname`**：局域网主机名，默认为机型标识（如 `rg34xx`）。
- **`mdns`**：是否启用 `<hostname>.local` 局域网解析，默认 `true`。
- **`ssh_password`**：SSH/SFTP 登录密码，留空默认 `root`（明文存储，请勿使用重要密码）。
- **`headphone_pop_fix`**：设为 `true` 尝试启用耳机退出爆音修复（默认 `false`，开启可能略微增加亮屏功耗；扬声器爆音修复始终开启）。

## 7. 启动优化、USB 访问与排障

### 7.1 启动与关机机制

- **首帧前 `/data` 只读挂载**：避免 TF 卡在开机关键路径上触发首次写盘造成的 FTL 停顿；首帧点亮后经过 2 秒宽限期，再在后台无感 `remount,rw` 并延迟启动 SSH、ADB 与 Wi-Fi。
- **关机安全卸载**：`rcK` 与关机流程在 `axp-off` 断电前按顺序同步并干净卸载 `/data` 与 `/mnt/sdcard`，降低 FAT32/ext4 脏标记与存档损坏风险。

### 7.2 USB 访问

- **ADB 调试**：开机前插好支持数据传输的 USB-C 线，系统启动完成后即可通过 `adb shell` 连接。
- **USB 大容量存储**：按住 **MENU** 并插线开机（或从控制中心诊断页进入），直到屏幕显示 `USB STORAGE: EJECT BEFORE RESTART`。传完文件后先在电脑安全弹出再重启掌机。

### 7.3 常见日志位置

- `<数据卡根目录>/baseos-boot.log`：启动链、前端发现、路径映射与升级过程主日志。
- `/run/boot-anim.log`：开机动画播放器帧率、遮罩、着色器与音频诊断日志（可通过 SSH/ADB 查看）。
- `<数据卡根目录>/.bosupd.failed`：A/B 升级失败时的残留包与回滚线索。

## 8. 更多技术文档

- [多前端详细路径映射说明](RG34XX-MULTI-FRONTEND-USER-GUIDE.md)
- [启动链与分区说明](00-boot-chain-and-partitions.md)
- [根文件系统与初始化流程](01-rootfs-and-init.md)
- [镜像构建与刷写说明](02-image-build-and-flash.md)
- [运行时电源、音频与网络](05-runtime-power-network.md)
- [分区布局与 A/B 更新机制](07-partition-layout-and-updates.md)
- [USB ADB 与 OTG 说明](08-usb-adb-and-otg.md)
- [Mesa PanVK Vulkan 支持说明](13-vulkan.md)
