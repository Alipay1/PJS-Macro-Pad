# 桌面软件快捷键页 · SD 资源

软件包共 **38 个分类页、375 个快捷键**。每页 2×5，标题为「软件 · 类别」，同一软件的分类共用轮盘图标。录制页特意留出空格，不绑定未经确认的操作。键盘只发送 USB HID 按键，不启动程序，也不自动切换前台应用。

| 软件 / 环境 | 页标题中的分类 | 页 / 键 |
| --- | --- | ---: |
| Windows 11 | 系统工具、窗口与桌面、资源管理器 | 3 / 30 |
| Linux（GNOME） | 桌面、工作区、终端 | 3 / 30 |
| Vim | 光标移动、模式与插入、修改与查找 | 3 / 30 |
| Photoshop | 常用工具、图层选区、画笔与视图 | 3 / 30 |
| Premiere | 播放导航、出入点与标记、时间线剪辑 | 3 / 30 |
| Illusion（Boris FX Particle Illusion） | 舞台与播放、工程与布局 | 2 / 20 |
| Adobe Illustrator | 绘图、对象 | 2 / 20 |
| AMD Software: Adrenalin Edition | 录制与回放 | 1 / 9 |
| NVIDIA App / ShadowPlay | 录制与回放 | 1 / 6 |

其他分类：Altium Designer（原理图编辑、PCB 视图、PCB 布线），SolidCraft（草图、实体建模、视图），KiCad（原理图、PCB 布局、PCB 布线），Word（编辑与查找、字体格式、段落与样式），PowerPoint（幻灯片编辑、放映控制），Excel（单元格编辑、工作表导航、公式与数据）。

## 安装到卡

**先更新固件，再安装完整页包。** 旧固件最多 32 页，且不包含全部新增汉字。本版不设固定页数；页表按配置动态分配。仍要求单份 YAML 不超过 **64 KiB**，合并内置页后总按钮数不超过 **512**，每页不超过 64 格。空卡使用本包后轮盘上是 **43 页、425 键**，其中 5 页是固件内置页。卡上额外的自定义页按实际数量另计。

从 PJS Macro Pad 项目的根目录运行：

```powershell
python -m pip install PyYAML pyserial
# 在键盘设置中打开读卡器，或使用下面的 --root 方式
python tools/install_software_deck.py
# 普通读卡器：把 E:\ 换成实际确认的卡根目录
# python tools/install_software_deck.py --root E:\
```

安装器只自动识别板子的 USB FAT 卷。它先检查页、图标冲突和容量，再把原 YAML 备份到项目的 `captures/card-backups/`。若整页仍与已发行旧版完全一致，只更新复核过的键帽或动作，不重写其他页面、启动页、亮度或注释。`SPACEBAR` 与 `SPACE` 等价。重复安装不产生改动；遇到同 ID 的自定义页、被修改的图标或无法保留的按键内注释，会停止而不是覆盖。写完后在屏上退出读卡器即可加载。

如需准备一个可手动复制的**空卡包**而不连接键盘：

```powershell
New-Item -ItemType Directory -Force build/sd-pack | Out-Null
python tools/install_software_deck.py --root build/sd-pack
```

将生成的 `macropad.yaml` 和整个 `macropad-apps/` 一起放到 FAT32 卡根目录；文件中的 `/sdcard/` 是板端挂载点，不是卡上的子目录。已有配置的卡应使用安装器合并，不要直接覆盖。

## 哪些按键需要上下文

- 除 GNOME 外，系统及商业应用页按 **Windows 桌面版**默认键位设计。GNOME 的 Super 是键帽图例中的 Win；「终端」页专指 **GNOME Terminal**，不是任意 Linux 终端或 KDE。Windows 的剪贴历史需要在主机启用。
- Vim 的移动、编辑、查找从**普通模式**开始。「行首插入」依次发 `g`、`I`，在第 1 列进入插入模式；单独 `I` 会跳过缩进。「矩形选择」发 `Ctrl+Q`，兼容把 `Ctrl+V` 映射为粘贴的 Windows/gVim 配置；终端若用 `Ctrl+Q` 控制流量，要先释放该热键。`/` 打开查找提示，需要自行输入并回车。单字母和符号以英文、美式物理键位为准。
- 新包的 Altium「PCB 布线 → 拐角模式」使用 `sequence`，先升级支持该动作的固件再安装新包。已安装旧包的卡无需重装：旧 `tap: [LEFT_SHIFT, SPACE]` 与新 `sequence` 一样，触屏时先按 Shift 再按空格，手指抬起或滑出时先松空格、后松 Shift。旁边的「拐角方向」仍只发空格。
- Photoshop 的单字母工具键取决于当前工具组；出入点、匹配帧等 Premiere 命令要先选对监视器或时间线，「波纹删除」使用**时间线面板**的 Alt+Backspace。Particle Illusion 与 Illustrator 是两个不同程序，前者应在粒子编辑器内使用，不要把 `Ctrl+W` 发给宿主程序。
- 两款显卡的录制、截图、保存回放分别映射如下；「保存回放」不会补录未开启回放时的画面。先启用对应驱动的录制/游戏内覆盖层；要录桌面需允许桌面捕获，GIF、摄像头等依硬件和设置而定。在 AMD 热键设置或 NVIDIA `Alt+Z` → 设置 → 键盘快捷键核对改键。若显卡热键抢占 Adobe 等应用的组合键，请修改一端的绑定。

  | 操作 | AMD Adrenalin | NVIDIA App |
  | --- | --- | --- |
  | 开始 / 停止录制 | Ctrl+Shift+E | Alt+F9 |
  | 保存即时回放 | Ctrl+Shift+S | Alt+F10 |
  | 截图 | Ctrl+Shift+I | Alt+F1 |

