// 模拟层 · 环境（鱼食/气泡/气石/水草/浮尘/爱心/沙尘/水流）
// 职责：布景实体的生成与步进、二维水流、碰撞、抚摸。
// 这些实体之间只通过全局 Model M 交互，本模块不依赖鱼/螃蟹的内部状态机。
#include "aq.h"

// ---------------------------------------------------------------- 鱼食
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

// 生育/抚摸共用的爱心生成：超过上限就不生成，避免粒子过多
void spawnHeart(double x, double y) {
  if ((int)M.hearts.size() >= HEART_CAP) return;
  Heart h;
  h.x = clampd(x, 1, COLS - 2);
  h.y = clampd(y, WATER_TOP + 0.4, WATER_BOTTOM - 0.5);
  h.age = 0;
  M.hearts.push_back(h);
}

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

// ---------------------------------------------------------------- 气泡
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

// ---------------------------------------------------------------- 浮尘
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

static void stepDust(double dt) {
  for (Dust& d : M.dust) {
    d.y += d.vy * dt;
    if (d.y < WATER_TOP + 1) { d.y = WATER_BOTTOM; d.x = rnd(2, COLS - 3); }
    if (d.y > WATER_BOTTOM) { d.y = WATER_TOP + 1; d.x = rnd(2, COLS - 3); }
  }
}

// ---------------------------------------------------------------- 水草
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

