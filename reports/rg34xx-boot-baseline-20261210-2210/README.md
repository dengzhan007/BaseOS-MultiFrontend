# RG34XX 当前系统启动基线采集（2026-12-10）

**目标仓库：** `dengzhan007/BaseOS-MultiFrontend`
**开发分支：** `test/rg34xx-multi-frontend`（`3a6ded91`，本次未改动）
**报告分支：** `reports`
**采集对象：** RG34XX 原系统 TF 卡启动状态，`Base OS 1.5.3 (h700)`，内核 `4.9.170 #19`
**采集方式：** 仅 `adb shell` 只读命令（`cat` / `ps` / `dmesg` / `pgrep` / 读 `/proc`）。未改配置、未刷写、未执行升级、未由 agent 重启或关机。

---

## 1. 结论摘要

- 3 次自然冷启动采集齐全，均为用户物理断电+开机，`boot_id` 与 `btime` 逐次变化，三次互不相同。
- 阶段时间高度稳定：rootfs 挂载中位数 **1.081822 s**，init 启动中位数 **1.083141 s**，前端界面进程（`linkslot`）启动中位数 **6.48 s**。
- **内核日志被环形缓冲截断**：三次采集最早保留时间戳为 0.766933 / 0.731438 / 0.717007 s，`0.000`–`0.7` s 段的内核日志在这三次里都已不在缓冲，**无法补采、未做推算**。
- 这套系统**没有 Android 属性服务**（无 `getprop`、无 `build.prop`），属性以 `/proc/1/environ` 与 `/proc/cmdline` 为准。
- **前端首次可操作时间无法从日志判定**，标记为需人工录像测量，本报告不给出该数值。
- 用户态不写 dmesg：三次 dmesg 最后一条均为 `20.95 s` 的 `axp2202_usb_power` 内核消息，"必要服务就绪" 无日志锚点，标为不可测。

---

## 2. 采样条件

| 项目 | 值 |
|---|---|
| 设备序列号 | `2c00107411818711bd2` |
| 传输 | ADB，`adb shell`，`id -u = 0` |
| 系统 | `Base OS 1.5.3 (h700)`，`/etc/os-release` 原样保存 |
| 内核 | `Linux rg34xx 4.9.170 #19 SMP PREEMPT Tue May 26 13:58:08 CST 2026 aarch64` |
| U-Boot 标识 | `2018.05(05/26/2026-13:55:09)`（来自 `/proc/1/environ` 的 `uboot_message`） |
| 根分区 | `/dev/mmcblk0p5`（ext4），`rootfs` 分区名见 `cmdline` |
| CPU | 4 核 `0x41/0xd03` Cortex-A53，`cpufreq-dt`，`performance`，当前 `1512000 kHz` |
| 采集规则 | 每次冷启动后等 `uptime ≥ 60 s`，只采一次，不重启 |
| 采集时刻 uptime | 77.37 s / 71.90 s / 78.76 s |

冷启动判定依据：用户手动断电+开机；agent 侧核对 `boot_id` 逐次变化且 `btime` 前进，三次 `boot_id` 互不相同（见 `summary.csv`）。

---

## 3. 三次启动阶段时间（内核单调时间，秒）

| 阶段 | 锚点 | boot-01 | boot-02 | boot-03 | 中位数 |
|---|---|---:|---:|---:|---:|
| 最早保留的内核日志 | dmesg 首行时间戳 | 0.766933 | 0.731438 | 0.717007 | **0.731438** |
| display 内核侧初始化结束 | `HDMI2.0 module init end` | 1.054250 | 0.988772 | 1.006324 | **1.006324** |
| rootfs 挂载完成 | `EXT4-fs (mmcblk0p5): mounted filesystem` | 1.131314 | 1.071179 | 1.081822 | **1.081822** |
| init 启动 | `Freeing unused kernel memory` | 1.132640 | 1.072502 | 1.083141 | **1.083141** |
| rootfs 重新挂载（最终 `data=ordered`） | `EXT4-fs (mmcblk0p5): re-mounted` | 1.201981 | 1.142127 | 1.152561 | **1.152561** |
| 前端会话包装进程启动 | `/proc/PID/stat` 第 22 字段 ÷ 100 | 1.61 | 2.42 | 1.64 | **1.64** |
| 前端界面进程启动 | 同上（`linkSlot/bin/linkslot`） | 5.82 | 6.48 | 6.83 | **6.48** |
| 界面进程相对 init 的延迟 | 上两行之差 | 4.69 | 5.41 | 5.75 | **5.41** |

补充观测（三次一致，未纳入中位数）：

