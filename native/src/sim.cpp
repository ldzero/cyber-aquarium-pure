// 模拟层：直接照 renderer/app.js 的行为模型移植（常量、权重、阈值一一对应）。
#include "aq.h"
#include <cstdlib>
#include <ctime>
#include <random>

Model M;
Layout L;
int winX = INT32_MIN, winY = INT32_MIN;

static std::mt19937 g_rng((unsigned)std::random_device{}());

void simSeed(unsigned s) { g_rng.seed(s); }

double rnd(double a, double b) {
  if (b < a) std::swap(a, b);
  double u = (g_rng() & 0xFFFFFF) / (double)0x1000000;
  return a + (b - a) * u;
}
int rndi(int a, int b) { return (int)std::lround(rnd(a, b)); }
double clampd(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }

u32 mixHex(u32 a, u32 b, double t) {
  t = clampd(t, 0, 1);
  int ar = (a >> 16) & 0xFF, ag = (a >> 8) & 0xFF, ab = a & 0xFF;
  int br = (b >> 16) & 0xFF, bg = (b >> 8) & 0xFF, bb = b & 0xFF;
  int r = (int)lround(ar + (br - ar) * t);
  int g = (int)lround(ag + (bg - ag) * t);
  int bl = (int)lround(ab + (bb - ab) * t);
  return ((u32)r << 16) | ((u32)g << 8) | (u32)bl;
}

Layout layoutFor(const wchar_t* name) {
  Layout l;
  if (!wcscmp(name, L"small")) { l.cellW = 6; l.cellH = 11; l.pad = 11; }
  else if (!wcscmp(name, L"large")) { l.cellW = 9; l.cellH = 17; l.pad = 14; }
  else { l.cellW = 7; l.cellH = 13; l.pad = 12; }
  l.width = COLS * l.cellW + l.pad * 2;
  l.height = ROWS * l.cellH + l.pad * 2;
  return l;
}

// ---------------------------------------------------------------- 品种表
static const char32_t B_CLOWN[] = U"><(((\u00B7>";
static const char32_t B_NEEDLE[] = U"><>";
static const char32_t B_ROUND[] = U"><\u00B0>";
static const char32_t B_CURL[] = U"><@((>";

const SpeciesDef SPECIES[4] = {
  {"clown", 2.4, 1.25, 0xff5a00, B_CLOWN, 7},
  {"shy", 2.6, 0.80, 0x6ef9ff, B_NEEDLE, 3},
  {"still", 2.2, 1.00, 0xff8ada, B_ROUND, 4},
  {"calm", 1.9, 0.95, 0xffe28a, B_CLOWN, 7},
};

BodySize bodySizeFor(int len) {
  switch (len) {
    case 2: return {2, 3, 0.6, 0.50, 0.61, 1.05};
    case 3: return {4, 5, 0.7, 0.55, 0.69, 1.00};
    case 4: return {4, 5, 0.8, 0.68, 0.77, 0.90};
    case 5: return {3, 4, 0.9, 0.81, 0.85, 0.80};
    case 6: return {3, 4, 1.0, 0.94, 0.93, 0.72};
    case 7: return {2, 3, 1.1, 1.07, 1.01, 0.64};
    default: return {2, 3, 1.2, 1.15, 1.05, 0.56};
  }
}

// ---------------------------------------------------------------- 饥饿
int satTierOf(double sat) {
  if (sat <= HUNGER_EMPTY) return 3;
  if (sat < STARVING) return 2;
  if (sat < HUNGRY) return 1;
  return 0;
}
int hungerTier(const Fish& f) { return satTierOf(f.satiety); }

double tankSat() {
  if (M.fish.empty()) return 0;
  double s = 0;
  for (const Fish& f : M.fish) s += f.satiety;
  return s / M.fish.size();
}
double lowestSat() {
  if (M.fish.empty()) return 100;
  double m = 100;
  for (const Fish& f : M.fish) m = std::min(m, f.satiety);
  return m;
}
u32 satToneOf(double sat) {
  if (sat < 5) return ((int)(M.t * 3) % 2 == 0) ? 0xb42318 : 0xe7b2ad;
  int tier = satTierOf(sat);
  if (tier == 3) return 0xb42318;
  if (sat < 20) return 0xa33b0a;
  if (sat < 45) return 0x7a5200;
  return 0x0b6b64;
}

// ---------------------------------------------------------------- 生成
static int nextId() {
  int id = 1;
  for (;;) {
    bool used = false;
    for (const Fish& f : M.fish) if (f.id == id) { used = true; break; }
    if (!used) return id;
    ++id;
  }
}

void addFish(int temper, double satiety) {
  if ((int)M.fish.size() >= 8) return;
  int t = temper;
  if (t < 0) t = 1 + (int)rndi(0, 2); // shy / still / calm
  if (t > 3) t = 3;
  Fish f;
  f.temper = (Temper)t;
  const SpeciesDef& sp = SPECIES[t];
  f.base = sp.base;
  f.greed = sp.greed * rnd(0.92, 1.12);
  f.len = sp.bodyLen;
  for (int i = 0; i < f.len; ++i) f.body[i] = sp.body[i];
  if (t == T_CALM && rnd(0, 1) < 0.4) {
    const char32_t curl[] = U"><@((>";
    f.len = 6;
    for (int i = 0; i < 6; ++i) f.body[i] = curl[i];
  }
  f.satiety = satiety >= 0 ? satiety : tankSat();
  f.seed = rnd(0, 6.28);
  f.x = rnd(2, COLS - f.len - 2);
  f.y = rnd(WATER_TOP + 1.6, WATER_BOTTOM - 1.0);
  f.dir = rnd(0, 1) < 0.5 ? 1 : -1;
  f.mode = F_CRUISE;
  f.modeT = rnd(2, 5);
  f.id = t == T_CLOWN ? 1 : nextId();
  // 游动质感：出生就带一点朝向和速度，不要从零启动
  f.vx = f.dir * f.base * FISH_SPEED * rnd(0.5, 0.9);
  f.vy = rnd(-0.08, 0.08);
  f.tailPhase = rnd(0, 6.28);
  f.wag = 0.2;
  f.effort = rnd(0.8, 1.15);
  f.effortT = rnd(0.4, 1.2);

  // 身份配色（出生定死）：小丑鱼条纹 / 双色 / 彩虹 / 单色
  static const u32 CLOWN_BANDS[7] = {0xff2d00, 0xffe9a8, 0xff5a00, 0xff7a00, 0xffe9a8, 0x240800, 0xff8a1f};
  static const u32 RAIN[5] = {0x6ef9ff, 0x8affd0, 0xffe28a, 0xff8ada, 0xb7a4ff};
  static const u32 ACC[5] = {0xff8ada, 0xffe28a, 0x8affd0, 0xb7a4ff, 0xff9f6e};
  if (t == T_CLOWN) {
    f.paint = PAINT_CLOWN;
    for (int i = 0; i < f.len; ++i) f.idCol[i] = CLOWN_BANDS[std::min(6, i)];
  } else {
    double r = rnd(0, 1);
    if (r < 0.4) {
      f.paint = PAINT_MONO;
      f.idCol[0] = t == T_SHY ? 0x6ef9ff : t == T_STILL ? 0xff8ada : 0xffe28a;
      for (int i = 0; i < f.len; ++i) f.idCol[i] = f.idCol[0];
    } else if (r < 0.7) {
      f.paint = PAINT_DUO;
      u32 acc = ACC[rndi(0, 4)];
      for (int i = 0; i < f.len; ++i) f.idCol[i] = (i == 0 || i == f.len - 1) ? acc : SPECIES[t].color;
    } else {
      f.paint = PAINT_RAINBOW;
      int hue = rndi(0, 4);
      for (int i = 0; i < f.len; ++i) f.idCol[i] = RAIN[(hue + i) % 5];
    }
  }
  M.fish.push_back(f);
}

