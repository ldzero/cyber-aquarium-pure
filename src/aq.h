// 赛博鱼缸 · 原生实现（Win32 + C++ + 位图字库）
// 与 Electron 版共用同一套行为模型；渲染改为「字形位图 + 32bpp 预乘帧缓冲 + 分层窗口」。
#pragma once
#define WIN32_LEAN_AND_MEAN
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <map>
#include <algorithm>

typedef uint32_t u32; // 0x00RRGGBB
typedef uint32_t cpt; // 码点

// ---------------------------------------------------------------- 网格与布局
constexpr int COLS = 55;
constexpr int ROWS = 22;
constexpr int WATER_TOP = 2;
constexpr int WATER_BOTTOM = 19;
constexpr int SEABED_ROW = 20;
constexpr int HUD_ROW = 21;

struct Layout {
  int cellW, cellH, pad, width, height;
};
Layout layoutFor(const wchar_t* name);

// 鱼的三种画法互斥：0 = 网格字符（原版） 1 = 像素扫掠 2 = 符号动态。
// paint() 里像素鱼优先，两个布尔同开时符号动态会被无声压掉 —— 所以只走这里改。
void renderModeSet(int m);
int renderModeGet();

// ---------------------------------------------------------------- 调色板（对应 app.js 的 P）
namespace P {
constexpr u32 frame = 0x1f8f8a, frameHi = 0x63f7e8;
constexpr u32 fishA = 0x6ef9ff, fishB = 0xff8ada, fishC = 0xffe28a;
constexpr u32 pellet = 0xffb347, bubble = 0x8fd8ff;
constexpr u32 plant = 0x2fbf8f, plantDim = 0x1c6f5e;
constexpr u32 hud = 0x9ffcff, hudWarn = 0xffc457, hudAlarm = 0xff6b6b;
constexpr u32 seal = 0x17484d, dust = 0x1c6f74;
constexpr u32 sand = 0x3ac4b0;
// 螃蟹
constexpr u32 crabClaw = 0xffb36b, crabBody = 0xff7a45, crabLeg = 0xc2643c;
constexpr u32 crabEye = 0xffe9a8, crabEyeDim = 0xc9a06a, crabFlash = 0xffd166, crabSand = 0xa2705a;
} // namespace P

// ---------------------------------------------------------------- 生理常量（与 app.js 同值）
constexpr double FISH_SPEED = 0.85;
constexpr double APPETITE_FULL = 99.0;
constexpr double DIGEST_MIN = 6, DIGEST_MAX = 12;
constexpr double HUNGRY = 40, STARVING = 15, HUNGER_EMPTY = 0.01;
constexpr double HUNGER_SPEED[4] = {1.0, 0.9, 0.65, 0.45};
constexpr double HUNGER_GREY[4] = {0.0, 0.18, 0.46, 0.72};
constexpr u32 HUNGER_GREY_TO = 0x6b8f8f;
constexpr double CHASE_SPEED[4] = {1.9, 2.2, 2.6, 3.0};
constexpr double SAT_DRAIN = 100.0 / (5 * 3600);
constexpr double SAT_MOVE_DRAIN = 0.0018;
constexpr double SAT_SCARE_COST = 0.35;
constexpr double SAT_MAX_SPEED = 14;
constexpr double OFFLINE_SAT_RATE = 0.1;
constexpr double FRAME_MS = 1000.0 / 15;

// 气泡：全局生成预算 + 总量上限，避免受惊时铺满画面
constexpr int BUBBLE_CAP = 12;
constexpr double BUBBLE_RATE = 2.6;   // 每秒最多生成几颗
constexpr double BUBBLE_BURST = 4.0;  // 预算上限（攒着也不超过这个数）

// 鱼身摆动：尾部摆幅上限（单位=行），头部恒为 0
constexpr double WAG_MAX = 0.62;

enum Temper { T_SHY = 0, T_STILL = 1, T_CALM = 2, T_CLOWN = 3 };
constexpr double PET_DWELL[4] = {0.85, 0.60, 0.55, 0.45};   // shy/still/calm/clown
constexpr double PET_HEART_GAP[4] = {0.95, 0.78, 0.85, 0.62};
constexpr double PET_MAX_TIME = 2.5, PET_COOL = 10.0, PET_MIN_SAT = 15.0;
constexpr double HEART_LIFE = 1.15, HEART_RISE = 1.7;
constexpr int HEART_CAP = 12;
constexpr double SLEEP_WEIGHT[4] = {0.8, 1.8, 2.2, 1.2}; // 按 Temper 索引

