# FlashDuck 合并后复验 · 2026-11-27

## 测的是哪套代码

本机 `main` 为 `f9cc112`，本机 `origin/main` 为 `a19f185`。检查时，历史 Pad／网关固件 `firmware/src/` 在 Git 中；手机热点／BLE 固件 `firmware/project/`、热点校准与主机测试等仍是本地未跟踪文件。两者的协议与分区表不能互用。热点版的校准分区 `duck_keys` 在 `0x10000`，网关版在 `0x12000`。网关版主机回归和分区校验通过，本次未重编网关应用。以下「热点」结果针对当前工作区，不是从干净的 HEAD 可重现的发布版本。没有提交、推送、连接开发板或写入 Flash。

## 实际结果与限制

| 测试对象 | 方法和本次结果 | 不代表什么 |
| --- | --- | --- |
| 手机热点固件 | 官方 ESP-IDF v6.0.1 针对 ESP32-S3 交叉编译通过。目标 16 MB Flash；分区表与上次一致。此次 app SHA-256：`8b21ece3f910f7f70f66c4f8de51caffd68e36e2068ecda8cfb5048a80c3cecf`。模式、颈位校准与轨迹主机测试通过。 | 未运行 Xtensa 镜像，未建立真实 SoftAP 或 BLE 连接。 |
| 热点固件内嵌网页 | 实际 Chrome 158.0.8127.37、Pixel 7 移动视口。打开和刷新零动作；左／中／右各一次；锁止回复有提示；丢回复不补发；配对码保留前导零，配对后操作键禁用。浏览器脚本记录并断言 6 次 POST。 | HTTP 设备回包由测试替身产生；不是 iPhone、Android 系统蓝牙或 ESP HTTP 服务验收。 |
| Pad 直控 Lua | 用 [ESP-Claw 官方 Web 模拟器](https://simulator.esp-claw.com/) 的 4 个运行时资源，校验固定 SHA-256 后在 Chrome 中执行，**23/23** 次 WASM 执行正常退出。包含一次扫描契约和两次真实 Node 网关回包交给 Lua 解析。 | 测的是另一套 Pad／网关原型，不是手机热点／BLE 镜像；浏览器内的 HTTP 是模拟的。 |
| 原厂聊天桥 Lua | 同一官方 WASM，**16/16** 通过，包括回环 HTTP／WebSocket 交互后解析响应。 | 鸭端是协议替身，不是机械动作回执。 |

另做了一次在线执行：浏览器在[官方运行时页面](https://simulator.esp-claw.com/runtime/esp_claw_sim?embedded=1)从官网实时获取四项资源并核对固定哈希，在本地 iframe 挂载仓库 Pad Lua 扫描契约，实际输出 `SCAN_PASS`、`exit=0`。只 GET 官网静态文件，没有上传工程或固件。它是同一扫描契约的独立复跑，不额外计入 23 项。

官方网页显示 **Lua LVGL Web Runtime**；上传入口 `accept=".lua,text/x-lua,text/plain"`。它运行 ESP-Claw 应用，不能导入本工程的 Xtensa `.bin` 来验证射频、绑定持久化、掉电重启或 GPIO7 波形。用另写的 Lua 模拟一只鸭也不能替代这些验收。

## 可复跑（从仓库根目录）

```sh
python3 dsh-service/flashduck-direct/firmware/tests/run-hotspot.py
node --test dsh-service/flashduck-direct/firmware/tests/gamepad.test.mjs
node dsh-service/flashduck-direct/firmware/tests/hotspot-browser.mjs
# 直接访问官方在线运行时；如有需要，设置 SIM_PROXY 为自己的系统代理地址
node dsh-service/flashduck-direct/pad/verify-online.mjs
# 下载并校验官方资源；需要时使用本机配置的 HTTPS 代理
sh dsh-service/flashduck-sim/download.sh
node dsh-service/flashduck-direct/pad/verify.mjs --loopback
node dsh-service/flashduck-sim/verify.mjs --loopback
```

## 裸板验收前需要处理

1. 把热点工程、校准脚本、测试及两种固件分流说明一起纳入 Git，否则其他机器检出不到这版固件。不要把私密配置或下载的模拟器资源提交进仓库。
2. 首次入网：随机热点密码只在热点启动时通过 USB 串口打印；手机单独拿着裸板无法得知密码。建议提供逐台密码交付或物理触发的本地重显。不要改成通用密码。
3. BLE：网页按钮启动约两分钟的**配对窗口**；真正的绑定和指令由手机原生 GATT 客户端完成。当前开始窗口的回包早于异步广播就绪，收到六位码不证明可发现。建议表明广播状态／失败原因。
4. 恢复：有效绑定记录下，长按 BOOT 才能返回热点；若 NVS 中的 peer 记录类型／长度损坏，当前代码会在初始化按键任务前返回，不能用同一按键恢复。应单独设计不解锁电机的授权记录恢复流程。
5. 不接舵机，用手机实际验证：热点入网 → 打开手柄 → BLE 配对失败/超时回热点 → 配对成功重启 → 绑定手机重连并写特征 → 陌生手机被拒 → 长按 BOOT 恢复热点。再用仪器验证校准、解锁前无 PWM 且动作只出现在 GPIO7。没有实物反馈前不能把协议受理当作鸭子已转头。