void spawnPellet(double x, double y) {
  if ((int)M.pellets.size() >= 24) return;
  Pellet p;
  p.x = clampd(x, 1, COLS - 2);
  p.y = clampd(y, WATER_TOP + 0.4, WATER_BOTTOM);
  p.vy = 1.6;
  p.sway = rnd(0, 6.28);
  p.id = ++M.pelletSeq;
  p.age = 0;
  M.pellets.push_back(p);
}

// 生成一颗气泡。depth 0=远 1=近，-1 表示随机；受全局预算与总量上限约束
// fromFish 只影响纯净画面的可见性（气石泡没有来源，在空画布上会显得漏气）
static void spawnBubbleAt(double x, double y, double depth, bool fromFish = false) {
  if ((int)M.bubbles.size() >= BUBBLE_CAP) return;
  if (M.bubbleBudget < 1.0) return;
  M.bubbleBudget -= 1.0;
  Bubble b;
  b.x = x;
  b.y = y;
  b.fromFish = fromFish;
  b.depth = depth < 0 ? rnd(0, 1) : clampd(depth, 0, 1);
  b.r = 0.65 + b.depth * 1.25 + rnd(0, 0.2);
  b.vy = -(1.5 + b.depth * 1.35 + rnd(0, 0.5)); // 近处的气泡更大更快
  b.wob = rnd(0, 6.28);
  M.bubbles.push_back(b);
}
void spawnBubble(double x, double y) { spawnBubbleAt(x, y, -1, true); }

// 气石：固定在沙面的冒泡点，给气泡一个来源和节奏，而不是到处随机冒
void seedVents() {
  M.ventN = rndi(2, 3);
  double lo = 3.0, hi = COLS - 4.0;
  for (int i = 0; i < M.ventN; ++i) {
    // 把水面等分，每个气石落在自己那一段里，避免挤在一块
    double a = lo + (hi - lo) * i / M.ventN;
    double b = lo + (hi - lo) * (i + 1) / M.ventN;
    M.vents[i].x = rnd(a + 1.0, b - 1.0);
    M.vents[i].t = rnd(0.4, 2.6);
  }
}

static void stepVents(double dt) {
  for (int i = 0; i < M.ventN; ++i) {
    M.vents[i].t -= dt;
    if (M.vents[i].t > 0) continue;
    M.vents[i].t = rnd(1.3, 2.8);
    spawnBubbleAt(M.vents[i].x + rnd(-0.25, 0.25), WATER_BOTTOM - 0.3, rnd(0.55, 1.0));
  }
}

void seedDust() {
  M.dust.clear();
  for (int i = 0; i < 26; ++i) {
    Dust d;
    d.x = rnd(2, COLS - 3);
    d.y = rnd(WATER_TOP + 1, WATER_BOTTOM);
    d.vy = rnd(-0.12, 0.12);
    d.a = rnd(0.2, 1.0);
    M.dust.push_back(d);
  }
}

// 水草不再是「随机撒 6~9 根」：先选 3~4 个落脚点（彼此至少隔 6.5 格），
// 每个落脚点长 2~3 根同色同相的草，成丛；再分前后两层，远景矮而暗、近景高而亮。
void seedPlants() {
  M.plants.clear();
  int clusters = rndi(4, 5);
  double cx[6] = {};
  int nc = 0;
  for (int c = 0; c < clusters; ++c) {
    double x = 0;
    bool ok = false;
    for (int tryI = 0; tryI < 14 && !ok; ++tryI) {
      x = rnd(4.0, COLS - 5.0);
      ok = true;
      for (int j = 0; j < nc; ++j)
        if (std::fabs(x - cx[j]) < 6.5) { ok = false; break; }
    }
    if (!ok) continue;
    cx[nc++] = x;

    int tone = rndi(0, 3);
    bool front = rnd(0, 1) < 0.45;
    int count = rndi(3, 4);
    double phase = x * 0.34; // 同一丛同相；整片水草随 x 缓慢错相 → 一道水流扫过去
    double hBase = front ? rnd(5.5, 8.0) : rnd(3.5, 5.5);
    for (int b = 0; b < count; ++b) {
      Plant p;
      p.layer = front ? 1 : 0;
      // 一丛共用根部（只差零点几格，多半落在同一列），靠固定的发散角把梢部拆开：
      // 下半截连成一片、上半截分出几支，才像一株草而不是几根并排的吸管
      double fan = (b - (count - 1) / 2.0);
      p.x = clampd(x + fan * 0.22, 2.0, COLS - 3.0);
      p.h = std::max(2.0, hBase + rnd(-0.7, 0.7) - std::fabs(fan) * 0.45);
      p.amp = front ? rnd(0.7, 1.45) : rnd(0.4, 0.9);
      p.rate = rnd(0.32, 0.58);
      p.phase = phase + rnd(-0.12, 0.12);
      p.lean = fan * 0.72 + rnd(-0.12, 0.12);
      p.tone = tone;
      p.kind = rndi(0, 2);
      p.buds = (b == 0 && rnd(0, 1) < 0.5) ? 1 : 0;
      M.plants.push_back(p);
    }
  }
  // 后排先画，顺序稳定
  std::stable_sort(M.plants.begin(), M.plants.end(),
                   [](const Plant& a, const Plant& b) { return a.layer < b.layer; });
}

// ---------------------------------------------------------------- 查询
// 与原版一致：光标是整数格，命中留左右各一格容差
Fish* fishAt(int col, int row) {
  for (Fish& f : M.fish) {
    int c0 = (int)lround(f.x);
    if (row == (int)lround(f.y) && col >= c0 - 1 && col <= c0 + f.len) return &f;
  }
  return nullptr;
}
// 螃蟹 9 格：身子行 ± 钳子行 ± 短腿行都算
bool crabAt(int col, int row) {
  int y = (int)lround(M.crab.y - M.crab.air);
  if (row != y && row != y - 1 && row != y + 1) return false;
  double x0 = (int)lround(M.crab.x);
  return col >= x0 - 0.4 && col <= x0 + 9 - 0.6;
}
double crabCX() { return M.crab.x + 4.5; }

// 水草弯曲：底部 35% 保持竖直（茎从沙里长出来的部分是直的），
// 往上才开始弯，弯曲量按幂次向梢部放大。
double plantBend(const Plant& pl, double t) {
  double u = std::max(0.0, (t - 0.28) / 0.72);
  return std::sin(M.t * pl.rate + pl.phase - t * 1.25) * pl.amp * std::pow(u, 1.3) +
         pl.push * std::pow(u, 1.15) + pl.lean * u * u;
}