- Altium「过孔尺寸」选完整的预设过孔，不只改钻孔孔径；与拐角、线宽一样，仅用于交互布线。KiCad 通孔键同样需要正在布线。SolidCraft 的 `Ctrl+Tab` / `Ctrl+Shift+Tab` 切换标签，不旋转模型。PowerPoint 放映中 PageUp/PageDown 先走动画步骤；没有待播放的动画时才翻页。Excel「工作表开头」不是当前数据表的标题行；「重算全部」用 `Ctrl+Alt+F9` 强制重算所有打开工作簿，「重算当前表」仍是 `Shift+F9`。Word 清字符格式和 Excel 整列选择都用 `Ctrl+Space`；输入法若抢占该组合键，改按键时序不能解决。

## 图标来源

卡上只需要本地 **64×64 透明 PNG**，运行时不联网。新增九套已放在 `macropad-apps/`。Windows、Adobe 三款、AMD 使用 [Tabler Icons v3.31.0](https://github.com/tabler/tabler-icons/tree/v3.31.0/icons/outline) 的相应标识；Particle Illusion 使用同库的 `sparkles` 粒子示意图（非厂商 Logo）。GNOME、Vim、NVIDIA 使用 [Simple Icons 15.0.0](https://github.com/simple-icons/simple-icons/tree/15.0.0/icons) 的标识。逐图上游文件、固定提交和配色在 [图标重建脚本](../../tools/build_software_icons.py)；[上游许可](icon-licenses/)随附。标识仅用以识别相应产品。

原六款软件若已用 `tools/extract_app_icons.ps1` 从本机程序提取图标，安装器优先使用它们。这些私有导出不随 Git 分发。干净检出会自动改用 `fallback-icons/` 的六张 Tabler 功能示意图，**不用安装任一桌面软件或运行提取脚本**。仅在维护公共 PNG 时需要联网及 `pip install CairoSVG Pillow`。

## 键位依据

- Microsoft：[Windows 快捷键](https://support.microsoft.com/en-us/accessibility/windows/keyboard-shortcuts-in-windows)；GNOME 帮助：[桌面](https://help.gnome.org/gnome-help/shell-keyboard-shortcuts.html)、[窗口与工作区](https://help.gnome.org/gnome-help/keyboard-shortcuts-set.html)、[Terminal](https://help.gnome.org/gnome-terminal/adv-keyboard-shortcuts.html)；Vim 帮助：[quickref](https://vimhelp.org/quickref.txt.html)。
- Adobe：[Photoshop 桌面键表](https://helpx.adobe.com/content/dam/help/en/photoshop/using/default-keyboard-shortcuts/photoshop-keyboard-shortcuts.pdf)、[Premiere 默认键表](https://helpx.adobe.com/premiere/desktop/get-started/keyboard-shortcuts/default-keyboard-shortcuts.html)、[Illustrator 默认键表](https://helpx.adobe.com/illustrator/desktop/get-started/preferences-and-settings/default-keyboard-shortcuts-for-illustrator.html)。Premiere 也可在本机安装目录的 `Keyboard Shortcuts/en/Adobe Premiere Pro Defaults.kys` 核对。
- Boris FX：[Particle Illusion → Keyboard Shortcuts](https://borisfx.com/documentation/continuum/bcc-particle-illusion/)。
- AMD：[录制设置与热键](https://www.amd.com/en/resources/support-articles/faqs/DH3-023.html)，并与本机已安装驱动的 `HKLM\SOFTWARE\AMD\DVR` 默认绑定交叉核对。NVIDIA：[Overlay 与录制](https://www.nvidia.com/en-us/geforce/news/nvidia-app-download-and-features/)、[启用与保存 Instant Replay 的区别](https://www.nvidia.com/en-us/geforce/news/nvidia-app-beta-update-av1-performance-tuning/)、[统计叠加层](https://www.nvidia.com/en-us/geforce/news/nvidia-app-global-dlss-overrides-rtx-40-series-smooth-motion/)。
- Altium Designer 26：[原理图](https://www.altium.com/documentation/altium-designer/shortcut-keys/schematic-editors) / [PCB](https://www.altium.com/documentation/altium-designer/shortcut-keys/pcb-editors)。SolidCraft 0.44.1：本机 `solidcraft-cli.exe commands`，参见[上游项目](https://github.com/tangency-labs/solidcraft)。KiCad 10：[Schematic Editor](https://docs.kicad.org/10.0/en/eeschema/eeschema.html) / [PCB Editor](https://docs.kicad.org/10.0/en/pcbnew/pcbnew.html) 的 Actions Reference。
- Microsoft：[Word](https://support.microsoft.com/en-us/office/keyboard-shortcuts-in-word-95ef89dd-7142-4b50-afb2-f762f663ceb2)、[PowerPoint 编辑](https://support.microsoft.com/en-us/accessibility/powerpoint/use-keyboard-shortcuts-to-create-powerpoint-presentations)、[PowerPoint 放映](https://support.microsoft.com/en-us/accessibility/powerpoint/use-keyboard-shortcuts-to-deliver-powerpoint-presentations)、[Excel](https://support.microsoft.com/en-us/office/keyboard-shortcuts-in-excel-1798d9d5-842a-42b8-9c99-9b7213f0040f)。

[自定义页面、键帽高亮与动作写法](../../docs/macropad-yaml/macropad-yaml-guide.md)。
