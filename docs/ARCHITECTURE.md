# 赛博鱼缸 · 架构与 AI 修改手册

> 给后续 AI 工具（和人）看的：这个项目怎么组织、改哪里、怎么验证。

## 模块地图（src/）

```
┌─────────────────────────────────────────────────────────────┐
│ main.cpp        Win32 分层窗口、消息循环、命令行测试入口      │
└──────────────┬──────────────────────────────────────────────┘
               │ 调用
               ▼
┌──────────────────────────┐   ┌──────────────────────────────┐
│ 模拟层（sim-*.cpp）      │   │ 渲染层（draw/fb/font/glyphfish）│
│                          │   │                              │
│ sim-core   常量/品种/SAT  │   │ fb        帧缓冲原语（混合）  │
│ sim-fish   鱼行为+生命周期│   │ draw      场景合成           │
│ sim-crab   螃蟹行为       │   │ font      位图字库烘焙       │
│ sim-env   鱼食/气泡/水流  │   │ glyphfish 符号鱼逐字位姿     │
│ sim        主调度/存档     │   │ menu      右键菜单/状态面板   │
└──────────────────────────┘   └──────────────────────────────┘
               │                              │
               └──────► Model M（全局，aq.h）◄┘
```

**全局只有一个模型**：`Model M`（定义在 sim-core.cpp，aq.h 里 extern）。所有模块通过它读写状态，没有类层次、没有回调。这是故意的——模拟和渲染都是单线程 15fps 固定步进，全局 struct 比面向对象更直接。

## 文件职责速查

| 文件 | 行数 | 改什么去这里 |
| --- | --- | --- |
| [aq.h](../src/aq.h) | ~420 | 所有常量、结构体、跨模块接口。**先看这里再动手** |
| [sim-core.cpp](../src/sim-core.cpp) | ~150 | 鱼品种表、体长参数、SAT 档位、颜色 |
| [sim-fish.cpp](../src/sim-fish.cpp) | ~520 | 鱼的行为状态机、生命周期（age/growth/mood/affinity/dying）、繁殖 |
| [sim-crab.cpp](../src/sim-crab.cpp) | ~160 | 螃蟹心情、夹人、让路 |
| [sim-env.cpp](../src/sim-env.cpp) | ~380 | 鱼食、气泡、气石、水草、浮尘、爱心、沙尘、水流、碰撞、抚摸、死亡碎片 |
| [sim.cpp](../src/sim.cpp) | ~320 | simStep 主循环、存档读写、初始化。**一般不动** |
| [fb.cpp](../src/fb.cpp) | ~250 | 帧缓冲混合原语。**除非要改渲染管线，否则别动** |
| [draw.cpp](../src/draw.cpp) | ~920 | 所有「怎么画」：字符网格、水面、水草、螃蟹、像素鱼、HUD、沙床 |
| [font.cpp](../src/font.cpp) | ~260 | GDI 烘字形到 8bpp 掩码、辉光模糊 |
| [glyphfish.cpp](../src/glyphfish.cpp) | ~430 | 符号鱼逐字位姿：摆尾、张口、眨眼、吞咽、转身 |
| [menu.cpp](../src/menu.cpp) | ~470 | 右键菜单布局、鱼状态面板、手册面板 |
| [main.cpp](../src/main.cpp) | ~1100 | Win32 窗口、鼠标交互、命令行测试入口 |

## 鱼的生命周期（v1.5 新增）

每条 `Fish` 新增了以下字段（在 [aq.h](../src/aq.h) 的 `struct Fish` 末尾）：

| 字段 | 范围 | 含义 |
|---|---|---|
| `age` | 0~lifespan | 已活秒数 |
| `lifespan` | 600~1080 | 总寿命（秒） |
| `growth` | 0~1 | 幼鱼 0 → 成鱼 1（约 300 秒） |
| `mood` | 0~100 | 心情：吃食+5、抚摸+、被吓-10，向「饱食×0.38 + 亲密×0.18」回归 |
| `affinity` | 0~100 | 亲密度：抚摸涨、吃食微涨、被吓降；不喂食也会自然积累 |
| `starveT` | 秒 | 连续空胃时长（温和档判饿死） |
| `dying` | 秒 | >0 = 濒死倒计时（7 秒） |
| `dead` | bool | 濒死结束，等主循环生成死亡碎片并移除 |
| `reproduceCd` | 秒 | 个体繁殖冷却 |