// 把一条鱼展开成「每列字形 + 每列纵向偏移（行）」：绘制与辉光必须用同一份，
// 否则辉光会和字形错位。offsets 让整串字不再钉死在一条水平线上——尾巴会摆。
int fishRender(const Fish& f, char32_t* out, int* dr) {
  int n = f.len;
  for (int i = 0; i < n; ++i) {
    char32_t ch;
    if (f.dir < 0) {
      ch = f.body[n - 1 - i];
      if (ch == U'<') ch = U'>';
      else if (ch == U'>') ch = U'<';
      else if (ch == U'(') ch = U')';
      else if (ch == U')') ch = U'(';
    } else {
      ch = f.body[i];
    }
    out[i] = ch;
    // i=0 是尾、i=n-1 是头：摆幅按幂次衰减，头部恒为 0
    // pow 3.2 让偏移几乎只落在最后那一个「尾鳍」字符上：整条鱼还是一整串，
    // 只有尾巴在甩；否则尾鳍会把 `><` 上下拆开，鱼就散架了
    double k = 1.0 - i / (double)std::max(1, n - 1);
    double amp = f.wag * std::pow(k, 3.2);
    dr[i] = (int)std::lround(std::sin(f.tailPhase - i * 0.85) * amp);
  }
  return n;
}

bool teasingCrab() {
  const Crab& cr = M.crab;
  if (cr.pinch > 0) return true;
  if (!M.cursor.inside) return false;
  return std::fabs(M.cursor.x - (cr.x + 4.5)) <= 7 && M.cursor.y >= cr.y - 3;
}

// ---------------------------------------------------------------- 行为
static void pickMode(Fish& f) {
  double w[4] = {5, 3, 2, SLEEP_WEIGHT[f.temper]};
  double total = w[0] + w[1] + w[2] + w[3];
  double r = rnd(0, total);
  int idx = 0;
  for (; idx < 3; ++idx) { if (r < w[idx]) break; r -= w[idx]; }
  switch (idx) {
    case 0: f.mode = F_CRUISE; f.modeT = rnd(4, 10); break;
    case 1: f.mode = F_IDLE; f.modeT = rnd(1.6, 4.2); break;
    case 2: f.mode = F_BURST; f.modeT = rnd(0.9, 2.2); break;
    default: {
      f.mode = F_SLEEP;
      f.modeT = rnd(7, 16) * bodySizeFor(f.len).sleepK;
      break;
    }
  }
  f.think = rnd(0.3, 1.2);
  f.hasWay = false; // 换状态就换一条新路线，避免每轮都走同一条
}

void scareFish(Fish& f) {
  f.scare = 1.1;
  f.satiety = clampd(f.satiety - SAT_SCARE_COST, 0, 100);
  f.mode = F_CRUISE;
  f.modeT = std::max(f.modeT, 1.0);
  M.scares++;
}

static void eat(Fish& f, Pellet& p) {
  BodySize bs = bodySizeFor(f.len);
  f.satiety = clampd(f.satiety + rnd(bs.foodMin, bs.foodMax), 0, 100);
  f.restT = (f.satiety > 99) ? rnd(DIGEST_MIN, DIGEST_MAX) : rnd(0.7, 1.6);
  f.gGulp = 0.05; // 符号鱼：从喉部往下滑的包块
  (void)p;
}

// 光标吸引力：四种性格
static bool cursorPull(Fish& f, double dt) {
  auto& cur = M.cursor;
  if (!cur.inside || f.mode == F_SLEEP) { f.orbit = 0; return false; }
  double cx = f.x + f.len / 2.0;
  double vx = cx - cur.x, vy = f.y - cur.y;
  double dist = std::sqrt(vx * vx + vy * vy);
  double since = M.t - cur.stamp;
  double base = f.base * FISH_SPEED;

  if (f.temper == T_SHY) {
    if (dist > 5.5) { f.orbit = 0; return false; }
    f.orbit = 0;
    f.dir = vx > 0 ? 1 : -1;
    f.x += f.dir * base * 2.1 * dt;
    f.y += (vy > 0 ? 1 : -1) * 0.7 * dt * FISH_SPEED;
    if (rnd(0, 1) < dt * 3) spawnBubble(f.x, f.y - 0.2);
    f.mode = F_CRUISE;
    f.modeT = std::max(f.modeT, 1.0);
    return true;
  }
  if (f.temper == T_STILL) {
    if (since < 1.8 || dist > 11) { f.orbit = 0; return false; }
    if (!f.orbit) f.orbit = rnd(0, 1) < 0.5 ? 1 : -1;
    double r = std::max(dist, 0.001);
    double ux = vx / r, uy = vy / r;
    double tx = -uy * f.orbit, ty = ux * f.orbit;
    double err = clampd((r - 3.4) * 0.8, -1.2, 1.2);
    f.x += (tx * base * 0.9 - ux * err * 2.2) * dt;
    f.y += (ty * base * 0.5 - uy * err * 1.6) * dt;
    f.dir = tx >= 0 ? 1 : -1;
    f.mode = F_CRUISE;
    f.modeT = std::max(f.modeT, 1.0);
    return true;
  }
  if (f.temper == T_CLOWN) {
    if (teasingCrab()) {
      f.orbit = 0;
      if (dist < 6) {
        f.dir = vx > 0 ? 1 : -1;
        f.x += f.dir * base * 1.1 * dt;
        f.y += (vy > 0 ? 1 : -1) * 0.4 * dt;
        f.mode = F_CRUISE;
        f.modeT = std::max(f.modeT, 1.0);
        return true;
      }
      return false;
    }
    if (dist > 14) { f.orbit = 0; return false; }
    if (!f.orbit) f.orbit = rnd(0, 1) < 0.5 ? 1 : -1;
    double r = std::max(dist, 0.001);
    double ux = vx / r, uy = vy / r;
    double tx = -uy * f.orbit, ty = ux * f.orbit;
    double err = clampd((r - 2.2) * 1.0, -1.6, 1.6);
    f.x += (tx * base * 1.3 - ux * err * 3.0) * dt;
    f.y += (ty * base * 0.7 - uy * err * 2.2) * dt;
    f.dir = tx >= 0 ? 1 : -1;
    f.mode = F_CRUISE;
    f.modeT = std::max(f.modeT, 2.0);
    return true;
  }
  // calm：只对正在移动的光标有反应
  f.orbit = 0;
  if (since > 0.7 || dist > 6.5) return false;
  f.dir = cur.x > cx ? 1 : -1;
  double gap = cur.x - f.len / 2.0 - f.x;
  if (std::fabs(gap) > 3) f.x += (gap > 0 ? 1 : -1) * base * 0.4 * dt;
  if (std::fabs(vy) > 1) f.y += (vy > 0 ? -1 : 1) * 0.6 * dt * FISH_SPEED;
  f.mode = F_CRUISE;
  f.modeT = std::max(f.modeT, 1.5);
  return true;
}

