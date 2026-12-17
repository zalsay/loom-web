# FlashDuck CAM 固件：直连配置与鸭端 DuckClaw AI 模式

目标：FlashDuck ESP32-S3-WROOM-1-N16R8（16 MB Flash、8 MB 八线 PSRAM）。在默认模式下，手机直接连鸭子的密码热点，不需要上游路由器。固件只为已校准并解锁后的动作使用 [官方 CAM 接线定义](https://github.com/FlashCat-Jordan/Flashduck/blob/9d4316e3f1f7ef693be4d62f4b1aa020a3daedf4/firmware/duckclaw/main/board/board_config.h#L16-L22)中的五个舵机脚：GPIO5/43/6/44（左右腿、左右脚）和 GPIO7（颈部）；GPIO4（嘴巴）不输出 PWM。**核对实物与接线后再试，不根据芯片型号推断整块板必然同版。**

本页描述 `project/` 的双模式固件。[场地网关版固件](README-gateway.md) 是另一套工程，使用 `src/`、`install.sh`、`tests/run.py` 和 `make-provisioning.py`；它的角度、密钥和分区配置不能用于本页镜像。

**屏幕适配只针对 FlashDuck CAM 载板**：[厂商 CAM／非 CAM 接线定义](https://github.com/FlashCat-Jordan/Flashduck/blob/9d4316e3f1f7ef693be4d62f4b1aa020a3daedf4/firmware/voice/main/boards/flashduck/config.h)的 CAM 分支使用 ST7789 240×240、MOSI=45、CLK=48、DC=47、RST=1、背光=38（高电平），没有片选。非 CAM 版的 GPIO38 是右脚，不可混刷。构建必须显式选择载板。屏蔽罩的 `N16R8` 只能确认模块和内存，不能确认载板接线。这不是小智语音固件；不启用摄像头或自主运动。扬声器只在唤醒应答、音量提示或对话播报时启用。

## 进入配置模式并连接 Wi-Fi

首次开机进入**配置模式**，不开麦克风、不监听语音。之后断电再开机，会恢复上次选定的模式；主动切回配置，或因固件崩溃、看门狗等异常复位进入配置后，会留在配置模式，直到手动切回 AI。进入 **AI 模式**后，说 **「小鸭小鸭」**；设备离线播放 **「我在」**，屏幕显示 `SAY COMMAND` 时再开口。说 **「开启配置模式」** 会离线重启，返回直连热点；说 **「增大音量」** 或 **「减小音量」** 会离线调整一档扬声器音量，并立即播报「当前音量百分之……」，不上传这段录音。每档 10 个百分点，范围 5%–95%，重启恢复到 55%。到达上限或下限时仍播报实际值；为避免低档太轻听不清，仅这句确认播报最低用 25% 档的增益。「我在」和 AI 播报仍按实际设置播放。要连续调几档，等播报结束后重新唤醒。说其他话则在联网时尝试发起一轮 AI 语音请求；模型服务只受理已绑定且符合计费准入的设备。没先唤醒时，直接说这些控制口令不会执行。

1. 用手机连接圆屏上显示的 `FlashDuck-xxxxxx` 热点，输入固定的热点密码 `66668888`。
2. 手机提示无互联网时保留连接，打开 `http://192.168.4.1/`。如果「已保存的 Wi-Fi」里有要用的网络，不用再输密码。新增网络或更新密码时，填写 2.4 GHz Wi-Fi 的 SSID 和密码（WPA2 或兼容个人加密，密码为 8–63 个可打印 ASCII 字符），点击「保存 Wi-Fi」。最多保存 8 个，同名网络更新原密码，不覆盖其他网络。保存不会重启，也不验证能否连上路由器。热点使用公开的固定密码，配置页是本地 HTTP；请在可信环境中使用。
3. 从「已保存的 Wi-Fi」选择一个，再点击「切换到 AI 模式」。热点会随重启关闭，鸭子用选定的网络连接路由器。重回配置模式或断电后，列表和上次用于切换的选择仍在。连不上时，用上面的离线语音或长按 BOOT 返回配置模式，再换网络或改密码。

| 模式 | 板上行为 |
| --- | --- |
| **配置模式（直连）** | 开 `FlashDuck-xxxxxx`，圆屏显示 SSID、固定密码和配置页 `http://192.168.4.1/`。不开麦克风；配置页同时保留左／中／右手柄。只有逐台校准并在现场确认居中、短按后松开 BOOT 才允许转头；网页不是急停入口。 |
| **AI 模式** | 关闭热点和网页手柄；路由器 Wi-Fi 与 `FlashDuck` BLE 遥控服务同时运行。可用唤醒词、物理 USB 或已授权 BLE 遥控器发起对话。DuckClaw 在板上运行，只将对话请求通过 HTTPS 发给已配置的模型服务。只有遥控动作入口能请求舵机 PWM，Agent 不控制电机。 |
| **Pad 模式（预留）** | 当前不可选择。AI 模式的 BLE 遥控不切换到 Pad 模式，也不继承旧 BLE 授权。 |

切到不同模式时拒绝新动作，等在途颈部轨迹或已受理步态（含其回正）结束后软件重启，交接网络和控制权。唤醒词与已在本地识别的配置口令不上传、不落盘。本地提示音播报时暂停麦克风；「我在」播完且屏幕提示后有 8 秒开始说话，只收一段短语音（包括结尾停顿，最多 4 秒）。没开口、只有短噪声或持续说到超时则丢弃，不请求 AI。普通提问会在本地判定结束后发给已配置的模型；本地口令有漏识或误识的可能。USB 的显式 `listen`/`talk` 入口仍可用。口令不是身份认证；串口的候选 ID、活动标志和分数仅供调试，不是置信度百分比。语音不可用时，在 AI 模式**长按 BOOT 五秒再松开**即可返回，不清除配置；普通断电重开不会切换模式。

## AI 模式蓝牙遥控器

1. 进入 **AI 模式**。首次登记遥控器，按住 BOOT **至少 2 秒、不满 5 秒**再松开。圆屏显示 `BLE PAIR`、**6 位数字**（可能有前导 `0`）及 **5 分钟**倒计时。5 秒或更久会回到配置模式，不会打开蓝牙配对。
2. 遥控器作为 BLE 中心设备扫描 `FlashDuck`，按下表的服务 UUID 选中目标，再使用系统配对界面输入屏幕数字。配对要求 LE Secure Connections、MITM 和持久密钥。登记完成后鸭端会断开一次；用同一遥控器重连再下发指令。只有一个已登记的遥控器可控制，断电保留，不接受自动换绑或重新配对。蓝牙登记与网页的 **4 位**云绑定独立；不需要清除或重做 Wi-Fi、旧 BLE 记录或网页绑定。手机如果忘记了系统蓝牙配对，本版不提供换绑流程；切回热点不会清除登记。
3. **只用语音**不需要舵机校准。**发动作**前请逐台校准、现场把颈部确认在中位，然后短按并松开 BOOT 解锁，每次开机重复。动作可以不联网执行；语音需 Wi-Fi 已就绪，模型请求需云端绑定与计费准入。

主服务 UUID：`5b5d1c00-2e0b-4ca5-9d15-4204b791da8e`。下表 `01`～`04` 指 UUID 首段末尾两位，其他字符不变。

| 特征 | 操作与数据 |
| --- | --- |
| `01` | 认证读；返回单字节 `0x01`，可请求系统建立认证链路；不会返回配对码，不是位置查询。 |
| `02` | 带响应写；单字节 `0x00` 回中、`0x01` 向左、`0x02` 向右（历史颈部定位）；扩展值 `0x03` 前进、`0x04` 后退、`0x05` 左转、`0x06` 右转，各执行一个步行／转向周期并自动回正。不是原厂 App 的整套配对或协议。 |
| `03` | 带响应写；准确一个字节 `0x01`，用鸭端麦克风启动一轮对话（无需说唤醒词）。不是从遥控器上传录音，也不是按住说话协议或离线配置口令。 |
| `04` | 带响应写；最多 128 字节、不含结尾 NUL 的 JSON 对象。用一个 ATT Write Request 发送；协商 ATT MTU 至少为负载长度加 3，例如全长 128 字节需 MTU ≥131。 |

`04` 支持 [原厂 DuckClaw 动作](https://github.com/FlashCat-Jordan/Flashduck/blob/9d4316e3f1f7ef693be4d62f4b1aa020a3daedf4/firmware/duckclaw/main/tools/tool_otto.c)的颈部子集，以及 [原厂 Voice 宽站距步行／转向](https://github.com/FlashCat-Jordan/Flashduck/blob/9d4316e3f1f7ef693be4d62f4b1aa020a3daedf4/firmware/voice/main/boards/flashduck/flashduck_movements.cc)的四个方向：

| JSON 示例 | CAM 动作 |
| --- | --- |
| `{"action":"head_turn","direction":-1}` | `-1` 右转；`0` 或 `1` 左转（省略默认 `1`）；随后回中。 |
| `{"action":"head_shake","steps":3}` | 回中 → 左右交替 `steps` 次 → 回中；`steps` 为 1–10 的整数，省略默认 3。 |
| `{"action":"look_around"}` | 中 → 左 → 中 → 右 → 中；不是视觉识别。 |
| `{"action":"home"}` | 仅颈部回中；`center`、`left`、`right` 也可作为单段定位命令。 |
| `{"action":"walk","steps":3,"direction":1}` | 前进 `steps` 个周期；`steps` 1–10，`direction` 为 `-1`/`0`/`1`，省略默认 3 和 `1`。 |
| `{"action":"walk_backward","steps":3}` | 后退 `steps` 个周期；`steps` 1–10，不接受 `direction` 字段。 |
| `{"action":"turn","steps":3,"direction":-1}` | 右转（`-1`）或左转（非负）；`steps` 1–5。 |
| `{"action":"stop"}` | 请求中断当前步态并沿 1.2 秒回正斜坡回到腿脚 90°、颈 135°。 |

颈部命令只写 GPIO7，仍是每段 35 步、每步至少 20 ms 的校准轨迹。步行/转向命令使用四个腿脚舵机和颈部：固定 `hip_offset=25`、`hip_amp=44`、`foot_amp=34`、`phase_deg=108`、周期 600 ms、头摆 24°，每 30 ms 采样，输出前做 700°/s 限速，执行后按原厂 `Home` 用 1.2 秒余弦缓动回正；步数上限与当前原厂命名动作一致（步行 1–10、转向 1–5），腿脚和颈部都要求逐台校准。相位每个命令从 0 开始，不复用跨命令相位。以上公式按锁定提交 `9d4316e3` 的 Voice 实现；当前原厂主页只改了默认值，不改变振荡公式。原厂代码为 MIT（[仓库 LICENSE](https://github.com/FlashCat-Jordan/Flashduck/blob/9d4316e3f1f7ef693be4d62f4b1aa020a3daedf4/LICENSE)），本工程是独立 C 实现。

`speed`、未知动作、额外或重复字段及不匹配的参数均拒绝。动作和语音各只有一个受理槽；同类忙时返回错误，不排队，也不自动重发。**写成功仅表示占到了槽**，不是对话完成、舵机到位或物理测量。`stop` 只要求步态退出并回正，不会取消正在进行的颈部轨迹；它不是断电急停。连接丢失、返回配置或按键都不是急停；结果未知时不要自动补发，先现场核实。

上台架先断开所有舵机：检查 AP 模式无 BLE，AI 中验证陌生手柄、配对超时、断开重连及断电保留；同时维持 Wi-Fi 完成一次 BLE 发起的录音与播报，并检查与唤醒词、USB 争用。未解锁时所有电机脚都应无 PWM。先只接颈轴测范围，再断开其他舵机、逐台接入腿脚并核对校准中位、端点、方向和步态。固件编译和主机测试不能替代这些项目。

### 用语音连接 Chromecast 遥控器

配对成功后，FlashDuck 在下次启动进入 AI 模式或失去蓝牙连接后，会尝试用**原来保存的配对**重连同一只遥控器。平时不用再说「连接遥控器」，也不用按 Home + Back；遥控器休眠时可以短按普通键唤醒。自动重连失败不会清除密钥或新建配对；遥控器不在附近时，重试间隔逐步延长，最长约一分钟。已有 FlashDuck 控制端或登记窗口时，先等它结束。恢复加密后重新发现 HID，方向键和 ATVV 仍以各自的就绪日志为准。

AI 主界面常驻显示 Chromecast 遥控器的蓝牙状态：`REMOTE OFFLINE`（未连接或等待重试）、`REMOTE CONNECTING`（正在连接）、`REMOTE CONNECTED`（加密连接和 HID 验证已完成）。自动重连和断开只更新这一行，不挡住方向键提示或 AI 对话状态。手动搜索、配对和验证码页面仍可单独显示。

首次配对，或需要重建已失效的配对时，在 AI 模式说「小鸭小鸭」，等「我在」播完、圆屏显示 `SAY COMMAND` 后，说「连接遥控器」。鸭端离线识别这条命令，不上传这段录音。

圆屏显示 `SEARCHING` 时，同时按住 Chromecast 遥控器的 **Home（主页）+ Back（返回）**。每次最多扫描 15 秒，查找可连接且广播完整名称 `Chromecast Remote` 的设备。发现后显示 `CONNECTING`（连接最长 10 秒）；验证标准 BLE HID 服务后显示 `PAIRING`。验证和配对合计最长 15 秒。建立加密连接且配对密钥保存成功后才显示 `REMOTE CONNECTED`。

`NOT FOUND` 表示没有匹配的可连接广播；`SEARCH ERROR`、`CONNECT ERROR`、`PAIR ERROR` 分别对应扫描、连接或 HID 验证、加密或密钥保存失败。`REMOTE BUSY` 表示 FlashDuck 控制端已连接或正处于登记窗口；请先断开控制端或等窗口关闭。手动配对的失败结果显示约 10 秒；成功后直接返回带 `REMOTE CONNECTED` 的 AI 主界面。在没有 FlashDuck 控制端占用的情况下，每次说口令都会先断开现有 Chromecast 连接（如有），仅清除本机已确认属于 Chromecast 的旧配对密钥，再扫描并重新配对。每次都需要让遥控器重新进入配对模式；不会清除 FlashDuck 控制端或其他未知设备的记录。

标准固件的 Chromecast 配对只接受 128 位 LE Secure Connections（Just Works，无数字比对）。广播名称和 PnP 产品信息不是身份认证；配对时只让手边这一只遥控器进入配对模式。配对与 FlashDuck 控制端身份分开保存；在发现和握手期间暂停控制端广播，结束后恢复。`REMOTE CONNECTED` 表示配对密钥已经保存，不表示方向键或语音已经就绪。

本机清理旧密钥不会清除遥控器自己保存的配对。若在 `PAIRING` 后显示 `PAIR ERROR`，串口的 `Chromecast disconnected during setup` 可区分断线与本机存储失败。`reason=531`（HCI `0x13`）只表示对端结束连接。对当前实测的遥控器，诊断记录显示 FlashDuck 请求 Secure Connections（`auth=0x09`），遥控器的响应没有设置 SC 位（`auth=0x05`），FlashDuck 因安全要求不符发出 SMP `Pairing Failed`（`0x03`），随后对端断开。这次失败发生在密钥保存之前；清理旧密钥不能解决这次协商不兼容。

对这只响应未设置 SC 位的 G9N9N 兼容遥控器，可用 `-DFLASHDUCK_CHROMECAST_LEGACY=ON` 构建测试版。请另用构建目录，并用 `-DSDKCONFIG=<新目录>/sdkconfig` 指定尚未生成的配置；不要复用标准版配置。该选项默认关闭。测试版仍在请求中提供 Secure Connections；只有鸭端主动连接的 Chromecast 可以协商到 128 位 Legacy Just Works，并须验证 HID 服务、加密和密钥写入，才显示 `REMOTE CONNECTED`。Legacy Just Works 比 Secure Connections 弱；不要把兼容版作为默认固件。FlashDuck 控制端仍要求经身份认证的 Secure Connections 和已授权身份。首个兼容镜像中，ESP-IDF 的隐私模块在启动时重置了应用的 NimBLE 存储回调，留下了没有归属标记的旧配对记录。修订版在每次初始化时重新安装回调，并在主机同步后核验；仍拒绝自动删除归属不明的记录。在这块 CAM 上，只读核对确认旧记录属于同一只 G9N9N 后，经授权用单板恢复镜像补写其归属标记。实机已通过首次配对、同次开机连续重配和重启后重配；每次均确认了新的 Legacy Just Works 密钥交换及保存。单板恢复逻辑不纳入普通兼容版；该板未找到原 FlashDuck BLE 控制端的授权标记，未验证免登记重连。

需要排查其他遥控器时，可在 CMake 显式设置 `-DFLASHDUCK_CHROMECAST_SMP_TRACE=ON`。该诊断选项默认关闭，只记录 Chromecast 配对阶段的 SMP 操作码、协商字段和失败原因，不输出密码、密钥或配对数据包的载荷。关闭时设为 `OFF`，避免复用构建目录时沿用诊断设置。

实机验收时，第一次配对以 `REMOTE CONNECTED` 和串口 `Chromecast HID link bonded using Legacy Just Works`（标准版为 `encrypted and bonded using Secure Connections`）为准。保持连接，再说一次口令，应先出现 `Chromecast old bond cleared; starting fresh pairing`，再进入扫描；按 Home + Back 后须再次完成密钥交换并显示 `REMOTE CONNECTED`。配对成功后重启到 AI 模式，**不要发配对口令，也不要按 Home + Back**。保持舵机断开且不按 BOOT；遥控器休眠时短按普通键唤醒，确认串口出现 `Chromecast HID link restored using saved bond`、方向键与 `Chromecast ATVV ready` 就绪日志，随后短按上键确认本次连接的输入生效。再让遥控器断线一次，验证它恢复可用后能重连。最后用原 FlashDuck 控制端重连，不重新登记，验证控制仍可用。如果看到 `unowned stored keys`，停止该项验收；不要擦除 NVS，也不要仅凭广播名称删除记录。

### G9N9N 兼容遥控器：方向和语音键

- **方向键**：仅当设备报告 `18D1:9450`、HID 版本 `0x011B`，并发现唯一匹配的 HID Input Report #2 后启用。等串口出现 `Chromecast HID direction reports ready`，先按下并松开一次方向键建立松手状态。左／右各发一次已校准的颈部定位，长按不连发；上键请求前进，下键请求后退，确认键不驱动舵机。四个方向现在都执行上文同一套宽站距步态：上键前进、下键后退、左键左转、右键右转，每个受理的按下执行一个 `walk`/`turn` 周期并自动回正；未完成腿脚校准时只报告 `drive disabled`，不会输出动力。按下只请求一次，长按不连发，松手、切换方向、报告截断或断连会请求中断并回正；停车后至少等 250 ms 且重新按下才可再次启动。步态受理和腿脚校准都要求 AI 模式、BOOT 解锁、无故障且空闲。动作忙、未解锁或有故障时不排队，松手不会手动回中，断连不是急停。
- **语音键**：等串口出现 `Chromecast ATVV ready` 后，按住语音键，对**遥控器上的麦克风**说话，再松开。鸭端在收到物理键的录音开始和停止信号后，把最多 4 秒远端录音交给现有语音服务；这段音频不是离线口令，会按正常语音对话路径发送。尽量留出按键后的启动时间再说话；没收到足够音频、10 秒内未收到停止、断连、离线或语音槽忙时不提交或排队。不会因为只收到搜索信号或远端无音频而改用板载麦克风。
- **LCD**：显示 `UP`、`DOWN`、`LEFT`、`RIGHT`、`VOICE`；收录遥控音频时显示 `Listening`，发送后等待回复时显示 `Thinking`，实际播放 PCM 时显示 `Speaking`。状态结束后回到原界面；语音回合失败显示 `Please retry`。
- **打断与重播**：播报时，已订阅的 HID Consumer 按键或 ATVV 物理语音键的新按下只停止播报，不发起动作、录音或重播；清除按键提示并回到原界面。松开后再按返回键（HID AC Back `0x0224`），从头播放最近一次收到的完整 AI PCM，不联网、不追加历史。缓存仅在 RAM，重启清空。返回键的实机报告仍需确认；红外、仅在遥控器本地处理或未订阅的按键不在范围内。

实机先把舵机负载断开，检查四个方向的串口日志、未解锁不动作、长按不连发、重配清掉旧报告，再按颈轴和腿脚台架步骤逐台接入。语音可把遥控器带离鸭端、在遥控器旁说一句易识别的话。`Chromecast remote microphone submitted` 只表示鸭端语音流程接收了录音，不表示请求成功。播报结束看 `duck.tts: finished` 并核对实际回复；失败看 `duck.error: Voice turn` 和 HTTP 状态。板端记录 `HTTP 0` 时，手上没有可用的 HTTP 失败码，不能仅凭它定位服务端模型。另试短按、断连中断和忙时拒绝。

未接舵机、未按 BOOT 时，可以先验收输入：每次连接后先按下、松开一次方向键，再间隔约一秒逐个短按。未完成舵机校准时，四个方向应分别显示 `up/forward (drive disabled)`、`down/backward (drive disabled)`、`left/turn-left (drive disabled)`、`right/turn-right (drive disabled)`；确认键不应开启录音或动作。重新配对后同样先松手再试。动作受理日志不能代替舵机脚波形或实际步态验收；恢复原控制端连接也不能用重新登记代替。

针对已收到 HTTP 502 的这块 CAM，复测语音无需为了后端诊断重刷或重新绑定。先等保存配对自动重连；仅在需要恢复失效的配对时才按原流程重新配对。保持舵机断开，不按 BOOT；等 `Chromecast ATVV ready` 后，手动按住语音键，对遥控器说一个不含个人信息的短问题，松开后只等这一轮。**实际听到对应回答**且出现 `duck.tts: finished` 才通过；如果仍是 `HTTP 502`，先停下，不用重按来碰运气。只记录带时区的测试时刻、采样数、HTTP 失败码或播放完成标记、是否听到回答，不转发完整串口输出（成功时可能有转录和答复正文）。

首轮兼容版实机已确认旧 G9N9N 配对按原流程重建、四个方向均收到、未解锁时左右动作未受理；ATVV 协商到 247 字节帧，收到并提交了 41,728 个实际音频采样（约 2.61 秒）。第二轮又提交 26,624 个采样，板端在发 HTTPS 前报 `Opus frame geometry rejected`：ESP32-S3 的编码库需要 190 字节本地输出缓冲，旧实现把它错当成最多 127 字节的实际上传包。分开检查缓冲容量与实际包长后，第三轮提交 53,248 个采样，设备在首次编码期间崩溃并按保护逻辑进入配置模式。实刷 ELF 显示 Opus/SILK 路径一个固定栈帧就占 9,520 字节，与调用者叠加已超过原语音任务的 12 KiB。将整个 DR01 任务加到 40 KiB 的试验镜像未再崩溃，但在收到 30,720 个采样后因内部栈分配失败而没发出请求。改为只给 Opus 编码分配独立的 40 KiB PSRAM 栈后，实机把 26,112 个遥控器采样（加静音尾部）编码为 6,164 字节，编码栈最少还剩 19,656 字节，上传栈最少还剩 3,144 字节。随后 `mbedtls_ssl_setup` 报 `-0x008D`（内存不足）；这一轮也还没发出 HTTP 请求。将软件 mbedTLS 的动态分配改到 PSRAM 后，保持原 TLS 记录长度和证书验证，上传和播报仍在内部栈上。实机提交 38,144 个遥控器采样，编码为 6,164 字节，完成经验证的 HTTPS，并于 2026-12-05 21:04:24（北京时间）收到实际 HTTP 502；编码栈最少还剩 19,576 字节，上传栈最少还剩 1,372 字节。同一时刻的生产 `model-request` 日志确认别名 `duck` 的上游响应为 `status=incomplete`，只有 `reasoning`，有 `incomplete_details` 且没有 `error`。没有可播报的回答；服务在模型响应校验阶段返回 `voice_model_failed`（HTTP 502），未进入 TTS。生产日志未记录未完成的具体原因；固定的 384 输出 token 上限可能被推理用完，但尚未证实。不自动重试。实机正常回复和播报、校准后的物理颈轴动作仍待验收。

## 在网页绑定 FlashDuck CAM

1. 按上一节在设备直连页保存 Wi-Fi。不用配置模型别名或用户令牌。
2. 切换到 AI 模式，说「小鸭小鸭」，听到「我在」并看到 `SAY COMMAND` 后，说「绑定设备」。这条口令在板端识别，不上传录音；设备离线播报「开始绑定」。开机不会自动申请绑定码。
3. 登录 ai-edu，在「我的设备」选择 FlashDuck CAM，原样输入屏幕上的 **4 位数字**（含可能的前导 `0`）。新码有效期为 3 分钟，屏幕显示剩余时间；超时未绑定则自动更换。设备查到已绑定后短暂显示 `PAIRED`，并停止轮换。
4. 断网时屏幕隐藏旧码并显示 `PAIR WIFI`；联网后自动继续。`PAIR RETRY` 表示请求失败，设备会退避重试。网页解绑后重新说「绑定设备」即可开始；长按 BOOT 五秒再松开仍回到配置模式。

绑定成功后，无需重启或另行配置，即可用 USB `chat`、`talk` 或唤醒后提问。模型服务在收到请求时查询当前绑定，并按绑定账号校验权限与计费；解绑后，新请求不再使用原账号。绑定不向设备下发新凭据，也不依赖 `pi-runtime`。板端在联网后生成一次随机设备密钥，存入默认 `nvs` 的 `duck_pairing/board_key`；配对与模型请求使用同一密钥，服务端绑定记录只保留 SHA-256 标识。固件不在日志、USB 或屏幕显示密钥或账号。升级要保留默认 `nvs`，不要在不同设备之间复制它；清除它会生成一个全新的设备身份，旧设备记录需在原账号手动解绑。

## 可选私有配置

网页只保存 Wi-Fi，不读写模型别名、用户令牌、设备绑定身份或舵机校准。网络列表与选择保存在鸭子的独立 NVS 记录中；升级后原先保存的单个网络会作为第一个选项出现。如果从未从网页保存，则兼容私有镜像中的 Wi-Fi。网页只显示网络名称，不回显密码。如需配置备用 Wi-Fi，或启用独立转写和播报，可用以下方式生成私有配置。以下在私有的本机目录内生成配置，**不会刷写、连接设备或调用模型**。不要在聊天、Git 或命令行参数中粘贴真实密码或用户令牌。

```sh
umask 077
python3 make-agent-config.py "$PRIVATE_AGENT_DIR"  # 新目录；交互输入 Wi-Fi，可选 edu-api 用户令牌
python3 "$IDF_PATH/components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py" \
  generate "$PRIVATE_AGENT_DIR/agent.csv" "$PRIVATE_AGENT_DIR/agent.bin" 0x6000
```

私有 `agent.bin` 仅适用于本工程的 **`duck_agent`** 命名分区（`0xe20000`，24 KiB），不是 `nvs` 或 `duck_keys`，不随公共固件提供。升级需校验目标板、备份和实际分区表；不得全擦。配置为明文，不要分享 CSV、BIN 或整片备份。`--wifi-only` 跳过可选的 `edu-api` 用户令牌，绑定后仍可对话。固件始终发送模型别名 `duck`，不读取或改写旧私有配置中的 `alias`。旧私有镜像里的 `mr_token` 及其他旧模型凭据均不读取。只有 USB `listen`（独立转写后交给 Agent）和 `speak`（单独播报）需要 `edu_token`（用户 access token，audience 包含 `edu-api`）。模型请求不会发送这个令牌。生成工具只预检格式、audience 和过期时间；签名和权限由服务端校验。过期后通过可信登录端更新私有配置，不把 refresh token 下发到设备。

AI 模式的屏幕显示 `NEED CONFIG`（缺少有效的 Wi-Fi 配置）、`CONNECTING`（等待网络）或 `SAY WAKE`（可尝试发起对话），出错会显示 `ERROR`。用物理 USB Serial/JTAG 串口 115200 输入 `chat 你好` 并换行。应用不监听 LAN 聊天端口、不从 USB 打印密钥；仅开放只读 `device_status` 工具。`SAY WAKE` 不保证服务商配额、模型授权或一次请求一定成功。

### PiE 接口与明确的一轮录音

固定公网域名为 `https://pie.meetlife.com.cn`。设备不访问 `module-gateway` 内网，不连接会自动调用家庭 Pi 的小智 WebSocket。固件只申请并显示 CAM 绑定码，由已登录的网页确认；不创建或核销小 π 的语音绑定码。

| 操作 | 公网 POST 路径 | 契约 |
| --- | --- | --- |
| ASR-only | `/pi-api/api/asr/transcriptions` | `Authorization: Bearer <edu_token>`、本轮 UUID，multipart 字段 `audio`（16 kHz 单声道 PCM16 WAV）、`language=zh`、`response_format=json`；取根字段 `text`。这是 **edu-api 新增** 的受保护路由；实际转写在 `model-request` 执行，不依赖 `pi-runtime`，不发起 Pi 对话。 |
| 模型推理 | `/model-request/v1/responses` | `Authorization: FlashDuck <设备密钥>`、每个独立模型步骤一个 `Idempotency-Key`；首次请求和工具续轮均发送 `model: "duck"`、`input` 和 `stream:false`。按 `output[]` 的文本／函数调用解析，工具在鸭端执行，后续用同一 `call_id` 提交工具结果。 |
| TTS | `/pi-api/api/tts/mimo` | `Authorization: Bearer <edu_token>`、JSON `text`。SSE `choices[0].delta.audio.data` 是 Base64 的 24 kHz 单声道 PCM16，不是 WAV；设备解码、重采样后播放。 |
| 一次语音对话（唤醒后提问或 `talk`） | `/model-request/v1/responses` | 首次请求和每次续轮均用同一 `Authorization: FlashDuck <设备密钥>`，每个步骤使用新的小写 UUIDv4 `Idempotency-Key`。首次请求和工具续轮均发送 `audio_model: "duck"`。首次请求额外发送 `audio_format: "opus"` 和 `audio`：16 kHz 单声道、60 ms、12 kbps CBR 的 Opus 包，按 `[大端 uint16 长度][包]` 串联后整体 Base64；`input` 最多六条历史。工具续轮用 `audio_continuation` 替换 `audio`，且不再带 `audio_format`，附上原样模型输出项及匹配 `call_id` 的工具结果。每步发送 `Accept: text/event-stream; profile=flashduck-voice-v1`，请求体保持 `stream:false`。先验证 `meta`（模型 JSON、转写、续轮凭据），工具步直接等待 `done`；最终步逐块接收 `audio`（每块 Base64 解码后 2–3072 字节，24 kHz 单声道 PCM16LE，合计最多 14400000 字节（180 秒；流式播放，不要求整段驻留内存））。`done` 和完整 HTTP 结束缺一不可。 |

Responses 的设备密钥格式为 64 个小写十六进制字符。固件不发送用户 ID 请求头，不回退到用户令牌。

在 AI 模式下用 USB 串口发送一条命令并换行：

- `chat 你好`：文字 → 板上 Agent → 文字，不自动录音或播报。
- `listen`（需 `edu_token`）：开始约 4 秒录音，转写成功后交给本板 Agent，以绑定身份发起文字模型请求。
- `talk`：录音约 4 秒。使用同一 DuckClaw 上下文、Responses 路径和板上只读 `device_status`；一轮最多三个模型步骤，最多在板上执行两次工具。录完后编码为 Opus 一次上传，无边录边传。首个有效音频块到达后申请扬声器，网络接收与播放分两个任务。接收端将 24 kHz 单声道 PCM16 写入 PSRAM 环形缓冲（96,000 字节，最多 2 秒），播报端预存 320 ms 音频后跨块连续重采样到 16 kHz。短句不足 320 ms 时，收到 `done` 并确认 HTTP 正常结束后直接播完。队列满时接收端等待，不丢样本；队列耗尽超过约 45 ms 后重新预存，避免零星小块造成连续停顿。播放期间暂停板载麦克风和唤醒／口令识别；结束后恢复。USB 发起的 `talk` 播完或被正常打断后输出 `duck.transcript:` 和 `duck.reply:`；唤醒或遥控器发起的对话不在串口输出转写或回复。不调用独立 ASR／TTS。
- `speak`（需 `edu_token`）：用独立 TTS 单独播报最近成功一轮的文字回复（包括完成或正常打断的 USB `talk`），不重做转写或模型推理。开启新一轮会清除旧的可播报回复。

唤醒后提问、`chat`、`listen` 和 `talk` 共用最近六条 RAM 消息，重启后清零。流式播报期间按键可停止发声，但仍接收剩余音频；只有响应正常结束，且播放完成或正常按键停止、扬声器成功释放，才写入本轮转写和回复。重播缓存按需在 PSRAM 中增长，内存不足时保留实时播放、放弃本次重播。`error`、截断、缺失 `done` 或播放失败都不提交历史或残缺音频。每步等待响应头最多约 85 秒，SSE 单次等待读取最多 20 秒（涵盖合成间隔），每步总计最多约 95 秒。失败不重试，不回退到文字 Responses 或独立 ASR／TTS。

一次只允许一个回合，忙时不排队。对 Responses，`401` 表示设备授权被拒，请检查固件与服务的协议版本；`403` 请检查设备绑定、权限或计费准入；`503` 是授权依赖或推理服务暂不可用。修复或重新绑定后可手动发起新一轮，无需重启；固件不缓存准入结果或自动重发。独立 ASR/TTS 的 `401` 则应检查 `edu_token`。`409` 表示请求可能已受理，不应自动重发。若旧版服务返回 `model is required`，表示尚未启用语音 Responses 契约，这一请求不会被当作文字模型请求。一个 ReAct 回合可能包含多个独立计费的模型步骤。服务端 ASR、用量保护及部署步骤见配套 `ai-education` 仓库的 `docs/device-voice-responses-api.md`。

`Wake voice turn: queued` 表示首问已交给本地语音任务；`duck.ai: chat` 仅表示设备已进入在线 AI 模式，不代表云端语音可用。若入队后收到 `406 voice_binary_accept_required`，应先核对公网入口实际指向的 `model-request` 版本，以及该实例收到的 `Accept` 是否与上表完全一致，不要先清除 Wi-Fi 或重新绑定。无需使用设备密钥即可做一个路由对照：对公网 Responses 路径发送空 JSON 对象，不带 `Authorization`，分别使用 `application/octet-stream`、`text/event-stream; profile=flashduck-voice-v1` 和 `application/json`。当前后端的三个请求均返回 `401`，但前两种应同时出现 `Cache-Control: no-store, no-transform` 和 `X-Content-Type-Options: nosniff`。只有二进制请求带这两个头，说明公网入口仍在按旧协议转发；还需结合线上版本和代理转发情况确定原因。这个对照不验证绑定、推理或播报。

上游代码来源、固定版本、改动及 CC BY-NC-SA 4.0 许可见 [DuckClaw 来源记录](project/components/duck_agent_port/PROVENANCE.md)。商业部署需另行确认授权；ESP-SR 模型、依赖和推理服务也有各自条款。

## 2026-12-12 流式语音发布记录

- 北京时间 11:50，生产 `model-request` 已切换至提交 `3e3961c54e9b532c633e6b8c96974602f073b839`，支持已绑定 CAM 的 Opus 上传和 SSE 播放。旧 DR01 仍可用。生产二进制 SHA-256 为 `64132543f17f73a0bf3af82a1ecab92ac399f980a6651d88e3e587c35450a901`。
- 已验证：本地真实 Redis 配合模拟 ASR、模型和合成服务跑通 Opus → SSE；目标固件完成编译，主机模拟验证首块播放、停止、断流与重播。生产容器、网关及公网健康检查通过；两个语音协议的未认证请求均返回 401。**本次未刷板，也未用真实设备发起计费语音请求。**
- 后续抗卡顿版验收：用遥控器发起一句较长的提问，记录串口 `SSE playout`。`pcm_ms` 为交给重采样器处理完成的音频时长，`start_ms` 为首块到开始处理音频的时间，`refills` 为中途重新预存后又收到音频的次数，`max_wait_ms` 为播放中软件缓冲等到后续音频（含重新预存）的最长时间。软件队列空不等于扬声器必然断音。完整播完后用返回键重播同一句对比；若重播在相同位置也卡顿，应检查上游音频和输出路径。
- 板端验收：参见[语音调用与排障](../FLASHDUCK-CAM-绑定与模型调用.md#73-播放与验收)。若出现 `Please retry`，先保存脱敏后的 `SSE failed`、`Voice worker done`、`duck.error` 和 `Boot mode`，记录是否听到音频、是否复位；不要凭 HTTP 200 判断播报成功，也不要直接擦除 NVS。

## 构建与离线校准

**发布顺序**：先升级 `model-request`，确认设备鉴权的 SSE 请求允许 `audio_format: "opus"`，再安装新版 CAM 固件。此前只接受 DR01 上行 Opus 的服务会拒绝新组合。默认构建启用流式接收；如需兼容旧服务，可在独立构建目录加 `-DFLASHDUCK_VOICE_DR01=ON`，使用 `Accept: application/octet-stream`，完整接收 DR01 后播放。两种模式均不会失败后自动换协议重发。

ESP-IDF **v6.0.1**，在已执行 `export.sh` 的 shell 中，从本目录运行。若旧配置因 mbedTLS 内存设置被拒绝，给下面的构建命令指定独立的输出目录和未生成的 `-DSDKCONFIG=<新目录>/sdkconfig`，再对实际输出目录运行构建检查；仅重新运行构建不会覆盖旧配置。软件 mbedTLS 的动态缓冲会驻留在 PSRAM；这不改变网络上的加密和证书校验，也不等于启用板上的 PSRAM 加密。

```sh
python3 tests/run-hotspot.py
python3 tests/test-gait.py
node --test tests/gamepad.test.mjs
idf.py -C project -DFLASHDUCK_BOARD=flashduck-cam build
python3 tests/check-voice-build.py project/build
python3 tests/check-agent-build.py project/build
python3 tests/test-voice.py --model project/build/srmodels/srmodels.bin
python3 tests/test-chromecast.py
python3 tests/test-chromecast-setup.py
python3 tests/test-chromecast-keys.py
python3 tests/test-chromecast-atvv.py
python3 tests/test-chromecast-input.py
python3 tests/test-mode-persistence.py
python3 tests/test-display.py
python3 tests/test-agent-loop.py --cjson project/managed_components/espressif__cjson
python3 project/components/duck_agent_port/test-provider.py project/managed_components/espressif__cjson/cJSON
python3 tests/test-device-asr.py --cjson project/managed_components/espressif__cjson
python3 tests/test-tts.py --cjson project/managed_components/espressif__cjson
python3 tests/test-voice-handoff.py
python3 tests/test-barge-capture.py
python3 tests/test-pie-turn.py
python3 tests/test-responses-voice.py --cjson project/managed_components/espressif__cjson
python3 tests/test-pairing-wire.py --cjson project/managed_components/espressif__cjson
python3 tests/test-wifi-config.py --cjson project/managed_components/espressif__cjson
```

首次构建需下载锁定的 ESP-SR 2.6.2 等构建依赖。CAM 麦克风用 I²S BCLK=42、WS=40、DIN=41，16 kHz 单声道。AI 待机只用官方 WakeNet9 `wn9_xiaoyaxiaoya_tts2` 监听「小鸭小鸭」。唤醒后的短语音窗口仍用量化中文 MultiNet6 `mn6_cn` 识别「开启配置模式」「增大音量」「减小音量」「绑定设备」「连接遥控器」，并丢弃在窗口内重复说出的唤醒词。应用和模型包要成对更新；从旧版升级时须同时写入新的 `srmodels.bin`。内置的「我在」和十档「当前音量百分之……」都用小米 MiMo TTS 的同一默认音色（`mimo_default`）预先生成，转为 16 kHz 单声道 PCM 后随固件离线播放。重新打包时，将对应语句的 MiMo WAV 命名为 `5.wav`、`15.wav`、……、`95.wav`，在 macOS 上用 [make-volume-prompts.py](tests/make-volume-prompts.py) 转换；设备不在线合成。公开分发前须核对语音素材条款或替换为明确可分发的录音。部署需同一次构建的应用、分区表和 `srmodels.bin`；模型仍在 `0x820000`，原 `nvs`、`duck_keys`、`factory` 布局不变。维护时先校验本机原厂备份与[分区表](project/partitions.csv)。只购入相同型号模组不能证明载板引脚相同。

无有效校准时，手柄页面、AI 与离线切换仍可验证，但绝不输出动作。让舵机断开机械负载，使用本机已实测的脉宽（整数 μs）和实际左右方向，不套用其他舵机的数据：

```sh
python3 make-hotspot-provisioning.py "$PRIVATE_DIR" \
  --left-us "$MEASURED_LEFT_US" --center-us "$MEASURED_CENTER_US" --right-us "$MEASURED_RIGHT_US"
parttool_size=0x6000
python3 "$IDF_PATH/components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py" \
  generate "$PRIVATE_DIR/neck.csv" "$PRIVATE_DIR/neck.bin" "$parttool_size"
```

`neck.bin` 只对应此工程的 **`duck_keys`** 命名分区，不是默认 `nvs`。左、右允许方向反装，只接受 1000–2000 μs，左右差至多 250 μs，中位必须严格在中间；这个范围只针对颈部。腿脚步态需要另外写入四个关节的三点脉宽（官方 0°/90°/180° 对应值）：键为 `ll_center_us/ll_zero_us/ll_full_us`、`rl_*`、`lf_*`、`rf_*`，每个关节的 zero/full 可在中线两侧任意方向，固件接受 500–2500 μs、中线严格居中；没有这四个校准或没有颈部校准时步态保持禁用。校准表由独立测量生成，不能照抄其他舵机；这个范围是固件边界，不是特定舵机的安全阈值。每次上电后先人工确认机构在校准中位，再短按并松开 `BOOT`；按键自身不输出 PWM。第一次授权动作才初始化相应舵机脚。颈部转头轨迹分 35 步、每步至少 20 ms；步态按 600 ms 周期每 30 ms 采样并回正。动作结束后 PWM 保持末端位置。网络断开不能中断已开始的颈部定位，按键和网页都不是急停；台架应当能立即切断舵机动力。

### 裸板与舵机验收

- 断开舵机，首次开机检查热点与 LCD。在直连网页保存 2.4 GHz Wi-Fi，从已保存列表选中它，再点击「切换到 AI 模式」，确认热点消失、路由器连接和 Agent 屏幕状态。返回配置模式，刷新网页确认列表和选择仍在；有第二个测试网络时，添加并切换验证两个网络互不覆盖。不写入私有配置，验证未绑定时 USB `chat` 提示无权调用，离线仍可切回。区分超时、无权调用和本地已就绪。
- PiE 绑定服务就绪后，在测试账号和本机 CAM 上验证：仅配置 Wi-Fi 就能在 AI 模式出码；网页认领后更新「我的设备」，鸭屏显示 `PAIRED`；第二个账号不能重用同一码或解绑。网页绑定后不重启，用 USB `chat` 和唤醒后提问验证真实文字与语音回复及绑定账号的使用记录。解绑后尝试新的回合应被拒绝，再说「绑定设备」，用新码绑定后手动开启新回合应恢复。分别检查码过期和断网时屏幕清除旧码。主机测试覆盖协议、状态和屏显，不代替实物和公网联测。
- 在配置网页选择已保存的 Wi‑Fi，勾选「本次在鸭子屏幕上显示语音测试倒计时」。`QUIET 20S` 时保持安静；看到 `SAY WAKE` 时说「小鸭小鸭」，听到「我在」后在 `WAIT 8S` 内保持安静，确认不会发 AI 请求或重启。倒计时仅显示，不影响识别。
- 在 AI 模式唤醒时，屏幕底部的 `WAKE OK` 表示本地已接受唤醒，不代表扬声器一定出声；`CUE ERROR` 表示提示音启动、播放或音频交接报错。各提示约显示两秒，不影响 `SAY COMMAND` 或测试倒计时。三次独立复测，每次间隔至少十秒，分别记录屏幕提示和是否听到「我在」。
- 在 AI 模式直接说「开启配置模式」应无动作；再单独说「小鸭小鸭」，等「我在」和 `SAY COMMAND`，说「开启配置模式」，确认只切回热点、不发请求。分别唤醒后说「增大音量」「减小音量」，从默认 55% 先增大、再减小，应依次听到「当前音量百分之六十五」和「当前音量百分之五十五」。继续调到上下限后再调一次，应仍播报 5% 或 95%；提示播完不会自动开启下一轮，下一次「我在」使用调整后的音量，音量口令不发 AI 请求。另测唤醒后问一个短问题，确认只发一个语音回合并播放回答，结束不自动开启下一轮。在配置模式说两句口令，应无应答、无切换。断网或尚未绑定时应仍可唤醒、离线返回；不同距离、噪声和近似读音另记识别率，主机测试不能替代真人验收。
- 实机验证播报打断：分别在上传、思考、AI 回复有声段、较长停顿、回复结束后及本地／USB 重播时直接说同一句话，只允许在实际播报窗口打断。至少在 15%、55%、95% 三档音量、近远距离做「仅扬声器播放」与「人声叠加」对照，检查无自触发、旧播报停止延迟、下一问首字是否保留、仅提交一次，以及断网后不会补发。主机模拟不能证实回声抑制质量或静音延迟。
- 不接舵机：用示波器或逻辑分析仪核对授权后颈部命令只在 GPIO7 出 PWM，腿脚步态只在 GPIO5/43/6/44 与 GPIO7 出 PWM，GPIO4 始终无 PWM；中心、端点和回正脉冲应落在本机校准值。应用不控制 ROM 或复位瞬态。
- 最后逐台接舵机：颈部先按原流程验证两端方向和行程；腿脚断开负载逐台验证 0°/90°/180° 映射与方向，再逐步接回并验证一个周期前进、后退、左转、右转、松手回正和断连回正。不要用原厂自动动作验收本镜像。
