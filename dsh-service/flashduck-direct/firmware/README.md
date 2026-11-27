# FlashDuck ESP32-S3 手机直控固件（v1）

目标：FlashDuck ESP32-S3-WROOM-1-N16R8（16 MB Flash、8 MB 八线 PSRAM）。在默认模式下，手机直接连鸭子的密码热点，不需要上游路由器。固件只给 [官方接线定义](https://github.com/FlashCat-Jordan/Flashduck/blob/9d4316e3f1f7ef693be4d62f4b1aa020a3daedf4/firmware/duckclaw/main/board/board_config.h#L16-L22)中的 GPIO7（颈部）输出 PWM。**核对实物与接线后再试，不根据芯片型号推断整块板必然同版。**

本页只描述 `project/` 下的热点／BLE 固件。[场地网关版固件](README-gateway.md) 是另一套工程，使用 `src/`、`install.sh`、`tests/run.py` 和 `make-provisioning.py`；它的角度、密钥和分区配置不能用于本页镜像。

**屏幕适配只针对 FlashDuck CAM 载板**：[厂商 CAM／非 CAM 接线定义](https://github.com/FlashCat-Jordan/Flashduck/blob/9d4316e3f1f7ef693be4d62f4b1aa020a3daedf4/firmware/voice/main/boards/flashduck/config.h)的 CAM 分支使用 ST7789 240×240、MOSI=45、CLK=48、DC=47、RST=1、背光=38（高电平），没有片选。非 CAM 版的 GPIO38 是右脚，不可混刷。构建必须显式选择载板。屏蔽罩的 `N16R8` 只能确认模块和内存，不能确认载板接线。本版屏幕是静态联网说明，不恢复原厂表情、相机或语音。

## 手机操作

1. 未绑定的设备启动 `FlashDuck-xxxxxx` 热点。看鸭子屏幕上的 Wi-Fi 名称，用默认密码 **`66668888`** 加入，再打开屏幕上的 `http://192.168.4.1/`。无需 USB 串口。热点和屏幕共用同一个密码配置；早期测试版留在 NVS 的随机热点密码不再使用。进入 BLE 控制模式后，屏幕显示 BLE 模式，不显示热点密码。
2. 手机选择保留不通互联网的 Wi-Fi 连接，手动打开 `http://192.168.4.1/`。手柄是左、回中、右三个单次命令，不连发。返回受理不等于舵机实际到位。
3. 要改用蓝牙，点击网页「蓝牙配对」，记下 6 位码，并在约 2 分钟内用手机原生 BLE GATT 客户端连接并配对（iPhone 的浏览器不会代你完成配对）。认证绑定成功后设备保存绑定并自动重启；热点失去连接是预期结果。超时不保存新模式，设备重启回热点。
4. 设备重启后，在同一手机的 BLE 客户端重新连接。若客户端缓存着旧连接，断开后重新扫描。只有绑定手机能控制；手机换新或删除系统绑定时，需要在板子**已开机**后按住 `BOOT` 至少 5 秒，松手后回热点重新配对。不要在通电前一直按着 `BOOT`，以免进入 ROM 下载模式；电源开关也不是这个恢复按键。

`66668888` 是便于现场上手的共用 Wi-Fi 密码，不是设备所有者凭证。附近知道它的人也能连接热点并打开手柄或发起绑定，请在有人看管的场地使用。网页显示的 **6 位 BLE 配对码仍然是临时随机码**，不是这个 Wi-Fi 密码。热点启动、屏幕点亮和打开网页都不会给舵机解锁。

## BLE 控制协议

服务 UUID `5b5d1c00-2e0b-4ca5-9d15-4204b791da8e`。配对时如系统没有自动弹出提示，在客户端读取配对特征 `5b5d1c01-2e0b-4ca5-9d15-4204b791da8e`；按系统提示输入网页的 6 位码。设备可能已经重启，所以初次读取不一定来得及返回。控制模式下对特征 `5b5d1c02-2e0b-4ca5-9d15-4204b791da8e` 使用 **Write Request / with response**，按十六进制写**一个字节**：`00` 回中、`01` 左、`02` 右（不是字符串 `"01"`）。控制写请求要求加密、认证、设备绑定及现场解锁。只支持一个控制者，不是蓝牙 HID。

## 构建与离线校准

ESP-IDF **v6.0.1**，在已执行 `export.sh` 的 shell 中，从本目录运行：

```sh
python3 tests/run-hotspot.py
node --test tests/gamepad.test.mjs
idf.py -C project -DFLASHDUCK_BOARD=flashduck-cam build
```

上述命令不会连接开发板。本版通过了主机回归（含热点 → BLE → 热点三帧完整 240×240 RGB565 像素比对）、移动 Chrome 手柄测试、ESP-IDF v6.0.1 的 `esp32s3` 交叉编译和镜像／分区表校验。未刷机；实际屏幕、手机蓝牙配对和 GPIO 波形仍待上板验收。独立镜像有[自己的分区表](project/partitions.csv)；不可假定与板上 Voice、DuckClaw 或某个 OTA 槽布局兼容。**先读取实际分区表并做本机原厂镜像的完整备份，确认可恢复，才考虑刷入。** 不要直接使用旧原型提到的分区偏移或 NVS CSV。此工程不自动擦除、不刷机。

无有效校准时，热点和配对可验证，但绝不输出动作。让舵机断开机械负载，使用本机已实测的脉宽（整数 μs）和实际左右方向，不套用其他舵机的数据：

```sh
python3 make-hotspot-provisioning.py "$PRIVATE_DIR" \
  --left-us "$MEASURED_LEFT_US" --center-us "$MEASURED_CENTER_US" --right-us "$MEASURED_RIGHT_US"
parttool_size=0x6000
python3 "$IDF_PATH/components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py" \
  generate "$PRIVATE_DIR/neck.csv" "$PRIVATE_DIR/neck.bin" "$parttool_size"
```

`neck.bin` 只对应此工程的 **`duck_keys`** 命名分区，不是默认 `nvs`。左、右允许方向反装，只接受 1000–2000 μs，左右差至多 250 μs，中位必须严格在中间。这个范围是固件边界，不是特定舵机的安全阈值。每次上电后先人工确认机构在校准中位，再短按并松开 `BOOT`；按键自身不输出 PWM。第一次授权动作才初始化 GPIO7。转头轨迹分 35 步，每步至少 20 ms，只能暂停后发下一条；动作结束后 PWM 保持末端位置。网络断开不能中断已开始的动作，按键和网页都不是急停；台架应当能立即切断舵机动力。

### 裸板与舵机验收

- 裸板：先核对 CAM 接线。确认圆屏上的 SSID、`66668888` 与网页地址完整可读，手机用屏幕信息就能入网；绑定成功重启后热点关闭，BLE 模式页不再显示密码。实测配对超时、陌生手机被拒、绑定手机重连、长按 BOOT 恢复热点并重新显示入网信息。每次重启都应保持动作锁止。主机测试不能验证实屏的亮度、方向或手机的系统蓝牙配对。
- 不接舵机：用示波器或逻辑分析仪核对授权后的 PWM 只出现在 GPIO7、中心和端点落在本机校准值、其他腿脚／嘴管脚不输出 PWM。应用不控制 ROM 或复位瞬态。
- 最后只接颈部舵机，其他舵机仍物理断开。先短按解锁并请求回中，再低风险验证两端方向和行程。不要用原厂自动动作或走路验收本镜像。
