# Cyber Aquarium pure

浮在 Windows 桌面上的赛博鱼缸：无边框、无缸体装饰，桌面上只看得见游动的鱼和一圈辉光。背景可切深色 / 玻璃 / 全透明三档。

![Cyber Aquarium pure](shots-native/pure-light-v15.png)

`v1.5.0` · MIT · Windows 10/11 x64 · [技术文档](docs/native.md) · [架构与 AI 修改手册](docs/ARCHITECTURE.md)

## 下载安装（普通用户）

1. 打开 [Releases](https://github.com/ldzero/cyber-aquarium-pure/releases) 页面。
2. 下载最新的 `cyber-aquarium.exe`。
3. 放到任意文件夹（建议纯英文路径），双击即可运行——免安装、无额外运行库、单文件约 400 KB。

想开机自动出现：把 exe 的快捷方式放进启动文件夹（`Win+R` 输入 `shell:startup`）。

| 项 | 说明 |
|---|---|
| 系统要求 | Windows 10 / 11 64 位 |
| 内存 | 12~16 MB |
| CPU | 2~8%（单核） |
| 首次运行提示 | 程序未签名，SmartScreen 可能拦截：点「更多信息」→「仍要运行」 |

## 怎么玩

| 操作 | 效果 |
|---|---|
| 点击鱼 | 吓它一下 |
| 点击空白处 | 撒鱼食 |
| 拖动画面 | 移动鱼缸位置 |
| 右键 | 打开设置菜单 |

## 菜单功能

| 菜单项 | 说明 |
|---|---|
| 查看鱼状态 | 列出每条鱼的编号、品种、饥饿、心情、亲密、年龄 |
| 撒一把鱼食 | 一次在水面撒 5 处鱼食 |
| 再加一条鱼 / 捞走一条鱼 | 手动增加或减少鱼的数量 |
| 换一缸清水 | 鱼受惊重新落水，状态刷新 |
| 换一缸水草 | 重新布置水草（纯鱼画面下不可见） |
| 死亡规则 | 温和（老死 + 长期饿死）/ 只老死 / 不死亡 |
| 尺寸 | 小 / 中 / 大，按屏幕 DPI 自动选择初始档位 |
| 背景 | 深色（不透明底板）/ 玻璃（半透明）/ 全透明 |
| 扫描线 | 开 / 关，叠加 CRT 扫描线效果 |
| 像素鱼 | 切换到像素鱼画法 |
| 符号鱼动态 | 切换到符号鱼画法（默认） |
| 总在最前 | 开 / 关窗口置顶 |
| 用户手册 | 打开内置操作说明 |
| 退出 | 关闭程序 |

> 画法只有两种：**像素鱼** 和 **符号鱼动态**，在菜单里随时切换，行为、交互、存档完全一致。

## 鱼会做什么

- **长大**：幼鱼出生时只有成鱼的 68% 大小，约 5 分钟长成。
- **变老**：寿命 10~18 分钟；老了会褪色、游得更慢。
- **繁殖**：两条成鱼的心情、饱食、亲密度都达标时靠近会产卵，幼鱼继承父母一方的品种；数量会自然控制在 2~6 条，避免占满画面。
- **死亡**：濒死时停止社交、慢慢沉底、整体变淡；死后组成鱼身的符号会散开、翻滚着落到底部，再淡出。

## 常见问题

**鱼不动了？** 鱼会睡觉和悬停，属于正常行为。点一下或喂食就会醒。
**点空白处没反应？** 只有鱼缸水域范围内才会撒食；画布透明区域不接收鼠标点击，请在鱼附近或窗口内操作。
**存档在哪里？** `%APPDATA%\cyber-aquarium\native-state.txt`，删掉即恢复一个全新的鱼缸。
**怎么退出？** 右键菜单点「退出」；或按 `Esc` 关闭菜单后再右键退出。
**会占很多资源吗？** 15fps 固定步进，内存 12~16 MB，日常几乎无感。

## 开发者

```bat
:: 编译（MinGW-w64 g++，C++17，约 10 秒）
build-native.cmd

:: 启动
build\cyber-aquarium.exe

:: 自检（改完必跑，退出码必须全 0）
build\cyber-aquarium.exe --selftest     :: 交互回归（含繁殖上限断言）
build\cyber-aquarium.exe --statetest    :: 存档往返
build\cyber-aquarium.exe --menutest     :: 菜单几何
build\cyber-aquarium.exe --clicktest    :: 点击链路

:: 性能与运动诊断
build\cyber-aquarium.exe --bench 8
build\cyber-aquarium.exe --motion
```

源码结构（`src/`，C++17）：

```text
├── aq.h            # 所有常量、结构体、跨模块接口（先看这里）
├── sim-core.cpp    # 品种表 / 体长参数 / SAT 档位 / 颜色
├── sim-fish.cpp    # 鱼行为状态机 + 生命周期 + 繁殖
├── sim-crab.cpp    # 螃蟹心情状态机
├── sim-env.cpp     # 鱼食/气泡/水草/浮尘/爱心/水流/死亡碎片
├── sim.cpp         # simStep 主循环 + 存档读写 + 初始化
├── fb.cpp          # 帧缓冲混合原语（32bpp ARGB DIB）
├── draw.cpp        # 纯鱼画面合成 + 背景底板 + 像素鱼
├── font.cpp        # GDI 位图字库烘焙 + 辉光掩码
├── glyphfish.cpp   # 符号鱼逐字位姿（摆尾/张口/眨眼/吞咽/转身）
├── menu.cpp        # 右键菜单 / 鱼状态面板 / 手册面板
└── main.cpp        # Win32 分层窗口 / 消息循环 / 鼠标交互 / 测试入口
```

改代码前请先读 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)（模块地图、AI 修改手册、验证流程、已知边界）。提交前四套自检必须全绿。

## 来源与致谢

本项目基于开源项目 [PanXingcheng01/cyber-aquarium](https://github.com/PanXingcheng01/cyber-aquarium)（MIT License）的 Win32 原生 C++ 版本二次开发。

- 原始版权归 **PanXingcheng** 所有，`LICENSE` 中保留原始版权声明与许可全文；
- 本仓库在上游基础上的修改：鱼的完整生命周期（成长/衰老/濒死/死亡碎片）、繁殖与人口控制、P0 性能优化、纯鱼画面与三档背景、架构与开发文档补全；
- 上游的行为模型、常量与渲染思路仍是本项目的重要参考，感谢原作者的开放与分享；
- 如原作者希望调整署名或使用方式，请通过 Issue 联系。

## License

MIT（见 [LICENSE](LICENSE)），保留上游版权声明。
