# AIC8800 无线启动与调试

## 什么算启动成功

- **共享驱动**：`esp_wifi_init()` 成功才允许启动 STA 或 NimBLE。NVS、系统网络接口、默认事件循环和 STA netif 分阶段准备。部分失败的 netif 释放；已成功的阶段复用。两个工作线程同时等待同一次固件加载时共用其结果，包括失败。下一次用户请求才发起新的加载。
- **BLE**：依次完成共享驱动、NimBLE 端口、HID 服务、名称/配对存储和主机任务。已完成的阶段不因关开广播而重复注册。HID 同步事件到达后才广播；创建任务失败、广播失败或主机 12 秒未同步都会回报错误、清掉“已开启”，下一次点启用会重试。没有对供应商外部控制器做热反初始化。
- **Wi-Fi**：两个事件处理程序各自只注册一次，失败续接。BSP 的同步扫描放在独立 Wi-Fi 任务，UI 不等待。结果读取完才发布完成，零个热点仍是合法结果。扫描失败不等于已有关联断开。
- 测试命令的 `ACK 0` **只是请求入队**。验收以真实的 BLE 广播/连接状态、STA 已启动且扫描完成为准，不以“请求成功”、热点数大于零、或重复输出一条旧状态为准。扫描不连接热点；脚本不会输入密码、配对或发送键盘报告。

## SDIO 和 TF 卡共存

AIC8800 使用 Slot 1（CLK 18、CMD 19、DAT0–3 为 GPIO14–17、复位 GPIO54），与 TF 的 Slot 0 引脚不同，但共用 SDMMC 控制器。厂商驱动在初始化时会重置控制器。`mp_aic_ensure()` 先等待当前文件操作结束，再为无线保留控制器，不持有卡锁等待固件加载。此时若要访问卡，从 SDSPI 档开始；若无线启动失败且期间没有访问卡，先重试原来的 SDMMC 档；如果有卡但控制器仍被占用（`no available sd host controller`），则在同一次操作内回退到 SPI。原生 SDMMC 正在向 USB 导出时拒绝抢占，请退出读卡器再启动无线。

`MP_WIRELESS_HIL` 在 Slot 1 枚举失败时记录 GPIO14 枚举前后电平。若两次都为 0，同时出现 `failed to disable clk` 和 `cis_calls=0`，优先检查 DAT0 是否被持续拉低、模块供电与复位信号；此时尚未进入 Wi‑Fi 扫描或 BLE 广播阶段。单次采样不能定位焊点。

## 可重复的真机测试

按[构建说明](../README.md#构建与烧录)准备环境。以下 `app-flash` 要求板上已有匹配的引导器和分区表；新板使用 `flash`。开始前退出 USB 读卡器并关闭串口监视器。

```sh
idf.py -B build-hil-radio -DMP_WIRELESS_HIL=ON -p COM3 app-flash
python tools/wireless_smoke.py -p COM3 status
python tools/wireless_smoke.py -p COM3 error-path --reset
python tools/wireless_smoke.py -p COM3 faults --reset
python tools/wireless_smoke.py -p COM3 ble-first --reset
python tools/wireless_smoke.py -p COM3 wifi-first --reset
python tools/wireless_smoke.py -p COM3 both --reset
```

`error-path` 在调用供应商驱动**之前**依次让 BLE、Wi-Fi、再次 BLE 各失败一次，不依赖可用射频，用于验证失败能退出、第二次能重试；它不声称广播或扫描成功。`faults` 逐段注入，再要求真正扫描和广播；如果 SDIO 本身失败，脚本必须失败，不能把未经执行的注入点报成通过。`ble-first` / `wifi-first` / `both` 不注入故障，检查两种启动顺序和同时请求，随后检查再次开关 BLE 不会重建 HID 主机。测试结束发出 `CLEAR` 和 `BLE_OFF`。Wi-Fi 驱动启动成功后照常驻留。

**真冷启动不能用 `--reset` 代替。** 拔掉 UART、OTG 及其他 5 V 供电，等电源灯灭，再接回 UART；不要先在屏上点无线，也不要再次复位。执行：

```sh
python tools/wireless_smoke.py -p COM3 wifi-first --log captures/wireless-cold.log
```

每个启动顺序都在新的启动周期验证。可选的 `--log` 写入 `captures/`，原始日志可能含附近热点名称。测试完成后恢复[普通固件](board-resources.md#恢复普通固件)。

### 注入点与状态

只接受本地调试 UART 上的 `MPWL STATUS`、`BLE_ON`、`BLE_OFF`、`WIFI_SCAN`、`FAIL <点名>`、`CLEAR`（每行均以 `MPWL ` 开头）。同时仅允许挂起一个单次故障，在对应实际调用前消费，不写 NVS。没有原始 HCI/SDIO 命令、任意 HID 输入或网络控制接口。

| 注入点 | 模拟失败的位置 |
| --- | --- |
| `AIC` | 共享 `esp_wifi_init()` |
| `WIFI_IP` / `WIFI_START` / `SCAN` | IP 事件注册、启动 STA、扫描 |
| `BLE_PORT` / `BLE_HID` / `BLE_TASK` / `ADV` | NimBLE 端口、HID 服务、主机任务、广播设置 |

`STATUS` 中 `armed` / `hits` 区分“已挂起”和“确实注入”；各阶段计数区分“被尝试”与“被重复注册”。`enum_calls` / `enum_err` 和 `cis_calls` / `cis_err` 来自真正的 Slot 1 调用；未执行时错误字段为 `ESP_ERR_INVALID_STATE`，请结合计数。`ble_err`、`reason` 分别给出 BLE 和 Wi-Fi 的最近错误。故障注入与 SDIO 观测都不编入普通固件。

主机测试入口见 [README 的主机检查](../README.md#主机检查)。C 测试覆盖共享初始化的阶段回滚/并发失败合并、BLE 逐阶段重试、Wi-Fi worker 的队列/注册/扫描及结果发布。Python 用分段 UART 帧检查 ACK、过期状态、超时/失败判据与单次注入消费。
