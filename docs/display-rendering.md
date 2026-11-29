# 轮盘与显示开发

- [`mp_layout_nav`](../components/macropad_config/mp_layout.c) 为绘制、命中测试和手势回放提供同一套底栏坐标：页码、后退、轮盘、前进、设置。轮盘横屏最多显示五个图标，竖屏最多三个。
- [`ui/wheel.ts`](../ui/wheel.ts) 负责拖动、惯性和回弹；[`ui/app.tsx`](../ui/app.tsx) 复用可见槽位。键帽按坐标命中，高亮取自键表，不依赖声明顺序。
- [`mp_bridge.c`](../main/mp_bridge.c) 在轮盘选页通过校验或 `goto` 执行时更新[页面历史](../main/mp_page_history.h)。拖动预览不入历史；历史箭头只移动游标，不执行目标页上的键。
- [`main/mp_display.c`](../main/mp_display.c) 管理 LCD 的三个 RGB565 帧缓冲，在显示刷新满足条件后才复用退役帧。PocketJS DPI 适配器上报物理损伤范围，用 PPA 同步需要修补的区域；不能重用还在扫描的缓冲。
- 原生开机页和读卡器加载页不依赖 PocketJS 就绪。读卡器退出时，加载动画只使用已经退役的备用帧，为 PocketJS 首帧保留独立的绘制缓冲。

## 排查拖动和换页卡顿

从键盘界面开始，加载至少两页，在调试 UART 无其他程序占用时运行：

```sh
python tools/wheel_bench.py -p COM3 -n 5 -o captures/wheel.json
```

脚本用 `MPWHEEL` 回放导航手势并读取帧采样。比较时保持旋转、键表和测试条件相同，分开看拖动帧间隔和松手换页的耗时：

- `guest`、`poll`：界面处理和输入读取耗时；`fence`、`mirror`：提交等待和损伤区域同步耗时。
- `present_at`：显示驱动接受该帧的时间，`bytes`：更新的缓冲字节数。时间字段以微秒计，不等同于手指接触到面板发光的光学延迟。

轮盘数学、回弹和面板点击范围可以用 `bun test tests/host/wheel.test.ts tests/host/panels.test.ts` 做主机回归。