// ---------------------------------------------------------------- 巡游转向
// 航点：随机挑一个「够远」的点，鱼以有限加速度朝它游，到了就换下一个。
// 这是「不再走固定直线、每次落点都一样」的关键——路径变成弧线，落点每轮都不同。
static void pickWay(Fish& f) {
  double bx = f.x, by = f.y, bestD = -1;
  // 约一半的航点故意选在「另一半水深」：这样鱼会真的横穿水层，
  // 而不是永远在自己那两三行里来回，纵向跨度才有变化
  bool crossLayer = rnd(0, 1) < 0.55;
  double yLo = WATER_TOP + 1.6, yHi = WATER_BOTTOM - 1.0;
  if (crossLayer) {
    if (f.y < (yLo + yHi) * 0.5) yLo = std::max(yLo, f.y + 4.5);
    else yHi = std::min(yHi, f.y - 4.5);
    if (yHi - yLo < 2) { yLo = WATER_TOP + 1.6; yHi = WATER_BOTTOM - 1.0; }
  }
  for (int i = 0; i < 7; ++i) {
    double nx = rnd(1.2, COLS - f.len - 1.2);
    double ny = rnd(yLo, yHi);
    double d = std::fabs(nx - f.x) + std::fabs(ny - f.y) * 0.85;
    if (d > bestD) { bestD = d; bx = nx; by = ny; }
    if (d > 13) { bx = nx; by = ny; break; }
  }
  f.wx = bx;
  f.wy = by;
  f.hasWay = true;
  f.wayT = rnd(8, 15);
}

// 速度朝「指向航点的目标速度」指数靠拢 → 转向有惯性，走弧线而不是折线
static void steerTo(Fish& f, double sp, double dt, double accel) {
  if (!f.hasWay || f.wayT <= 0) pickWay(f);
  double ux = f.wx - f.x, uy = f.wy - f.y;
  double d = std::sqrt(ux * ux + uy * uy);
  if (d < 1.1) { pickWay(f); ux = f.wx - f.x; uy = f.wy - f.y; d = std::sqrt(ux * ux + uy * uy); }
  if (d < 0.001) { ux = (double)f.dir; uy = 0; d = 1; }
  ux /= d; uy /= d;

  double k = 1.0 - std::exp(-accel * dt);
  f.vx += (ux * sp - f.vx) * k;
  f.vy += (uy * sp * 0.70 - f.vy) * k; // 纵向给七成：横着游为主，但上下也敢走
  f.x += f.vx * dt;
  f.y += f.vy * dt;
  f.wayT -= dt;
  if (std::fabs(f.vx) > 0.10) f.dir = f.vx > 0 ? 1 : -1;

  if (f.x < 0.4) { f.x = 0.4; f.vx = std::fabs(f.vx); pickWay(f); }
  else if (f.x > COLS - f.len - 0.4) { f.x = COLS - f.len - 0.4; f.vx = -std::fabs(f.vx); pickWay(f); }
  if (f.y < WATER_TOP + 1.3) { f.y = WATER_TOP + 1.3; if (f.vy < 0) f.vy = std::fabs(f.vy); }
  else if (f.y > WATER_BOTTOM - 0.4) { f.y = WATER_BOTTOM - 0.4; if (f.vy > 0) f.vy = -std::fabs(f.vy); }
}

static void stepFish(Fish& f, double dt) {
  f.think -= dt;
  f.modeT -= dt;
  if (f.glowT > 0) f.glowT = std::max(0.0, f.glowT - dt);
  if (f.petCool > 0) f.petCool = std::max(0.0, f.petCool - dt);
  if (f.emoteLife > 0) f.emoteLife -= dt;
  if (f.restT > 0) f.restT -= dt;

  int tier = hungerTier(f);
  double speedMul = HUNGER_SPEED[tier] * FISH_SPEED;

  // 被倒进水里
  if (f.falling) {
    f.y += f.dropVy * dt;
    f.x += f.scatterDir * f.base * 0.6 * dt;
    f.dir = (int)f.scatterDir;
    f.x = clampd(f.x, 0, COLS - f.len);
    if (f.y >= f.dropY) {
      f.falling = false;
      f.outT = 2.2;
      spawnBubble(f.x, f.y - 0.2);
    }
    return;
  }
  // 胆小鱼游出缸外后从墙外游回
  if (f.returning) {
    f.dir = f.x < 0 ? 1 : -1;
    f.x += f.dir * f.base * 2.6 * speedMul * dt;
    f.y += std::sin(M.t * 3.2 + f.seed) * 0.25 * dt;
    f.y = clampd(f.y, WATER_TOP + 1.6, WATER_BOTTOM - 0.2);
    if (f.x >= 0 && f.x <= COLS - f.len) { f.returning = false; f.mode = F_CRUISE; f.modeT = rnd(2, 4); f.think = 0; }
    return;
  }
  // 被撞
  if (f.bumpT > 0) {
    f.bumpT -= dt;
    f.y += f.bumpDir * 1.15 * dt;
    f.x += f.dir * f.base * 0.55 * speedMul * dt;
    f.x = clampd(f.x, 0, COLS - f.len);
    f.y = clampd(f.y, WATER_TOP + 1.2, WATER_BOTTOM - 0.2);
    return;
  }
  // 被摸：安静下来
  if (f.petT > 0) {
    f.petT -= dt;
    f.y += std::sin(M.t * 2.4 + f.seed) * 0.4 * dt;
    return;
  }

  // 饥饿表情
  f.emoteT -= dt;
  if (f.emoteT <= 0 && f.mode != F_SLEEP) {
    f.emoteT = tier == 0 ? 12 : (tier == 1 ? rnd(9, 18) : (tier == 2 ? rnd(2.5, 4.5) : rnd(1.6, 3)));
    if (tier > 0) {
      f.emote = f.satiety < 5 ? U'!' : U'\u2026';
      f.emoteLife = tier >= 2 ? 2.4 : 1.8;
    }
  }
  if (f.emoteLife <= 0) f.emote = 0;

  // 受惊：顺着当前朝向冲
  if (f.scare > 0) {
    f.scare -= dt;
    f.x += f.dir * f.base * 3.2 * speedMul * dt;
    f.y += std::sin(M.t * 9 + f.seed) * 1.4 * dt;
    f.trail -= dt;
    if (f.trail <= 0) { f.trail = 0.06; spawnBubble(f.x + f.len / 2.0, f.y - 0.2); }
    if (f.temper == T_SHY) {
      f.y = clampd(f.y, WATER_TOP + 1.6, WATER_BOTTOM - 0.2);
      if (f.scare <= 0 && (f.x < 0 || f.x > COLS - f.len)) f.returning = true;
    } else {
      if (f.x < 0) { f.x = 0; f.dir = 1; f.scare = std::min(0.25, f.scare); }
      if (f.x > COLS - f.len) { f.x = COLS - f.len; f.dir = -1; f.scare = std::min(0.25, f.scare); }
      f.y = clampd(f.y, WATER_TOP + 1.6, WATER_BOTTOM - 0.2);
    }
    return;
  }

  // 追食
  if (f.satiety < APPETITE_FULL && f.restT <= 0) {
    Pellet* best = nullptr;
    double bestD = 1e9;
    for (Pellet& p : M.pellets) {
      double d = std::fabs(p.x - (f.x + f.len / 2.0)) + std::fabs(p.y - f.y) * 0.6;
      double range = tier >= 2 ? 22 : (tier == 1 ? 14 : (f.satiety > 70 ? 5 : 9));
      if (d < range && d < bestD) { bestD = d; best = &p; }
    }
    if (best) {
      f.mode = F_CRUISE;
      double mouth = f.x + (f.dir > 0 ? f.len : 0);
      double dx = best->x - mouth, dy = best->y - f.y;
      double dd = std::sqrt(dx * dx + dy * dy);
      double sp = f.base * CHASE_SPEED[tier] * FISH_SPEED;
      if (dd > 0.001) {
        f.x += dx / dd * sp * dt;
        f.y += dy / dd * sp * dt * 0.8;
      }
      f.dir = dx >= 0 ? 1 : -1;
      if (dd < 1.1) {
        eat(f, *best);
        M.pellets.erase(std::remove_if(M.pellets.begin(), M.pellets.end(),
                                       [&](const Pellet& p) { return p.id == best->id; }),
                        M.pellets.end());
        spawnBubble(f.x + f.len / 2.0, f.y - 0.2);
      }
      f.x = clampd(f.x, 0, COLS - f.len);
      f.y = clampd(f.y, WATER_TOP + 1.2, WATER_BOTTOM - 0.2);
      return;
    }
  }

  // 性格反应
  if (cursorPull(f, dt)) {
    f.x = clampd(f.x, 0, COLS - f.len);
    f.y = clampd(f.y, WATER_TOP + 1.2, WATER_BOTTOM - 0.2);
    return;
  }

  // 状态机
  if (f.modeT <= 0) pickMode(f);
  switch (f.mode) {
    case F_CRUISE: {
      // 划水节奏：发力 → 滑行 → 再发力，速度在 ±30% 之间起伏，
      // 不再是一条匀速直线
      f.effortT -= dt;
      if (f.effortT <= 0) { f.effortTarget = rnd(0.55, 1.32); f.effortT = rnd(0.45, 1.5); }
      f.effort += (f.effortTarget - f.effort) * std::min(1.0, dt * 3.6);
      steerTo(f, f.base * speedMul * f.effort, dt, 2.6);
      break;
    }
    case F_IDLE:
      // 原地悬停：绕一个小圈微微漂移，尾鳍继续摆——不是一动不动
      f.vx *= std::exp(-3.6 * dt);
      f.vy *= std::exp(-3.6 * dt);
      f.x += std::cos(M.t * 0.85 + f.seed * 1.7) * 0.42 * dt;
      f.y += std::sin(M.t * 1.15 + f.seed) * 0.55 * dt;
      if (std::fabs(f.vx) > 0.22) f.dir = f.vx > 0 ? 1 : -1;
      break;
    case F_BURST: {
      f.effortT -= dt;
      if (f.effortT <= 0) { f.effortTarget = rnd(1.2, 1.6); f.effortT = rnd(0.5, 1.1); }
      f.effort += (f.effortTarget - f.effort) * std::min(1.0, dt * 5.0);
      steerTo(f, f.base * speedMul * 2.6, dt, 4.6);
      break;
    }
    case F_SLEEP:
      f.y = clampd(f.y + std::sin(M.t * 0.9 + f.seed) * 0.12 * dt, WATER_TOP + 1.6, WATER_BOTTOM - 0.6);
      f.vx *= std::exp(-2.6 * dt);
      f.vy = 0;
      break;
  }
  f.x = clampd(f.x, 0, COLS - f.len);
  f.y = clampd(f.y, WATER_TOP + 1.2, WATER_BOTTOM - 0.2);
  (void)M;
}

