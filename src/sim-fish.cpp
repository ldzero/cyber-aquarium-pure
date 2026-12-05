// 模拟层 · 鱼
// 职责：鱼的生成、行为状态机（巡航/悬停/冲刺/睡眠）、性格反应、
//       追食、受惊、抚摸、碰撞、摆尾相位。
// 鱼的绘制（字符展开/像素脊椎/符号鱼动态）在 draw.cpp / glyphfish.cpp。
#include "aq.h"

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

// ---------------------------------------------------------------- 查询
// 与原版一致：光标是整数格，命中留左右各一格容差
Fish* fishAt(int col, int row) {
  for (Fish& f : M.fish) {
    int c0 = (int)lround(f.x);
    if (row == (int)lround(f.y) && col >= c0 - 1 && col <= c0 + f.len) return &f;
  }
  return nullptr;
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

// 鱼的每帧步进（由 sim.cpp 的主循环调用）
void stepFish(Fish& f, double dt) {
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
