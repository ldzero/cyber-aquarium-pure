// 模拟层 · 环境
// 职责：鱼食、气泡、爱心、死亡碎片、碰撞、抚摸。
//
// 这里只剩「鱼自己能产生的东西」。水草、浮尘、气石、螃蟹、水面晃动、二维水流
// 已经随「画面上只有鱼」这个决定一起移除了 —— 它们看不见，留着只是每帧白算。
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
// 只有鱼吐的泡。depth 0=远 1=近：远处的泡小、升得慢、几乎不摆；
// 近处的大、升得快、摆幅大 —— 这一条就是「纵深」。
static void spawnBubbleAt(double x, double y, double depth) {
  if ((int)M.bubbles.size() >= BUBBLE_CAP) return;
  Bubble b;
  b.depth = depth < 0 ? rnd(0, 1) : clampd(depth, 0, 1);
  b.r = 0.65 + b.depth * 1.25 + rnd(0, 0.2);
  // 一口气吐出来的几个泡出生在同一点上，半径又只差一点点，会一路贴着升上去。
  // 两个 O 圆环叠在一块，屏幕上就是个「8」—— 看着像渲染错了的字符，其实是布局。
  // 出生时先横向挤开：这个位置有泡占着，就往旁边挪一格再试。
  for (int k = 0; k < 6; ++k) {
    bool clash = false;
    for (const Bubble& o : M.bubbles) {
      if (std::fabs(o.x - x) < (b.r + o.r) * 0.9 && std::fabs(o.y - y) < (b.r + o.r) * 0.9) {
        clash = true;
        break;
      }
    }
    if (!clash) break;
    x += (rnd(0, 1) < 0.5 ? -1.0 : 1.0) * rnd(0.9, 1.6);
    y -= rnd(0.4, 1.0);
  }
  b.x = clampd(x, 0.5, COLS - 1.5);
  b.y = y;
  b.vy = -(1.5 + b.depth * 1.35 + rnd(0, 0.5));
  b.wob = rnd(0, 6.28);
  M.bubbles.push_back(b);
}
void spawnBubble(double x, double y) { spawnBubbleAt(x, y, -1); }

static void stepBubbles(double dt) {
  for (int i = (int)M.bubbles.size() - 1; i >= 0; --i) {
    Bubble& b = M.bubbles[i];
    b.age += dt;
    b.y += b.vy * dt;
    b.x += std::sin(M.t * (1.6 + b.depth * 1.4) + b.wob) * (0.14 + b.depth * 0.40) * dt;
    if (b.y < WATER_TOP + 0.2 || b.age > 30) M.bubbles.erase(M.bubbles.begin() + i);
  }
  // 泡之间软排斥，但只推横向。纵向不动是有意的：气泡本来就该往上走，
  // 让它们纵向互推就会出现「被上面的泡挡住、停在原地」的怪状。
  // 数量上限只有 12，两两处理每帧不到 70 对，可以忽略开销。
  const int n = (int)M.bubbles.size();
  for (int i = 0; i < n; ++i) {
    for (int j = i + 1; j < n; ++j) {
      Bubble& a = M.bubbles[i];
      Bubble& c = M.bubbles[j];
      const double need = (a.r + c.r) * 0.92;
      const double dy = c.y - a.y;
      if (std::fabs(dy) >= need) continue;
      // 纵向上挨得够近，才需要看看横向差多少；差出的部分按半圆算
      const double needX = std::sqrt(std::max(0.0, need * need - dy * dy));
      const double dx = c.x - a.x;
      if (std::fabs(dx) >= needX) continue;
      const double push = (needX - std::fabs(dx)) * 0.5;
      const double sgn = dx >= 0 ? 1.0 : -1.0;
      a.x -= sgn * push;
      c.x += sgn * push;
    }
  }
  for (Bubble& b : M.bubbles) b.x = clampd(b.x, 0.5, COLS - 1.5);
}

// ---------------------------------------------------------------- 爱心
static void stepHearts(double dt) {
  for (int i = (int)M.hearts.size() - 1; i >= 0; --i) {
    Heart& h = M.hearts[i];
    h.age += dt;
    h.y -= HEART_RISE * dt;
    if (h.age >= HEART_LIFE) M.hearts.erase(M.hearts.begin() + i);
  }
}

