# 木质机器狗：当前固件接线与首次通电

更新：2026-12-17。适用于 `53c816b` 的 `wooden-dog-luxiaoban-cam`，板卡为**鹿小班 ESP32-S3 N16R8 CAM（DC-DC 版）**。本页按代码和板卡资料绘制，不代表已接线或已通过实机验收。`H1`、`H2` 是原理图排针编号，不是板子的左右侧；**先核对 PCB 版本及 `IOxx` 丝印，不要凭 USB 接口方向数针**。

- [从零搭建到验收](wooden-crawler-build.md) · [分步 3D 搭建动画](wooden-crawler-build.html) · [孩子看的接线图](wooden-crawler-wiring.html) · [大人核对用的完整接线图（SVG，可打印）](wooden-crawler-wiring.svg)
- [固件构建与遥控操作](../../dsh-service/flashduck-direct/firmware/wooden-dog/README.md) · [板卡资料](https://www.xinlucity.com/?s=resourcedetail/index/id/555.html) · [DC-DC 版板卡原理图](https://testxinlu.oss-cn-beijing.aliyuncs.com/static/upload/file/warehouse/2026/11/09/1794186803420280.pdf)

![木质机器狗接线图：电机、PDM 麦克风和备选 I²S 麦克风](wooden-crawler-wiring.svg)

## 先选台架配置，不把三组线都接上

| 图 | 固件与用途 | 接什么 |
| --- | --- | --- |
| A | 默认版：用 Chromecast BLE 遥控验证一只 TT 电机 | 起步只接 CAM 的电脑 USB；确认 GPIO 波形后再逐步接驱动和电机，不接麦克风 |
| B | 唤醒测试版：`WOODEN_DOG_WAKE=ON`、`WOODEN_DOG_MIC_PDM=ON` | CAM 的电脑 USB + LMD2718＋NS4168 组合板的 **MIC 区** |
| C | 唤醒测试版：`WOODEN_DOG_WAKE=ON`、`WOODEN_DOG_MIC_PDM=OFF` | CAM 的电脑 USB + 独立 INMP441 模块；不与 B 共接 |

B/C 验收时**断开驱动、电机和扬声器**。唤醒固件仍保留 BLE HID 遥控代码，但识别「小白小白」只报 USB 串口事件，不会使能电机或播报。当前独立固件不启用 OV3660 相机、扬声器、Wi-Fi 或舵机；相机 DVP 排线、SPK 信号和喇叭均不接。这替代了曾把 `GPIO14` 画到扬声器 `SDA` 的样机方案。

## A · 默认电机版

| 从哪里接 | 接到哪里 | 说明 |
| --- | --- | --- |
| 电脑 USB | CAM 原生 `USB1`（USB-C） | 原理图中直连 ESP32-S3 `USB_D±`，同一根线提供 5 V 和 USB Serial/JTAG；另一口 `USB2` 连 CH340，不是本固件的默认日志口 |
| CAM `GPIO47`（H2-16） | L9110S `INA` | 3.3 V 逻辑；固件只在这个输入发出最长 1 秒的单向脉冲 |
| CAM `GPIO21`（H2-17） | L9110S `INB` | 3.3 V 逻辑；当前固件一直保持低 |
| 台架独立限流电源正极 | L9110S `VCC` | 电压和限流应按实物驱动板及 TT 电机规格设定，不从 CAM 的 3.3 V 排针取电 |
| 台架独立限流电源负极 | L9110S `GND`，并接 CAM `GND`（H2-20） | 驱动电流直接回独立电源负极；CAM 仅共地作信号参考，不承载电机回流 |
| L9110S 同一通道的两路电机输出 | TT 电机配套 PH2.0 两针插头 | 两根电机线都接驱动输出，不接 GPIO 或系统地 |
| L9110S `INA` 和 `INB` | 各自通过外部下拉接驱动 `GND` | 复位、下载、断电时也应确保两路不漂浮；按实物核对板上是否已有可靠下拉 |

- 板上 **SW2 是 BOOT / IO0，SW1 是 RESET / EN**，不用外接按钮。Chromecast 遥控器走 BLE，不接信号线。
- 预期波形：空闲两路低；驱动时仅 `INA` 拉高，到 1 秒上限或收到停止条件回落。L9110S 与两线 TT 电机具备反转所需的硬件，**这次固件没有实现倒车或转向**。木质连杆能否反向运转是另一项机械验收。
- 接驱动前核对具体模块的输入高电平阈值是否兼容 3.3 V、驱动额定电流，以及 TT 电机的额定电压和启动／堵转电流。旧商品记录的板供电范围是 3.3–5.5 V，**不是该电机的实测规格**。

## B · 现有 LMD2718＋NS4168：只接 PDM 麦克风

| 从哪里接 | 接到哪里 | 说明 |
| --- | --- | --- |
| CAM `GPIO42`（H2-5） | 组合板 **MIC `CLK`** | CAM 输出 PDM 时钟 |
| 组合板 **MIC `DATA`** | CAM `GPIO14`（H1-19） | CAM 的输入；确认数据脚兼容 3.3 V 逻辑 |
| 组合板 `GND` | CAM `GND`（H2-20） | 如果麦克风另用电源，该电源负极也接共地 |
| 电压与电流已核对的匹配电源 | 组合板 `VCC` | 不猜接 3.3 V 或 5 V；供电不明时整块不接，不能只断 `VCC` 却仍给 `CLK` 送信号 |

`GPIO41` 留空。**SPK 区的 `LRCLK`、`BCLK`、`SDA` 和扬声器均不接**；扬声器 `SDA` 不是麦克风的 `DATA`。

## C · 可选 INMP441：标准 I²S 麦克风

| 从哪里接 | 接到哪里 | 说明 |
| --- | --- | --- |
| CAM `3V3`（H1-1） | INMP441 `VDD` / `VCC` | 不接 5 V |
| CAM `GND`（H2-20） | INMP441 `GND` 和 `L/R`（或 `L/R SEL`） | `L/R` 接地，选左声道 |
| CAM `GPIO42`（H2-5） | INMP441 `SCK` / `BCLK` | CAM 输出位时钟 |
| CAM `GPIO41`（H2-6） | INMP441 `WS` / `LRCLK` | CAM 输出字选择时钟 |
| INMP441 `SD` / `DOUT` | CAM `GPIO14`（H1-19） | CAM 输入；使用短线，模块无 `SD` 下拉时按规格在 `SD` 与 `GND` 间接 100 kΩ |

## 上电、换线和装机电源

1. **先只接电脑 USB。** 不接外部 5 V，也不接 L9110S 和电机。用示波器或逻辑分析仪确认上电、复位、下载及停止时两路安全状态，再按固件说明验证遥控触发和断连停机。串口日志不能代替波形。
2. **电机单独验收。** 先加驱动，不插电机；波形和供电确认后，再架空底盘并限流、短时点动。出现机构卡滞、异常电流或重启立即断电。
3. **唤醒单独验收。** 断电后按 B 或 C 接一块麦克风，保持驱动、电机和扬声器脱开。重新接 USB，确认串口出现 `Listening locally for 小白小白`；分别说「小白小白」「小白」「小鸭小鸭」，观察命中、漏识和误报。
4. **装机供电是待验选项。** [候选稳压模块](https://item.taobao.com/item.htm?id=1080054056933&skuId=6130463656903)标称 5 V／3.3 V，Type-C 是充电输入。先核对模块线序、极性、输出电压和带载能力，才能用模块稳压 `5 V` → CAM `5V_IN`（H1-20）、模块 `GND` → CAM `GND`（H2-20）。`5V_IN` 与板上两口 USB 的 VBUS 相通，**接外部 5 V 前拔掉 USB；插 USB 前断开外部 5 V**。裸电芯不直连。电机继续单独限流供电，待整机起步不掉压、不复位，再评估合并供电。

**待上板核对：** PCB 丝印、组合板 MIC 供电及逻辑电平、驱动的电平和带载能力、电机电流、外部下拉、装机供电和机械行程。本图未替代这些检查。