// ---------------------------------------------------------------- 生命周期
// 电子宠物式的一生：幼鱼 → 成鱼 → 衰老 → 濒死 → 死亡（符号拆解落底）。
// 死亡规则可在菜单里切三档，默认「温和」：老死 + 长期饿死，让缸里的鱼不会永葆青春。
enum DeathRule { DR_GENTLE = 0, DR_OLD = 1, DR_NONE = 2 };
constexpr double GROW_SECONDS = 300.0;  // 幼鱼长到成鱼所需时间
constexpr double FISH_GROW_MIN = 0.68;  // 幼鱼体型 = 成鱼的这个比例
constexpr double STARVE_DEATH = 50.0;   // 连续空胃多少秒会饿死（仅温和档）
constexpr double DYING_SECONDS = 7.0;   // 濒死到彻底消失的时长
constexpr double AGE_GREY_FROM = 0.75;  // 寿命过了这个比例开始显老

// ---------------------------------------------------------------- 繁殖
// 繁殖条件：两条成鱼靠近、心情好、不挨饿、亲密度够，就有概率产卵。
// 不要求同品种：开局固定是 4 个不同品种，若只允许同品种，缸里永远凑不出一对。
constexpr int FISH_MAX = 8;             // 硬上限（手动加鱼/读档），避免占用过多计算资源
constexpr int FISH_BREED_MAX = 6;       // 自然繁殖上限：到 6 条就不再繁殖
constexpr double REPRODUCE_DIST = 3.6;  // 亲鱼需要靠近到的格数
constexpr double REPRODUCE_COOLDOWN = 180.0; // 每条亲鱼产卵后的冷却（秒）
constexpr double REPRODUCE_GAP = 120.0;      // 两次繁殖之间的全局间隔（秒）
constexpr double REPRODUCE_GAP_SCARCE = 30.0;// 只剩 2 条时的回补间隔
constexpr double REPRODUCE_PROB = 0.35; // 满足条件时的产卵概率
constexpr double REPRODUCE_MIN_MOOD = 50.0; // 心情低于此值不繁殖
constexpr double REPRODUCE_MIN_SAT = 12.0;  // 饥饿低于此值（快饿死）不繁殖
constexpr double REPRODUCE_MIN_AFF = 40.0;  // 亲密度低于此值不繁殖

// ---------------------------------------------------------------- 生物数据
// 品种定义：外观 + 性格参数一体化。新增品种不需要改 Temper 枚举。
struct SpeciesDef {
  const char* key;          // 品种 ID（JSON 里的 name）
  double base, greed;       // 游速、贪吃系数
  u32 color;                // 体色 #rrggbb
  char32_t body[12];        // 鱼身字符序列（第 1 个 = 鱼头，第 2 个 = 鱼眼，最后 2 个 = 鱼尾）
  int bodyLen;              // 体长（字符数）
  int temper;               // 性格索引（0=shy 1=still 2=calm 3=clown）
  double sleepWeight;       // 状态机里睡眠的权重
  double petDwell;          // 抚摸所需停留时间（秒）
  double petHeartGap;       // 两次爱心间隔（秒）
};
extern std::vector<SpeciesDef> SPECIES;
void initDefaultSpecies();   // 确保 SPECIES 有内置默认值（首次初始化用）

struct BodySize { int foodMin, foodMax; double sleepK, dropK, glowK, waterK; };
BodySize bodySizeFor(int len);

// ---------------------------------------------------------------- 模型
enum FishMode { F_CRUISE = 0, F_IDLE = 1, F_BURST = 2, F_SLEEP = 3 };
enum Paint { PAINT_MONO = 0, PAINT_DUO = 1, PAINT_RAINBOW = 2, PAINT_CLOWN = 3 };

