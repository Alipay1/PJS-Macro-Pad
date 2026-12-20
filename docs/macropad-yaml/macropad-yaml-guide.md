# PJS Macro Pad YAML 编写指南

每份 YAML 是一个独立键表：它定义屏幕设置、键位、页面以及顶部导航。新键表放在板载 TF 卡的 `configs/` 目录；原来的卡根目录 `macropad.yaml` 仍可使用。[模板文件](examples/template/macropad.yaml)新增「工作」页，替换内置「工具」页，两页可互相跳转。

离线查阅时，将[文档包](README.md)所在的整个 `macropad-yaml` 文件夹复制到 TF 卡根目录。

## 配置模板

**只改组合键**时，直接用 `tap` 即可。下面「复制」在手指按下时按住 Ctrl 和 C，在手指抬起时依次释放 C 和 Ctrl。若要指定每个键的先后顺序，参考「工具」页右下角的 `Shift+Space`。两种写法都使用 `version: 1`，不需要额外的延时或触发字段。

```yaml
version: 1
start_page: work
display: {rotation: 90, brightness: 70}
navigation:
  grid: {rows: 2, cols: 3}
  pages: [work, tools, edit, media, web, slides]
pages:
  - id: work
    title: 工作
    color: "#3B82F6"
    icon: {mode: ascii, value: W}
    grid: {rows: 2, cols: 2}
    keys:
      # 按下：Ctrl → C；松手：先松 C，再松 Ctrl。
      - {at: [0, 0], label: 复制, highlight: true, action: {tap: [LEFT_CTRL, C]}}
      - {at: [0, 1], label: 向左, action: {hold: [LEFT]}}
      - {at: [1, 0], label: 静音, action: {consumer: MUTE}}
      - {at: [1, 1], label: 工具, highlight: true, action: {goto: tools}}

  # tools 与内置工具页同名，替换整页。
  - id: tools
    title: 工具
    icon: {mode: image, path: /sdcard/icons/design.png}
    grid: {rows: 2, cols: 2}
    keys:
      - at: [0, 0]
        label: Vim gg
        # 第一次 G 必须先松开，第二次 G 一直保持到手指抬起。
        action:
          sequence:
            - down: G
            - up: G
            - down: G
            - up: G
      - {at: [0, 1], label: Esc, action: {tap: ['kbd:0x29']}}
      - {at: [1, 0], label: 工作, highlight: true, action: {goto: work}}
      - at: [1, 1]
        label: Shift+Space
        action:
          sequence:
            # 手指按下：按住 Shift，再按住空格。
            - down: LEFT_SHIFT
            - down: SPACE
            # 手指抬起或滑出：先松空格，再松 Shift。
            - up: SPACE
            - up: LEFT_SHIFT
```

## 字段说明

| 位置 | 字段 | 用法 |
| --- | --- | --- |
| 顶层 | `version` | 必填。格式版本，固定为整数 `1`。 |
| 顶层 | `start_page` | 必填。配置加载后显示的页 ID。 |
| 顶层 | `display` | 可选。`rotation` 是屏幕角度：`90`、`270` 为横屏，`0`、`180` 为竖屏；更改方向后重启生效。`brightness` 是背光亮度百分比，取整数 10–100。省略的项沿用内置设置。 |
| 顶层 | `navigation` | 可选。顶部下拉窗的行列数、按钮目标和排列顺序。见下节。 |
| 顶层 | `pages` | 必填。至少列出一页。用新 ID 添加页面，沿用内置 ID 则整页替换；其余内置页保留。 |
| 页面 | `id` | 必填。1–32 个英文字母、数字、`_` 或 `-`，区分大小写，在文件内唯一。 |
| 页面 | `title` | 可选。页标题，最多 64 个 UTF-8 字节；省略时显示 `id`。 |
| 页面 | `color` | 可选。页面主题色，写成带引号的 `"#RRGGBB"`。 |
| 页面 | `icon` | 可选。轮盘和顶部跳转按钮共用的图标：`mode: ascii` 配 `value`（一个英文字母）；`mode: image` 配 `path`（以 `/sdcard/` 开头的图片路径）。支持 PNG、ICO、JPG/JPEG、GIF（首帧）和 BMP。 |
| 页面 | `grid` | 必填。`rows` 为行数：横屏 1–6，竖屏 1–8；`cols` 为列数，两种方向均为 1–8。 |
| 页面 | `keys` | 必填。键位列表，空页写 `keys: []`。合并内置页后总计最多 512 个键位。 |
| 键位 | `at` | 必填。`[行, 列]` 从左上角 `[0, 0]` 起算，同页每格最多一个键，空位省略。 |
| 键位 | `label` | 可选。键帽文字，最多 96 个 UTF-8 字节。 |
| 键位 | `highlight` | 可选布尔值，不加引号。`true` 用本页主题色高亮键帽，`false` 关闭。同页可高亮多个键；只要有一个键写了此字段，其余未写的键就不高亮。整页省略时，仍只高亮 `[0, 0]` 的键。 |
| 键位 | `action` | 必填。从下表选一种动作。 |

