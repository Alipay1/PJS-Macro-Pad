# 使用与开发文档

## 使用

- [连接与使用](../README.md#连接与使用)：USB 键盘、换页、媒体键和设置。
- [YAML 编写指南](macropad-yaml/macropad-yaml-guide.md) · [可运行模板](macropad-yaml/examples/template/macropad.yaml) · [TF 卡离线文档包](macropad-yaml/README.md)：对照组合键和连续点按的按下、保持与释放顺序；整目录复制可离线使用。
- [旧键表升级指南](macropad-yaml/navigation-profiles-guide.md)：添加顶部页面导航，保留原件并切换不同 YAML。
- [桌面软件快捷键包](../examples/software-deck/README.md)：安装到 TF 卡及各应用的使用条件。
- [TF 读卡器](tf-reader.md)：打开、退出、重新加载键表，以及无法打开卷时的排查。

## 开发

- [更新 YAML 文档包](../tools/build_macropad_yaml_docs.py)：在仓库根目录运行 `python tools/build_macropad_yaml_docs.py` 从指南生成模板，并同步键名和资源；`--check` 校验内容，`--zip` 另生成 `build/macropad-yaml.zip`。
- [构建与烧录](../README.md#构建与烧录)：板级依赖、PocketJS 构建输入和主机测试。
- [板级资源与 HIL](board-resources.md)：资源所有权、事件接口和串口验收方法。
- [开机流程](board-startup.md) · [触摸采样](touch-controller.md) · [无线启动](wireless-startup.md) · [轮盘与显示](display-rendering.md)

复测命令中的 `COM3` 是示例串口。生成的抓屏、日志和采样数据放在 `captures/`。