struct Fish {
  int id = 0;
  Temper temper = T_CLOWN;
  Paint paint = PAINT_CLOWN;
  int len = 0;
  char32_t body[12] = {}; // 「头 → 尾」：0 头、1 眼、2 鳃、末 2 位尾；按朝左书写（<O)))><）
  u32 idCol[12] = {}; // 身份色，出生定死（跟 JS fishLookColor 一致）
  double x = 0, y = 0;
  int dir = 1;
  double base = 2.4, greed = 1.25;
  double satiety = 72;
  FishMode mode = F_CRUISE;
  double modeT = 3, think = 0, seed = 0;
  double scare = 0, bumpT = 0, bumpDir = 1;
  // 受惊传染：邻近同伴延迟一小段时间才炸开；方向背离被吓的那条鱼
  double scareDelay = 0;
  int scareDir = 0, scareDirY = 0;
  double petT = 0, petCool = 0, trail = 0, glowT = 0;
  bool falling = false, returning = false;
  double dropVy = 0, dropY = 0, scatterDir = 1, outT = 0;
  char32_t emote = 0;
  double emoteLife = 0, emoteT = 0;
  int orbit = 0;
  double restT = 0; // 吃完歇着（对应 JS 的 fullT / rest）
  // ---- 生命周期：出生时定下寿命，年龄随真实时间推进
  double age = 0;        // 已存活秒数
  double lifespan = 900; // 寿命（秒）
  double growth = 1;     // 成长度 0=幼鱼 1=成鱼（只影响体型与一点点游速）
  double mood = 70;      // 心情 0~100，受饥饿/抚摸/惊吓影响
  double affinity = 20;  // 亲密度 0~100，抚摸与投喂会涨，惊吓会掉
  double starveT = 0;    // 连续空胃时长（温和档用来判饿死）
  double reproduceCd = 0; // 繁殖冷却时间（秒）
  double dying = 0;      // >0 = 濒死倒计时，停止一切社交行为
  bool dead = false;     // 濒死结束，等 sim 主循环生成死亡特效并移除
  // 追食认领：锁定一粒细胞直到吃完或超时，避免几条鱼每帧重算距离、反复让来让去
  int aimPellet = -1;
  double aimT = 0;

  // ---- 游动质感（v1.4）：速度有惯性、巡游走航点、划水有节奏、身体会摆
  double vx = 0, vy = 0;      // 平滑后的速度（格/秒）
  double wx = 0, wy = 0;      // 巡游航点
  double wayT = 0;            // 航点剩余时间，超时换一个
  bool hasWay = false;
  double effort = 1;          // 划水强度（冲刺-滑行节奏）
  double effortTarget = 1;
  double effortT = 0;
  double tailPhase = 0;       // 摆尾相位
  double wag = 0.18;          // 身体摆幅（0 = 僵硬，WAG_MAX = 很活）

  // ---- 符号鱼动态（移植自 preview/fishlab.html 的 pose/step）
  // 这里只放「视觉状态」，不改行为：f.dir 仍然是行为层给出的目标朝向，
  // gFace 是画面上真正朝的方向，两者不同时播一段转身压缩动画。
  int gFace = 0;              // 0 = 还没初始化
  double gTurnT = 0;          // 转身剩余时间
  int gTurnTo = 0;
  double gTurnKick = 0;       // 转身时尾巴多甩一下
  double gMouth = 0;          // 张口 0~1
  double gBreathe = 0;        // 呼吸（体节等比鼓起）
  double gBlink = 0;          // 眨眼
  double gBlinkT = 2.4;
  double gGulp = -1;          // 吞咽包块沿身体下滑的位置（u），-1 = 没有
  double gChew = 0;           // 咀嚼（体节轻微起伏）
  double gPuffT = 2.0;        // 下一口泡泡的倒计时
  double gPuffTmr = 0;        // 本口已吐时长
  int gPuffN = 0, gPuffDone = 0;
};

enum CrabMode { C_SLEEP = 0, C_WANDER, C_CHASE, C_FLEE, C_DODGE };
struct Crab {
  double x = 24, y = 18, yTarget = 18, rowT = 25;
  int dir = 1;
  CrabMode mode = C_WANDER;
  double modeT = 2.5, pinch = 0, walk = 0, speed = 0, stride = 0, exciteT = 0, air = 0;
  int puffs = 1, dodgeDir = 0;
  bool escapeRow = false;
};

// 水草：kind 0 细叶 / 1 藤蔓 / 2 羽毛；layer 0 背景（暗、矮） / 1 前景（亮、高）
struct Plant {
  double x = 0, h = 4, amp = 2, rate = 0.45, phase = 0, push = 0;
  int tone = 0, buds = 0;
  int kind = 0, layer = 1;
  double lean = 0; // 出生时自带的倾斜，让每根草姿态不同
};

