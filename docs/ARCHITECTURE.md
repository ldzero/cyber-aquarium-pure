# 赛博鱼缸 · 架构与 AI 修改手册

> 给后续 AI 工具（和人）看的：这个项目怎么组织、改哪里、怎么验证。

## 一句话前提

**画面里只有鱼。** 水面、水草、沙床、螃蟹、HUD、边框都已经从代码里删掉了，
不是「隐藏开关」，是连同它们的模拟、存档、菜单项一起移除。
所以不要再去找 `minimal` 之类的开关，也不要以为某个分支只是没打开。

删掉它们的原因很直接：这些东西在 1.5 的呈现里一帧都画不出来（画布只画鱼），
但每帧仍在跑碰撞、步进水草、算气石节奏——纯属白烧 CPU，还让「菜单项点了没反应」。

## 模块地图（src/）

```
┌─────────────────────────────────────────────────────────────┐
│ main.cpp        Win32 分层窗口、消息循环、命令行测试入口      │
└──────────────┬──────────────────────────────────────────────┘
               │ 调用
               ▼
┌──────────────────────────┐   ┌──────────────────────────────┐
│ 模拟层（sim-*.cpp）      │   │ 绘制层（draw/fb/font/glyphfish）│
│                          │   │                              │
│ sim-core   常量/品种/档位 │   │ fb        帧缓冲原语（混合）  │
│ sim-fish   行为+生命周期  │   │ draw      画面合成            │
│ sim-env    鱼食/气泡/爱心 │   │ font      位图字库烘焙        │
│ sim        主调度/存档    │   │ glyphfish 符号鱼逐字位姿      │
│ species-json 品种表解析   │   │ menu      菜单/状态/手册      │
└──────────────────────────┘   └──────────────────────────────┘
               │                              │
               └──────► Model M（全局，aq.h）◄┘
```

**全局只有一个模型**：`Model M`（定义在 sim-core.cpp，aq.h 里 extern）。所有模块通过它读写状态，
没有类层次、没有回调。模拟和渲染都是单线程 15fps 固定步进，全局 struct 比面向对象更直接。

## 文件职责速查

| 文件 | 行数 | 改什么去这里 |
| --- | --- | --- |
| [aq.h](../src/aq.h) | ~460 | 所有常量、结构体、跨模块接口。**先看这里再动手** |
| [sim-core.cpp](../src/sim-core.cpp) | ~128 | 品种表、体长参数、饱食档位、颜色 |
| [sim-fish.cpp](../src/sim-fish.cpp) | ~940 | 鱼的行为状态机、生命周期（age/growth/mood/affinity/dying）、繁殖 |
| [sim-env.cpp](../src/sim-env.cpp) | ~303 | 鱼食、气泡（含互斥散开）、爱心、死亡碎片、碰撞软分离（行为后再补一次）、抚摸 |
| [sim.cpp](../src/sim.cpp) | ~286 | simStep 主循环、存档读写、初始化。**一般不动** |
| [species-json.cpp](../src/species-json.cpp) | ~321 | species.json 解析与模板生成。**改解析器先看「改品种表解析」那节** |
| [fb.cpp](../src/fb.cpp) | ~230 | 帧缓冲混合原语。**除非要改渲染管线，否则别动** |
| [draw.cpp](../src/draw.cpp) | ~553 | 三种鱼的画法、鱼食/气泡/爱心/死亡碎片、背景板、扫描线 |
| [font.cpp](../src/font.cpp) | ~307 | GDI 烘字形到 8bpp 掩码、辉光模糊 |
| [glyphfish.cpp](../src/glyphfish.cpp) | ~445 | 符号鱼逐字位姿：摆尾、张口、眨眼、吞咽、转身 |
| [menu.cpp](../src/menu.cpp) | ~552 | 右键菜单布局、鱼状态面板、手册面板 |
| [main.cpp](../src/main.cpp) | ~1423 | Win32 窗口、鼠标交互、命令行测试入口 |

## 一帧是怎么过的

1. `WM_TIMER`（8ms 一跳）累加时间，够 1/15 秒就 `simStep(FRAME_MS/1000)`，可能一帧补多步。
2. `simStep`：`simStepEntities()`（鱼食/气泡/爱心/碎片/碰撞/抚摸）→ 逐条 `stepFish()`
   → 扣饱食、推进摆尾相位、`glyphFishStep()`（符号鱼的视觉状态）→ `stepReproduce()`。
