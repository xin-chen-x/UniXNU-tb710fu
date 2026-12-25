# TB710FU 12 GiB 内存配置与 10 GiB DarwinBoot 窗口

这份配置适用于 12 GiB 样机。默认 8 GiB 配置不变（`RAM_Mid0` 763 MiB、`RAM_Mid1` 159 MiB、`RAM_High` 5 GiB）。物理容量由使用者在构建时指定，固件没有自动识别功能。

| 条目 | 起点 | 8 GiB 长度 | 12 GiB 长度 | 12 GiB 结束地址，不含 |
| --- | --- | --- | --- | --- |
| RAM_Mid0 | `0x880000000` | 763 MiB | 761 MiB | `0x8AF900000` |
| RAM_Mid1 | `0x8B0000000` | 159 MiB | 127 MiB | `0x8B7F00000` |
| RAM_High | `0x8C0000000` | 5 GiB | 9 GiB | `0xB00000000` |

在 OriginOS 7 的 A 槽，启动时 FDT、sysfs 与 Linux System RAM 对中间两段的结束地址一致。此前的配置分别越过这两个边界 2 MiB 和 32 MiB。样机的高地址 DDR 分成相邻的 4 GiB 和 6 GiB 两条。跨条目核对时可以合并相邻范围，重叠或缺页均应拒绝。不能据此判断所有 12 GiB 设备的保留区都相同。

## 12 GiB 的 RAM_High 是 9 GiB

12 GiB 的 `RAM_High` 取整个高 bank 常规段 `0x8C0000000..0xB00000000`（9 GiB）。依据是已安装 UEFI（RC1 `boot_b`）在 8 GiB 窗口下写出的 loader 表：窗口 `0x8C004000..0xAC004000` 的 excluded 表为空（窗口内没有不可用页），而 outside 表列出的上方空闲段一直延伸到 `0xB00000000`。若重建 `boot_b` 时仍用旧的 5 GiB 行，映射会缩到 `0xA00000000`。

## 10 GiB 窗口与低 bank 采纳

12 GiB 的 ADT 请求 `darwinboot-memory-size = 0x280000000`（10 GiB）。DarwinBoot 的 `DarwinWindowStart` 选窗口内 usable 最多的候选（`candidate = align_up(free_start, 2 MiB) + 0x4000`）：

| 候选起点 | 窗口内 usable |
| --- | --- |
| `0x880004000` | 761.75 + 127 + 9216 = 10104.75 MiB（最佳） |
| `0x8C004000` | 9216 MiB |

窗口为 `0x880004000..0xB00004000`。Head = `max(10 GiB/64, 32 MiB)` = 160 MiB，加上 `Layout.Used`（约 220 MiB）仍落在 Mid0 的 761 MiB run 内。loader 写入 64 槽 excluded 表：

| 不可用范围 | 大小 |
| --- | --- |
| `0x8AF900000..0x8B0000000` | 7 MiB |
| `0x8B7F00000..0x8C0000000` | 129 MiB |
| `0xB00000000..0xB00004000` | 16 KiB（窗口尾） |

outside 表此时只剩低 bank 的 4 段（`0x84a00000`、`0xa8000000`、`0xac400000`、`0xe1bb0000` 起）。XNU `arm_vm_outside_init` 要求候选 `base >= gDramBase`、`end <= gPhysBase`，且 2 MiB 对齐后的跨度不超过 4 GiB：`0x84800000..0xF3800000` = 1.734 GiB，通过。`darwinboot-memory-outside-kept` 保留 `0xa6100000:0xf00000`（DBI_Dump）和 `0xd0000000:0x10000`。

预期 `hw.memsize` ≈ 10104 MiB − 16 KiB + 1287.125 MiB ≈ **11391 MiB ≈ 11.12 GiB**。这不是 12 GiB：两个高 bank 空洞（136 MiB）、窗口尾 16 KiB、以及固件保留/低 bank 不可用页不计入。`hardware_qualified` 仍为 false，直到实机启动确认。

窗口上限需要固件补丁 `firmware/patches/0006-darwinboot-window-16g.patch`：pinned `UniXNU/DarwinBoot@5243c68` 的 `DarwinWindowSizeValid` 只接受 ≤ `0x200000000`，大于 8 GiB 会被拒（`EFI_COMPROMISED_DATA`）。该补丁把它提到 16 GiB，与上游 main `1b49280213c0` 一致。

## 检查与构建

在设备仓库根目录运行以下检查。第二条命令用环境变量 `TB710FU_CAPTURE` 指定本机采集的内存范围 JSON。

```sh
python -B firmware/overlay/Platforms/Lenovo/tb710fuPkg/Tools/check-board.py --ram-gib 12
python -B scripts/check-tb710fu-memory-map.py --ram-gib 12 --capture "$TB710FU_CAPTURE"
```

`--capture` 只验证源表中的常规内存条目。若要做更严格的窗口检查，使用 `--live-dts`、`--twrp-dts` 和 `--adt` 指定独立采集的两份 DTS 和实际生成的 ADT；12 GiB 的跨 run 窗口另加 `--window 0x880000000:0x280000000`。`board.toml` 的 `owned_memory_size` 仍是 6 GiB：仓库锁定的 UniXNU `0c1bac3` 生成器上限为 8 GiB，12 GiB 的窗口由本地打包脚本写入 ADT（`rc1_kernel_update.py --adt-window 0x280000000`，记在 `build-receipt.json`）。不能用范围检查的 PASS 代替排除区、窗口外内存或实际 XNU 管理量验证。

已有锁定版本的构建工作区可用 `python3 tools/ci_firmware.py build --ram-gib 12 --lzma`。默认仍为 8 GiB、无 LZMA。12 GiB 的构建和 `collect --ram-gib 12` 使用 `.work/firmware-artifacts/12gb/`。构建脚本会在部署副本中选择内存配置，检查 DSC 的允许改动，并核对实际链接出的 FD 表。原有 UFS 和 LZMA 选项独立生效。两种构建不要共用已应用过补丁的工作树。`.github/workflows/uefi-lzma.yml` 的 `workflow_dispatch` 输入 `ram_gib`、`runner` 用于云端构建 12 GiB 固件。