`start_page` 和 `goto` 都可引用自定义页或[内置页](reference/default_macropad.yaml)的 ID。内置页为 `edit`、`tools`、`media`、`web`、`slides`。

### 中文键名和页标题

`label` 和 `title` 可直接填写 UTF-8 中文，例如 `label: Mu按键发言`、`label: Mu语音激活`。固件内置 Noto Sans SC 的 30,890 个字符映射，读取键表时自动补齐所需字形，包括顶部标题、导航页名和跳转键提示。不必在 TF 卡上放字体，也不需要因改字而重新烧录。修改文件后退出读卡器或重新选择键表即可。

若仍出现方框，请检查字符是否在该字体的范围内（例如部分表情不支持）。每个字号一次最多额外加载 2,048 个不同字符。末尾的 `…` 表示键帽宽度不足，与缺字不同。

## 顶部页面导航

点键盘最上方的整条标题栏（左、右两端都可点）展开导航；再点标题栏或点窗外收起。点一个图标会直接跳转并收起，不会执行目标页上的按键。角标是目标在**合并后轮盘中的页号**，从 1 开始，而不是它在下拉窗中的序号。

- `navigation.grid` 必填：`rows` 为 1–6，`cols` 为 1–8。按钮从左到右、从上到下排列，每屏显示 `rows × cols` 个；放不下时用窗底的左右箭头翻屏。末屏空格不响应点按。
- `navigation.pages` 可省略，此时列出合并后的所有页。显式列表至少一个页 ID，不能重复，必须能在合并后的页面里找到；允许列内置页，也允许只列常用页。未列出的页面仍可用轮盘和 `goto` 打开。
- 完全省略 `navigation` 时默认使用 **2 行 × 4 列、全部页面**。因此不用改已有 YAML 就能使用标题栏。想升级大型键表但不想重复维护页 ID，可以只加 `navigation: {grid: {rows: 3, cols: 5}}`。
- 使用目标页的 `icon`（字母或 TF 图片）；内置页有默认图标，无可用图片的自定义页回退到 ID 首字母。图标上的页号不随导航排序改变。

## 按键动作

键盘键和媒体键在手指按下键帽时开始发送，松手、滑出键帽或触摸中断时释放。滑到另一键不会触发新按键。长按时，电脑可能像对待实体键盘一样自动重复输入。

| 动作 | 用法 |
| --- | --- |
| `tap` | 一个键或组合键。例如 `[LEFT_CTRL, C]` 在触屏时先按 Ctrl 再按 C，松手时先松 C 再松 Ctrl。 |
| `hold` | 按下和释放时机与 `tap` 相同，键帽上另有「按住」提示。 |
| `sequence` | 按顺序执行 1–32 步。每步用 `down` 按下或用 `up` 松开一个键盘键。开始和结束时所有键都松开；同一键的按下与松开必须交替。 |
| `consumer` | 按下并保持媒体键，如 `MUTE`（静音）、`PLAY_PAUSE`（播放/暂停）或 `VOLUME_UP`（提高音量），松手时释放。 |
| `goto` | 只在同一键帽上松手时跳转到指定页面，不发送键盘输入。 |

