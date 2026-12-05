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