// ---------------------------------------------------------------- 螃蟹
static void pickCrabMode() {
  Crab& cr = M.crab;
  double cx = crabCX();
  bool nearby = M.cursor.inside && std::fabs(M.cursor.x - cx) <= 12;
  if (cr.exciteT > 0) {
    cr.mode = nearby ? C_CHASE : C_WANDER;
    cr.modeT = nearby ? rnd(1.0, 2.0) : rnd(2, 4);
    return;
  }
  double r = rnd(0, 1);
  if (r < 0.32) { cr.mode = C_SLEEP; cr.modeT = rnd(7, 16); }
  else if (r < 0.76) { cr.mode = C_WANDER; cr.modeT = rnd(5, 11); }
  else if (nearby && r < 0.91) { cr.mode = C_CHASE; cr.modeT = rnd(1.2, 2.4); }
  else if (nearby) { cr.mode = C_FLEE; cr.modeT = rnd(0.8, 1.6); }
  else { cr.mode = C_WANDER; cr.modeT = rnd(3, 6); }
}

static void stepCrab(double dt) {
  Crab& cr = M.crab;
  double cx = crabCX();
  cr.modeT -= dt;
  if (cr.pinch > 0) cr.pinch = std::max(0.0, cr.pinch - dt);
  if (cr.exciteT > 0) cr.exciteT = std::max(0.0, cr.exciteT - dt);

  // 逃跑时换行
  if (cr.escapeRow && cr.mode != C_FLEE) { cr.escapeRow = false; cr.yTarget = cr.y; cr.rowT = rnd(20, 40); }
  if (cr.escapeRow && cr.pinch <= 0) {
    double dy = cr.yTarget - cr.y;
    cr.y += (dy > 0 ? 1 : -1) * std::min(std::fabs(dy), 1.8 * dt);
    cr.y = clampd(cr.y, 18, 19);
    if (std::fabs(cr.yTarget - cr.y) <= 0.01) { cr.y = cr.yTarget; cr.escapeRow = false; cr.rowT = rnd(20, 40); }
  } else if (cr.mode != C_SLEEP && cr.pinch <= 0) {
    cr.rowT -= dt;
    if (cr.rowT <= 0) { cr.rowT = rnd(20, 40); cr.yTarget = (cr.yTarget == 18) ? 19 : 18; }
    double dy = cr.yTarget - cr.y;
    if (std::fabs(dy) > 0.01) cr.y += (dy > 0 ? 1 : -1) * std::min(std::fabs(dy), 0.25 * dt);
  }

  if (cr.modeT <= 0) pickCrabMode();

  double speed = 0;
  switch (cr.mode) {
    case C_SLEEP: speed = 0; break;
    case C_WANDER:
      speed = 0.75;
      if (rnd(0, 1) < dt * 0.4) cr.dir = -cr.dir;
      break;
    case C_CHASE: speed = 2.0; cr.dir = M.cursor.x > cx ? 1 : -1; break;
    case C_FLEE: speed = 3.4; cr.dir = M.cursor.x > cx ? -1 : 1; break;
    case C_DODGE: speed = 1.6; if (cr.dodgeDir) cr.dir = cr.dodgeDir; break;
  }
  if (cr.pinch > 0) speed = 0;
  cr.speed = speed;
  cr.x += cr.dir * speed * dt;
  cr.x = clampd(cr.x, 1.5, COLS - 2.5 - 9);
  cr.walk += speed * dt;
  if (speed > 0 && cr.mode != C_SLEEP) {
    cr.stride += speed * dt;
    if (cr.stride > 1.2) {
      cr.stride = 0;
      Puff p;
      p.x = cr.x + (cr.dir > 0 ? 0 : 8);
      p.y = cr.y + 1;
      p.age = 0;
      M.puffs.push_back(p);
    }
  }
  // 让路
  if (cr.mode != C_DODGE && cr.pinch <= 0) {
    for (const Fish& f : M.fish) {
      if (f.mode == F_SLEEP) continue;
      if (f.y < cr.y - 2.2) continue;
      double dx = f.x + f.len / 2.0 - cx;
      if (std::fabs(dx) > 5.5) continue;
      double p = (cr.mode == C_SLEEP) ? dt * 0.18 : dt * 2.2;
      if (rnd(0, 1) < p) {
        cr.mode = C_DODGE;
        cr.modeT = rnd(0.6, 1.2);
        cr.dodgeDir = dx > 0 ? -1 : 1;
        break;
      }
    }
  }
}