**死亡规则**（`M.deathRule`，菜单可调）：
- `DR_GENTLE`（0，默认）：老死 + 连续空胃 50 秒饿死
- `DR_OLD`（1）：只老死
- `DR_NONE`（2）：只衰老，永不死亡

**死亡特效**：鱼死后调用 `spawnDeathGlyphs(f)`，把 `f.body[]` 的每个字符拆成 `DeathGlyph` 粒子，在 [sim-env.cpp](../src/sim-env.cpp) 的 `stepDeathGlyphs()` 里推进：重力下落、各自终端速度、左右摇曳、落地回弹、淡出。绘制在 [draw.cpp](../src/draw.cpp) 的 `drawDeathGlyphsPure()`，走 `fbMaskXform` 带旋转和缩放。

## 繁殖（v1.5 新增）

**触发条件**（[sim-fish.cpp](../src/sim-fish.cpp) 的 `stepReproduce()`）：
- 两条成鱼（`growth >= 0.8`），不要求同品种（幼鱼随机继承父母一方品种）
- 双方 `mood >= 50`、`satiety >= 12`、`affinity >= 40`
- 距离 ≤ 3.6 格
- 全局 `M.breedCd <= 0`、每条亲鱼 `reproduceCd <= 0`
- 按 35% 概率产卵；只剩 ≤2 条时放宽到 mood 35 / aff 25 / 距离 7 / 概率 100%

**人口控制**：
- `FISH_MAX = 8`：硬上限（手动加鱼/读档）
- `FISH_BREED_MAX = 6`：自然繁殖上限
- `REPRODUCE_GAP = 120s`：两次繁殖间全局间隔
- 每次产卵后亲鱼扣 2 点饥饿、进入 180 秒冷却；全局 `breedCd` 写入存档

## AI 修改手册（按任务类型）

### 我想改鱼的游速 / 饥饿 / 性格阈值
→ [aq.h](../src/aq.h) 顶部常量区（`FISH_SPEED`、`HUNGER_*`、`CHASE_SPEED`、`SLEEP_WEIGHT`）。
→ 行为细节在 [sim-fish.cpp](../src/sim-fish.cpp)：`cursorPull()` 是性格反应，`stepFish()` 是主状态机。

### 我想改生命周期 / 繁殖参数
→ [aq.h](../src/aq.h) 生命周期与繁殖常量区（`GROW_SECONDS`、`STARVE_DEATH`、`DYING_SECONDS`、`REPRODUCE_*`）。
→ 行为逻辑在 [sim-fish.cpp](../src/sim-fish.cpp) 的 `stepReproduce()` 和 `stepFish()` 末尾的生命周期段。
→ 死亡碎片在 [sim-env.cpp](../src/sim-env.cpp) 的 `stepDeathGlyphs()` / `spawnDeathGlyphs()`。

### 我想加一种新鱼
→ [sim-core.cpp](../src/sim-core.cpp) 的 `SPECIES[]` 加一行（注意 Temper 枚举只有 4 种，要加性格得改 aq.h）。
→ body 字符串按「头 → 尾」写，且按鱼头朝左绘制（ASCII 惯例，如 `<O)))><`）：第 1 个 = 鱼头、第 2 个 = 鱼眼、第 3 个 = 鱼鳃、最后 2 个 = 鱼尾、其余 = 鱼身。部位只由位置决定，与字形无关（见 [glyphfish.cpp](../src/glyphfish.cpp) 的 `roleOf`）。
→ [aq.h](../src/aq.h) 的 `Temper` 枚举和 `PET_DWELL` / `PET_HEART_GAP` / `SLEEP_WEIGHT` 数组。

### 我想改鱼的画法（像素/符号/字符）
→ 三种画法互斥，由 `renderModeSet(0/1/2)` 切换。
→ 像素鱼：[draw.cpp](../src/draw.cpp) 的 `drawPixelFish()` + `spineWave()`。
→ 符号鱼动态：[glyphfish.cpp](../src/glyphfish.cpp) 全部。
→ 字符鱼（最原始）：[sim-fish.cpp](../src/sim-fish.cpp) 的 `fishRender()` 展开字形 + [draw.cpp](../src/draw.cpp) 的 `composeFish()`。