// 水草弯曲：底部 35% 保持竖直（茎从沙里长出来的部分是直的），
// 往上才开始弯，弯曲量按幂次向梢部放大。
double plantBend(const Plant& pl, double t) {
  double u = std::max(0.0, (t - 0.28) / 0.72);
  return std::sin(M.t * pl.rate + pl.phase - t * 1.25) * pl.amp * std::pow(u, 1.3) +
         pl.push * std::pow(u, 1.15) + pl.lean * u * u;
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

// ---------------------------------------------------------------- 爱心 / 沙尘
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

// ---------------------------------------------------------------- 死亡碎片
// 鱼死后，组成它的每个符号独立下落：起步慢、越落越快，落地后停一会儿再淡出。
// 这里只管物理与寿命，画法在 draw.cpp（纯净画面也照画）。
static void stepDeathGlyphs(double dt) {
  for (int i = (int)M.deathGlyphs.size() - 1; i >= 0; --i) {
    DeathGlyph& d = M.deathGlyphs[i];
    d.age += dt;
    // 刚死的一瞬碎片先原地停一下，再按延迟从尾到头依次松脱
    if (d.age < d.delay) continue;
    if (!d.landed) {
      d.vy = std::min(d.vt, d.vy + 1.15 * dt);          // 重力 + 各自终端速度
      d.vx *= std::exp(-0.85 * dt);                      // 水的横向阻尼
      d.x += (d.vx + std::sin(M.t * 1.5 + d.sway) * 0.09) * dt;
      d.y += d.vy * dt;
      d.rot += d.spin * dt;
      d.x = clampd(d.x, 0.2, COLS - 0.8);
      if (d.y >= d.landY) {
        const double impact = d.vy;
        d.y = d.landY;
        if (d.bounces < 1 && impact > 1.25) {
          // 磕到缸底轻轻弹一下，再落定 —— 不是「瞬间钉住」
          d.bounces++;
          d.vy = -impact * 0.20;
          d.vx *= 0.45;
          d.spin *= 0.45;
        } else {
          d.landed = true;
          d.landT = d.age;
          d.vy = 0;
          d.vx = 0;
          d.spin = 0;
        }
      }
    } else {
      // 落地后先停 1.1 秒让人看清，再用 2.6 秒淡出
      d.fade = clampd(1.0 - (d.age - d.landT - 1.1) / 2.6, 0, 1);
      if (d.fade <= 0.001) M.deathGlyphs.erase(M.deathGlyphs.begin() + i);
    }
  }
}

// ---------------------------------------------------------------- 水流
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

// ---------------------------------------------------------------- 碰撞 / 抚摸
// 碰撞：鱼×鱼做确定性软分离（重叠越深推得越快），鱼×蟹保留一下小反应。
// 旧写法是「随机触发 + 只改 y」，两条鱼会长时间叠在一起穿模，撞上也几乎看不出来。
static void stepBumps(double dt) {
  for (size_t i = 0; i < M.fish.size(); ++i) {
    for (size_t j = i + 1; j < M.fish.size(); ++j) {
      Fish& a = M.fish[i];
      Fish& b = M.fish[j];
      if (a.falling || b.falling || a.returning || b.returning) continue;
      if (a.dying > 0 || b.dying > 0 || a.dead || b.dead) continue;
      const bool as = a.mode == F_SLEEP, bs = b.mode == F_SLEEP;
      if (as && bs) continue;
      const double acx = a.x + a.len * 0.5, bcx = b.x + b.len * 0.5;
      const double dx = bcx - acx, dy = b.y - a.y;
      // 「不重叠」的判定范围：水平各让 0.62 个体长，竖直 1.15 行
      const double minX = std::max(0.5, (a.len + b.len) * 0.5 * 0.62);
      const double minY = 1.15;
      if (std::fabs(dx) >= minX || std::fabs(dy) >= minY) continue;
      double w = (1.0 - std::fabs(dx) / minX) * (1.0 - std::fabs(dy) / minY);
      double push = w * 2.6 * dt;
      double sx = dx >= 0 ? 1 : -1;
      double sy = dy >= 0 ? 1 : -1;
      // 鱼是横条，主要从上下错开；水平只让一点，避免看起来像被横着怼
      if (as) {                 // 睡着的当固定物，只推醒着的那条
        b.y += sy * push;
        b.x += sx * push * 0.35;
      } else if (bs) {
        a.y -= sy * push;
        a.x -= sx * push * 0.35;
      } else {
        a.y -= sy * push;
        b.y += sy * push;
        a.x -= sx * push * 0.35;
        b.x += sx * push * 0.35;
      }
    }
  }
  for (Fish& f : M.fish) {
    f.x = clampd(f.x, 0, COLS - f.len);
    f.y = clampd(f.y, WATER_TOP + 1.2, WATER_BOTTOM - 0.2);
  }
  for (Fish& f : M.fish) {
    if (f.mode == F_SLEEP || f.bumpT > 0 || f.dying > 0 || f.dead) continue;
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
  if (!target || target->mode == F_SLEEP || target->satiety < PET_MIN_SAT || target->petCool > 0 ||
      target->dying > 0 || target->dead) {
    M.petHold = 0;
    M.petFishId = -1;
    return;
  }
  if (M.petFishId != target->id) { M.petFishId = target->id; M.petHold = 0; M.petHeartT = 0; }
  if (M.t - cur.stamp < 0.08) M.petHold += dt;
  else M.petHold = 0;

  // 按 temper 字段匹配品种
  const SpeciesDef* sp = nullptr;
  for (const SpeciesDef& s : SPECIES) {
    if (s.temper == target->temper) { sp = &s; break; }
  }
  if (!sp) sp = &SPECIES[std::min((int)target->temper, (int)SPECIES.size() - 1)];
  if (M.petHold >= sp->petDwell) {
    target->petT = 0.25;
    target->modeT = std::max(target->modeT, 0.6);
    // 被摸：心情与亲密度一起涨；养得越久越亲人
    target->mood = clampd(target->mood + dt * 6.0, 0, 100);
    target->affinity = clampd(target->affinity + dt * 2.0, 0, 100);
    double gap = sp->petHeartGap;
    M.petHeartT -= dt;
    if (M.petHeartT <= 0 && (int)M.hearts.size() < HEART_CAP) {
      M.petHeartT = gap * rnd(0.8, 1.3);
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

// ---------------------------------------------------------------- 交互入口
void feedAt(double col, double row) {
  if (row < WATER_TOP || row > WATER_BOTTOM || col < 1 || col > COLS - 2) return;
  int n = 1 + (int)(rnd(0, 2.999));
  for (int i = 0; i < n; ++i) spawnPellet(col + rnd(-2.2, 2.2), row + rnd(-1.2, 1.2));
  M.feeds++;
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

// ---------------------------------------------------------------- 主步进暴露
// 把各实体的步进函数收在这里，sim.cpp 的 simStep() 只调这一个。
void simStepEntities(double dt) {
  M.freshT = std::max(0.0, M.freshT - dt);
  M.bubbleBudget = std::min(BUBBLE_BURST, M.bubbleBudget + BUBBLE_RATE * dt);
  stepPellets(dt);
  stepPetting(dt);
  stepBumps(dt);
  stepVents(dt);
  // 鱼的步进在 sim.cpp 里单独循环（要算 SAT 衰减和摆尾相位）
  stepHearts(dt);
  stepPuffs(dt);
  stepDeathGlyphs(dt);
  stepCrab(dt);
  stepBubbles(dt);
  stepDust(dt);
  stepPlants(dt);
  stepWater(dt);
}