// ---------------------------------------------------------------- 其它实体
static void stepPellets(double dt) {
  for (int i = (int)M.pellets.size() - 1; i >= 0; --i) {
    Pellet& p = M.pellets[i];
    p.age += dt;
    if (!p.settled) {
      p.y += p.vy * dt;
      p.x += std::sin(M.t * 1.3 + p.sway) * 0.35 * dt;
      if (p.y >= SEABED_ROW - 0.35) { p.y = SEABED_ROW - 0.35; p.settled = true; }
    }
    if (p.age > 45) M.pellets.erase(M.pellets.begin() + i);
  }
}

static void stepBubbles(double dt) {
  for (int i = (int)M.bubbles.size() - 1; i >= 0; --i) {
    Bubble& b = M.bubbles[i];
    b.age += dt;
    b.y += b.vy * dt;
    // 越近的气泡摆得越大（视差），远处的几乎是直着上去
    b.x += std::sin(M.t * (1.6 + b.depth * 1.4) + b.wob) * (0.14 + b.depth * 0.40) * dt;
    if (b.y < WATER_TOP + 0.2 || b.age > 30) M.bubbles.erase(M.bubbles.begin() + i);
  }
}

static void stepDust(double dt) {
  for (Dust& d : M.dust) {
    d.y += d.vy * dt;
    if (d.y < WATER_TOP + 1) { d.y = WATER_BOTTOM; d.x = rnd(2, COLS - 3); }
    if (d.y > WATER_BOTTOM) { d.y = WATER_TOP + 1; d.x = rnd(2, COLS - 3); }
  }
}

static void stepHearts(double dt) {
  for (int i = (int)M.hearts.size() - 1; i >= 0; --i) {
    Heart& h = M.hearts[i];
    h.age += dt;
    h.y -= HEART_RISE * dt;
    if (h.age >= HEART_LIFE) M.hearts.erase(M.hearts.begin() + i);
  }
}

static void stepPuffs(double dt) {
  for (int i = (int)M.puffs.size() - 1; i >= 0; --i) {
    Puff& p = M.puffs[i];
    p.age += dt;
    p.y -= 0.4 * dt;
    if (p.age > 0.9) M.puffs.erase(M.puffs.begin() + i);
  }
}

static void stepPlants(double dt) {
  for (Plant& p : M.plants) {
    double target = 0;
    for (const Fish& f : M.fish) {
      if (f.mode == F_SLEEP || f.mode == F_IDLE) continue;
      double d = f.x + f.len / 2.0 - p.x;
      if (std::fabs(d) < 5) target += f.dir * (1 - std::fabs(d) / 5) * 2.0;
    }
    p.push += (target - p.push) * std::min(1.0, dt * 3.5);
  }
}

void stirWater(double power) {
  M.water.vx += rnd(-1, 1) * 4.0 * power;
  M.water.vy += rnd(-1, 1) * 2.0 * power;
  M.water.energy = std::sqrt(M.water.vx * M.water.vx + M.water.vy * M.water.vy);
  M.surfaceKick = 1.6;
  M.tilt = clampd(M.water.vx * 0.08, -1.2, 1.2);
}

static void stepWater(double dt) {
  auto& w = M.water;
  w.vx *= std::exp(-2.6 * dt);
  w.vy *= std::exp(-3.2 * dt);
  if (std::fabs(w.vx) < 0.005) w.vx = 0;
  if (std::fabs(w.vy) < 0.005) w.vy = 0;
  w.energy = std::sqrt(w.vx * w.vx + w.vy * w.vy);

  if (w.energy > 0.02) {
    for (Fish& f : M.fish) {
      if (f.returning) continue;
      double waterK = bodySizeFor(f.len).waterK;
      double resist = f.mode == F_SLEEP ? 1.15 : 0.9;
      f.x += w.vx * dt * 1.8 * waterK * resist;
      f.y += w.vy * dt * 1.2 * waterK * resist;
      f.x = clampd(f.x, 0, COLS - f.len);
      f.y = clampd(f.y, WATER_TOP + 1.2, WATER_BOTTOM - 0.2);
      if (w.energy >= 1.6 && f.mode == F_SLEEP) { f.mode = F_CRUISE; f.modeT = rnd(2, 4); }
    }
    for (Plant& p : M.plants) p.push += w.vx * dt * 1.4;
    for (Bubble& b : M.bubbles) b.x += w.vx * dt * 1.1;
    for (Pellet& p : M.pellets) {
      if (p.settled) { if (w.energy > 1.2 && w.vy < -1.0) p.settled = false; continue; }
      p.x += w.vx * dt * 1.2;
      p.y += w.vy * dt * 1.2;
    }
    if (w.energy >= 1.6 && M.crab.mode == C_SLEEP) { M.crab.mode = C_WANDER; M.crab.modeT = rnd(2, 4); }
    M.crab.x += w.vx * dt * 0.25; // 螃蟹很重
    if (w.energy >= 2.4) M.crab.air = std::min(1.5, M.crab.air + dt * 2.0);
  }
  M.crab.air = std::max(0.0, M.crab.air - dt * 1.6);
  M.tilt += (-w.vx * 0.05 - M.tilt) * std::min(1.0, dt * 4.0);
  M.heave += (-w.vy * 0.04 - M.heave) * std::min(1.0, dt * 5.0);
  M.surfaceKick = std::max(0.0, M.surfaceKick - dt);
}

// 碰撞：鱼×鱼、鱼×蟹，各自错开
static void stepBumps(double dt) {
  for (size_t i = 0; i < M.fish.size(); ++i) {
    for (size_t j = i + 1; j < M.fish.size(); ++j) {
      Fish& a = M.fish[i];
      Fish& b = M.fish[j];
      if (a.mode == F_SLEEP || b.mode == F_SLEEP || a.bumpT > 0 || b.bumpT > 0) continue;
      double acx = a.x + a.len / 2.0, bcx = b.x + b.len / 2.0;
      if (std::fabs(acx - bcx) > 3.0) continue;
      if (std::fabs(a.y - b.y) > 1.0) continue;
      if (rnd(0, 1) > dt * 5) continue;
      a.bumpT = 0.55; a.bumpDir = a.y >= b.y ? 1 : -1;
      b.bumpT = 0.55; b.bumpDir = -a.bumpDir;
    }
  }
  for (Fish& f : M.fish) {
    if (f.mode == F_SLEEP || f.bumpT > 0) continue;
    if (std::fabs((f.x + f.len / 2.0) - crabCX()) > 3.5) continue;
    if (std::fabs(f.y - M.crab.y) > 1.2) continue;
    if (rnd(0, 1) > dt * 4) continue;
    f.bumpT = 0.6;
    f.bumpDir = 1;
  }
}