3. 主循环画一帧：深色/玻璃档先 `memcpy` 离屏底板，再 `drawPureScene()`（鱼食 → 死亡碎片 →
   鱼 → 小记号 → 气泡），然后 `drawOverlay()`（标签/菜单/面板），最后可选扫描线。
4. `UpdateLayeredWindow(ULW_ALPHA)` 提交。

**渲染层只读 M**；写 M 的只能是 `sim-*.cpp` 和主循环里的交互入口。

## 鱼的生命周期

每条 `Fish` 的相关字段（[aq.h](../src/aq.h)）：

| 字段 | 范围 | 含义 |
|---|---|---|
| `age` | 0~lifespan | 已活秒数 |
| `lifespan` | 600~1080 | 总寿命（秒） |
| `growth` | 0~1 | 幼鱼 0 → 成鱼 1（约 300 秒） |
| `mood` | 0~100 | 心情：吃食 +5、抚摸 +、被吓 -10，向「饱食×0.38 + 亲密×0.18」回归 |
| `affinity` | 0~100 | 亲密度：抚摸涨、吃食微涨、被吓降；不喂食也会每秒 +0.08 |
| `starveT` | 秒 | 连续空胃时长（温和档判饿死） |
| `dying` | 秒 | >0 = 濒死倒计时（约 7 秒） |
| `dead` | bool | 濒死结束，等主循环生成死亡碎片并移除 |
| `reproduceCd` | 秒 | 个体繁殖冷却 |

**死亡规则**（`M.deathRule`，菜单可调）：
- `DR_GENTLE`（0，默认）：老死 + 连续空胃 50 秒饿死
- `DR_OLD`（1）：只老死
- `DR_NONE`（2）：只衰老，永不死亡

**死亡特效**：`spawnDeathGlyphs(f)` 把 `f.body[]` 每个字符拆成 `DeathGlyph` 粒子，
`stepDeathGlyphs()` 推进重力/阻尼/摇曳/落地回弹/淡出，`drawDeathGlyphsPure()` 用
`fbMaskXform` 带旋转缩放画出来。

## 繁殖

`stepReproduce()` 在主循环末尾调用：
- 两条成鱼（`growth >= 0.8`），不要求同品种（幼鱼随机继承父母一方）
- 双方 `mood >= 50`、`satiety >= 12`、`affinity >= 40`、距离 ≤ 3.6 格
- 全局 `M.breedCd <= 0`、每条亲鱼 `reproduceCd <= 0`，按 35% 概率产卵
- 只剩 ≤2 条时放宽到 mood 35 / aff 25 / 距离 7 / 概率 100%，全局间隔 30~50 秒

人口控制：`FISH_MAX = 8`（手动/读档硬上限）、`FISH_BREED_MAX = 6`（自然繁殖上限）、
`REPRODUCE_GAP = 120s`。

## AI 修改手册（按任务类型）

### 改游速 / 饥饿 / 性格阈值
→ [aq.h](../src/aq.h) 顶部常量区（`FISH_SPEED`、`HUNGER_*`、`CHASE_SPEED`、`SLEEP_WEIGHT`）。
→ 行为细节在 [sim-fish.cpp](../src/sim-fish.cpp)：`cursorPull()` 是性格反应，`stepFish()` 是主状态机。

### 改转身频率（鱼老是掉头）
`dir` 是「画面上该朝哪边」的唯一来源，它被三处改：`steerTo()` 按 `vx` 符号、追食按食物方位、
受惊按远离方向。巡游态里 `vx` 穿过 0 就等于掉头（还要播 0.5 秒压缩动画），所以「掉多少次、掉得多硬」
取决于两件事：**换航点的策略**，以及**朝向能不能一帧内翻过去**。

已经定型的五条规则（前三条是航点，后两条是模型本身）：

1. **选点不许落在正后方**：`pickWay()` 会丢掉 `(nx - f.x) * f.dir < -2.5` 的候选。旧规则
   「7 个候选里挑最远的」天然指向身后，实测 47.5% 的新航点在反方向 → 换一次点掉一次头。
