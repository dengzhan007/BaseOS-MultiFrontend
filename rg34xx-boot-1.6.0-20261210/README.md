# RG34XX BaseOS 1.6.0 升级后启动验证与三次冷启动采集（2026-12-10）

**目标仓库：** `dengzhan007/BaseOS-MultiFrontend`
**开发分支：** `test/rg34xx-multi-frontend`（`3a6ded91`，本次未改动）
**报告分支：** `reports`
**采集对象：** RG34XX 原系统 TF 卡启动，`Base OS 1.6.0 (h700)`，`baseos-update` 报 `1.6.0 (3a6ded9)`，内核 `4.9.170 #19`
**对比基线：** 同卡升级前 `Base OS 1.5.3 (h700)`，见 `reports/rg34xx-boot-baseline-20261210-2210/`
**采集方式：** 仅 `adb shell` 只读命令（`cat` / `ps` / `dmesg` / `pgrep` / `/usr/sbin/gptslot` / `/usr/sbin/baseos-update status`）。未改配置、未刷写、未执行升级、未由 agent 重启或关机。

---

## 1. 结论摘要

- 升级结果确认：`Base OS 1.6.0 (h700)`，内核未变（`4.9.170 #19`，与 1.5.3 同一构建），U-Boot 未变（`2018.05(05/26/2026-13:55:09)`）——**1.6.0 是纯用户态/init 侧变更**。
- A/B 槽位确认：`SLOT_ACTIVE=A`（active LBA 434176，inactive LBA 1482752，每槽 1048576 扇区 = 512 MiB），`trial: none (committed)`，卡上无 pending payload，升级历史末条 `ac3822da… 1.6.0 3a6ded9`。
- **最显著的行为变化：根文件系统变为只读挂载**。1.6.0 为 `/dev/root / ext4 ro,relatime,data=ordered`，且 dmesg 中**不再出现** `EXT4-fs (mmcblk0p5): re-mounted` 这一行；1.5.3 为 `rw,noatime,nodiratime,nobarrier,noauto_da_alloc,data=ordered`（1.152561 s 处 remount）。可写层下移到 tmpfs（`/run` 32M、`/var` 64M、`/tmp` 262M）+ `/data`(p6) + `/mnt/sdcard`(p7)。
- **1.6.0 新增启动打点**：`/run/boot-frontend-exec`、`/run/boot-first-frame`、`/run/boot-clock-handoff`。三轮冷启动稳定给出前端 exec 中位数 **6.12 s**、首帧 **7.99 s**，首帧滞后 exec **1.84 s**（1.87 / 1.84 / 1.84，波动 ±0.03 s）。
- 内核/init 阶段与 1.5.3 无实质差异：rootfs 挂载中位数 1.080022 s（1.5.3 1.081822 s，−1.8 ms），init 启动 1.081336 s（1.5.3 1.083141 s，−1.8 ms）——都在采样抖动内。
- 前端界面进程启动中位数 6.23 s（1.5.3 6.48 s，−0.25 s）；但前端会话包装进程启动推迟到 2.33 s（1.5.3 1.64 s，+0.69 s），说明 wrapper 起得更晚、却更早拉到 UI。
- 内核日志仍被环形缓冲截断：三次最早保留 0.706917 / 0.716873 / 0.776839 s，`0–0.7 s` 段缺失，**未做推算**。

---

## 2. 升级与槽位证据（`upgrade/`）

| 项目 | 值 | 来源文件 |
|---|---|---|
| 版本 | `Base OS 1.6.0 (h700)` / `VERSION_ID=1.6.0` | `upgrade/version_after.txt`、`boot-*/version_slot_upgrade.txt` |
| update 组件版本 | `version: 1.6.0 (3a6ded9)` | `upgrade/update_status.txt` |
| 槽位几何 | `SLOT_ACTIVE=A`，`SLOT_BASE=434176`，`SLOT_SECTORS=1048576` | `upgrade/slot_geometry.txt` |
| 试运行状态 | `trial: none (committed)`，`payload: none on the card` | `upgrade/update_status.txt` |
| 历史末条 | `ac3822da… 1.6.0 3a6ded9` | `upgrade/update_history.txt` |
| 失败日志 | `/data/baseos-boot.log`、`/data/update/fail.log`、`/data/update/error.log` 均 absent | `upgrade/failure_logs.txt` |
| 分区名 | p1 special / p2 boot-resource / p3 env / p4 boot / p5 rootfs / p6 UDISK / p7 primary | `upgrade/partition_names.txt` |

`pre_upgrade_reference.txt` 里记录了口径差异：1.5.3 基线当时**没有**采 `gptslot` / `baseos-update status`，因此"升级前活动槽是 B"只能由 A/B 机制推断（更新写入非活动槽并在重启时翻 GPT，现在 A 活动），**是推断，不是实测**。

另：升级后那次启动的 `cmdline` 带 `bootreason=unknow`（`upgrade/version_after.txt`），本次三轮采集均为 `bootreason=button`。

---

