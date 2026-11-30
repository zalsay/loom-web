# Metalio E-Ink 4 普通版 · G 老师绑定与计费试用固件

**仅适用于普通版 Metalio E-Ink 4（ESP32-S3，16 MiB）。不要刷 Plus、FlashDuck 或其他机型。** 基线为 [Metalio E-Ink 4 v2.0.63](https://github.com/CloudZao/Metalio-E-INK4/tree/d12f481f4a42420634bb56a928f3959a977367d4)，ESP-IDF 5.5.4。镜像清除了上游 CloudZao 专有服务地址，不保证原厂云服务可用。

## 试用前先确认后端

固件已对接 CAM 的 FlashDuck 绑定协议，但此包不包含后端部署。请先确认 **edu-api 配对服务 → model-request 设备鉴权与计费** 已依次部署，网页已提供「赛博鸭绑定码」入口，设备网络在试点范围内，且 `fast` 已在 model-request 启用。没有这些条件不能用本固件做生产语音；不必灌入旧版用户 token，也不要用生产余额盲试。

1. Pad 连 Wi-Fi，进入「G 老师 → 菜单 → 家长设置」，点「获取绑定码」。进页面本身只查询、不发码；离开页面会停止取码。四位数字含前导零，有效期最多 180 秒。
2. 家长登录网页，在「我的设备」中把四位数字填进「赛博鸭绑定码」，点「绑定赛博鸭」。这是共享 FlashDuck 类型，不是小 π 界面，也不是原厂激活码。解除绑定仍从网页管理；Pad 下次语音请求会由服务端重新校验当前绑定。
3. Pad 显示已绑定后，长按桌面或 G 老师的实体 AI 键，到「正在录音」再说话，**松手即提交**，录音最长 8 秒。一次只发一个请求，服务端按当前绑定账号预检余额并结算用量，设备不另发扣费请求，不自动重试。绑码和状态查询不调用语音模型。请使用授权试用账号和不含敏感内容的录音；即使设备未播出答复，服务端也可能已产生用量。

## 固件选择与备份

- `metalio-eink4-regular-g-teacher-bound-v2.0.63.bin` 是从 `0x0` 写入的**整机合并镜像**，不是 OTA 或 SD 包。会触及其他 Flash 区间，可能清掉 Wi-Fi、设置、原 OTA 状态等。适用于首次安装且已有完整备份的试用机。
- `metalio-eink4-regular-g-teacher-bound-app-v2.0.63.bin` 仅含应用。只有目标机已经使用相同的试用分区表和配套资源时，维护者才可在核实实际启动槽位后走应用更新。不要把它写入 `0x0`，不要猜测槽位，不要当作原厂 OTA 包。已有绑定的设备应保留 `gteacher_cfg`（`0xff4000` 起 `0xc000` 字节）；全片擦除、覆盖此分区或换板会丢失身份，需要解除旧绑定再重新绑定。

以下命令假设你已拿到单独交付的试用包，并在其解压目录执行。若只有源码，请先按[构建说明](<README.md#应用与构建>)生成、验证对应镜像。本仓库不附带二进制。用自己的串口替换 `PORT`。确认检测到 `16MB`；若无法识别或提示 Secure Boot、Flash 加密、ROM 下载受限，停止。不要用 `--force`。无串口时参见[上游 USB 模式](https://github.com/CloudZao/Metalio-E-INK4/blob/d12f481f4a42420634bb56a928f3959a977367d4/README_zn.md#L591-L625)。

```sh
python3 -m venv "$HOME/.venvs/metalio-esptool4"
source "$HOME/.venvs/metalio-esptool4/bin/activate"
python -m pip install 'esptool==4.14.0'
shasum -a 256 -c SHA256SUMS
PORT='/dev/cu.usbmodem实际编号'
python -m esptool --chip esp32s3 --port "$PORT" --baud 115200 flash_id
```

先备份需要的 SD 内容，再把整片 Flash 备份到未同步的私有目录；不能跨设备共享或复用备份。确认备份文件名未用过。读取失败或大小不是 `16777216` 字节就停止：

```sh
BACKUP="metalio-original-$(date +%Y%m%d-%H%M%S).bin"
python -m esptool --chip esp32s3 --port "$PORT" --baud 115200 \
  read_flash 0x0 0x1000000 "$BACKUP"
wc -c < "$BACKUP"
shasum -a 256 "$BACKUP" > "$BACKUP.sha256"
```

## 初次整机安装与恢复

仅在确认机型、容量、串口和备份后执行。**不要先全片擦除。**

```sh
python -m esptool --chip esp32s3 --port "$PORT" --baud 115200 \
  write_flash --flash_mode dio --flash_freq 80m --flash_size 16MB \
  0x0 metalio-eink4-regular-g-teacher-bound-v2.0.63.bin
```

恢复时使用该机的完整备份。先验证哈希和大小，再原样写回；恢复旧备份不撤销网页上的绑定，需要从网页管理。不要把设备身份写到公开镜像中。

```sh
BACKUP='metalio-original-你的时间戳.bin'
shasum -a 256 -c "$BACKUP.sha256"
wc -c < "$BACKUP"
python -m esptool --chip esp32s3 --port "$PORT" --baud 115200 \
  write_flash --flash_mode keep --flash_freq keep --flash_size keep 0x0 "$BACKUP"
```

## 本包验证范围

已经交叉编译，核对分区表和七个镜像段；镜像不含身份分区内容。假 GPIO、音频、NVS、时钟与 TLS 跑通离线语音、页面、配对、DR01 用例。没有连真机、刷机、绑定生产账号、发送生产语音或产生扣费。真机按键、墨水屏、音频，以及生产绑定与结算仍待验收。详见包内 `image-check.log` 与 `offline-tests.log`。