2. **到点判定认「越过」**：`steerTo()` 里除 1.1 格半径，还认 `dot(航点-位置, v) < 0 && d < 4`。
   只靠半径的话，带惯性的鱼会绕着航点转圈进不去，只能等 `wayT` 超时换点（实测超时 117 次
   vs 到点 64 次），换点频率翻倍就是掉头机会翻倍。
3. **`dir` 有滞回**：`|vx| > 0.22` 才认掉头（原 0.10）。阈值太低时 `vx` 在 0 附近一抖就翻身。
4. **群游是 boids 三力，不再改航点**：`flockForce()` 只输出一个方向偏置（分离 1.10 / 聚合 0.70 /
   对齐 0.55，感知半径 13 格），由 `steerTo()` 叠到导航方向上。旧做法是把 `wx/wy` 每帧往同伴
   重心挪 26%，航点会一步跳到鱼身后 → 鱼为了追它当场折返，实测掉头的 85% 来自这里。
5. **朝向有转向速率限制**：`steerTo()` 每帧最多转 `TURN_RATE_CRUISE = 1.55 rad/s`（≈89°/秒），
   所以 180° 折返至少要 2 秒。这条才是「不硬掉头」的根 —— 只把群游力调小，掉头依然是一帧翻过去。

实测（4 条鱼 × 300 秒 × 3 个种子，临时副本里加计数探针）：
**40.9 → 25.2（改航点策略）→ 12.8 次/分·缸**（每缸 9.3 → 18 秒一次）。
同时「并排同向」的鱼从 13% 升到 18%，最大单帧转角从 **170.6° 降到 84°**（84° 那一下是撞墙反弹，
玻璃是真的硬，这里允许瞬转），超过 20°/帧 的帧从 2% 降到 0%。

注意区分两种「改法」：把群游力每帧限幅到 0.06 格也能把掉头压到 10 次/分，但成群率会从 99% 掉到
79%、离散半径 7.6 → 14.1 格，等于把鱼群拆散；boids 是 94%、10.7 格，代价小得多。**别再用「限幅」
去换掉头率。**


### 改生命周期 / 繁殖参数
→ [aq.h](../src/aq.h) 生命周期与繁殖常量（`GROW_SECONDS`、`STARVE_DEATH`、`DYING_SECONDS`、`REPRODUCE_*`）。
→ 行为在 `stepReproduce()` 与 `stepFish()` 末尾；碎片在 [sim-env.cpp](../src/sim-env.cpp)。

### 加一种新鱼
→ 改 `%APPDATA%\cyber-aquarium\species.json` 即可，不用重编译：
  `name / base / greed / color / body / bodyOrder / bodyLen / temper / sleepWeight / petDwell / petHeartGap`。
→ `body` 按「头 → 尾」写（`<·)))><`），部位只由位置决定：第 1 个 = 头、第 2 个 = 眼、
  第 3 个（长度≥5 时）= 鳃、最后 2 个 = 尾、其余 = 身。详见 `glyphfish.cpp` 的 `roleOf()`。
→ 内置默认值在 [sim-core.cpp](../src/sim-core.cpp) 的 `initDefaultSpecies()`（首次启动生成模板用）。

### 改鱼的画法
→ 三态互斥，统一走 `renderModeSet(0 网格 / 1 像素 / 2 符号)`。
→ 像素鱼：[draw.cpp](../src/draw.cpp) 的 `fishGeo` / `spineWave` / `drawPixelFish`。
→ 符号鱼：[glyphfish.cpp](../src/glyphfish.cpp) 全部。
→ 网格字符：[draw.cpp](../src/draw.cpp) 的 `drawFishSpritePure()`。

### 加一个菜单项
→ [aq.h](../src/aq.h) 的 `MenuId` 枚举加一项。
→ [menu.cpp](../src/menu.cpp) 的 `ITEMS[]` 加一行、`valueOf()` 加取值、`menuInvoke()` 加动作。
→ 菜单字号会自动缩到放得下窗口，不需要手工调布局。

### 改存档格式
→ [sim.cpp](../src/sim.cpp) 的 `stateSave()` / `stateLoad()`。**必须保持向后兼容**：
  新字段一律追加在末尾，读档按 `sscanf` 的 `got` 数判断缺哪些字段。

