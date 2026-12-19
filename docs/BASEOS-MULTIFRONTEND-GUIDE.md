# BaseOS-MultiFrontend 使用与特性文档

> **当前版本：** `v1.6.0.5`（基于上游 [BaseOS](https://github.com/pvaibhav/BaseOS) v1.6.0 增强）
> **支持机型：** 全 11 款 Anbernic H700 掌机（`rg28xx`、`rg34xx`、`rg34xxsp`、`rg35xxplus`、`rg35xxh`、`rg35xxpro`、`rg35xxsp`、`rg40xxh`、`rg40xxv`、`rgcubexx`、`rgsp`）
> **发行版下载：** [BaseOS-MultiFrontend Releases](https://github.com/dengzhan007/BaseOS-MultiFrontend/releases/latest)

## 1. 版本定位与核心增强

BaseOS-MultiFrontend 保留了上游 BaseOS 轻量、极速、基于 BusyBox 的系统底座设计，并在不修改第三方前端源码的前提下，面向全 11 款 H700 掌机补充了多前端管理、跨前端存档与金手指共享、自定义启动快捷键、60fps 开机动画、三路独立 LED 控制接口、启动与关机可靠性优化等特性：

| 维度 | 上游 BaseOS | BaseOS-MultiFrontend |
|---|---|---|
| 前端管理 | 默认单前端启动 | 支持 `Frontends/<id>/` 多前端共存、热切、自定义开机选择器快捷键与目录名签名缓存 |
| 多配置 Profile | 由前端自行处理 | 同一前端可建立多个独立 Profile，隔离收藏/设置/即时存档 |
| 目录兼容与共享 | 依赖前端自带目录结构 | 自动创建标准目录 + 零修改路径映射，统一共享 `Games/`、`Saves/`、`Bios/`、`Cheats/` 等（含前端内置存档/金手指非破坏性合并共享） |
| 控制中心与诊断 | 基础诊断页 | 全 11 款机型适配的图形控制中心（中/英文切换、启动快捷键录制、H700 摇杆与 L3/R3 按键测试、USB 存储自动退出重启） |
| 开机动画与背光同步 | 仅支持静态启动图与 WAV 音效 | 内置 `baseos-boot-anim` 60fps 开机动画与 ALSA 音频播放器，配合 loader 压黑与统一亮屏 |
| 指示灯控制接口 | 仅内核固定策略 | 新增 `/usr/sbin/baseos-led`，三路独立控制电源绿灯、低电量红灯与橙色充电灯（均支持常亮/熄灭/闪烁/呼吸/自动） |
| 启动与关机优化 | v1.6.0 原生快启与无黑屏重启/关机 | 首帧前 `/data` 只读挂载、首帧后 2s 延迟后台服务、512ms 充电模式长按开机与关机安全卸载 |
| Vulkan 图形支持 | v1.6.0 Mesa PanVK | 完整保留 Mesa PanVK（基于原厂 Mali kbase 驱动输出到 fbdev） |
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
3. 将 TF1 插回掌机开机。首次启动会自动扩容可见的 `BASEOS` 数据分区并创建 `Frontends/` 与全部共享目录，等待完成后再关机。
4. **刷写后不要重新格式化 TF1**。之后即可将前端和 ROM 放入 TF1 的可见分区，或插入一张格式化为 FAT32（NextUI 亦支持 exFAT）的 TF2 数据卡（检测到可用 TF2 时优先使用 TF2，空白 TF2 挂载后也会自动创建标准目录）。

### 2.3 无损 A/B 升级（`.bosupd`）

适用于已刷入 BaseOS 七分区 A/B 镜像的设备（不能用于从原厂系统直接升级）：

1. 将对应机型的 `.bosupd` 复制到当前活动数据卡根目录（插了 TF2 放 TF2 根目录，否则放 TF1 可见分区根目录）。
2. 安全弹出 TF 卡后插回掌机开机。
3. BaseOS 会在启动阶段自动唤醒背光并校验、刷入备用槽位，完成后自动重启并删除 `.bosupd`。升级期间请勿断电或拔卡；如果升级失败，根目录会保留 `.bosupd.failed` 及日志。

## 3. 多前端安装与目录规则

### 3.1 推荐目录结构

首次刷卡扩容或挂载空白 TF2 时，BaseOS 会自动在数据卡根目录建好 `Frontends/` 与全部共享目录。每个前端独立放在 `Frontends/<自定义名称>/` 下，**保留完整解压目录及隐藏文件夹**（例如 `.system/`）：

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
> `.baseos/compat.scan-state`（`frontend-compat-api=6`）会同步记录 `Frontends/*` 目录名签名，因此在 Windows/FAT32 下拷入保留旧修改时间的前端目录也能在下次开机自动识别；平时目录未变化时直接跳过扫描，不影响启动速度。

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
| `Saves/`（电池存档） | 共享 | 跨前端延续游戏存档；前端程序目录内自带的 `Saves/` 会先做一次非破坏性种子合并（`seed_once`，不覆盖已有文件）再嵌套挂载到共享目录 |
| `Bios/`、`Cheats/`、`Overlays/`、`Shaders/` | 默认共享 | 前端自带的 `Cheats/` 与 `System/Cheats/` 同样会自动 `seed_once` 合并后共享；可通过 Profile 映射配置设为私有 |
| 收藏、最近游玩、前端设置、即时存档 | 按 Profile 隔离 | 互不覆盖，删除单个 Profile 不影响程序和 `Games/`、`Saves/` |

更细粒度的 `*_target`、`share_*`、`shared_map` 高级路径映射规则，参见 [多前端详细路径映射与技术说明](RG34XX-MULTI-FRONTEND-USER-GUIDE.md#5-路径映射规则)。

## 4. 开机快捷键与控制中心

### 4.1 开机组合键

| 开机操作 | 效果 |
|---|---|
| 不按任何组合键 | 直接启动已设定的默认前端 |
| 按住 **L1 或 R1**（默认，可通过 `selector_key` 自定义） | 进入 **前端选择器 / 控制中心** |
| 按住 **MENU**（优先级最高，不可被 `selector_key` 占用） | 进入 **USB 大容量存储模式**，连接电脑读写 TF 卡 |

### 4.2 前端选择器按键

| 按键 | 功能 |
|---|---|
| 方向键 上 / 下 | 选择前端、Profile 或设置项 |
| **A** | 临时启动所选前端（不修改默认启动项）；在 **启动快捷键 / Boot hotkey** 行按 **A** 进入按键录制 |
| 方向键 左 / 右 | 在 **启动快捷键 / Boot hotkey** 行快速切换常用预设 |
| **START** | 将所选条目设为默认前端并立即启动；在 **启动快捷键 / Boot hotkey** 行一键恢复默认 `L1,R1` |
| **SELECT** | 启用 / 停用当前条目 |
| **Y** | 重命名当前配置 Profile |
| **R1** | 重命名当前前端程序包 |
| **L1** | 删除当前配置 Profile（保留程序包与 `Games/`、`Saves/`） |
| **X** | 删除整个前端程序包（保留 `Games/`、`Saves/`） |

控制中心同时内置**诊断与维护页面**：可在页面内按 **L1** 切换中/英文，支持全按键、H700 左右摇杆（含 35%/21% 滞回死区与 L3/R3 实机键码适配）实时测试、系统信息查看以及一键重启进入 USB 存储模式。

## 5. 开机动画（`baseos-boot-anim`）

BaseOS-MultiFrontend 内置轻量级 C 实现的 60fps 开机动画与 ALSA 音频播放器 `baseos-boot-anim`，在系统初始化与前端拉起期间并行播放，并与早期背光控制联动，消除开机阶段无画面的背光漏光与闪烁。

- **自动发现位置**：开机阶段自动扫描前端目录中的 `Config/boot_intro.conf`（支持卡根或 `Frontends/*/linkSlot/Config/boot_intro.conf`）。
- **核心能力**：
  - 早期 loader 保持 PWM0 初始化同时压黑背光，并在内核启动前原地归零 `lcd_backlight`，由 `baseos-boot-anim` 在第 0 帧渲染前 50 ms 以默认亮度（`50`）统一唤醒背光；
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

如未使用 `baseos-boot-anim`，仍可在 TF1 的 `BASEOS` 分区根目录放置短 WAV 文件 `startup_sound.wav` 播放传统开机音效（系统会在跳过动画时自动调用 `baseos-boot-anim --wake-only` 亮屏）。

## 6. LED 指示灯控制接口（`baseos-led`）

从 `v1.6.0.2` 起，BaseOS-MultiFrontend 内置命令行工具 `/usr/sbin/baseos-led`，向前端作者与系统脚本开放**电源绿灯、低电量红灯与橙色充电灯**三路独立控制接口，无需内核改动或 `/sys/class/gpio`，三颗灯可各自独立或同时驱动。

### 6.1 命令语法与支持动作

```sh
baseos-led work   <on|off|blink-slow|blink-fast|breathe|auto|status> [period_ms]
baseos-led lowpwr <on|off|blink-slow|blink-fast|breathe|auto|status> [period_ms]
baseos-led chg    <on|off|blink-slow|blink-fast|breathe|auto|status>
```

| 目标参数 | 对应指示灯 | 支持动作 | 可选周期 `[period_ms]` | 说明 |
|---|---|---|---|---|
| `work` | 电源指示灯（绿灯） | `on` / `off` / `blink-slow` / `blink-fast` / `breathe` / `auto` / `status` | `breathe`: `300–20000`（默认 `2400`）<br>`blink-*`: `100–20000`（默认 `1000`/`250`） | 动态解析设备树 `work_led` 引脚；`off` 切高阻熄灭，`on` 常亮，`blink-*`/`breathe` 启动轻量后台软件 PWM，`auto` 恢复输出交回内核管理 |
| `lowpwr` | 低电量指示灯（红灯） | `on` / `off` / `blink-slow` / `blink-fast` / `breathe` / `auto` / `status` | `breathe`: `300–20000`（默认 `2400`）<br>`blink-*`: `100–20000`（默认 `1000`/`250`） | 动态解析设备树 `low_pwr_led` 引脚，动作与 `work` 一致，可与 `work` 并发控制互不干扰 |
| `chg` | 充电指示灯（橙灯） | `on` / `off` / `blink-slow` / `blink-fast` / `breathe` / `auto` / `status` | 不支持（芯片固定频率） | 直接控制 AXP2202（I2C `0x34`）`REG 0x70`；硬件支持常亮、熄灭、1 Hz 慢闪、4 Hz 快闪、硬件呼吸灯，以及 `auto` 交回芯片自动充放电指示 |

> **兼容与实现说明：**
> - `work` 与 `lowpwr` 通过切换 Allwinner PIO `CFG`（`0x1` 输出 / `0x7` IO Disable）实现控制，不抢占内核 `axp2202_battery` 驱动所有权；设置 `off` 后不会被内核 10 秒电量轮询覆盖反弹。
> - `work` 与 `lowpwr` 的 `breathe`（125 Hz 余弦 Gamma 2.2 软件 PWM）和 `blink-*` 会在后台运行独立守护进程（PID 记录在 `/run/baseos-led-work.pid`、`/run/baseos-led-lowpwr.pid`，共享 `/run/baseos-led.lock` 防止同组 PIO 寄存器竞争），命令本身立即返回 `0`；再次对该灯执行任意控制命令时会自动停止旧进程。深度休眠（Suspend to RAM）期间 CPU 挂起，软件呼吸会随之暂停，唤醒后继续。
> - `work` 与 `lowpwr` 的引脚号在运行时直接从 `/proc/device-tree/soc@03000000/twi@0x07081400/pmu/bat-power-supply/` 动态读取，跨 H700 机型自动适配；若个别机型设备树未定义对应节点，命令会返回非零退出码并在 `stderr` 提示。
> - `chg` 的 `auto` 会读取设备树 `pmu_chgled_type` 恢复原厂默认充电灯策略；前端退出或不需要自定义灯效时建议调用对应目标的 `auto`。

### 6.2 返回值与 `status` 输出

- **退出码**：`0` 表示执行成功，`1` 表示硬件/设备树访问失败或当前机型不支持该灯，`2` 表示参数或周期范围错误。
- **`status` 输出格式**：
  - `baseos-led work status` / `baseos-led lowpwr status`：输出 `led=<work|lowpwr> bank=<N> pin=<P> cfg=0x<C> dat=<0|1> pull=<0..3> daemon=<running(pid=...)|none>`（其中 `cfg=0x1` 为输出使能，`cfg=0x7` 为关闭/高阻）。
  - `baseos-led chg status`：输出 `led=chg bus=<B> addr=0x34 reg70=0x<VV> mode=<off|on|blink-slow|blink-fast|breathe|auto-type-a|auto-type-b|auto-breathe>`。

### 6.3 前端调用示例

Shell 脚本：

```sh
# 熄灭或点亮单颗灯，其余灯不受影响
if [ -x /usr/sbin/baseos-led ]; then
    /usr/sbin/baseos-led work off
    /usr/sbin/baseos-led work on
fi

# 启动呼吸灯或闪烁（绿灯/红灯支持自定义周期 ms）
/usr/sbin/baseos-led work breathe
/usr/sbin/baseos-led work breathe 1200
/usr/sbin/baseos-led lowpwr breathe 3000
/usr/sbin/baseos-led lowpwr blink-fast
/usr/sbin/baseos-led chg breathe

# 三灯全部恢复系统默认自动管理
/usr/sbin/baseos-led work auto
/usr/sbin/baseos-led lowpwr auto
/usr/sbin/baseos-led chg auto
```

C / C++ 前端（建议先检测可执行文件存在，命令本身非阻塞立即返回）：

```c
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static void baseos_set_led(const char *target, const char *action, int period_ms)
{
    if (access("/usr/sbin/baseos-led", X_OK) != 0)
        return;
    char cmd[128];
    if (period_ms > 0)
        snprintf(cmd, sizeof(cmd), "/usr/sbin/baseos-led %s %s %d >/dev/null 2>&1", target, action, period_ms);
    else
        snprintf(cmd, sizeof(cmd), "/usr/sbin/baseos-led %s %s >/dev/null 2>&1", target, action);
    (void)system(cmd);
}
```

## 7. 系统配置（`baseos.conf`）

在 TF1 可见分区根目录编辑 `baseos.conf` 后重启生效（即使前端在 TF2 上，该文件仍保存在 TF1 且跨系统升级保留）：

```ini
hostname=my-handheld
mdns=true
ssh_password=root
headphone_pop_fix=false
selector_key=L1,R1
```

- **`hostname`**：局域网主机名，默认为机型标识（如 `rg34xx`）。
- **`mdns`**：是否启用 `<hostname>.local` 局域网解析，默认 `true`。
- **`ssh_password`**：SSH/SFTP 登录密码，留空默认 `root`（明文存储，请勿使用重要密码）。
- **`headphone_pop_fix`**：设为 `true` 尝试启用耳机退出爆音修复（默认 `false`，开启可能略微增加亮屏功耗；扬声器爆音修复始终开启）。
- **`selector_key`**：开机进入前端选择器的物理 GPIO 快捷键，默认 `L1,R1`（支持 1–4 个逗号分隔的物理按键，自动拒绝保留给 USB 存储模式的 `MENU` 键与非 GPIO 摇杆输入；也可以直接在控制中心的 **启动快捷键 / Boot hotkey** 行按 **A** 录制保存）。

## 8. 启动优化、USB 访问与排障

### 8.1 启动与关机机制

- **早期背光压黑与统一唤醒**：native loader 在内核启动前保持背光关闭，避免无画面阶段背光提前亮起；进入开机动画、A/B 升级、USB 存储、控制中心或前端前统一唤醒背光。
- **充电模式快速长按开机**：关机充电画面下长按电源键 `512 ms` 即可退出充电模式并正常开机（与冷开机按键时长一致）。
- **首帧前 `/data` 只读挂载**：避免 TF 卡在开机关键路径上触发首次写盘造成的 FTL 停顿；首帧点亮后经过 2 秒宽限期，再在后台无感 `remount,rw` 并延迟启动 SSH、ADB 与 Wi-Fi。
- **关机安全卸载**：`rcK` 与关机流程在 `axp-off` 断电前按顺序同步并干净卸载 `/data` 与 `/mnt/sdcard`，降低 FAT32/ext4 脏标记与存档损坏风险。

### 8.2 USB 访问

- **ADB / `ewdb` 调试**：开机前插好支持数据传输的 USB-C 线，系统启动完成后即可通过调试桥连接。
- **USB 大容量存储**：按住 **MENU** 并插线开机（或从控制中心诊断页进入），屏幕会显示 `USB STORAGE: UNPLUG OR HOLD START TO REBOOT`（失败时显示 `USB STORAGE FAILED: HOLD START TO REBOOT`）。传完文件在电脑安全弹出后，**直接拔出数据线**（0.5 秒消抖）或**长按 START 约 1.5 秒**，屏幕提示 `EXITING USB STORAGE: REBOOTING` 并自动安全解绑、落盘并重启。

### 8.3 常见日志位置

- `<数据卡根目录>/baseos-boot.log`：启动链、前端发现、路径映射与升级过程主日志。
- `/run/boot-anim.log`：开机动画播放器帧率、遮罩、着色器与音频诊断日志（可通过 SSH/ADB 查看）。
- `<数据卡根目录>/.bosupd.failed`：A/B 升级失败时的残留包与回滚线索。

## 9. 更多技术文档

- [多前端详细路径映射说明](RG34XX-MULTI-FRONTEND-USER-GUIDE.md)
- [启动链与分区说明](00-boot-chain-and-partitions.md)
- [根文件系统与初始化流程](01-rootfs-and-init.md)
- [镜像构建与刷写说明](02-image-build-and-flash.md)
- [运行时电源、音频与网络](05-runtime-power-network.md)
- [分区布局与 A/B 更新机制](07-partition-layout-and-updates.md)
- [USB ADB 与 OTG 说明](08-usb-adb-and-otg.md)
- [Mesa PanVK Vulkan 支持说明](13-vulkan.md)

## 10. 更新日志（Changelog）

### v1.6.0.5
- **跨前端共享内置存档与金手指（`baseos-frontend-paths`）**：
  - 对前端目录自带的 `Saves/`、`Cheats/` 及嵌套 `System/Cheats/`，启动前先执行一次非破坏性种子合并（`seed_once`，仅补全缺失文件、不覆盖共享目录已有文件），再通过嵌套绑定挂载映射到数据卡统一的 `Saves/` 和 `Cheats/`。
  - 修复 POSIX `sh` 下 `copy_tree_missing` 递归目录时的局部变量覆盖问题，改用子 Shell 隔离并增加深度上限（`<= 8`），避免同级或深层目录漏拷。
- **修复旧时间戳前端文件夹漏扫（`baseos-frontend-compat`）**：
  - `.baseos/compat.scan-state` 升级至 `frontend-compat-api=6`，记录 `Frontends/*` 排序目录名签名，不再只依赖 mtime（`-nt`）；解决 Windows/FAT32 拷贝保留旧时间戳或时钟偏差导致无法识别前端的问题，升级后首次开机自动重扫一次，平时目录未变仍直接跳过。
- **修复 H700 摇杆机型诊断页按键测试（`baseos-control-center`）**：
  - 自动探测 Anbernic H700 偏移轴布局（`ABS_Z`/`ABS_RX` 左摇杆、`ABS_RY`/`ABS_RZ` 右摇杆，兼容标准 `ABS_X/Y/RX/RY`），通过 `EVIOCGABS` 动态读取各轴量程与中心点，适配双摇杆与单摇杆 H700 机型。
  - 加入 35% 进入 / 21% 退出滞回死区，仅在按键测试页上报摇杆事件并在进入时重置状态，消除静止漂移与回中误触发。
  - 将 H700 实机键码 `BTN_TR2`（`0x139`）与 `BTN_MODE`（`0x13c`）正确映射为 **L3 / R3**（兼容标准 `BTN_THUMBL`/`BTN_THUMBR`），并防止热键录制页误把 R3 当作取消键。
- **构建与测试改进**：单机型测试工作流新增 `target` 机型选项；QEMU 启动冒烟测试内存从 `512 MB` 提升至 `1024 MB`，避免大体积 rootfs 解压 initramfs 报 `write error`。

### v1.6.0.4
- **自定义前端选择界面启动快捷键（`selector_key`）**：在控制中心新增 **启动快捷键 / Boot hotkey** 设置项（按 **A** 录制物理 GPIO 按键、**左 / 右** 切换预设、**START** 恢复默认 `L1,R1`、**MENU** 取消），持久化写入 TF1 `baseos.conf` 并采用零额外等待的通用 `gpio-keys` 采样，不影响冷启动速度。
- **新刷卡与空白数据卡自动创建标准目录**：首次刷卡扩容（`expand-storage`）及挂载 TF1 / 空白 TF2 启动（`frontend-session`）时自动建好 `Frontends/` 与全部共享目录（`Games/`、`Saves/`、`Bios/`、`Cheats/`、`Overlays/`、`Shaders/`），已存在时零开销跳过。
- **USB 大容量存储模式支持拔线 / 长按 START 自动退出并重启**：就绪提示更新为 `USB STORAGE: UNPLUG OR HOLD START TO REBOOT`，确认连接主机后拔线（0.5 秒消抖）或长按 **START** 约 1.5 秒自动调用 `baseos-reboot` 安全解绑、落盘并重启。

### v1.6.0.3
- **同步上游 `pvaibhav/BaseOS` v1.6.0 正式版及 `#53` 热修（`7579356`）**：
  - **每机 DRAM DQ 位延迟训练与 SID 绑定缓存**（#48）：修复部分 LPDDR4 机型偶发内存时序异常，首次训练后结果缓存于扇区 16 供后续快启复用。
  - **全 11 款机型 USB 音频驱动**（#25）：OTG 端口统一支持 USB 音频适配器。
  - **软件 PWM 震动驱动（`h700_rumble_pwm`，#43）**：通过 `ANBERNIC-keys` `EV_FF` 提供平滑震动强度调节。
  - **实验性在线屏幕刷新率控制**：新增 `h700_panel_refresh` 内核模块、`/usr/sbin/baseos-refresh` 与交互式校准器 `baseos-refresh-calibrate`（含超时自动回退保护）。
  - **`ewdb` 调试桥与独立 USB 存储模式**（#49）：以纯 Go 静态 `ewdbd` 替代旧版 `adbd`，并将 USB 存储切换为独立单功能模式（保留 `nofua=0`）。
  - **无黑屏直通重启与加固关机**：引入 `power-quiesce.sh` 与直通 `reboot -f`，避免 USB 连接或异常状态下的黑屏卡死；加固 `axp-off` 断电时序并保留 `--set-onlevel`（512 ms 充电模式长按开机）。
  - **PortMaster 基础系统契约**：内置静态 GNU Bash 5.2、轻量 `baseos-udevd`（24 KB 内存占用）、`/data/cache` 可写缓存目录与 24 MiB 剩余空间自动清理（整合至首帧后 `/data` 读写重挂载流程，不影响冷启动速度），以及 `libmali.so.1`、`lib32` 符号链接。
  - **只读根分区 `/mnt/boot` 修复（#53）与开源协议文件**：预建 `/mnt/boot` 挂载点，并随镜像打包 `LICENSE` 与 `THIRD-PARTY-LICENSES.md`。

### v1.6.0.2
- **新增独立三灯控制工具（`/usr/sbin/baseos-led`）**：支持独立或并发控制电源绿灯（`work`）、低电量红灯（`lowpwr`）与 AXP2202 橙色充电灯（`chg`）；`work`/`lowpwr` 动态读取设备树引脚并切换 PIO `CFG`，支持 `on`/`off`/`blink-slow`/`blink-fast`/`breathe`/`auto`/`status`（含 125 Hz 余弦 Gamma 2.2 软件呼吸灯与自定义周期 `[period_ms]`，不受内核 10 秒电量轮询覆盖）；`chg` 通过 AXP2202 `REG 0x70` 硬件支持 `on`/`off`/`blink-slow`/`blink-fast`/`breathe`/`auto`/`status`。
- **早期背光压黑与亮屏同步**：native loader（`early-display.c` + `loader.c`）在保持 PWM0 初始化的同时将占空比与设备树 `lcd_backlight` 归零，防止内核 `disp2` 提前拉亮背光；由 `baseos-boot-anim` 在第 0 帧前 50 ms 以默认亮度 `50` 统一亮屏，并在 `.bosupd` A/B 升级、USB 存储、控制中心及无动画路径调用 `--wake-only` 提前亮屏。
- **充电模式长按开机提速**：`charger-wait` 长按电源键退出充电模式开机时间从 `1000 ms` 缩短至 `512 ms`；`axp-off` 新增 `--set-onlevel` 辅助参数。
- **修复 A/B 升级后 native loader 迁移**：`frontend-session` 在调用 `baseos-boot-migrate` 前先将 `/data` 重新挂载为 `rw`，修复因 `/data` 只读导致 `.bosupd` 升级后新版 native loader 静默跳过的问题。
- **全机型发布构建修复与文档完善**：全机型发布工作流统一为全部 11 款机型动态编译最新 native loader；补充 `baseos-led` 前端调用说明与版本更新日志。

### v1.6.0.1
- **60fps 开机动画深度优化（`baseos-boot-anim`）**：以预计算 `x_edge`/`y_edge` 查表替代逐像素取模，新增 L1 行缓冲与相邻重复行复用、遮罩行级快路径并提升播放调度优先级，确保着色器与原生遮罩同开时稳定满帧。
- **全机型文档完善**：新增全 11 款 H700 机型中文使用与特性文档并更新 README。
