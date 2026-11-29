# ST7123 触摸采样

## 实现与边界

- Board Manager 持有 I²C 总线，触摸任务独占传感器设备。地址、时钟和面板尺寸取自板描述；应用不提高总线频率。每笔组合读事务最多等待 40 ms，界面线程不等待 I²C。
- [`mp_touch.c`](../components/macropad_board/mp_touch.c) 在启动时读两次描述，校验分辨率和槽位上限。运行期从 `0x0010` 读状态，有坐标时从 `0x0014` 按固定槽位数读取，每槽 7 字节；读取长度不受未经验证的运行期字段控制。
- [`mp_st7123_report.h`](../components/macropad_board/mp_st7123_report.h) 校验报文长度和原始坐标。总线出错或收到非法报告时取消当前接触，不把坏坐标夹到屏幕边缘；等到明确抬起才接受新接触。连续发生超时或总线卡住时只尝试恢复专用 I²C 总线，不重置正在使用的 LCD 或整板。
- [`mp_input.c`](../main/mp_input.c) 将原始坐标映射到当前显示方向。连续移动可以合并，按下和抬起必须保序；事件队列积压导致丢失边沿时取消接触。

## 测试方法

按[板级测试说明](board-resources.md)编译 HIL 固件。用 `TOUCHSTAT` 查看采样与错误总数、`TOUCHERR` 区分传输错与非法报文、`TOUCHEDGES` 核对按下／抬起；单次 `STATE touch` 只表示最后一次状态。

在 Windows 连接 UART 与 OTG，使用专用 FAT32 测试卡。空闲压力测试期间不触屏，检查 USB 切换时采样持续推进，不出现非法帧和意外触摸。要验证实体触摸，打开设置页，在不触发按钮的标题区域按住、横向滑动并抬起。

```sh
python tools/touch_smoke.py -p COM3 --idle --cycles 3 --log captures/touch-idle.jsonl
python tools/touch_smoke.py -p COM3 --finger --seconds 30 --log captures/touch-finger.jsonl
```

空闲采样、合成轮盘回放与实体触摸是不同测试，不用前两者代替实体手势验收。