`sequence` 以**最后一个 `down`** 为分界：触屏时按原顺序执行到这一步，松手时再依次执行末尾的 `up`。例如模板的 `Vim gg` 在触屏时发送 `G↓ → G↑ → G↓`，松手时发送最后一个 `G↑`。

| 模板中的键 | 手指按下时发送 | 保持按住 | 抬起或滑出时发送 |
| --- | --- | --- | --- |
| 复制 | Ctrl↓、C↓ | Ctrl + C | C↑、Ctrl↑ |
| Shift+Space | Shift↓、空格↓ | Shift + 空格 | 空格↑、Shift↑ |
| Vim gg | G↓、G↑、G↓ | 第二个 G | G↑ |

升级旧键表时，保留 `tap: [LEFT_SHIFT, SPACE]` 即可得到模板中相同的按下和释放顺序。不要把连续点按的 `down` 全部移到前面，否则可能变成组合键，或因重复按下被拒绝。USB 与蓝牙键盘共用同一套规则。

`tap` 和 `hold` 的列表至少有一个键，同一键只写一次。组合中的普通键一起按、一起松；修饰键先按、后松。`tap`、`hold` 和 `sequence` 同时最多按住 6 个普通键，修饰键另计。

[键盘键和媒体键名称](reference/keynames.md)不区分大小写。键盘键也可用 HID 用法码，如模板中的 `kbd:0x29` 等同于 `ESCAPE`。

## 切页历史

从顶部导航点选、拨动轮盘、点轮盘图标或点 `goto` 键切到另一页，都会记一次；停在原页不记。页码旁的 **←** 回到上一条，设置旁的 **→** 重访下一条。没有记录时，对应箭头变暗、不可点击。

最多可回退 64 次。回退后从顶部导航、轮盘或 `goto` 切到另一页，新的路径会替换原来的前进记录。重启或重新加载键表后，从 `start_page` 重新开始。

## 保存与加载

用 UTF-8 编码和空格缩进；整数字段不加引号，每个 `{…}` 或 `[…]` 写在一行内。整行注释以 `#` 开头。

1. 在 TF 卡建立 `configs/`，放入一个或多个 `.yaml` / `.yml`（扩展名不区分大小写），如 `configs/work.yaml` 和 `configs/media.yml`。只枚举这个目录的直接文件，不递归子目录；卡根的兼容入口 `macropad.yaml` 也单独列出。每份文件至多 64 KiB；单个文件名至多 255 个 UTF-8 字节。
2. 将模板的[工具页图标](examples/template/icons/design.png)复制到卡上的 `icons/design.png`。图片使用绝对路径 `/sdcard/...`，不会因 YAML 移到 `configs/` 改变。
3. 退出板载读卡器后会重读**原来选中的**文件。首次切换到另一份，请点「设置 → 配置读取」，在文件列表中点对应行；立即进入加载画面，成功后显示该文件的 `start_page`。超过一屏用箭头翻页。文件不存在或 YAML 校验不通过时保留先前可用的键表，不把错误文件设为当前文件。
4. 「配置读取」与「配置保存」按钮右侧显示当前文件名，过长会滚动。保存只回写当前文件（合并后的页面、导航配置和当前亮度），不会覆盖目录里的其他键表。若显示 `default_macropad.yaml（内置）`，第一次保存写到卡根 `macropad.yaml`。重启优先重读已记住的文件；卡不可用时使用最近的有效 Flash 备份。

**从已有卡升级**（[逐步操作与验收表](navigation-profiles-guide.md)）：在电脑先备份原文件，保留原页 ID、键位和图标路径；把副本放到 `configs/`，只增加 `navigation`。退出读卡器并在文件列表选择副本，点标题栏检查首、末页跳转后再保存。不要用示例覆盖自己的键表。

参考：[双页配置示例](examples/custom-deck/macropad.yaml) · [字母图标实机效果](images/custom-ascii.png) · [图片图标实机效果](images/custom-image.png)。