struct Pellet {
  double x = 0, y = 0, vy = 1.6, sway = 0, age = 0;
  bool settled = false;
  int id = 0;
};
// depth 0=远 1=近：决定字号、亮度、上浮速度与摆动幅度，也决定绘制层
struct Bubble {
  double x = 0, y = 0, vy = 0, wob = 0;
  double r = 1, depth = 0.5, age = 0;
  // 来源：鱼吐的（含游动尾迹）还是气石冒的。纯净画面只留前者 ——
  // 没有水草和沙床时，凭空从底部冒上来的气泡会读成「画面漏了」。
  bool fromFish = false;
};
struct Dust { double x = 0, y = 0, vy = 0, a = 0; };
struct Heart { double x = 0, y = 0, age = 0; };
struct Puff { double x = 0, y = 0, age = 0; };

// 死亡特效：鱼死后，组成鱼的每个符号变成独立碎片，慢慢落向缸底，
// 落地后停留一会儿再淡出。它不是「布景」，所以纯净画面同样要画。
struct DeathGlyph {
  double x = 0, y = 0;     // 格坐标
  double vx = 0, vy = 0;   // 速度（格/秒）
  double vt = 2.4;         // 每片自己的终端速度，落得有快有慢
  double sway = 0;         // 横向摇曳相位
  double rot = 0;          // 翻滚角度
  double spin = 0;         // 翻滚角速度
  double scale = 1;        // 单片大小（远处略小，增加纵深）
  double delay = 0;        // 离体延迟：尾巴先散、头最后散
  double age = 0;          // 存活时长
  double landT = 0;        // 落地时刻
  double landY = 18.6;     // 落点行（每片略有高低）
  double fade = 1;         // 透明度 1 → 0
  int bounces = 0;         // 落地小弹跳次数
  bool landed = false;
  char32_t ch = 0;
  u32 col = 0;
};

struct Model {
  // 视图状态
  int sizeIdx = 1; // 0 small 1 medium 2 large
  // 背景三档：0=深色不透明 / 1=半透明玻璃（带 alpha，桌面隐约透出）/ 2=全透明。
  // dark 只表示「要不要铺那块深色底板」，由 bgMode 派生（0/1 为 true，2 为 false），
  // 老的绘制代码一律读 M.dark，不用关心三档差异。
  int bgMode = 0;
  bool dark = false;
  bool alwaysOnTop = true;
  bool scanline = false;
  // 鱼的表示方式：true = 像素扫掠（连续脊椎，可蜿蜒）；false = 字形拼接（原版）
  bool pixelFish = false;
  // 字形拼接时是否启用「逐字位移/旋转/等比缩放」的动态（移植自 fishlab）。
  // 关掉就退回原来整串钉在字符网格上的画法，方便 A/B 对比。
  // 注意：和 pixelFish 是**互斥**的，都通过 renderModeSet() 改，别单独赋值。
  bool glyphMotion = true;
  // 纯净画面：画布上只画鱼（和鱼自己吐的泡），不画水面/水草/沙床/螃蟹/HUD/边框。
  // 这是「只保留鱼」的展示模式，也是现在默认的画面。
  bool minimal = true;
  // 死亡规则：0=温和（老死 + 长期饿死） 1=只老死 2=不死亡（只衰老）
  int deathRule = DR_GENTLE;
  // 生物
  std::vector<Fish> fish;
  Crab crab;
  std::vector<Plant> plants;
  std::vector<Pellet> pellets;
  std::vector<Bubble> bubbles;
  std::vector<Dust> dust;
  std::vector<Heart> hearts;
  std::vector<Puff> puffs;
  std::vector<DeathGlyph> deathGlyphs;
  // 布景
  int sandSeed = 421;
  double t = 0;
  double freshT = 0, pearlT = 0, surfaceKick = 0, surfaceCenter = COLS / 2.0;
  double tilt = 0, heave = 0;
  struct { double vx = 0, vy = 0, energy = 0; } water;
  // 气泡预算与气石（固定冒泡点，给画面留节奏）
  double bubbleBudget = 2.0;
  struct Vent { double x = 0, t = 0; };
  Vent vents[3];
  int ventN = 0;
  // 光标（格坐标）
  struct { double x = -1, y = -1; bool inside = false; double stamp = 0; } cursor;
  // 交互状态
  double petHold = 0;
  int petFishId = -1;
  double petHeartT = 0;
  int taggedFish = -1;
  double tagUntil = 0;
  // 统计（自检/基准用）
  int feeds = 0, scares = 0, pets = 0, pinches = 0, frames = 0;
  double breedCd = 0; // 全局繁殖间隔：避免刚死一条就立刻补满
  double lastStepMs = 0, lastPaintMs = 0;
  double qpcFreq = 1000.0;
  int pelletSeq = 0;
};

extern Model M;
extern Layout L;

