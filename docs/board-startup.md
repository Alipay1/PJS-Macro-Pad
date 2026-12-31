# 开机流程与排障

## 屏幕与键表

1. [`app_main()`](../main/main.c) 初始化资源事件和输入订阅，复位触摸控制器后启动 LCD。原生启动页在默认横屏提交首帧并打开背光，无需先解析键表或启动 PocketJS。
2. 启动过程中按固件内置页面 → Flash 备份 → TF 卡的顺序加载，使用可用的最高优先级配置。挂载 TF 卡前先使用 Flash 备份或内置配置中的方向和亮度；备份同时记录已选文件名，挂载后重读该文件。升级前的无名备份仍映射到卡根 `macropad.yaml`。
3. SD 挂载和触摸初始化各允许 [5 次重试](../main/mp_boot.h)，间隔 450 ms。卡已挂载但 YAML 缺失或无效时，不重复挂载，继续使用 Flash 备份或内置页面。触摸或 SD 初始化重试耗尽时显示对应提示，继续进入键盘界面。
4. 主界面开始时才在 PSRAM 中解压所选方向的 PocketJS 包。开机页本身不依赖界面包解压。退出读卡器时使用同一原生绘制路径显示[加载动画](tf-reader.md#打开与退出)。

## 板级顺序

- [`mp_touch_reset()`](../components/macropad_board/mp_touch.c) 在 LCD 打开前处理 `TP_RST`，不要与 `LCD_RST` 混用。运行期采样和故障恢复见[触摸控制器](touch-controller.md)。
- [`mp_card.c`](../components/macropad_board/mp_card.c) 沿用 Board Manager 的低有效 GPIO4 和 ESP-IDF 挂载接口。切电前必须持有介质锁、关闭文件、释放旧挂载和 SPI 总线，且 USB 未持有卡。先隔离信号，开漏释放 GPIO4 关电 200 ms，撤销信号弱下拉后再开电等 60 ms。`off=1 on=0` 是预期的门极回读，不是卡座电压；异常时记录 `sd_power` 错误，仍尝试读卡。卡座供电要测 TF1 的 4 脚或 C14。

## TF 卡恢复顺序

- 读文件、保存键表和 USB MSC 使用同一档位。开机或检测到重新插卡后依次尝试 **四线 SDMMC 40 → 20 → 10 MHz，单线 SDMMC 5 MHz，SDSPI 20 → 5 MHz**。失败后先释放旧总线，请求断电，再试下一档。切换协议后时钟不可直接比较。每个新档和 MSC 接管前，使用 IDF 连读 8 次，每次 16 扇区；任一次失败都不接受该档。成功只表示通过了读探测，不是写测速结果。
- 开机时由进度页逐次重试；运行中挂载或 MSC 打开失败时按同一张表尝试剩余档位，USB 一旦拿到卡就不再切换。文件读 I/O 异常时，关闭文件并重新挂载，再重读一次。缺文件、超长或 YAML 语法错误不触发切电，不重放写入，不自动格式化。连续挂载失败保留 3 秒退避，手动操作可清除退避。
- `boot_probe.py` 的 `TF attempts` 汇总本次启动的尝试；成功行显示驱动报告的线宽与频率，失败行显示目标配置。确认 `config source: sdcard` 才说明键表来自卡上。无线与 TF 的互斥见[无线启动](wireless-startup.md)。

## 串口排查

退出读卡器、关闭串口监视器。热复位测试可以用 CH340 的 RTS 脉冲拉低 EN；真冷启动要断开 UART、OTG 和其他电源，等电源灯灭后重新上电，不能用 EN 复位代替。

```sh
# 热复位
python tools/boot_probe.py -p COM3 --en-ms 150 -o captures/boot-warm.log
# 冷启动：运行后再接回 UART，不主动拉 EN
python tools/boot_probe.py -p COM3 --wait-port 30 -o captures/boot-cold.log
```

先看 `boot splash submitted` 与 `first keyboard frame submitted` 区分 LCD 启动和键盘界面启动，再查触摸、TF 挂载和键表来源。只有键表日志显示来自 `sdcard` 才说明读到了卡上有效配置；用内置页或 Flash 备份进入键盘不等于读卡成功。旋转、启动页绘制和重试逻辑可运行[主机测试](../README.md#主机检查)。
