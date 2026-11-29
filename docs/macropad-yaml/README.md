# PJS Macro Pad YAML 离线文档包

把整个 `macropad-yaml` 文件夹复制到 TF 卡根目录，打开[编写指南](macropad-yaml-guide.md)。设备加载的是卡根目录的 `macropad.yaml`；复制文档包不会更换当前键表。

| 资料 | 用途 |
| --- | --- |
| [编写指南](macropad-yaml-guide.md) | 查看键帽高亮、五种按键动作、切页历史及加载步骤。 |
| [完整模板](examples/template/macropad.yaml) | 可直接编辑的 YAML，演示多个高亮键、组合键、按住、连续点按、媒体键和切页。 |
| [键名表](reference/keynames.md) | 查普通键、修饰键、媒体键的名称、别名和 HID 用法码。 |
| [内置键表](reference/default_macropad.yaml) | 查五个内置页面的 ID、键位和动作。 |
| [Work / Design 双页示例](examples/custom-deck/macropad.yaml) | 对照[字母图标](images/custom-ascii.png)和[图片图标](images/custom-image.png)的实机效果。 |

**启用模板或示例：**将所选示例目录中的 `macropad.yaml` 和 `icons/` 一起复制到卡根目录。要保留现有键位，可只把需要的页或键位合并到现有 `macropad.yaml`，并复制用到的图标。