### 改品种表解析
→ [species-json.cpp](../src/species-json.cpp)。两个已经踩过的坑：
1. `\uXXXX` 转义必须一次跳过 **6** 个字符（`\`+`u`+4 位）。只跳 5 个再 +2 会多吃掉后面一个正常字符，
   鱼身会少一截。
2. `bodyLen` 只能用来「截短」，不能用来「拉长」——拉长就会读到 `SpeciesDef::body` 里没初始化的码点，
   屏幕上画出一个方框（1.5 之前的鱼尾乱码就是这么来的）。

### 改字形烘焙
→ [font.cpp](../src/font.cpp)。三个已经踩过的坑：
1. **`propAtlas()` 的 `cw` 有意留 0**（比例字体按字形步进走，没有「一格」的概念）。
   写成 `if (cw <= 0 || ch <= 0) return nullptr` 这种校验，会让菜单/帮助/状态栏**一个字都画不出来**，
   面板只剩一块空底色 —— 而 `--menutest` 只量几何，完全测不出来。只能查 `ch`。
2. **等宽模式的位图宽度不能锁死在 `cw`**。Consolas 里没有的字形（`゜` U+309C、`彡` U+5F61
   这类 CJK / 假名区字符）GDI 会 font linking 到中文字体，步进是整整两格；只给一格宽，
   右半边直接被裁掉：小圆圈整个变白，三撇只剩左边一撇。
3. **宽字形（步进超过一格）要用 `FW_BOLD` 重烘一次**。它们在等宽字号的像素高度下笔画极细，
   符号鱼又按墨迹高度等比缩，不加重就糊成一块深色。

## 验证流程（每次改完必跑）

```bat
build-native.cmd

build\cyber-aquarium.exe --selftest     :: 30 项，退出码必须 0
build\cyber-aquarium.exe --statetest    :: 8 项
build\cyber-aquarium.exe --menutest     :: 135 项
build\cyber-aquarium.exe --clicktest    :: 20 项（真窗口灌鼠标消息）

build\cyber-aquarium.exe --bench 8      :: 三档画法每帧耗时
build\cyber-aquarium.exe --motion       :: 60 秒运动统计
```

自检/点击测试会通过 `CYBER_AQUARIUM_STATE` 把存档改道到临时文件，不会污染真实鱼缸。

## 不变量（别踩）

1. **不要把 `Model M` 拆成多个全局变量**——所有模块共享它，拆开只会增加耦合。
2. **渲染层不许改模拟状态**：draw/fb/font/glyphfish 只读 M。
3. **Win32 只出现在 main.cpp / fb.cpp / font.cpp**，其它文件不碰 Windows API。
4. **存档字段只增不删**，读老存档缺字段用默认值补。
5. **繁殖时 vector 会扩容**：遍历用下标并锁定 `n0 = M.fish.size()`，不要持引用。
6. **画法三态互斥**：`pixelFish` / `glyphMotion` 别单独赋值，走 `renderModeSet()`。

## 已知边界

- 没有单实例锁：可以同时开多个鱼缸（各自独立运行，但会互相覆盖同一份存档）。
- 没有托盘图标，退出只能走菜单或 Esc。
- 尺寸切换会重建帧缓冲与字库缓存，有约一帧的卡顿。
- 全透明档下透明像素不接收鼠标点击（`UpdateLayeredWindow` 的命中规则），
  所以撒食要走菜单，右键一律开菜单。
- 鱼的命中判定按字符包围盒，不是曲线距离。

## 移植要点（如果要离开 Windows）

- Win32 耦合点：`main.cpp`（分层窗口/消息循环）、`fb.cpp`（CreateDIBSection）、`font.cpp`（GDI 烘字）。
- 模拟层（sim-*.cpp）完全平台无关，只依赖 `cmath`/`cstdio`/`random`。
- 渲染层真正平台相关的只有「怎么把 32bpp 缓冲区递交给屏幕」——换掉 `UpdateLayeredWindow` 即可。
- MCU：推荐 STM32H7（RGB565 + LTDC + DMA2D）或 ESP32-P4；第一约束是帧缓冲内存，第二是屏幕带宽。
