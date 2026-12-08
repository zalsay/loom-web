# 普通版 E-Ink 4：G 老师、赛博鸭绑定与语音计费

目标为 [Metalio E-Ink 4 v2.0.63 固定提交](https://github.com/CloudZao/Metalio-E-INK4/tree/d12f481f4a42420634bb56a928f3959a977367d4)（ESP32-S3、16 MiB、非 Plus）。两套桌面仍各有六个应用：保留原百问 AI 图标和位置，点击打开 G 老师。小鸭练习和示例项目仍不接真实项目数据。

## 绑定与计费

- Pad 连 Wi-Fi 后，进入「G 老师 → 菜单 → 家长设置」。打开只查询状态；点「获取绑定码」才请求四位码（保留前导零，有效期最多 180 秒）。家长登录网页，在「我的设备」中填写「赛博鸭绑定码」，再点「绑定赛博鸭」。Pad 沿用 CAM 的 FlashDuck 类型；不是小 π 绑定入口。退出、待机、升级时停止配对并清除画面上的码。
- 首次取码时从设备随机源生成 32 字节身份密钥，保存到 `gteacher_cfg` / `gt_binding` / `identity_v1`，不写入成品镜像。公用配对端点是固定 HTTPS 的 `/pi-api/api/devices/flashduck/pairing/{start,status}`。不需要生成旧试用 token，不运行旧的 [provision_voice.py](dsh-service/g-teacher-pad/metalio/provision_voice.py)，不共享密钥和包含它的 Flash 备份。
- 桌面或 G 老师中长按实体 AI 键（BOOT/GPIO0，约 500 ms）录音，最多 8 秒，松手才提交。一次按键只发送一次 HTTPS DR01 请求（`POST /model-request/v1/responses`、`Authorization: FlashDuck <device_key>`、`audio_model=pad`）。Pad 不传账号、也不另发计费请求。服务器每次按当前绑定解析账号，沿用既有余额预检和 `working_model` 用量结算；一个已受理请求不因随后换绑而变更结算账号。配对查询不调用语音模型。语音不自动重试、没有用户 token 回退、不执行设备工具或续跑；本地绑定标记不是扣费授权。
- 新 Pad 的 DR01 首步发送 `audio_format=opus`：16 kHz 单声道、60 ms 一包、12 kbit/s 固定码率。每包前缀为两字节大端长度，整段再做标准 Base64，仍使用原 JSON 请求。8 秒录音最多 134 包，音频负载 12,328 字节，Base64 后 16,440 字节（不含 JSON 其他字段）。设备不再生成上传用 WAV；服务端解码为原 ASR 所需的 WAV，旧 Pad 的 WAV 请求仍兼容。先更新 model-request，再更新 Pad 固件。
- Pad 的 DR01 请求体上传时限为 30 秒，与服务端的请求体读取时限对齐；连接和等待回复的时限不变。
- 松手前退出、待机或升级会取消；松手后退出可停止后续播放，但撤不回已传数据或已发生用量。返回经过校验后，右侧显示「我」的转写，左侧显示「G 老师」的答复，并播放 24 kHz 单声道答复。气泡正文优先使用 30 px 字号，长消息换行，手指从气泡文字开始拖动也能纵向滚动；「播放结束」显示于底部，其余状态提示仍在气泡之外。每页显示一轮，可从底部翻看最近的本地聊天历史。保留原厂阅读器/待机按键路由，不保证原厂云服务可用。
- G 老师复用现有 PCM 播放任务：第一帧前由电源策略开启扬声器功放，播完（含 DMA 尾帧）或取消后释放，不切换原厂语音状态。
- 生产需先部署 edu-api 配对服务，再部署支持 FlashDuck owner-auth 的 model-request；确认试点网段、网页入口、`pad` 别名和计费策略后，才用授权设备验收。本仓库改动不会部署后端、刷机或触发扣费。

## 对话历史

已完成的「我的转写 + G 老师答复」及可重播的答复 PCM 保存在 SD 卡 `metalio/e-ink/gteacher/`，不保存用户的原始录音。这个目录不受百问 AI 的 `chat_log` 清理影响。最多保留 20 轮，重启后打开对话默认显示最新一轮。

每次发起新语音请求，Pad 从已加载的历史中取最近最多 3 轮的文字，按时间顺序作为 `input` 发送；服务端再追加本轮转写。历史 PCM 不上传，也不参与模型上下文。

有已保存记录时隐藏「按住 AI 键说话」提示，用底部「上一轮／下一轮」查看；每页一轮，长内容仍可滚动。录音、请求和播放期间不翻页。无卡或写入失败不影响本轮回复；损坏的记录不会显示。

## 北京时间

桌面和待机页统一按 UTC+8 显示。Pad 连接 Wi‑Fi 后由独立 SNTP 校准系统时间，校准成功才把北京时间保存到板载 PCF8563；原厂 OTA 仍保持原状。升级后第一次需要联网校时，之后断网重启可使用板载时钟，不对历史 RTC 数值直接加 8 小时。

## 每日清单一期

原厂清单复用现有任务页和待机缓存，以已绑定设备身份访问 `edu-api` 的读取、完成和删除接口。服务端须先上线，创建与 AI 创建均不在本版范围。运行 `bash "$M/checklist-test/run.sh" "$FW"` 验证请求路径、认证头、TLS 配置、空 POST 和响应上限；此检查不连接真实服务。

## 应用与构建

[绑定版补丁](dsh-service/g-teacher-pad/metalio/g-teacher-bound.patch)从固定基线独立应用；不要叠加[旧实体 AI 键版](dsh-service/g-teacher-pad/metalio/g-teacher-ptt.patch)或[仅桌面入口版](dsh-service/g-teacher-pad/metalio/g-teacher-entry.patch)。仅在复现旧版时选择 `apply.py --variant ptt`。

```sh
FW="$HOME/metalio-eink4-g-teacher-bound"
M="$PWD/dsh-service/g-teacher-pad/metalio"
git clone https://github.com/CloudZao/Metalio-E-INK4.git "$FW"
git -C "$FW" checkout --detach d12f481f4a42420634bb56a928f3959a977367d4
python3 -B "$M/apply.py" --check "$FW"
python3 -B "$M/apply.py" "$FW"
python3 -B "$M/check_routes.py" "$FW"
git -C "$FW" diff --check
```

激活 **ESP-IDF 5.5.4**，保留固定提交的普通版 `sdkconfig`（16 MiB / `partitions/v1/16m.csv`）。`esp_mmap_assets` 2.0.1 即使禁用 QOI 仍需导入 `qoi-conv`：

```sh
(
  cd "$FW" || exit
  python -m pip install Pillow numpy qoi-conv &&
    python scripts/blank_cloudzao_endpoints.py &&
    python scripts/blank_cloudzao_endpoints.py --check &&
    bash ./merge_firmware.sh
)
python3 -B "$M/check_ptt_image.py" "$FW/build" "$FW/firmware/metalio-e-ink4-2.0.63.bin"
```

分区表与旧实体 AI 键包相同；比原厂表新增 `gteacher_cfg`（`0xff4000` / `0xc000`），保留 `0x9000` 原厂 NVS。**已有绑定的同布局 Pad 后续应只更新应用，保持 `gteacher_cfg` 不被覆写或擦除。** 首次整机刷写前须备份整片 Flash；详见[绑定版说明](dist/pad/metalio-eink4-g-teacher-bound-2.0.63/FLASH-README.md)。

## 离线验证

```sh
bash "$M/test/run_history_test.sh" "$FW"
python3 -B "$M/test/run_pad_clock_test.py" "$FW"
python3 -B "$M/test/run_audio_power_test.py" "$FW"
bash "$M/test/run_voice_test.sh" "$FW" --with-page
python3 -B "$M/dr01-test/run.py" "$FW"
python3 -B "$M/pairing-test/run.py" "$FW"
bash "$M/state-test/run.sh" "$FW"
```

语音控制器离线测试需要 `pkg-config` 可发现的 `opus`；DR01 测试需要 `libcjson` 和 `mbedcrypto`。

离线测试编译相同的状态机、页面、网络协议和控制器，替换硬件、NVS、单调时钟和 TLS 传输。不能证明真实 GPIO、音频、墨水屏刷新、绑定或计费端到端行为。