// ---------------------------------------------------------------- 死亡碎片
// 鱼死后，组成它的每个符号独立下落：先原地停一下，再按延迟从尾到头依次松脱；
// 落地轻磕一次再停稳，停 1.1 秒后用 2.6 秒淡出。这里只管物理，画法在 draw.cpp。
static void stepDeathGlyphs(double dt) {
  for (int i = (int)M.deathGlyphs.size() - 1; i >= 0; --i) {
    DeathGlyph& d = M.deathGlyphs[i];
    d.age += dt;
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
      d.fade = clampd(1.0 - (d.age - d.landT - 1.1) / 2.6, 0, 1);
      if (d.fade <= 0.001) M.deathGlyphs.erase(M.deathGlyphs.begin() + i);
    }
  }
}

// ---------------------------------------------------------------- 碰撞
// 鱼×鱼做确定性软分离（重叠越深推得越快）。旧写法是「随机触发 + 只改 y」，
// 两条鱼会长时间叠在一起穿模，撞上也几乎看不出来。
static void stepBumps(double dt, double strength) {
  for (size_t i = 0; i < M.fish.size(); ++i) {
    for (size_t j = i + 1; j < M.fish.size(); ++j) {
      Fish& a = M.fish[i];
      Fish& b = M.fish[j];
      if (a.falling || b.falling || a.returning || b.returning) continue;
      if (a.dying > 0 || b.dying > 0 || a.dead || b.dead) continue;
      const bool as = a.mode == F_SLEEP, bs = b.mode == F_SLEEP;
      const double acx = a.x + a.len * 0.5, bcx = b.x + b.len * 0.5;
      const double dx = bcx - acx, dy = b.y - a.y;
      // 判定要用「视觉宽度」，不能直接拿字符数。
      // glyphfish 的字距是 0.92 格（PITCH_K），一条 len 格的鱼在屏幕上是 0.92*len
      // 格长，所以这里按 0.92 折一次，再乘 0.86 的重叠余量 —— 合起来约 0.79 个 len，
      // 也就是允许约 14% 的轻微搭接。早先直接写 0.62，两条鱼能叠进三分之一身长
      // 才开始被推开，符号鱼动态模式看着最明显（每个字符还带旋转和缩放）。
      constexpr double VIS_LEN_K = 0.92;
      const double minX = std::max(0.6, (a.len + b.len) * 0.5 * VIS_LEN_K * 0.86);
      // 竖直 1.30 行：鱼身墨迹高度约 0.85 格，张口时头再涨 16%，摆尾还有上下起伏。
      // 原来的 1.15 不够 —— 两条鱼上下错开一行仍然会压在一起。
      const double minY = 1.30;
      if (std::fabs(dx) >= minX || std::fabs(dy) >= minY) continue;
      double w = (1.0 - std::fabs(dx) / minX) * (1.0 - std::fabs(dy) / minY);
      // 推力从 2.6 提到 4.2 格/秒：原来的速度追不上鱼本身的游速，
      // 两条同向并游时会贴着走好几秒才慢慢分开，看起来就像「重叠着游」。
      double push = w * 4.2 * dt * strength;
      double sx = dx >= 0 ? 1 : -1;
      double sy = dy >= 0 ? 1 : -1;
      // 鱼是横条，主要从上下错开；水平只让一点，避免看起来像被横着怼
      if (as && bs) {
        // 两条都睡着也要分开。早先这里直接 continue，于是它们能叠在同一处睡到醒 ——
        // 静止的重叠最扎眼，实测占了全部重叠的四分之一。慢速挪开，不惊动。
        double slow = push * 0.4;
        a.y -= sy * slow;
        b.y += sy * slow;
        a.x -= sx * slow * 0.3;
        b.x += sx * slow * 0.3;
      } else if (as) {          // 睡着的当固定物，只推醒着的那条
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
}

void separateFish(double dt, double strength) { stepBumps(dt, strength); }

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
}

// ---------------------------------------------------------------- 主步进暴露
// 把各实体的步进函数收在这里，sim.cpp 的 simStep() 只调这一个。
void simStepEntities(double dt) {
  stepPellets(dt);
  stepPetting(dt);
  stepBumps(dt, 1.0);
  // 鱼的步进在 sim.cpp 里单独循环（要算 SAT 衰减和摆尾相位）
  stepHearts(dt);
  stepDeathGlyphs(dt);
  stepBubbles(dt);
}
