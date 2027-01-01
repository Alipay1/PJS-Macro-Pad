# PJS Macro Pad

为 ESPP4-A DevKit v1.1（ESP32-P4）设计的 **USB 触屏宏键盘**。轻点即可复制文本、切歌或翻到下一张幻灯片，也可以用 YAML 自定义每页的键位、配色和图标。

[连接与使用](#连接与使用) · [自定义键位](#自定义键位) · [桌面软件快捷键包](examples/software-deck/README.md) · [构建与烧录](#构建与烧录)

<p align="center">
  <img src="docs/images/ui/deck.png" width="720" alt="编辑页：两行键帽显示复制、粘贴、撤销等操作及其快捷键，底部是页面轮盘。">
</p>

## 连接与使用

用 USB 数据线将开发板的 **USB OTG** 口接到电脑。设备的 USB 产品名为 `PJS Macro Pad`，同时提供 HID 键盘和 48 kHz、16 位的单声道 USB 麦克风。

- **麦克风**：在系统或录音软件的输入设备中选择 `ES8311 Microphone`。普通模式和读卡器模式都可录音；切换模式会让 USB 重新连接，需重新开始录音。板载扬声器只播放本地按键音。
- **按键**：点「复制」发送 `Ctrl+C`；按住「向左」移动光标，松手即停。板载扬声器会播放一声短促的按键音。
- **换页**：点顶部整条标题栏展开图标导航，再点收起；点带页号的图标直接跳转。也可滑动底部轮盘、点轮盘图标，或点自定义的 `goto` 键。页码旁的 **←** 回到上一个访问页，设置旁的 **→** 重访下一页，最多可回退 64 次。内置五页，每页两行五键。[媒体页示例](docs/images/ui/media.png)。
- **设置**：点右下角的设置图标，可调节亮度、读写键表或开启 TF 读卡器。同一菜单还提供蓝牙键盘与双频 Wi-Fi 两项实验功能。启用蓝牙后，在电脑上选择 `PJS Macro Pad` 配对（[无线功能与调试](docs/wireless-startup.md)）。

## 自定义键位

用一张空的 FAT32 或 exFAT 格式 TF 卡，即可给轮盘加上 **Work** 和 **Design** 两页。固件不会自动格式化挂载失败的卡。

1. 将卡插入开发板，点「设置 → 读卡器」，在电脑上打开这张卡。
2. 将[双页示例](examples/custom-deck/)中的 `macropad.yaml` 和 `icons/` 复制到卡根目录。
3. 等文件写入完成，点「退出读卡器」。新页面会出现在轮盘中。若用独立读卡器写卡，插回开发板后点「设置 → 配置读取」并选中文件。其他键表可并存于 TF 卡的 `configs/` 中，配置保存只回写当前文件。

例如，要将 Work 页左上角的「Copy」换成「全选」并用本页主题色高亮，替换 `keys` 中坐标为 `[0, 0]` 的一行：

```yaml
      - {at: [0, 0], label: 全选, highlight: true, action: {tap: [LEFT_CTRL, A]}}
```

同页可给多个键设置 `highlight: true`。整页没写 `highlight` 时沿用左上角高亮；写了以后，只有标为 `true` 的键高亮。

键盘键（`tap`、`hold`、`sequence`）和媒体键（`consumer`）随手指按下和释放。例如，`tap: [LEFT_SHIFT, SPACE]` 在触屏时先按 Shift 再按空格，松手或滑出键帽时先松空格再松 Shift。原有键表不需要修改。`goto` 仍在同一键帽上松手时跳转。

要替换整张内置页，沿用它的 ID 即可；要切换横竖屏，修改 `display.rotation` 后重启。见 [YAML 编写指南](docs/macropad-yaml/macropad-yaml-guide.md)、[含按下与释放示例的模板](docs/macropad-yaml/examples/template/macropad.yaml)和[内置键表](main/default_macropad.yaml)。要在卡上查阅，将[离线文档包](docs/macropad-yaml/README.md)整个复制到 TF 卡根目录。

[桌面软件快捷键包](examples/software-deck/README.md#安装到卡)提供 **38 个分类页、375 个快捷键**，包括 KiCad 布线、Vim 编辑、Photoshop 图层和 Excel 工作表导航等布局。

## 构建与烧录

使用 **ESP-IDF v6.0.1**。将 ESPP4-A 板级支持包中的 `espp4_a_boards`、`gc4023` 和 `p4_wireless` 放入 `../components/`（相对于仓库根目录）。PocketJS 运行库和横竖屏 `.pkb` 不随 Git 分发；首次构建前按[构建输入说明](components/pocketjs/README.md#prepare-build-inputs)生成。

连接开发板的 **UART** 口，在 ESP-IDF 终端进入仓库根目录后运行（`COM3` 换成实际串口）：

```sh
idf.py build
idf.py -p COM3 flash
```

默认构建的应用镜像是 `build/pjs_macro_pad.bin`。从旧版 6 MiB 应用分区升级时，先用「配置保存」把键表备份到 TF 卡，再用上述 `flash` 更新分区表。后续若引导程序和分区表未变，可用 `idf.py -p COM3 app-flash` 只更新应用。

<details>
<summary>修改界面与实机抓屏</summary>

[界面源码](ui/)使用 PocketJS 和 Solid。准备好[构建输入](components/pocketjs/README.md#prepare-build-inputs)后，修改界面时运行 `bash ui/build.sh` 重新打包，再构建固件。自定义 YAML 的键名和页标题会从固件内置的 [Deck Sans 补充字库](main/assets/NOTICE.md#deck-sans-fallback)按需取字。更改这些中文标签只需重新加载键表，不必改字体或重编固件。`POCKET_FONT_REGULAR` 和 `POCKET_EXTRA_CHARS` 仍可用于更换界面基础字体或新增静态界面文案。

连接 UART 并关闭串口监视器后，可用[抓屏脚本](tools/dump_screen.py)保存当前画面：

```sh
python -m pip install pyserial
python tools/dump_screen.py --port COM3 -o captures/screen.png
```

</details>

### 主机检查

完成固件构建后，可在 ESP-IDF 终端运行 `python tools/check_usb_audio.py --cc gcc`（使用电脑本机的 GCC 或 Clang）。脚本从 ELF 读取普通、读卡器两种模式的全速和高速描述符，检查 HID、MSC 端点，并用模拟采样测试 TinyUSB 麦克风的数据连续性、静音和重新开流，无需连接开发板。

<details>
<summary>运行本地测试（Python、Bun 和 C）</summary>

生成横竖屏 `.pkb` 后，在仓库根目录运行 Python 和界面测试：

```sh
python -m pip install PyYAML
python -m unittest discover -s tests/host -p "test_*.py"
bun test tests/host/wheel.test.ts tests/host/panels.test.ts
```

用 Bash 和主机 C 编译器运行无线启动、切页历史、键表和图标测试：

```bash
mkdir -p build
cc -std=c11 -Itests/host/stubs -Imain tests/host/test_aic.c main/mp_aic.c -o build/test_aic
./build/test_aic
cc -std=c11 -Itests/host/stubs -Imain tests/host/test_ble_start.c -o build/test_ble_start
./build/test_ble_start
cc -std=gnu11 -DMP_WIRELESS_HIL -Itests/host/wireless_stubs -Itests/host/stubs -Imain \
  tests/host/test_wifi_start.c -o build/test_wifi_start
./build/test_wifi_start
cc -std=c11 -Imain tests/host/test_page_history.c -o build/test_page_history
./build/test_page_history
cc -std=c11 -Itests/host/stubs -Icomponents/macropad_config/include -Icomponents/macropad_config \
  tests/host/test_config.c components/macropad_config/{mp_config,mp_yaml,mp_layout,mp_keynames,mp_keyboard}.c -o build/test_config
./build/test_config main/default_macropad.yaml examples/software-deck/macropad.yaml examples/custom-deck/macropad.yaml
cc -std=c11 -Itests/host/stubs -Icomponents/macropad_config/include \
  -Icomponents/macropad_image/include -Icomponents/macropad_image \
  tests/host/test_image.c components/macropad_image/{mp_image,stb_image_impl}.c -o build/test_image
./build/test_image tests/host/fixtures examples/software-deck/{macropad-apps,fallback-icons}/*.png
```

</details>

**更多文档** · [使用与开发索引](docs/README.md) · [TF 读卡器](docs/tf-reader.md) · [板级资源与 HIL 测试](docs/board-resources.md)

## 第三方资源与许可

| 随仓库提供的内容 | 许可与来源 |
| --- | --- |
| ESP Board Manager 生成的板级 C 文件 | [Espressif Modified MIT](components/gen_bmgr_codes/LICENSE)，仅供配合乐鑫产品使用。 |
| PocketJS 组件与开机图形 | [组件来源与本地修改](components/pocketjs/README.md) · [MIT](components/pocketjs/pocket_runtime/LICENSE) · [开机图形来源](main/assets/NOTICE.md) |
| stb_image 图像解码器 | [上游许可文本](components/macropad_image/STB_LICENSE.txt) |
| Deck Sans 基础字体与完整映射字库 / Deck Symbols 字体子集 | [字体来源](ui/fonts/NOTICE.txt) · [SIL OFL 1.1](ui/fonts/OFL.txt) |
| 桌面软件快捷键包的公共图标 | [逐图来源](examples/software-deck/README.md#图标来源) · [Tabler MIT](examples/software-deck/icon-licenses/Tabler-MIT.txt) · [Simple Icons CC0](examples/software-deck/icon-licenses/Simple-Icons-CC0.txt) |