// 抚摸：光标压在鱼身上且静止
static void stepPetting(double dt) {
  auto& cur = M.cursor;
  Fish* target = nullptr;
  if (cur.inside) {
    target = fishAt((int)cur.x, (int)cur.y);
  }
  if (!target || target->mode == F_SLEEP || target->satiety < PET_MIN_SAT || target->petCool > 0) {
    M.petHold = 0;
    M.petFishId = -1;
    return;
  }
  if (M.petFishId != target->id) { M.petFishId = target->id; M.petHold = 0; M.petHeartT = 0; }
  if (M.t - cur.stamp < 0.08) M.petHold += dt;
  else M.petHold = 0;

  if (M.petHold >= PET_DWELL[target->temper]) {
    target->petT = 0.25;
    target->modeT = std::max(target->modeT, 0.6);
    M.petHeartT -= dt;
    if (M.petHeartT <= 0 && (int)M.hearts.size() < HEART_CAP) {
      M.petHeartT = PET_HEART_GAP[target->temper] * rnd(0.8, 1.3);
      Heart h;
      h.x = target->x + rnd(0, target->len);
      h.y = target->y - 1;
      h.age = 0;
      M.hearts.push_back(h);
      M.pets++;
    }
    if (M.petHold > PET_MAX_TIME) {
      target->petCool = PET_COOL;
      target->petT = 0;
      M.petHold = 0;
    }
  }
}

// ---------------------------------------------------------------- 交互
void feedAt(double col, double row) {
  if (row < WATER_TOP || row > WATER_BOTTOM || col < 1 || col > COLS - 2) return;
  int n = 1 + (int)(rnd(0, 2.999));
  for (int i = 0; i < n; ++i) spawnPellet(col + rnd(-2.2, 2.2), row + rnd(-1.2, 1.2));
  M.feeds++;
}

void pinchCrab() {
  Crab& cr = M.crab;
  cr.pinch = 0.75;
  cr.mode = C_FLEE;
  cr.modeT = 1.6;
  cr.dir = rnd(0, 1) < 0.5 ? -1 : 1;
  if (rnd(0, 1) < 0.85) { cr.escapeRow = true; cr.yTarget = (cr.y < 18.5) ? 19 : 18; }
  M.pinches++;
}

void clickAt(double col, double row) {
  int c = (int)col, r = (int)row;
  if (crabAt(c, r)) { pinchCrab(); return; }
  if (Fish* f = fishAt(c, r)) { scareFish(*f); return; }
  feedAt(col + 0.5, row + 0.5);
}

void pourAll() {
  for (Fish& f : M.fish) {
    f.falling = true;
    f.dropVy = 2.4 + rnd(0, 1.6);
    f.dropY = rnd(WATER_TOP + 6, WATER_BOTTOM - 2);
    f.scatterDir = rnd(0, 1) < 0.5 ? -1 : 1;
    f.scare = 0;
    f.mode = F_CRUISE;
    f.modeT = rnd(2, 4);
    f.x = rnd(3, COLS - f.len - 3);
    f.y = WATER_TOP + 0.6;
    f.emote = 0;
  }
  M.freshT = 8;
  M.surfaceKick = 1.6;
  M.surfaceCenter = rnd(10, COLS - 10);
}

// ---------------------------------------------------------------- 主步进
void simStep(double dt) {
  M.t += dt;
  LONGLONG t0 = 0, t1 = 0;
  QueryPerformanceCounter((LARGE_INTEGER*)&t0);

  M.freshT = std::max(0.0, M.freshT - dt);
  M.bubbleBudget = std::min(BUBBLE_BURST, M.bubbleBudget + BUBBLE_RATE * dt);
  stepPellets(dt);
  stepPetting(dt);
  stepBumps(dt);
  stepVents(dt);
  for (Fish& f : M.fish) {
    double x0 = f.x, y0 = f.y;
    stepFish(f, dt);
    double speed = std::min(SAT_MAX_SPEED, std::sqrt((f.x - x0) * (f.x - x0) + (f.y - y0) * (f.y - y0)) / std::max(1e-6, dt));
    f.satiety = clampd(f.satiety - (SAT_DRAIN + speed * SAT_MOVE_DRAIN) * dt, 0, 100);
    // 摆尾：相位推进与实际游速挂钩，动得越快摆得越明显
    f.tailPhase += dt * (1.25 + speed * 1.55);
    f.wag = (f.mode == F_SLEEP || f.petT > 0) ? 0.15
                                              : clampd(0.38 + speed * 0.26, 0.38, WAG_MAX);
    // 符号鱼的视觉状态（张口/呼吸/眨眼/转身/吐泡）只跟画法有关，像素鱼模式下跳过
    if (!M.pixelFish && M.glyphMotion) glyphFishStep(f, dt);
  }
  stepHearts(dt);
  stepPuffs(dt);
  stepCrab(dt);
  stepBubbles(dt);
  stepDust(dt);
  stepPlants(dt);
  stepWater(dt);

  if (M.taggedFish > 0 && M.t > M.tagUntil) M.taggedFish = -1;
  M.frames++;
  QueryPerformanceCounter((LARGE_INTEGER*)&t1);
  M.lastStepMs = (t1 - t0) * 1000.0 / M.qpcFreq;
}

// ---------------------------------------------------------------- 初始化 / 存档
static std::wstring statePath() {
  // 测试可以把它指到临时文件，免得自检/点击测试把用户真正的鱼缸状态覆盖掉
  const wchar_t* override = _wgetenv(L"CYBER_AQUARIUM_STATE");
  if (override && *override) return override;
  // 注意：MinGW 的 swprintf 里 %s 会被当成窄字符串，这里必须手工拼宽字符串
  const wchar_t* appdata = _wgetenv(L"APPDATA");
  std::wstring dir = appdata ? appdata : L".";
  dir += L"\\cyber-aquarium";
  CreateDirectoryW(dir.c_str(), nullptr);
  dir += L"\\native-state.txt";
  return dir;
}

void simInit(bool fresh) {
  LONGLONG f = 0;
  QueryPerformanceFrequency((LARGE_INTEGER*)&f);
  M.qpcFreq = f > 0 ? (double)f : 1000.0;
  M.fish.clear();
  M.plants.clear();
  M.pellets.clear();
  M.bubbles.clear();
  M.hearts.clear();
  M.puffs.clear();
  if (!fresh && stateLoad()) {
    // 离线饥饿
    seedDust();
    seedVents();
    return;
  }
  M.sandSeed = rndi(1, 999);
  seedPlants();
  seedDust();
  seedVents();
  addFish(T_CLOWN, 4);
  addFish(-1, rnd(18, 25));
  addFish(-1, rnd(18, 25));
  M.crab.x = rnd(2.5, 30);
  for (int i = 0; i < 2; ++i) spawnBubbleAt(rnd(3, COLS - 4), rnd(WATER_TOP + 2, WATER_BOTTOM), rnd(0.4, 1));
}

