# SAN14 Companion

三国志14 威力加强版双屏辅助操作界面，面向 Peanuts Native / Eden Duo 的独立开发项目。

目标是让玩家在下屏点具体指令，在上屏直接进入原版操作弹窗。上屏继续负责地图、城池和部队操作，以及弹窗中的选人、选目标和确认。弹窗打开后，下屏保留对应指令的高亮。

## 安装

本包面向《三国志14 威力加强传承版》亚洲版 1.1.1（`0100CD4012DCA000`）。原版游戏需已能在花生中启动。

- [花生中文分支 0.1.11.1 及以上](https://github.com/Fuck996/peanuts-native/releases)可在「设置 → 屏幕 → 双屏伴侣」从 4NPC 安装源在线安装。退出游戏，找到《三国志14》，安装后重新启动游戏。
- 也可从 [Releases](https://github.com/Fuck996/San14-Companion/releases) 下载原始 `.dsmod.zip`，在同一页面选择「从文件安装」。

[小红书](https://xhslink.cn/o/A6lISDxIPiT) · [B 站](https://space.bilibili.com/3706971291126166) · [GitHub](https://github.com/Fuck996/San14-Companion)

## 当前交付

浏览器原型覆盖传承版 40 项和原威力加强版 32 项，可模拟未解锁隐藏、不可用置灰和空弹窗快速切换。支持 RP Duo 4:3、16:10、16:9、1:1、3:4、9:16 和跟随窗口比例。菜单目录和原生组件分开维护。

[交互原型](prototype/index.html) · [战略阶段设计图](prototype/design-map.png) · [弹窗打开后的设计图](prototype/design-command.png) · [组件清单](companion/components.json)

首页显示当前势力的资金、兵粮、兵力、在任武将数，以及原版日期和剩余命令书。首页和顶部状态栏使用 ImageGen 生成的汉代风格透明位图。宽屏首页横排四张势力卡，下方依次为势力命令、地图显示和情报。窄屏将势力卡排成两列，地图显示和情报分列下方左右。状态栏显示设备时间、FPS、CPU 和 GPU 温度、电量与充电状态。CPU 和 GPU 分别读取各自最高有效温区，70°C 起橙色，80°C 起红色。

势力命令在左侧显示大分类，左上角的返回首页按钮与分类同尺寸，右侧显示指令。窄屏将分类排在上方两行，指令改为单列滚动。点击分类只切换下屏列表，点击具体指令会从地图打开原版操作窗。已接入 20 种操作窗的原版 B 返回路径。切换会等待原版弹窗动画结束，再按当前焦点打开目标。原版进入其他确认画面时，导航停止并交还手柄。禁用状态在原版显示该分类时更新，尚未读取的列表会在首次打开时核对可用性。

原版弹窗切换期间保留下屏按钮的显示，等原版窗口确认后再更新高亮和实际变化的可用状态。

「地图显示」打开下屏势力地图，沿用原版「势力详情」小地图的势力色。可滚动图例显示当前战局的君主名和对应色块，本势力在第一行。地图从当前游戏读取地形和据点数据，并在下屏绘制。[实机结果、参考实现与构建条件](research.md)

上屏性能叠层由花生控制。只对本游戏关闭时，可在花生应用外部目录的 `env-0100CD4012DCA000.txt` 设置 `DM_OVERLAY=0`。移除这条覆盖后按花生原设置显示，修改在重启游戏后生效。

## 导出组件

安装 Pillow，使用 Noto Serif CJK 的简体中文 Bold 字体及其 OFL 文件。切换 `--edition pk` 可导出原威力加强版布局。输出位于 `dist/layout-fixtures/`。[Noto Serif CJK](https://github.com/notofonts/noto-cjk/tree/Serif2.003/Serif)

```sh
python3 -m pip install Pillow
python3 companion/build.py --edition complete --font /path/NotoSerifSC-Bold.otf --font-license /path/OFL.txt
```

原生模块编译 `companion/module.cpp`、`companion/navigation.cpp`、`companion/live_state.cpp`、`companion/faction_data.cpp` 和 `companion/system_hud.cpp`，使用 C++20 和 Peanuts `dm/peanuts/rt/mods` 下的 ABI 头文件。使用 Android NDK 生成 arm64 共享库后，将路径传给 `--android-module`。添加 `--package` 可导出传承版的测试安装包。

## 开源许可

本次变更起，4NPC 有权重新授权的项目源码和自制资源采用 [MIT + NO CLAUDE（MITNC-1.0）](LICENSE)，属于源码可见许可，不是标准 MIT 开源许可。变更前已发布版本仍保留其[原 MIT 许可](https://github.com/Fuck996/San14-Companion/blob/f9298e49a027e0564707e564097881e1f9242cd9/LICENSE)。

第三方内容不改许可。安装包使用的 Noto Serif CJK 字体图集仍遵循 SIL Open Font License 1.1，附带的 `dualscreen/type/OFL.txt` 包含版权和许可全文。