### 我想改布景（水草/气泡/沙床）
→ 生成逻辑：[sim-env.cpp](../src/sim-env.cpp) 的 `seedPlants()` / `seedVents()` / `seedDust()`。
→ 绘制逻辑：[draw.cpp](../src/draw.cpp) 的 `drawPlants()` / `drawBubbles()` / `drawSand()`。

### 我想加一个菜单项
→ [aq.h](../src/aq.h) 的 `MenuId` 枚举加一项。
→ [menu.cpp](../src/menu.cpp) 的 `menuLabel()` 加文案、`menuInvoke()` 加动作、`geom()` 加布局。

### 我想改存档格式
→ [sim.cpp](../src/sim.cpp) 的 `stateSave()` / `stateLoad()`。**必须保持向后兼容**（老存档能读），参考 `minimal=` / `breed=` 字段的迁移逻辑。当前 fish 行已到 31 字段（age/lifespan/growth/mood/affinity/reproduceCd），新增字段一律追加在末尾。

## 验证流程（每次改完必跑）

```bat
:: 1. 编译
build-native.cmd

:: 2. 四套自检（必须全绿）
build\cyber-aquarium.exe --selftest     :: 交互回归（含繁殖上限断言）
build\cyber-aquarium.exe --statetest    :: 存档往返
build\cyber-aquarium.exe --menutest     :: 菜单几何
build\cyber-aquarium.exe --clicktest    :: 点击链路

:: 3. 可选：性能与运动诊断
build\cyber-aquarium.exe --bench 8     :: 纯合成基准
build\cyber-aquarium.exe --motion      :: 60 秒运动统计
```

**注意**：跑自检前先关掉正在运行的鱼缸（单实例锁）。

## 已知边界（别踩）

1. **不要把 `Model M` 拆成多个全局变量**——所有模块共享它，拆开只会增加耦合。
2. **不要在渲染层（draw/fb/font）里改模拟状态**——它们只读 M，写 M 的只能是 sim-*.cpp。
3. **Win32 只出现在 main.cpp 和 fb.cpp**（fb.cpp 用 GDI 创建 DIB）。font.cpp 也用 GDI 烘字。其它文件不碰 Windows API。
4. **存档字段只增不删**：读老存档时缺字段用默认值补上（见 stateLoad 的 fish= 行 sscanf 的 `got` 判断）。
5. **单实例锁**：第二次启动会直接退出，调试时先 `Get-Process cyber-aquarium | Stop-Process`。
6. **繁殖时 vector 会扩容**：遍历时用下标并锁定 `n0 = M.fish.size()`，不要持引用。

## 性能优化现状（v1.5）

已落地的无观感损失优化：
1. 深色主题下 `paint()` 直接 memcpy 底板，跳过 `fbClear`（省一整帧写入）。
2. 符号鱼姿态每帧只算一次（`drawGlyphFishLayer()`），辉光与鱼身共用；`mouthPx()` 只算头部。
3. 字形查表（`Atlas::get` / `atlasFor`）移出循环，缓存 `Atlas*`。
4. 扫描线压暗+提亮合并为一趟全屏遍历。

实测：small/medium/large 每帧约 2.2 / 3.5 / 6.1 ms（含 DWM 提交）。

## 移植要点（如果要离开 Windows）

- Win32 耦合点：`main.cpp`（分层窗口/消息循环）、`fb.cpp`（CreateDIBSection）、`font.cpp`（GDI 烘字）。
- 模拟层（sim-*.cpp）**完全平台无关**，只依赖 `cmath`/`cstdio`/`random`。
- 渲染层里真正平台相关的只有「怎么把 32bpp 缓冲区递交给屏幕」——替换 `UpdateLayeredWindow` 为别的 presenting API 即可。
- **MCU 评估**：推荐 STM32H7（RGB565 + LTDC + DMA2D）或 ESP32-P4；需改为 RGB565、预烘焙字形、脏矩形、定点运算。行为/繁殖/生命周期对 MCU 完全不构成压力，第一约束是帧缓冲内存，第二是屏幕带宽。
