# 木质机器狗：鹿小班 ESP32-S3 CAM

独立目标 `wooden-dog-luxiaoban-cam`，不替换 `flashduck-cam`。默认版仅验证单个 TT 直流电机的控制路径：不启动 OV3660、I²S、语音、Wi-Fi、Agent 或鸭子的 BLE 控制服务。没有转向、倒车或舵机指令。外接麦克风后可构建本地唤醒测试版；PDM 组合板版本还能在唤醒后通过音频板播放内置「我在」提示音。

[完整搭建文档](../../../../docs/lab/wooden-crawler-build.md) · [分步 3D 搭建动画](../../../../docs/lab/wooden-crawler-build.html) · [完整接线图（SVG）](../../../../docs/lab/wooden-crawler-wiring.svg) · [音频版接线图](../../../../docs/lab/wooden-dog-audio-wiring.svg) · [逐线接线表](../../../../docs/lab/wooden-crawler-wiring.md)。图 A 是默认电机版；唤醒测试按图 B 或 C 二选一；完整音频版用专用 D 图，并断开驱动、电机和存储卡。

## 构建

使用 ESP-IDF **6.0.1**。在本目录执行：

```sh
idf.py -B build -D FLASHDUCK_BOARD=wooden-dog-luxiaoban-cam build
```

目标为 ESP32-S3、16 MiB QIO / 80 MHz Flash、8 MiB OPI PSRAM、USB Serial/JTAG。已识别板的原厂分区表位于 `0x8000`，NVS 为 `0x9000`–`0xefff`，factory 应用位于 `0x10000`、大小 2 MiB。新项目保留同一布局，不需要全片擦除或鸭子配置镜像。刷写前应先确认板卡与串口对应关系、核对 Flash 和安全状态、备份完整 Flash 并验证校验值；其他版次不得套用这块板的分区假设。

## 无负载上电

- 首次刷写和验证只接原生 `USB1`（USB Serial/JTAG）。断开 L9110S 和电机供电，不接外部 5 V。`5V_IN`（H1-20）与板上两口 USB 的 VBUS 相通。
- 板上原理图标注 SW2 = BOOT/IO0，SW1 = RESET/EN。进入下载模式时按住 BOOT、点按 RESET、再松开 BOOT。
- 电机控制候选接线：`GPIO47` → L9110S `INA`，`GPIO21` → `INB`，共地。接驱动前须确认实板针脚、驱动输入对 3.3 V 的兼容性、供电及堵转电流；确保 MCU 复位、下载、断电时驱动两路输入也有可靠外部下拉。不要把电机接到 GPIO 上。
- 用示波器或逻辑分析仪实测两路引脚。固件设计为默认两路低，运行期间只有 `INA` 拉高，每次按住最长 1 秒；松开即停，到时限后回到低。串口启动日志不能替代上电与复位波形验证。

## 遥控操作

1. 电机保持脱开。把兼容的 Chromecast 遥控器置于配对状态，再按住板上 BOOT 2–5 秒（不含 5 秒）并松开，触发本地搜索。仅沿用已验证的型号和绑定校验，不开启通用 BLE 遥控接口。
2. HID 订阅成功后，按住 BOOT 5–9 秒（不含 9 秒）并松开，打开 15 秒测试窗口。先按下并松开一个非停止方向键，发送实际的中立报告。
3. 窗口内按住上键才允许单向行走，每次最长 1 秒；长按不续期、不连发，两次启动至少间隔 500 ms。松开上键立即停止；下键、返回键、BOOT 按下或 HID 断链会停止并解除武装。重连不会自动解除这一限制。

应先完成无负载波形检查，再单独安排电机点动测试。

## 「小白小白」离线唤醒测试版

