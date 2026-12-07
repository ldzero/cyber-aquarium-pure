// 模拟层 · 工具与常量
// 职责：随机数、数学工具、布局表、品种表、饥饿档位、SAT 颜色。
// 这里不放任何行为逻辑；行为逻辑在 sim-fish.cpp / sim-crab.cpp / sim-env.cpp。
#include "aq.h"
#include <random>

// 全局模型与布局（定义在本文件，其它模块通过 aq.h 的 extern 访问）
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
  if (!wcscmp(name, L"small")) { l.cellW = 7; l.cellH = 13; l.pad = 12; }
  else if (!wcscmp(name, L"large")) { l.cellW = 14; l.cellH = 26; l.pad = 20; }
  else { l.cellW = 10; l.cellH = 19; l.pad = 16; }
  l.width = COLS * l.cellW + l.pad * 2;
  l.height = ROWS * l.cellH + l.pad * 2;
  return l;
}

// ---------------------------------------------------------------- 品种表
// 默认品种表（首次启动会被 species.json 覆盖）
// 性格参数对应 Temper：0=shy 1=still 2=calm 3=clown
std::vector<SpeciesDef> SPECIES;

void initDefaultSpecies() {
  if (!SPECIES.empty()) return;
  SpeciesDef sp;
  sp.key = "clown"; sp.base = 2.4; sp.greed = 1.25; sp.color = 0xff5a00;
  sp.bodyLen = 7; sp.temper = 3; sp.sleepWeight = 1.2; sp.petDwell = 0.45; sp.petHeartGap = 0.62;
  char32_t body0[] = U"<\u00B7)))><";
  for (int i = 0; i < 7; ++i) sp.body[i] = body0[i];
  SPECIES.push_back(sp);

  sp.key = "shy"; sp.base = 2.6; sp.greed = 0.80; sp.color = 0x6ef9ff;
  sp.bodyLen = 3; sp.temper = 0; sp.sleepWeight = 0.8; sp.petDwell = 0.85; sp.petHeartGap = 0.95;
  char32_t body1[] = U"<><";
  for (int i = 0; i < 3; ++i) sp.body[i] = body1[i];
  SPECIES.push_back(sp);

  sp.key = "still"; sp.base = 2.2; sp.greed = 1.00; sp.color = 0xff8ada;
  sp.bodyLen = 4; sp.temper = 1; sp.sleepWeight = 1.8; sp.petDwell = 0.60; sp.petHeartGap = 0.78;
  char32_t body2[] = U"<\u00B0><";
  for (int i = 0; i < 4; ++i) sp.body[i] = body2[i];
  SPECIES.push_back(sp);

  sp.key = "calm"; sp.base = 1.9; sp.greed = 0.95; sp.color = 0xffe28a;
  sp.bodyLen = 7; sp.temper = 2; sp.sleepWeight = 2.2; sp.petDwell = 0.55; sp.petHeartGap = 0.85;
  char32_t body3[] = U"<\u00B7)))><";
  for (int i = 0; i < 7; ++i) sp.body[i] = body3[i];
  SPECIES.push_back(sp);
}

// 按性格取品种。品种表是照着 species.json 的书写顺序排的，跟 temper 值无关，
// 所以 temper 不能直接当索引 —— 早先调试工具里写 SPECIES[T_CLOWN] 就取错了品种，
// 只因为那会儿第 4 个品种和 clown 的体形恰好一样，才一直没露馅。
// 找不到就按老规矩取最后一个兜底，和模拟层既有行为一致。
const SpeciesDef* speciesByTemper(int t) {
  if (SPECIES.empty()) return nullptr;
  for (const SpeciesDef& s : SPECIES)
    if ((int)s.temper == t) return &s;
  return &SPECIES[std::max(0, std::min(t, (int)SPECIES.size() - 1))];
}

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

// ---------------------------------------------------------------- 饥饿档位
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