## 3. 三次冷启动阶段时间（内核单调时间，秒）

| 阶段 | 锚点 | boot-01 | boot-02 | boot-03 | 1.6.0 中位数 | 1.5.3 中位数 | 差 |
|---|---|---:|---:|---:|---:|---:|---:|
| 最早保留的内核日志 | dmesg 首行时间戳 | 0.706917 | 0.716873 | 0.776839 | **0.716873** | 0.731438 | −0.015 |
| display 内核侧初始化结束 | `HDMI2.0 module init end` | 0.978539 | 0.998928 | 1.049209 | **0.998928** | 1.006324 | −0.007 |
| rootfs 挂载完成 | `EXT4-fs (mmcblk0p5): mounted filesystem` | 1.059515 | 1.080022 | 1.129626 | **1.080022** | 1.081822 | −0.002 |
| init 启动 | `Freeing unused kernel memory` | 1.060826 | 1.081336 | 1.130943 | **1.081336** | 1.083141 | −0.002 |
| rootfs 重新挂载 rw | `EXT4-fs (mmcblk0p5): re-mounted` | 缺失 | 缺失 | 缺失 | **不适用** | 1.152561 | — |
| 前端会话包装进程启动 | `/proc/PID/stat` 第 22 字段 ÷ 100 | 2.33 | 1.47 | 2.40 | **2.33** | 1.64 | +0.69 |
| 前端界面进程启动 | 同上（`linkSlot/bin/linkslot`） | 6.23 | 5.02 | 6.45 | **6.23** | 6.48 | −0.25 |
| 界面进程相对 init 的延迟 | 上两行之差 | 5.17 | 3.94 | 5.32 | **5.17** | 5.41 | −0.24 |
| **前端 exec 打点** | `/run/boot-frontend-exec` | 6.12 | 4.94 | 6.37 | **6.12** | 无此打点 | — |
| **首帧打点** | `/run/boot-first-frame` | 7.99 | 6.78 | 8.21 | **7.99** | 无此打点 | — |
| 首帧 − exec | 上两行之差 | 1.87 | 1.84 | 1.84 | **1.84** | — | — |

`/run/boot-clock-handoff` 原始值（秒，空格分隔，未经解释）：

- boot-01：`6.12 1.443 6.129 7.572`
- boot-02：`4.94 1.436 4.947 6.383`
- boot-03：`6.37 1.448 6.372 7.820`

字段1 = `boot-frontend-exec`，字段3 = 字段1 + 0.006~0.007，字段4 = 首帧 − 0.39~0.42，字段2 稳定在 1.436~1.448。**字段语义本报告不做推断**，原样保留。

补充观测（未纳入中位数）：

- `hdmi_hpd_sys_config_release`：13.173779 / 13.173735 / 13.333777 s（1.5.3：13.32 / 13.30 / 13.18，同量级）
- 最后一条内核消息：boot-01 为 37.806632 s（`adbd … oom_adj is deprecated`，由本次 adb 连接触发），boot-02/03 为 20.954097 / 20.954206 s（`axp2202_usb_power`，与 1.5.3 一致）
- dmesg 行数：409 / 410 / 409（1.5.3：410 / 404 / 409）

前端进程链（三次一致，与 1.5.3 相同）：

```text
/sbin/frontend-session            (PID 1306，sleeping，PPid=1)
  └─ /mnt/sdcard/System/linkSlot/shell/launch.sh
       └─ /mnt/sdcard/System/linkSlot/bin/linkslot   ← 真正持有界面的进程（PID 2537）
```

三次采集时 `linkslot` 均在运行（`ui_running_at_collect=yes`）。`ps` 条目数 142（1.5.3 为 152），差异仅为 `kworker` 线程数量与编号，无用户态进程增减。

---

## 4. 与 1.5.3 的行为差异清单

| 项 | 1.5.3 | 1.6.0 | 影响 |
|---|---|---|---|
| 根文件系统挂载 | `rw,noatime,nodiratime,nobarrier,noauto_da_alloc,data=ordered`，1.152561 s 处 remount | `ro,relatime,data=ordered`，无 remount 行 | 系统分区不可写；状态只能落 tmpfs/`/data`/TF 卡。掉电耐受性提升，但依赖写 `/` 的旧脚本会失败 |
| `/run` 启动打点 | 无 | `boot-frontend-exec` / `boot-first-frame` / `boot-clock-handoff` | 首次具备"前端启动 / 首帧"客观时间戳 |
| `/run` 内 BaseOS 文件 | 旧集 | 额外 `baseos-diag-boot`、`baseos-diag.lock`、`baseos-native-health.lock`、`baseos-frontend-catalog`、`baseos-frontend-selector-boot-checked` | 诊断与前端选择器状态落地 |
| `/data` 内容 | — | `boot-pair-v2`、`charger-off-stamp`、`rcK-trace.log`、`spruce_shutdown.log`、`usb-mux*` 等 17 项 | 关机/充电/USB 复用留痕增强 |
| `baseos.conf` | — | `hostname=rg34xx`、`mdns=true`、`headphone_pop_fix=false`、`frontend_id=linkslot-0.0.1--default` | 配置由 TF 卡 `/mnt/sdcard/baseos.conf` 提供 |
| 内核 / U-Boot | `4.9.170 #19` / `2018.05(05/26/2026-13:55:09)` | 相同 | 无底层变更 |