void stateSave() {
  FILE* f = _wfopen(statePath().c_str(), L"wb");
  if (!f) return;
  fprintf(f, "size=%d\n", M.sizeIdx);
  fprintf(f, "dark=%d\n", M.dark ? 1 : 0);
  fprintf(f, "top=%d\n", M.alwaysOnTop ? 1 : 0);
  fprintf(f, "scanline=%d\n", M.scanline ? 1 : 0);
  fprintf(f, "pixel=%d\n", M.pixelFish ? 1 : 0);
  fprintf(f, "gmotion=%d\n", M.glyphMotion ? 1 : 0);
  fprintf(f, "minimal=%d\n", M.minimal ? 1 : 0);
  fprintf(f, "pos=%d,%d\n", winX, winY);
  fprintf(f, "sand=%d\n", M.sandSeed);
  fprintf(f, "fishCount=%d\n", (int)M.fish.size());
  for (const Fish& fi : M.fish) {
    char body[64] = {};
    int bi = 0;
    for (int i = 0; i < fi.len; ++i) {
      char32_t c = fi.body[i];
      if (c < 128) body[bi++] = (char)c;
      else if (c == 0x00B7) { body[bi++] = (char)0xC2; body[bi++] = (char)0xB7; }
      else if (c == 0x00B0) { body[bi++] = (char)0xC2; body[bi++] = (char)0xB0; }
      else body[bi++] = '?';
    }
    body[bi] = 0;
    fprintf(f, "fish=%d|%d|%d|%s|%.2f\n", fi.id, (int)fi.temper, fi.len, body, fi.satiety);
  }
  for (const Plant& p : M.plants)
    fprintf(f, "plant=%.2f|%.2f|%d|%.2f|%.2f|%d|%d|%d|%.2f\n",
            p.x, p.h, p.tone, p.amp, p.rate, p.buds, p.kind, p.layer, p.lean);
  fclose(f);
}

void renderModeSet(int m) {
  M.pixelFish = (m == 1);
  M.glyphMotion = (m == 2);
}

int renderModeGet() { return M.pixelFish ? 1 : (M.glyphMotion ? 2 : 0); }

bool stateLoad() {
  FILE* f = _wfopen(statePath().c_str(), L"rb");
  if (!f) return false;
  char line[512];
  bool any = false;
  bool hasMinimal = false;
  while (fgets(line, sizeof(line), f)) {
    if (!strncmp(line, "size=", 5)) { M.sizeIdx = atoi(line + 5); any = true; }
    else if (!strncmp(line, "dark=", 5)) M.dark = atoi(line + 5) != 0;
    else if (!strncmp(line, "top=", 4)) M.alwaysOnTop = atoi(line + 4) != 0;
    else if (!strncmp(line, "scanline=", 9)) M.scanline = atoi(line + 9) != 0;
    else if (!strncmp(line, "pixel=", 6)) M.pixelFish = atoi(line + 6) != 0;
    else if (!strncmp(line, "gmotion=", 8)) M.glyphMotion = atoi(line + 8) != 0;
    else if (!strncmp(line, "minimal=", 8)) { M.minimal = atoi(line + 8) != 0; hasMinimal = true; }
    else if (!strncmp(line, "pos=", 4)) sscanf(line + 4, "%d,%d", &winX, &winY);
    else if (!strncmp(line, "sand=", 5)) M.sandSeed = atoi(line + 5);
    else if (!strncmp(line, "fishCount=", 10)) { /* 只作参考，实际按 fish= 行重建 */ }
    else if (!strncmp(line, "fish=", 5)) {
      int id = 0, temper = 2, len = 3;
      double sat = 72;
      char body[64] = {};
      if (sscanf(line + 5, "%d|%d|%d|%63[^|]|%lf", &id, &temper, &len, body, &sat) >= 4) {
        Fish fi;
        fi.id = id;
        fi.temper = (Temper)std::max(0, std::min(3, temper));
        fi.len = std::max(2, std::min(12, len));
        const SpeciesDef& sp = SPECIES[fi.temper];
        fi.base = sp.base;
        fi.greed = sp.greed;
        // 从 UTF-8 还原 body
        int bi = 0;
        for (const char* p = body; *p && bi < fi.len;) {
          unsigned char c = (unsigned char)*p;
          if (c < 0x80) { fi.body[bi++] = c; p++; }
          else if (c == 0xC2 && (unsigned char)p[1] == 0xB7) { fi.body[bi++] = 0x00B7; p += 2; }
          else if (c == 0xC2 && (unsigned char)p[1] == 0xB0) { fi.body[bi++] = 0x00B0; p += 2; }
          else { fi.body[bi++] = '?'; p += 2; }
        }
        if (bi == 0) { for (int i = 0; i < fi.len; ++i) fi.body[i] = sp.body[i]; }
        fi.satiety = sat;
        static const u32 CLOWN_BANDS[7] = {0xff2d00, 0xffe9a8, 0xff5a00, 0xff7a00, 0xffe9a8, 0x240800, 0xff8a1f};
        fi.paint = fi.temper == T_CLOWN ? PAINT_CLOWN : PAINT_MONO;
        for (int i = 0; i < fi.len; ++i)
          fi.idCol[i] = fi.temper == T_CLOWN ? CLOWN_BANDS[std::min(6, i)] : SPECIES[fi.temper].color;
        fi.seed = rnd(0, 6.28);
        fi.x = rnd(2, COLS - fi.len - 2);
        fi.y = rnd(WATER_TOP + 1.6, WATER_BOTTOM - 1.0);
        fi.dir = rnd(0, 1) < 0.5 ? 1 : -1;
        fi.mode = F_CRUISE;
        fi.modeT = rnd(2, 5);
        if ((int)M.fish.size() < 8) M.fish.push_back(fi);
      }
    } else if (!strncmp(line, "plant=", 6)) {
      Plant p;
      // 老存档只有 6 个字段：kind/layer/lean 用默认值补上，保证能读
      int kind = 0, layer = 1;
      double lean = 0;
      int got = sscanf(line + 6, "%lf|%lf|%d|%lf|%lf|%d|%d|%d|%lf",
                       &p.x, &p.h, &p.tone, &p.amp, &p.rate, &p.buds, &kind, &layer, &lean);
      if (got >= 6) {
        if (got >= 9) { p.kind = kind; p.layer = layer; p.lean = lean; }
        M.plants.push_back(p);
      }
    }
  }
  fclose(f);
  // 老存档没有 minimal 这一行：那时默认画法是「像素鱼 + 完整缸」。
  // 直接沿用会把用户永远留在旧画面上，所以这里做一次性迁移 ——
  // 老存档升级成「纯净画面 + 符号鱼」；用户之后自己关掉，就会写成 minimal=0。
  if (!hasMinimal) {
    M.minimal = true;
    renderModeSet(2);
  }
  // 老存档可能两个开关注都是 1（那时像素鱼会静默压掉符号动态），统一归到符号鱼
  if (M.pixelFish && M.glyphMotion) renderModeSet(2);
  if (M.fish.empty()) return false;
  if (M.plants.empty()) seedPlants();
  return any;
}