// 工具
double rnd(double a, double b);
int rndi(int a, int b);
double clampd(double v, double lo, double hi);
u32 mixHex(u32 a, u32 b, double t);
int hungerTier(const Fish& f);
u32 satToneOf(double sat);
int satTierOf(double sat);
double tankSat();
double lowestSat();

// 模拟
void simInit(bool fresh);
void simSeed(unsigned s);   // 固定随机种子（截图/回放用）
void simStep(double dt);
int loadSpeciesFromJson();  // 从 %APPDATA%\species.json 加载品种表（首次启动生成模板）
void addFish(int temperOrMinus1, double satiety);
// 按品种表下标出生（不随机、不出变体），初始化时用来保证品种不重复
void addFishSpecies(int idx, double satiety);
void spawnPellet(double x, double y);
void spawnBubble(double x, double y);
void spawnHeart(double x, double y); // 生育/抚摸共用的爱心生成
void clickAt(double col, double row);   // 格坐标
void feedAt(double col, double row);
void scareFish(Fish& f);
void pinchCrab();
void pourAll();
void stirWater(double power);
void seedPlants();
void seedDust();
void seedVents();
Fish* fishAt(int col, int row);
bool crabAt(int col, int row);
bool teasingCrab();
double crabCX();            // 螃蟹几何中心（格坐标）

// 生命周期（渲染/存档共用）
double fishBodyScale(const Fish& f);  // 体型缩放：幼鱼 < 1，成鱼 = 1
double fishAgeGrey(const Fish& f);    // 衰老/濒死的灰化程度 0~1
void spawnDeathGlyphs(const Fish& f); // 鱼死亡时把鱼身符号拆成掉落碎片

// 模块内部接口（拆分后跨文件用，不对外）
void stepFish(Fish& f, double dt);
void stepCrab(double dt);

// 渲染用：把一条鱼展开成「每列字形 + 每列纵向偏移（行）」，绘制与辉光共用同一份结果
int fishRender(const Fish& f, char32_t* out, int* dr);
// 屏幕格 i（左→右）对应的 body 下标（body[] 为「头 → 尾」），配色用
int fishCellBodyIdx(const Fish& f, int i);
// 字符的左右镜像（<↔>、(↔)、[↔]、/↔\）。鱼身按「朝左」书写，朝右时逐字镜像
char32_t mirrorFishChar(char32_t c);

// ---------------------------------------------------------------- 像素鱼（连续脊椎 + 扫掠填充）
// 与字符渲染共用同一份运动状态，只换身体的表示方式，切换开关不改变行为。
// 脊椎参数 s∈[0,1]：0 = 头，1 = 尾。
void fishSpine(const Fish& f, int n, double* sx, double* sy, double* sh);

// 水草在归一化高度 t∈(0,1] 处的横向偏移（格）。绘制与诊断共用，避免两份实现漂移。
double plantBend(const Plant& pl, double t);

// 存档
bool stateLoad();
void stateSave();
extern int winX, winY;

// ---------------------------------------------------------------- 位图字库
struct Glyph {
  int w = 0, h = 0, adv = 0;
  // 墨迹外框（相对位图左上角）。符号鱼要按「墨迹高度」做等比拟合，
  // 所以烘焙时顺手算好，绘制时不再逐帧扫掩码。
  int ix = 0, iy = 0, iw = 0, ih = 0;
  std::vector<uint8_t> a; // w*h 覆盖度 0~255
};

// 预烘焙的辉光：字形覆盖度做高斯近似模糊后的掩码（每 字形×半径 只算一次）
struct Glow {
  int w = 0, h = 0, r = 0;
  std::vector<uint8_t> a;
};
class Atlas {
public:
  int cw = 0, ch = 0;   // 格宽/格高（mono）或基准高度（比例）
  int height = 0;       // 烘焙用的字号
  bool mono = true;
  std::map<cpt, Glyph> g;
  std::map<int, std::map<cpt, Glow>> glows; // 半径 → 字形 → 辉光
  const Glyph* get(cpt cp);
  const Glow* glow(cpt cp, int radius);
};
Atlas* atlasFor(int cellW, int cellH); // 等宽：一格一字
Atlas* propAtlas(int height);          // 比例：按字形实际步进
void fontShutdown();