- `hdmi_hpd_sys_config_release`：13.323830 / 13.303782 / 13.183765 s
- 最后一条内核消息 `axp2202_usb_power: current limit not set`：20.964003 / 20.954309 / 20.954202 s
- 三次 dmesg 行数：410 / 404 / 409

前端进程链（三次一致）：

```text
/sbin/frontend-session            (PID 1333~1345，sleeping，PPid=1)
  └─ /mnt/sdcard/System/linkSlot/shell/launch.sh
       └─ /mnt/sdcard/System/linkSlot/bin/linkslot   ← 真正持有界面的进程
```

三次采集时 `linkslot` 均在运行（`ui_running_at_collect=yes`）。

---

## 4. 可测量性

| 指标 | 可测 | 依据 / 限制 |
|---|---|---|
| Kernel 最早日志 | **部分** | dmesg 环形缓冲已回卷，最早只到 ~0.72–0.77 s；`0.000`–`0.7 s` 缺失，无第二来源 |
| init 启动 | 是 | `Freeing unused kernel memory` 单调时间戳 |
| rootfs 挂载完成 | 是 | `EXT4-fs (mmcblk0p5): mounted` / `re-mounted` |
| 必要服务就绪 | **否** | 用户态不写 dmesg；设备无 syslog/`/var/log` 内容；rcS 无时间戳落地 |
| GPU/display 就绪 | **部分** | 只有内核侧 `HDMI2.0 module init end`；面板/模式设定完成无明确锚点，`hdmi_hpd_sys_config_release`(≈13.2 s) 语义不等同"就绪" |
| 前端进程启动 | 是 | `/proc/PID/stat` 第 22 字段 ÷ `CLK_TCK=100`，精度 0.01 s |
| 前端首次可操作 | **否** | 日志与 `/proc` 均无该信号；**需人工录像测量，本报告未推算** |

---

## 5. 缺失项与说明（不伪造、不补齐）

1. **`getprop` 全部属性：缺失。** 设备为 busybox BaseOS，`command -v getprop` 为空，`/system/build.prop`、`/default.prop` 均不存在。已改采 `/proc/1/environ`（含 `androidboot.*` 的等价注入）与 `/proc/cmdline`，并在 `boot-*/properties.txt` 顶部显式写明这一点。
2. **内核 0.000–0.7 s 日志：缺失。** 三次采集的首条 dmesg 均 > 0.7 s，说明缓冲已覆盖该段。减少等待时间也无法保证取回，除非外部 UART 记录（本次任务未授权、未执行）。
3. **rcS / 服务就绪 / 前端启动的用户态日志：缺失。** dmesg 只有内核消息，最后一条固定在 20.95 s；`/var/log` 为空。
4. **前端"首次可操作"：不可测。** 无 UI 事件、无帧计数、无输入响应时间戳。若需要，只能由人工录像逐帧测量。
5. **GPU 就绪：语义未闭合。** 内核日志只证明 HDMI 模块 probe 完成，不能等同于显示通路可用。
6. 三次样本量仅 3，中位数只作基线参考，不具备统计显著性。

---

## 6. 目录内容

```text
rg34xx-boot-baseline-20261210-2210/
├── README.md             本报告
├── environment.txt       主机/设备/方法/只读声明
├── summary.csv           三次启动逐项数值 + median 行
├── SHA256SUMS            以下全部文件的校验和
├── boot-01/              properties, cmdline, dmesg, ps, cpu, version,
├── boot-02/              frontend, display_gpu, init_rcs_frontend,
└── boot-03/              init_inventory, mounts, uname, uptime,
                          bootid_btime, meta
```

每个 `boot-NN/meta.txt` 记录：采集本地时间、UTC 时间、`boot_id`、`btime`、采集时 uptime、最早保留 dmesg 时间戳、是否判定截断、冷启动备注。

---

## 7. 复现

采集脚本逻辑（本地未提交）：`build/collect-boot-baseline.sh <index> <outdir> <cold|warm> <note>`，只执行 `adb shell` 读取类命令；汇总脚本 `build/summarize-boot-baseline.py`。

复现要点：

1. 设备以原系统 TF 启动，`adb` 可用且 `id -u` 为 0；
2. 用户完成物理断电与开机；
3. 等 `uptime ≥ 60 s` 后再采；
4. 每次采集核对 `boot_id` 与 `btime`，确保是新的启动；
5. 不要为凑数据而主动 reboot。

---

## 8. 边界

本次仅读取设备运行时状态，未修改任何配置、启动脚本、分区或系统文件；未刷写、未升级、未由 agent 重启或关机；未上传任何系统分区镜像。报告中的时间均为原始时间戳或其直接差值，没有为"看起来完整"而补齐缺失段。
