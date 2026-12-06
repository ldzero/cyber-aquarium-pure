# 赛博鱼缸 · ASCII Cyber Aquarium

浮在 Windows 桌面上的字符鱼缸桌宠：无边框、背景全透明——桌面上只看得见字符和那圈辉光。

**主开发版本：Win32 原生 C++ 版**（单文件 ~400KB，内存 12~16MB，CPU 2~8% 单核）。
Electron 版已归档为参考实现，见 `legacy-electron/`，不再主动迭代。

`v1.5.0-native` · MIT · Windows 10/11 x64 · [原生版技术文档](docs/native.md) · [架构与 AI 修改手册](docs/ARCHITECTURE.md)

![赛博鱼缸](shots-native/pure-light.png)

## 快速上手（玩家）

1. 双击 `启动赛博鱼缸.cmd`（首次会自动编译，需 PATH 里有 MinGW-w64 `g++`）。
2. 点水面撒鱼食；点鱼吓它；停在鱼身上摸它出 ♥；右击空白出菜单。
3. 默认是「纯净画面」：只有鱼，画布全透明；菜单 →「纯净画面」可切回完整缸（水面/水草/沙床/螃蟹/HUD）。
4. 存档在 `%APPDATA%\cyber-aquarium\`，删掉即恢复默认。

> 不想看代码只想养鱼：去 [Releases](https://github.com/PanXingcheng01/cyber-aquarium/releases) 下打包好的安装版/便携版（当前为 Electron 版，原生版安装包尚未发布）。

## 鱼的生命周期与繁殖（v1.5）

每条鱼都有完整的电子宠物式一生：

- **幼鱼 → 成鱼**：出生时体型是成鱼的 68%，约 5 分钟长成。
- **衰老**：寿命 600~1080 秒随机；过了 75% 寿命开始褪色、变慢。
- **濒死**：停止社交、慢慢沉底、整体变淡，约 7 秒后死亡。
- **死亡特效**：组成鱼的符号逐个解体，带身份色下落、翻滚、落地回弹，最后淡出消失。
- **死亡规则**（菜单可调）：温和（老死 + 长期饿死）/ 只老死 / 不死亡。
- **繁殖**：两条成鱼满足心情/饥饿/亲密度条件时靠近产卵；幼鱼继承父母一方品种。自然繁殖上限 6 条，防止鱼太多占用资源；只剩 2 条时会加速回补。

## 开发（开发者）

```bat
:: 编译（约 10 秒）
build-native.cmd

:: 启动
build\cyber-aquarium.exe

:: 自检（改完必跑）
build\cyber-aquarium.exe --selftest    :: 交互回归（含繁殖上限断言）
build\cyber-aquarium.exe --statetest   :: 存档往返
build\cyber-aquarium.exe --menutest    :: 菜单几何
build\cyber-aquarium.exe --clicktest   :: 点击链路
build\cyber-aquarium.exe --bench 8     :: 纯合成基准
```

## 代码结构（原生版为主线）

```text
cyber-aquarium/
├── src/                      # 主程序源码（C++17，12 个文件）
│   ├── aq.h                  # 所有常量、结构体、跨模块接口（先看这里）
│   ├── sim-core.cpp          # 品种表/体长参数/SAT 档位/颜色/随机数
│   ├── sim-fish.cpp          # 鱼行为状态机 + 生命周期 + 繁殖
│   ├── sim-crab.cpp           # 螃蟹心情状态机
│   ├── sim-env.cpp           # 鱼食/气泡/气石/水草/浮尘/爱心/水流/碰撞/抚摸/死亡碎片
│   ├── sim.cpp                # simStep 主循环 + 存档读写 + 初始化
│   ├── fb.cpp                 # 帧缓冲混合原语（32bpp ARGB DIB）
│   ├── draw.cpp               # 场景合成（字符网格/水面/水草/螃蟹/像素鱼/HUD/沙床）
│   ├── font.cpp               # GDI 位图字库烘焙 + 辉光掩码
│   ├── glyphfish.cpp          # 符号鱼逐字位姿（摆尾/张口/眨眼/吞咽/转身）
│   ├── menu.cpp               # 右键菜单/鱼状态面板/手册面板
│   └── main.cpp              # Win32 分层窗口/消息循环/鼠标交互/测试入口
├── docs/
│   ├── ARCHITECTURE.md       # 模块地图 + AI 修改手册（改代码前先读）
│   └── native.md             # 原生版完整技术文档
├── build-native.cmd          # 一键编译
├── 启动赛博鱼缸.cmd           # 一键启动
├── legacy-electron/           # 【归档】Electron 版行为模型参考，不再迭代
├── shots-native/              # 自检截图
└── plugins/themes/           # 主题包目录（原生版尚未接入，预留）
```

## 开发流程约定

1. **新功能先在 C++ 版实现**（`src/`）；Electron 版（`legacy-electron/app/`）只作行为模型对照，不再跟进。
2. 改行为常量（鱼速/饥饿/性格权重/繁殖阈值等）时，以 `src/aq.h` 为唯一事实来源。
3. 提交前跑 `--selftest` + `--statetest` + `--menutest` + `--clicktest`，必须全绿。
4. 版本号：`package.json`（legacy）不再代表原生版；原生版版本写在 `docs/native.md` 顶部。

## 与 Electron 版的关系

| 项 | Electron 版（legacy） | C++ 版（主线） |
| --- | --- | --- |
| 状态 | 归档参考 | 主开发 |
| 渲染 | Canvas 2D + Chromium | 位图字库 + 分层窗口 |
| 内存 | ~340 MB | 12~16 MB |
| CPU | ~19% | 2~8% 单核 |
| 产物 | 285 MB 运行时 | ~400 KB 单 exe |
| 行为模型 | 事实来源（已被 C++ 逐条对齐） | 已对齐，后续独立演进 |

已知未移植项：主题包（`plugins/themes/*.json`）、独立手册窗口、托盘图标。详见 `docs/native.md`「已知限制」。

## 来源与致谢

本项目基于开源项目 [PanXingcheng01/cyber-aquarium](https://github.com/PanXingcheng01/cyber-aquarium)（MIT License）的 Win32 原生 C++ 版本二次开发。

- 原始版权归 **PanXingcheng** 所有，`LICENSE` 中保留原始版权声明与许可全文；
- 本仓库在上游基础上的修改：鱼的完整生命周期（成长/衰老/濒死/死亡碎片）、繁殖与人口控制、P0 性能优化、架构与开发文档补全；
- 上游的行为模型、常量与渲染思路仍是本项目的重要参考，感谢原作者的开放与分享；
- 如原作者希望调整署名或使用方式，请通过 Issue 联系。

## License

MIT（见 `LICENSE`），保留上游版权声明。
