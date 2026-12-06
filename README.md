# 赛博鱼缸 · Cyber Aquarium

一只浮在 Windows 桌面上的字符鱼缸：无边框、背景全透明，桌面上只看得见游动的鱼和一圈辉光。不挡操作、不进任务栏，可以喂食、抚摸，看它们从小鱼长大、成对繁殖。

![赛博鱼缸](shots-native/pure-light.png)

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
| 点击水面 | 撒一颗鱼食 |
| 点击鱼 | 吓它一下 |
| 鼠标停在鱼身上 | 抚摸，冒出爱心，亲密度上涨 |
| 右键空白处 | 打开设置菜单 |
| 右键鱼 | 显示这条鱼的状态（SAT 标签） |
| 拖动空白处 | 移动鱼缸位置 |

菜单里可以调整：

- **画法**：像素鱼 / 符号鱼动态 / 经典字符鱼（三选一）
- **尺寸**：小 / 中 / 大，或切到「纯净画面」（只留鱼，画布全透明）
- **死亡规则**：温和（老死 + 长期饿死）/ 只老死 / 不死亡
- **其他**：总在最前、扫描线、鱼状态面板、内置手册、退出

## 鱼会做什么

- **长大**：幼鱼出生时只有成鱼的 68% 大小，约 5 分钟长成。
- **变老**：寿命 10~18 分钟；老了会褪色、游得更慢。
- **繁殖**：两条成鱼的心情、饱食、亲密度都达标时靠近会产卵，幼鱼继承父母一方的品种；数量会自然控制在 2~6 条，避免占满画面。
- **死亡**：濒死时停止社交、慢慢沉底、整体变淡；死后组成鱼身的符号会散开、翻滚着落到底部，再淡出。

## 常见问题

**鱼不动了？** 鱼会睡觉和悬停，属于正常行为。点一下或喂食就会醒。
**点空白处没反应？** 纯净画面下只有鱼和气泡能接收点击（透明像素不响应鼠标），空白处请右键打开菜单。
**存档在哪里？** `%APPDATA%\cyber-aquarium\native-state.txt`，删掉即恢复一个全新的鱼缸。
**怎么退出？** 右键菜单点「退出」；或按 `Esc` 关闭菜单后再次右键退出。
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
├── draw.cpp        # 场景合成（字符网格/水面/水草/螃蟹/像素鱼/HUD/沙床）
├── font.cpp        # GDI 位图字库烘焙 + 辉光掩码
├── glyphfish.cpp   # 符号鱼逐字位姿（摆尾/张口/眨眼/吞咽/转身）
├── menu.cpp        # 右键菜单 / 鱼状态面板 / 手册面板
└── main.cpp        # Win32 分层窗口 / 消息循环 / 鼠标交互 / 测试入口
```

改代码前请先读 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)（模块地图、AI 修改手册、验证流程、已知边界）。提交前四套自检必须全绿。

## 来源与致谢

本项目基于开源项目 [PanXingcheng01/cyber-aquarium](https://github.com/PanXingcheng01/cyber-aquarium)（MIT License）的 Win32 原生 C++ 版本二次开发。

- 原始版权归 **PanXingcheng** 所有，`LICENSE` 中保留原始版权声明与许可全文；
- 本仓库在上游基础上的修改：鱼的完整生命周期（成长/衰老/濒死/死亡碎片）、繁殖与人口控制、P0 性能优化、架构与开发文档补全；
- 上游的行为模型、常量与渲染思路仍是本项目的重要参考，感谢原作者的开放与分享；
- 如原作者希望调整署名或使用方式，请通过 Issue 联系。

## License

MIT（见 [LICENSE](LICENSE)），保留上游版权声明。
