# DevKit v1.1 板级资源与 HIL 测试

## 调用边界

1. **BSP / 驱动**：板描述来自 `espp4_a_boards/esp32_p4_devkit`；不复制供应商寄存器表、不改 `managed_components`。沿用项目锁定的 [ESP-IDF](https://github.com/espressif/esp-idf)、[ESP Board Manager](https://github.com/espressif/esp-board-manager)、[ESP Video](https://github.com/espressif/esp-video-components)、[IoT Button](https://github.com/espressif/esp-iot-solution) 和 [TinyUSB](https://github.com/hathach/tinyusb)。无线仍用本 BSP 的 AIC8800 固件。
2. **资源所有者**：`components/macropad_board` 管 LCD 打开、PWM、触摸采样、介质所有权、SD 文件读写、音频编解码、CSI 单帧、BOOT 键和 UART 接收。现有 USB HID/UAC/MSC、Wi‑Fi 和 BLE 各有自己的驱动/工作线程，不另建第二个控制器。同一 TF 卡不能同时交给 FatFs 和 USB 主机。
3. **应用 / 订阅者**：`main/mp_input` 把触摸原始坐标转为当前 UI 的坐标；连续移动可合并，按下/抬起保序，越界坐标、总线读错或消费者积压溢出时取消接触并等待抬起，而不是误触键盘。配置层解析 YAML、管理 Flash 备份，但不操作 SPI 或 FatFs。PocketJS 停止/重启不释放同一方向的板级 LCD DMA 缓冲。

`mp_bus_subscribe(resource, callback, context)` 注册生命周期与固件相同的订阅，`mp_bus_send` 把固定大小的 `mp_board_event_t` 复制到专用 `esp_event` 循环；`mp_bus_latest` 读取最后一次**已分发**的事件，尚无观测时返回 `false`。处理器不可阻塞，不得保留 payload 指针。实际音频、图像、文件内容走有所有者的接口，不塞进消息队列。无线、USB 和卡检测是约 250 ms 的变化快照，不承诺记录每一个中间状态。`error == ESP_OK` 表示该次操作/状态查询成功，不等于对应外设的全部功能通过。

| 资源主题 | 所有者 / 实际数据 | `STATE` 的两个整数 |
|---|---|---|
| `lcd`, `backlight` | Board Manager + DPI/PPA；LEDC PWM | 面板宽/高；亮度百分比/保留 |
| `touch` | 独立 ST7123 I²C 采样任务 → 事件 → PocketJS | 原始 x/y，`-1/-1` 为抬起；错误时走取消 |
| `sd`, `sd_power`, `card_detect` | SDMMC / SDSPI + FatFs；GPIO4 电源门控，BSP 卡检测脚 | mount/read/replace/verify 为 0/1/2/3，detail 为字节数或 0；门控开/上电前电平；有卡为 1 |
| `speaker`, `mic` | ES8311 DAC/ADC + I²S，NS4150 常开；ADC 任务向 UAC 提交 PCM | 初始化为 0；完成的帧数，麦克风测试另给峰值（不保存录音） |
| `camera` | GC4023、SCCB、MIPI-CSI、V4L2 | 成功实际出帧后给宽/高；不能用 BSP 返回 init 成功代替出帧 |
| `wifi`, `ble` | AIC8800 共用初始化；原有 STA / NimBLE HID 工作者 | Wi‑Fi 状态/版本计数；BLE 状态/启用位 |
| `usb` | 板载 OTG 的设备模式：HID + UAC，读卡器额外启用 MSC | MSC 模式；bit0 HID ready，bit1 UAC 正在传输。不把 USB 主机例程与设备模式同时启用 |
| `uart` | CH340 → UART0；一个 RX 所有者分派所有调试协议 | 波特率/保留 |
| `button`, `reset` | IoT Button GPIO35；`esp_reset_reason()` | 按下为 1，detail=1 表示注入而非真按；复位原因为枚举值 |

RST 接 EN、绿色电源灯接电源：没有可驱动的灯/RST GPIO。CH340、模拟功放、电源与排针无独立的软件数据接口。空闲排针未默认驱动，CSI 摄像头按需获取、结束后关闭并释放，不影响键盘启动。

## HIL 固件与串口协议

普通固件默认关闭 HIL 和读卡器诊断开关。本板配置将 NimBLE 动态内存放在 PSRAM，给 TF/SPI 与 AIC8800 的并发传输保留内部 DMA 内存。若重用已有的 `sdkconfig`，在 menuconfig 中确认 `CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL=y`，避免本地配置覆盖默认值。在 ESP-IDF 6.0.1 终端独占调试串口；关闭监视器，先退出读卡器，再烧录或复位。已有相同分区表的设备只要 `app-flash`；新板按主 README 烧录。

```sh
idf.py -B build-hil -DMP_BOARD_HIL=ON -DMP_HIL_SETTINGS=ON -DMP_WIRELESS_HIL=ON build
idf.py -B build-hil -p COM3 app-flash
python tools/host_regression.py --log captures/host.log
python tools/board_hil.py -p COM3 --log captures/board.jsonl
python tools/board_hil.py -p COM3 --command "STATE touch" --log captures/touch.jsonl
```

115200 baud，ASCII，一次一个命令。请求：`MPB1 <8位非零小写十六进制ticket> <命令>\n`；响应：`MPB1 <ticket> <ESP错误名> <value> <detail>`。主机按 ticket 对应响应，忽略旧响应及普通日志，超时不重发写操作。非法命令带有效 ticket 返回 `ESP_ERR_INVALID_ARG`；非 ASCII、超长及错误帧丢弃。主机脚本的 JSONL 可追加；默认跳过未接入的摄像头，只有显式 `--camera` 才包含其采集/状态用例。全套退出 0 才是所选断言全部通过，1 为测试失败，2 为串口不可用。

| 命令 | 回执依据 |
|---|---|
| `PING` / `STATE <主题>` | 协议版本和主题数 / 最后一次观测；没有事件为 `ESP_ERR_NOT_FOUND` |
| `BUTTON 1` / `BUTTON 0` | 软件 BOOT 边沿广播由订阅端观察到；不发送键盘报告 |
| `KEYPAGE` / `KEYTEST ROUTE` / `KEYTEST SEQUENCE` / `KEYTEST DIRECTION` | 专项采集固件：查询 Altium 布线页，点击卡上固定的 Shift+Space / Space 键位，或执行四步 YAML 样例；不改卡。须关闭 BLE。串口应答仅代表动作已分发，以 USB 实收帧判定。 |
| `SDTEST` | 独占创建随机 ticket 命名的临时文件，写入、同步、关闭、重新打开比对、删除和卸载；已有同名文件不动 |
| `CLICK` / `MIC` | 原音频任务真实 DAC 写入 / ADC 读取后回报；不是“请求已排队” |
| `TOUCHSTAT` / `TOUCHERR` / `TOUCHEDGES` | 真实任务的累计采样数/错误数、I²C 错误/非法报文、按下/抬起次数；任务未采过样则返回 `ESP_ERR_INVALID_STATE` |
| `CAMERA` | 尝试获取一帧 RGB565；DQBUF 有 2 秒上限，失败清理 CSI/I²C/共享 LDO 引用，不保存像素 |

USB 按键专项用 `MP_BOARD_HIL=ON`、`MP_HIL_KEY_CAPTURE=ON` 编译。连接 UART 与 USB OTG 后运行 `python tools/key_edges_smoke.py -p COM3 -o captures/key-edges`（替换为实际 UART，需 pyserial、hidapi）。脚本用串口切页、dump 板载画面、注入固定动作，再从 USB 中断端点读取原始报文。采集固件模拟按住 350 ms；除逐帧核对顺序外，脚本要求首个按下报告在 200 ms 内到达，最后一次按下和首次释放间隔至少 200 ms，防止松手后才快速连发整组报告。采集版在原报告描述符外包一层厂商集合，避免向电脑当前应用打字；正式固件无该集合及按键注入命令。

`MPWHEEL` 回放轮盘拖动。板级 HIL 固件另提供 `MPNAV S` 读取当前页和箭头状态，`MPNAV B` / `F` 点左／右箭头，`MPNAV G` 点本页第一个指向其他页的 `goto` 键。回放使用当前布局的触摸坐标；实际手指接触会取消回放。USB 设置使用 `MPSET`，无线单次故障使用 `MPWL`。

切页验收从刚加载的起始页开始；轮盘下一站需有 `goto` 键。将正在使用的 TF 键表复制到电脑，运行下例（需 pyserial、PyYAML、Pillow）。脚本记录换页、历史分叉、64 次回退与前进，并从 LCD 抓屏检查键帽和两侧箭头。

```sh
python tools/navigation_smoke.py -p COM3 --yaml captures/macropad.yaml -o captures/navigation
```

顶部导航和多文件选择专项使用 `MP_BOARD_HIL` 与 `MP_HIL_SETTINGS`。`MPUI x y` 输入逻辑像素坐标，经过真实 guest 的触摸链；只接受标题栏、齿轮、已打开的下拉窗或设置界面，拒绝普通键帽坐标。`MPUI STATE` 是只读状态，`MPUI FILE n` 只读列表中第 n 项（从 0 开始）。先在已确认身份的 TF 卡上备份原件，安装独立的长文件名、多屏导航键表，并在电脑保留这份 YAML 的读回副本。示例：

```sh
python tools/profile_navigation_smoke.py -p COM3 --profile configs/workstation-software-shortcuts-and-page-navigation-profile.yaml --yaml captures/on-card-copy.yaml -o captures/profile-nav
```

可选 `--bad configs/broken.yaml` 验证拒绝无效文件；`--scratch configs/fixture.yml` 只对**明确指定的测试副本**执行保存。脚本采集 CRC 校验的原始 LCD dump，检查首末跳转与页号角标、两端开合、历史、文件选择加载画面、长名字两处滚动，以及当前文件的回读。正式构建不提供 `MPUI`。

其他测试按需运行，串口号换成实际端口：

```sh
python tools/boot_probe.py -p COM3 --en-ms 150 -o captures/boot.log
python tools/wheel_bench.py -p COM3 -n 2 -o captures/wheel.json
python tools/dump_screen.py -p COM3 -o captures/screen.png
python tools/reader_smoke.py -p COM3 --log captures/reader.log
python tools/reader_smoke.py -p COM3 --mib 32 --log captures/reader-32m.log
python tools/touch_smoke.py -p COM3 --idle --cycles 3 --log captures/touch-msc.jsonl
python tools/wireless_smoke.py -p COM3 --reset both --log captures/radio.log
```

读卡器专项要求 Windows、FAT/FAT32 卡和 OTG 数据线；只写识别为本产品 VID/PID **及序列号**的卷。`wireless_smoke.py` 分别跑 `error-path`、`faults`、`ble-first`、`wifi-first`、`both`，每项要求新启动且未导出 TF 卡。缺少物理摄像头/卡/无线对端不是测试通过。实触、物理 BOOT、亮度观感、声学质量和 BLE 配对按键需另行人工验收。

### TF 卡与 MSC 吞吐量

用 `MP_HIL_SETTINGS=ON` 构建，关闭 `MP_READER_DIAGNOSTICS`，避免逐命令日志影响测速。`--mib 32` 新建随机文件，计时包含写入、刷新和关闭，不含模式切换。退出读卡器、重新枚举并逐字节验证后才删除测试文件。比较固件时用同一张卡、同一 USB 口。普通固件不响应 `MPSET`。

USB 读卡器沿用应用已选的 SDMMC 或 SDSPI 档位和 `esp_tinyusb` 的 SD 卡后端。串口如 `card reader mode on: SDMMC 4-bit 20000 kHz, MSC 8192 B` 表示驱动报告的接口、线宽、时钟和每次 USB 传输的缓冲上限。不能用 BSP 的四线布线推断实际速率。对比测试还应检查 `touch bus errors` 是否增长，以及退出时键表能否重新加载。

## 恢复普通固件

测试后显式关闭所有测试与诊断开关。使用独立的 `build` 目录，避免复用 HIL 构建缓存；首次烧录用 `flash`。

```sh
idf.py -B build -DMP_BOARD_HIL=OFF -DMP_HIL_SETTINGS=OFF -DMP_HIL_KEY_CAPTURE=OFF -DMP_WIRELESS_HIL=OFF -DMP_READER_DIAGNOSTICS=OFF build
idf.py -B build -p COM3 app-flash
```

专项说明：[开机流程](board-startup.md) · [触摸控制器](touch-controller.md) · [TF 读卡器](tf-reader.md) · [无线启动](wireless-startup.md) · [轮盘与显示](display-rendering.md)。