---

## 5. 可测量性

| 指标 | 可测 | 依据 / 限制 |
|---|---|---|
| Kernel 最早日志 | **部分** | 环形缓冲已回卷，最早 ~0.71–0.78 s；`0–0.7 s` 缺失，无第二来源 |
| init 启动 | 是 | `Freeing unused kernel memory` |
| rootfs 挂载完成 | 是 | `EXT4-fs (mmcblk0p5): mounted filesystem` |
| rootfs 转为可写 | **1.6.0 不适用** | 设计上不再 remount rw；`re-mounted` 行缺失是预期结果，不是采集失败 |
| 前端 exec / 首帧 | 是（1.6.0 新增） | `/run/boot-frontend-exec`、`/run/boot-first-frame`，秒（内核启动起算） |
| 前端进程启动 | 是 | `/proc/PID/stat` 第 22 字段 ÷ `CLK_TCK=100`，精度 0.01 s |
| 必要服务就绪 | **否** | 用户态不写 dmesg；最后一条内核消息固定在 20.95 s |
| 前端首次可操作（按键有响应） | **否** | 打点只到"首帧"，无输入响应时间戳；如需该值须人工录像逐帧测量 |

---

## 6. 缺失项与说明（不伪造、不补齐）

1. **`0–0.7 s` 内核日志缺失**：三次首条 dmesg 均 > 0.7 s，缓冲已覆盖；要补只能外部 UART 记录（本次未授权）。
2. **升级前活动槽未经实测**：1.5.3 基线未采 `gptslot`，只能按 A/B 机制推断为 B。
3. **`/run/boot-clock-handoff` 字段语义未确认**：只有原始数值，报告不做解释性推断。
4. **`re-mounted` 行缺失**：这是 1.6.0 的设计结果（rootfs 常驻只读），已在 `summary.csv` 中留空并在此说明，不填占位值。
5. **用户态服务就绪与"首次可操作"无客观锚点**，同上。
6. 样本量 3，中位数仅作基线参考，不具备统计显著性；boot-02 整体偏快（exec 4.94 / 首帧 6.78），与 boot-01/03 形成约 1.3 s 的双峰，原因未定位。

---

## 7. 目录内容

```text
rg34xx-boot-1.6.0-20261210/
├── README.md              本报告
├── environment.txt        主机/设备/方法/只读声明（含 rootfs 挂载对照）
├── summary.csv            三次启动逐项数值 + 1.6.0 打点列 + median 行
├── SHA256SUMS             以下全部文件的校验和
├── upgrade/               升级后证据（version/status/geometry/history/partitions/failure logs）
├── boot-01/  boot-02/  boot-03/
│   ├── dmesg.txt  proc_uptime.txt  proc_stat.txt  proc_meminfo.txt
│   ├── proc_cmdline.txt  proc_mounts.txt  proc_partitions.txt  proc_bootconfig.txt
│   ├── cpu.txt  gpu_mali.txt  input_devices.txt  audio.txt  ps.txt
│   ├── frontend.txt  version_slot_upgrade.txt  boot_markers.txt
│   ├── data_access.txt  properties.txt
│   └── meta.txt
```

每个 `boot-NN/meta.txt` 记录：采集本地/UTC 时间、`boot_id`、`btime`、采集时 uptime、最早保留 dmesg 时间戳、`boot-frontend-exec`、`boot-first-frame`、冷启动备注。

---

## 8. 复现

采集脚本（本地未提交到开发分支）：`build/collect-boot-160.sh <index> <outdir> <cold|warm> <note>`；汇总脚本：`build/summarize-boot-160.py <report-dir>`（锚点定义与 1.5.3 的 `summarize-boot-baseline.py` 完全一致，保证可比）。

复现要点：

1. 设备以原系统 TF 启动 1.6.0，`adb` 可用且 `id -u` 为 0；
2. 用户完成物理断电与开机；
3. 等 `uptime ≥ 60 s` 后再采，每次只采一次；
4. 核对 `boot_id` 与 `btime` 逐次变化，确认是新的启动；
5. 不要为凑数据而主动 reboot；
6. Git Bash 下须设 `MSYS_NO_PATHCONV=1`、`MSYS2_ARG_CONV_EXCL='*'`，否则 `/usr/sbin/gptslot` 等绝对路径会被改写为 `C:/Program Files/Git/...`，命令在设备上以 `/bin/sh: C:/Program: not found` 失败。

---

## 9. 边界

本次仅读取设备运行时状态，未修改任何配置、启动脚本、分区或系统文件；未刷写、未升级、未由 agent 重启或关机；未上传任何分区镜像。所有时间均为原始时间戳或其直接差值。
