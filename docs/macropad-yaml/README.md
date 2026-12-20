# PJS Macro Pad YAML 离线文档包

把整个 `macropad-yaml` 文件夹复制到 TF 卡根目录，打开[编写指南](macropad-yaml-guide.md)。设备加载的是 `configs/` 中选中的 YAML，或卡根目录的兼容文件 `macropad.yaml`；复制文档包不会更换当前键表。

| 资料 | 用途 |
| --- | --- |
| [旧键表升级指南](navigation-profiles-guide.md) | 保留卡根原件，另建多文件键表，配置 N×M 导航并在板上验收。 |
| [编写指南](macropad-yaml-guide.md) | 查看顶部导航网格、文件选择与保存、键帽高亮、五种按键动作、切页历史及加载步骤。 |
| [完整模板](examples/template/macropad.yaml) | 逐步对照「复制」、`Shift+Space` 和 `Vim gg` 的按下与释放，另含按住、媒体键、切页及高亮。 |
| [键名表](reference/keynames.md) | 查普通键、修饰键、媒体键的名称、别名和 HID 用法码。 |
| [内置键表](reference/default_macropad.yaml) | 查五个内置页面的 ID、键位和动作。 |
| [Work / Design 双页示例](examples/custom-deck/macropad.yaml) | 对照[字母图标](images/custom-ascii.png)和[图片图标](images/custom-image.png)的实机效果。 |

**从旧版升级：** 保留 `version: 1` 和原有键表。键盘键与媒体键随手指按下、抬起；`sequence` 把最后一个 `down` 后的所有 `up` 留到松手时发送。详见[按键动作](macropad-yaml-guide.md#按键动作)。

**启用模板或示例：**把示例 YAML 另存为卡上的 `configs/work.yaml`，将 `icons/` 复制到卡根目录，然后在「配置读取」中选择 `work.yaml`。要保留现有键位，可只把需要的页或键位合并到现有 `macropad.yaml`，并复制用到的图标。