// ---------------------------------------------------------------- 帧缓冲
struct FrameBuffer {
  int w = 0, h = 0;
  u32* px = nullptr; // 预乘 ARGB（内存序 B,G,R,A）
  HDC dc = nullptr;
  HBITMAP bmp = nullptr;
  HGDIOBJ oldBmp = nullptr;
};
bool fbCreate(FrameBuffer& fb, int w, int h, HDC refDC);
void fbDestroy(FrameBuffer& fb);
inline void fbClear(FrameBuffer& fb) { memset(fb.px, 0, (size_t)fb.w * fb.h * 4); }
void fbBlend(FrameBuffer& fb, int x, int y, u32 color, double alpha);       // over
void fbBlendAdd(FrameBuffer& fb, int x, int y, u32 color, double alpha);    // 加法（辉光）
void fbFillRect(FrameBuffer& fb, int x, int y, int w, int h, u32 color, double alpha);
void fbRoundRect(FrameBuffer& fb, int x, int y, int w, int h, int r, u32 color, double alpha, bool fill);
void fbLine(FrameBuffer& fb, int x0, int y0, int x1, int y1, u32 color, double alpha);
void fbGlyph(FrameBuffer& fb, int x, int y, const Glyph& g, u32 color, double alpha, bool add = false);
void fbAddMask(FrameBuffer& fb, int x, int y, const Glow& gl, u32 color, double alpha);
void fbEllipse(FrameBuffer& fb, double cx, double cy, double rx, double ry, u32 color, double alpha);
void fbText(FrameBuffer& fb, int x, int y, const std::u32string& s, u32 color, Atlas& at, double alpha);
int textWidth(const std::u32string& s, Atlas& at);

// 渲染
void paint(FrameBuffer& fb);
void blendOver(u32& dst, u32 c, int A);   // 帧缓冲原语层暴露（fb.cpp），draw.cpp 扫描线用
void blendAdd(u32& dst, u32 c, int A);
void drawPixelFish(FrameBuffer& fb, const Fish& f);
void drawPixelFishGlow(FrameBuffer& fb);
// 符号鱼（字形 + 逐字变换）：动作算法与像素鱼共用同一份 Fish 状态
void glyphFishStep(Fish& f, double dt);
void drawGlyphFish(FrameBuffer& fb, const Fish& f);
void drawGlyphFishGlow(FrameBuffer& fb);
void drawGlyphFishLayer(FrameBuffer& fb); // 整层一次算姿态：辉光 + 鱼身共用
void glyphFishDump(const Fish& f);   // 调试：打印每个字符的位姿
u32 fishCharColor(const Fish& f, int i);
bool saveBmp(const FrameBuffer& fb, const wchar_t* path, u32 bg);

// ---------------------------------------------------------------- 掩码仿射绘制
// 把 8bpp 覆盖度掩码按「等比缩放 + 旋转 + 平移」画进帧缓冲。
// (mcx,mcy) 是掩码里要钉到 (cx,cy) 的那个点；符号鱼用它把「墨迹中心」对准脊椎。
void fbMaskXform(FrameBuffer& fb, const uint8_t* a, int w, int h, double mcx, double mcy,
                 double cx, double cy, double rot, double s, u32 color, double alpha, bool add);

// ---------------------------------------------------------------- 菜单与覆盖层
enum MenuId {
  MI_STATUS = 0, MI_FEED, MI_ADD, MI_REMOVE, MI_FRESH, MI_PLANTS, MI_DEATH,
  MI_SIZE, MI_BGMODE, MI_SCANLINE, MI_PIXELFISH, MI_GLYPHMOTION, MI_TOP, MI_HELP, MI_QUIT, MI_COUNT
};
struct MenuState {
  bool open = false;
  int hover = -1;   // 行索引
  int hoverSub = -1; // 行内选项（尺寸那一行的三个圆点）
  double openedAt = 0;
};
extern MenuState MENU;
extern bool g_helpOpen;
extern bool g_statusOpen;
extern bool g_wantQuit;
extern bool g_wantRelayout;

const wchar_t* menuLabel(int id);
int menuHit(double px, double py, int* subOut); // 设备像素 → 项索引，-1 表示未命中
void menuInvoke(int id);
void menuSetSize(int idx);
int menuSelfTest();   // 菜单几何自检：逐行把中心点喂回 menuHit
bool menuHitPanel(double px, double py);              // 点是否落在菜单面板内
bool menuRowCenter(int id, double* cx, double* cy);  // 测试用：菜单项中心点
bool menuDotCenter(int k, double* cx, double* cy);     // 测试用：尺寸圆点中心
double menuWidth();
double menuHeight();
void drawOverlay(FrameBuffer& fb);
int statusPanelRows(); // 状态面板的行数（供自检）