拔掉 USB 后接线，按实际 PCB 丝印及[鹿小班 DC-DC 版原理图](https://testxinlu.oss-cn-beijing.aliyuncs.com/static/upload/file/warehouse/2026/11/09/1794186803420280.pdf)核对；驱动、电机和扬声器均不接。以下两种麦克风接法二选一，不能共接。

### LMD2718＋NS4168 组合板（当前机器狗）

收音-only 版只接组合板 **MIC** 区：CAM `GPIO42`（H2-5）→ `CLK`，`DATA` → CAM `GPIO14`（H1-19），`GND` → CAM `GND`（H2-20）。接 `VCC` 前核对模块额定电压和电源余量；若另用电源，其负极也共地。收音-only 版的 **SPK** 区 `LRCLK`、`BCLK`、`SDA` 及扬声器全部断开，`GPIO41` 不用。启用 `WOODEN_DOG_WAKE_CUE=ON` 的 PDM 音频版，另外接 **SPK** 区：`GPIO41` → `BCLK`、`GPIO1` → `LRCLK/WS`、`GPIO38` → `SDA/DIN`，喇叭两线接配套 `SPK+ / SPK−`，不接系统 GND。不能把 `SDA` 当作麦克风数据输出，所有电压和数据脚必须兼容 3.3 V 逻辑。

```sh
idf.py -B build-wake -D SDKCONFIG=sdkconfig.wake \
    -D FLASHDUCK_BOARD=wooden-dog-luxiaoban-cam -D WOODEN_DOG_WAKE=ON \
    -D WOODEN_DOG_MIC_PDM=ON -D WOODEN_DOG_WAKE_CUE=ON \
    -D WOODEN_DOG_WAKE_DIAGNOSTICS=ON build
```

唤醒版现在会在识别到「小白小白」后暂停 PDM 收音，在 I2S1 上播放预置的「我在」PCM，然后重新打开收音。音频输出固定为 `BCLK=GPIO41`、`WS=GPIO1`、`DOUT=GPIO38`，使用音频板的播放输入和配套喇叭输出；播放失败会记录日志，唤醒任务仍会尝试恢复收音。默认提示音来自仓库已有的 `direct_prompt_wo_zai.inc`。

若使用 INMP441，`GPIO41` 已经是麦克风 `WS`，会与喇叭 `BCLK` 冲突。因此 INMP441 构建必须显式关闭提示音：

```sh
-D WOODEN_DOG_WAKE_CUE=OFF
```

它仍然可以做纯收音唤醒，但不会驱动这套喇叭播放。

由 I2S0 产生 PDM 时钟，硬件转换为 16 kHz PCM16。诊断版读取同一数据线上的两个时隙，不代表有两个麦克风。电平非零不代表识别成功，需查看 `已唤醒：小白小白` 事件和「我在」是否播放。测试误触发时单独说对照词，避免将混合测试的事件数当成命中率。

### 独立 INMP441（可选，标准 I²S）

| 麦克风 | 鹿小班 CAM |
| --- | --- |
| `VDD` / `VCC` | `3V3`（H1-1），不接 5 V |
| `GND` 和 `L/R` | `GND`（H2-20），选左声道 |
| `SCK` / `BCLK` | `GPIO42`（H2-5） |
| `WS` / `LRCLK` | `GPIO41`（H2-6） |
| `SD` / `DOUT` | `GPIO14`（H1-19，曾列作扬声器候选数据脚，本测试只作麦克风输入） |

若模块没有 `SD` 下拉，按麦克风规格在 `SD` 与 `GND` 间加 100 kΩ 下拉；走短线并按模块规格去耦。原声控套件的小绿板、模拟麦克风或 PDM 麦克风不直接适用这组接线。

```sh
idf.py -B build-wake -D SDKCONFIG=sdkconfig.wake \
    -D FLASHDUCK_BOARD=wooden-dog-luxiaoban-cam -D WOODEN_DOG_WAKE=ON \
    -D WOODEN_DOG_MIC_PDM=OFF -D WOODEN_DOG_WAKE_CUE=OFF \
    -D WOODEN_DOG_WAKE_DIAGNOSTICS=OFF build
```

### 识别行为与验收

始终使用独立构建目录和 `sdkconfig`。本版用 ESP-SR 2.6.2 的中文 MultiNet6 识别单一短语 `xiao bai xiao bai`，不是为该词训练的 WakeNet 模型。`WOODEN_DOG_WAKE_CUE=OFF` 时只在 USB 串口输出 `已唤醒：小白小白`，不落盘、不上传、不播报，也不会使能电机；启用 PDM 播放版时会额外暂停收音并播放「我在」，随后恢复监听；遥控路径不变。

如需排查未唤醒，显式设 `WOODEN_DOG_WAKE_DIAGNOSTICS=ON`。每次启动后的前 180 秒，串口额外显示左右时隙约每秒的平均绝对电平、峰值、左声道削波计数及候选分数，不输出音频样本。只将左声道送入识别器；右声道浮空可能有杂波。分数不是概率百分比，候选也不等于唤醒。恢复普通版时显式设回 `OFF` 并重建。

测试版的[分区表](partitions.wake.csv)保留 NVS 和应用原地址，增加 `0x210000` 起 4 MiB 的模型区。已核对本机备份中该范围原为空白；其他板仍需独立核对。接麦后经确认再刷，同一构建的分区表、应用和 `srmodels.bin` 必须成套写入，不擦 NVS、不全片擦除。回退时恢复默认构建的分区表和应用。

首次验收：只接 USB 和麦克风，确认串口出现 `Listening locally for 小白小白`。分别说「小白小白」「小白」「小鸭小鸭」，再测试安静、普通交谈与不同距离；记录命中、漏识和误报。编译通过不代表真人识别和电气接线已验证。
