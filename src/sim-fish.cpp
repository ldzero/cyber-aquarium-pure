// 模拟层 · 鱼
// 职责：鱼的生成、行为状态机（巡航/悬停/冲刺/睡眠）、性格反应、
//       追食、受惊、抚摸、碰撞、摆尾相位。
// 鱼的绘制（字符展开/像素脊椎/符号鱼动态）在 draw.cpp / glyphfish.cpp。
#include "aq.h"

// 转角归一到 (-π, π] 用；限定在本文件，不去污染 aq.h。
namespace { constexpr double kPi = 3.14159265358979323846; }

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

// 按品种生成一条鱼并放进缸里。鱼身一律照抄品种表：
// 这里曾经有一个「calm 有 40% 概率变成写死的 <))@><」的随机变体，
// 会把 species.json 里配好的鱼身顶掉，使用者无从判断到底是配置错了还是程序在乱来，已删除。
static void spawnFishFrom(const SpeciesDef& sp, double satiety) {
  int t = (int)sp.temper;
  if (t > 3) t = 3;
  Fish f;
  f.temper = (Temper)t;
  f.base = sp.base;
  f.greed = sp.greed * rnd(0.92, 1.12);
  f.len = sp.bodyLen;
  for (int i = 0; i < f.len; ++i) f.body[i] = sp.body[i];
  f.satiety = satiety >= 0 ? satiety : tankSat();
  f.seed = rnd(0, 6.28);
  // 生命周期：刚出生的鱼是幼鱼，寿命随机，保证同一批鱼不会同时老死
  f.age = 0;
  f.lifespan = rnd(600, 1080);
  f.growth = 0;
  f.mood = rnd(60, 85);
  f.affinity = rnd(15, 35);
  f.starveT = 0;
  f.dying = 0;
  f.dead = false;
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
  // 色表是按「尾 → 头」排的，而 body[] 现在是「头 → 尾」，所以索引要反过来取
  static const u32 CLOWN_BANDS[7] = {0xff2d00, 0xffe9a8, 0xff5a00, 0xff7a00, 0xffe9a8, 0x240800, 0xff8a1f};
  static const u32 RAIN[5] = {0x6ef9ff, 0x8affd0, 0xffe28a, 0xff8ada, 0xb7a4ff};
  static const u32 ACC[5] = {0xff8ada, 0xffe28a, 0x8affd0, 0xb7a4ff, 0xff9f6e};
  if (t == T_CLOWN) {
    f.paint = PAINT_CLOWN;
    for (int i = 0; i < f.len; ++i) f.idCol[i] = CLOWN_BANDS[std::min(6, f.len - 1 - i)];
  } else {
    double r = rnd(0, 1);
    if (r < 0.4) {
      f.paint = PAINT_MONO;
      // 单色直接取品种表里的 color。早先这里写死成
      // `t == T_SHY ? 0x6ef9ff : t == T_STILL ? 0xff8ada : 0xffe28a`，
      // 与默认配色恰好一致，所以一直没被发现 —— 但改 species.json 的 color 对单色鱼无效。
      f.idCol[0] = sp.color;
      for (int i = 0; i < f.len; ++i) f.idCol[i] = f.idCol[0];
    } else if (r < 0.7) {
      f.paint = PAINT_DUO;
      u32 acc = ACC[rndi(0, 4)];
      for (int i = 0; i < f.len; ++i) f.idCol[i] = (i == 0 || i == f.len - 1) ? acc : sp.color;
    } else {
      f.paint = PAINT_RAINBOW;
      int hue = rndi(0, 4);
      for (int i = 0; i < f.len; ++i) f.idCol[i] = RAIN[(hue + (f.len - 1 - i)) % 5];
    }
  }
  M.fish.push_back(f);
}

// 按品种表下标指定出生，用于初始化时保证品种不重复
void addFishSpecies(int idx, double satiety) {
  if ((int)M.fish.size() >= FISH_MAX || SPECIES.empty()) return;
  int i = idx < 0 ? 0 : (idx >= (int)SPECIES.size() ? (int)SPECIES.size() - 1 : idx);
  spawnFishFrom(SPECIES[i], satiety);
}

void addFish(int temper, double satiety) {
  if ((int)M.fish.size() >= FISH_MAX) return;
  int t = temper;
  const SpeciesDef* sp = nullptr;
  if (t < 0) {
    // -1 = 随机任一种。早先只在 1..3 里抽，配置里 temper 为 0 的品种永远出不来
    sp = &SPECIES[rndi(0, (int)SPECIES.size() - 1)];
    t = (int)sp->temper;
  }
  if (t > 3) t = 3;
  // 按 temper 字段匹配品种
  if (!sp) {
    for (const SpeciesDef& s : SPECIES) {
      if (s.temper == t) { sp = &s; break; }
    }
  }
  if (!sp) sp = &SPECIES[std::min((int)t, (int)SPECIES.size() - 1)];
  spawnFishFrom(*sp, satiety);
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

// 字符左右镜像：body 按「朝左」书写（<O)))><），朝右时逐字换反向字符
char32_t mirrorFishChar(char32_t c) {
  switch (c) {
    case U'<': return U'>';
    case U'>': return U'<';
    case U'(': return U')';
    case U')': return U'(';
    case U'[': return U']';
    case U']': return U'[';
    case U'/': return U'\\';
    case U'\\': return U'/';
    default: return c;
  }
}

// 把一条鱼展开成「每列字形 + 每列纵向偏移（行）」：绘制与辉光必须用同一份，
// 否则辉光会和字形错位。offsets 让整串字不再钉死在一条水平线上——尾巴会摆。
// body[] 是「头 → 尾」，且按朝左画；朝左时按原样落格，朝右时反向取字并镜像。
int fishRender(const Fish& f, char32_t* out, int* dr) {
  int n = f.len;
  for (int i = 0; i < n; ++i) {
    char32_t ch = f.body[fishCellBodyIdx(f, i)];
    if (f.dir > 0) ch = mirrorFishChar(ch);
    out[i] = ch;
    // 摆尾从尾端往头衰减：fromTail=0 是尾尖，摆幅最大；头部恒为 0。
    // 尾端在屏幕的哪一侧由朝向决定，所以先换算成「离尾尖几格」
    int fromTail = f.dir < 0 ? (n - 1 - i) : i;
    double k = 1.0 - fromTail / (double)std::max(1, n - 1);
    double amp = f.wag * std::pow(k, 3.2);
    dr[i] = (int)std::lround(std::sin(f.tailPhase - fromTail * 0.85) * amp);
  }
  return n;
}

// 屏幕格 i（左→右）对应 body[] 的下标。配色要跟字符走，所以单独抽出来给绘制层共用。
int fishCellBodyIdx(const Fish& f, int i) {
  return f.dir < 0 ? i : f.len - 1 - i;
}

// ---------------------------------------------------------------- 生命周期
// 体型：幼鱼瘦小，成长到成鱼后固定为 1。开方曲线让「小时候长得快」，
// 玩家能明显看出新鱼在长大，而不是前几分钟几乎没变化。
double fishBodyScale(const Fish& f) {
  double g = clampd(f.growth, 0, 1);
  return FISH_GROW_MIN + (1.0 - FISH_GROW_MIN) * std::sqrt(g);
}

// 灰化：老年逐渐褪色，濒死时快速变灰。绘制层把它混进水色灰蓝，
// 读起来是「这条鱼真的老了」，而不是换个颜色。
double fishAgeGrey(const Fish& f) {
  double k = 0;
  if (f.lifespan > 1) {
    double u = (f.age / f.lifespan - AGE_GREY_FROM) / (1.0 - AGE_GREY_FROM);
    k = clampd(u, 0, 1) * 0.30;
  }
  if (f.dying > 0) {
    double d = 1.0 - clampd(f.dying / DYING_SECONDS, 0, 1);
    k = std::max(k, 0.30 + 0.45 * d);
  }
  return k;
}

// 进入濒死：停止一切社交行为，慢慢沉底；倒计时结束后由 sim 主循环收走。
static void startDying(Fish& f) {
  if (f.dying > 0 || f.dead) return;
  f.dying = DYING_SECONDS * rnd(0.85, 1.25);
  f.mode = F_IDLE;
  f.modeT = 99;
  f.scare = 0;
  f.scareDelay = 0;
  f.petT = 0;
  f.emote = U'\u2026';
  f.emoteLife = 3.0;
}

// 死亡特效：把鱼身的每个字符拆成独立碎片。碎片带着各自的身份色，
// 所以「一条小丑鱼散架」在画面上仍是那条小丑鱼的条纹。
void spawnDeathGlyphs(const Fish& f) {
  char32_t body[12];
  int dr[12];
  int n = fishRender(f, body, dr);
  const double cx = f.x + (n - 1) * 0.5;
  for (int i = 0; i < n; ++i) {
    DeathGlyph d;
    d.x = f.x + i;
    d.y = f.y + dr[i];
    d.ch = body[i];
    d.col = fishCharColor(f, fishCellBodyIdx(f, i));
    const double k = i / (double)std::max(1, n - 1); // 0 = 头 … 1 = 尾
    // 离体时先从身体中线往两侧松一点：头「撑」得最久，尾巴先散
    d.vx = (d.x - cx) * 0.10 + rnd(-0.06, 0.06);
    d.vy = rnd(-0.06, 0.10);
    d.vt = 2.0 + rnd(0, 0.9);            // 每片终端速度不同，落得有快有慢
    d.sway = rnd(0, 6.28);
    d.spin = rnd(-1.8, 1.8) * (0.4 + 0.6 * k);
    d.rot = rnd(-0.12, 0.12);
    d.scale = rnd(0.92, 1.06);
    d.delay = (1.0 - k) * 0.14 + rnd(0, 0.10);
    d.landY = WATER_BOTTOM - 0.35 + rnd(-0.20, 0.10);
    M.deathGlyphs.push_back(d);
  }
  // 最后一口气：从鱼心冒一颗泡
  spawnBubble(f.x + f.len * 0.5, f.y - 0.3);
}

// ---------------------------------------------------------------- 繁殖
// 两条成鱼靠近时，如果双方都心情好、不挨饿、亲密度够，就有概率产卵。
// 不要求同品种：开局是 4 个不同品种，若只允许同品种，缸里永远凑不出一对。
// 幼鱼随机继承父母其中一方的品种与外观，出生时是幼鱼，过几分钟才长大。
void stepReproduce(double dt) {
  // 全局间隔先走：即使缸满了或暂时没有配对，倒计时也要继续
  if (M.breedCd > 0) M.breedCd = std::max(0.0, M.breedCd - dt);
  // 冷却先走：即使缸已经满了，冷却也要继续倒计时，否则鱼一死就要再等满一轮
  for (Fish& f : M.fish) {
    if (f.reproduceCd > 0) f.reproduceCd = std::max(0.0, f.reproduceCd - dt);
  }

  const int n0 = (int)M.fish.size();
  if (n0 >= FISH_BREED_MAX || n0 < 2) return; // 自然繁殖上限 / 没有配对
  if (M.breedCd > 0) return;                  // 两次繁殖之间留出间隔

  // 鱼快死光时放宽条件，给种群一个「抢救」机会，避免最后两条也因心情差一点而绝后
  const bool scarce = n0 <= 2;
  const double minMood = scarce ? 35.0 : REPRODUCE_MIN_MOOD;
  const double minAff = scarce ? 25.0 : REPRODUCE_MIN_AFF;
  const double maxDist = scarce ? 7.0 : REPRODUCE_DIST;
  const double prob = scarce ? 1.0 : REPRODUCE_PROB;

  auto ready = [&](const Fish& f) {
    return f.growth >= 0.8 && f.mood >= minMood &&
           f.satiety >= REPRODUCE_MIN_SAT && f.affinity >= minAff &&
           f.reproduceCd <= 0 && f.dying <= 0 && !f.dead && f.scare <= 0 &&
           !f.falling && !f.returning;
  };

  // 用下标遍历并锁定 n0：产卵时 push_back 会让 vector 重新分配，
  // 边走边往 M.fish 里塞会立刻让引用/迭代器失效，所以先算好再统一收尾。
  bool bred = false;
  for (int i = 0; i < n0 && !bred; ++i) {
    if (!ready(M.fish[i])) continue;
    for (int j = i + 1; j < n0; ++j) {
      if (!ready(M.fish[j])) continue;
      const Fish& a = M.fish[i];
      const Fish& b = M.fish[j];
      double dx = (b.x + b.len * 0.5) - (a.x + a.len * 0.5);
      double dy = b.y - a.y;
      if (std::sqrt(dx * dx + dy * dy) > maxDist) continue;

      // 满足条件，按概率产卵
      if (rnd(0, 1) >= prob) continue;

      // 幼鱼随机继承父母其中一方的品种
      const Fish& parent = rnd(0, 1) < 0.5 ? a : b;
      const SpeciesDef* sp = nullptr;
      for (const SpeciesDef& s : SPECIES) {
        if (s.temper == parent.temper) { sp = &s; break; }
      }
      if (!sp) sp = &SPECIES[std::min((int)parent.temper, (int)SPECIES.size() - 1)];

      Fish kid;
      kid.temper = (Temper)sp->temper;
      kid.base = sp->base;
      kid.greed = sp->greed * rnd(0.92, 1.12);
      kid.len = sp->bodyLen;
      for (int k = 0; k < kid.len; ++k) kid.body[k] = sp->body[k];
      kid.satiety = clampd((a.satiety + b.satiety) * 0.5, 30, 60);
      kid.seed = rnd(0, 6.28);
      kid.age = 0;
      kid.lifespan = rnd(600, 1080);
      kid.growth = 0; // 幼鱼
      kid.mood = rnd(60, 85);
      kid.affinity = clampd((a.affinity + b.affinity) * 0.5, 15, 45);
      kid.starveT = 0;
      kid.reproduceCd = REPRODUCE_COOLDOWN;
      kid.dying = 0;
      kid.dead = false;
      kid.x = (a.x + b.x) * 0.5 + rnd(-0.5, 0.5);
      kid.y = (a.y + b.y) * 0.5 + rnd(-0.3, 0.3);
      kid.dir = rnd(0, 1) < 0.5 ? 1 : -1;
      kid.mode = F_CRUISE;
      kid.modeT = rnd(2, 5);
      kid.id = nextId();
      kid.vx = kid.dir * kid.base * FISH_SPEED * rnd(0.5, 0.9);
      kid.vy = rnd(-0.08, 0.08);
      kid.tailPhase = rnd(0, 6.28);
      kid.wag = 0.2;
      kid.effort = rnd(0.8, 1.15);
      kid.effortT = rnd(0.4, 1.2);

      // 继承亲鱼配色
      static const u32 CLOWN_BANDS[7] = {0xff2d00, 0xffe9a8, 0xff5a00, 0xff7a00, 0xffe9a8, 0x240800, 0xff8a1f};
      static const u32 RAIN[5] = {0x6ef9ff, 0x8affd0, 0xffe28a, 0xff8ada, 0xb7a4ff};
      static const u32 ACC[5] = {0xff8ada, 0xffe28a, 0x8affd0, 0xb7a4ff, 0xff9f6e};
      if (kid.temper == T_CLOWN) {
        kid.paint = PAINT_CLOWN;
        for (int k = 0; k < kid.len; ++k) kid.idCol[k] = CLOWN_BANDS[std::min(6, kid.len - 1 - k)];
      } else {
        double r = rnd(0, 1);
        if (r < 0.4) {
          kid.paint = PAINT_MONO;
          kid.idCol[0] = sp->color; // 与出生一致：单色取品种表的 color
          for (int k = 0; k < kid.len; ++k) kid.idCol[k] = kid.idCol[0];
        } else if (r < 0.7) {
          kid.paint = PAINT_DUO;
          u32 acc = ACC[rndi(0, 4)];
          for (int k = 0; k < kid.len; ++k) kid.idCol[k] = (k == 0 || k == kid.len - 1) ? acc : sp->color;
        } else {
          kid.paint = PAINT_RAINBOW;
          int hue = rndi(0, 4);
          for (int k = 0; k < kid.len; ++k) kid.idCol[k] = RAIN[(hue + (kid.len - 1 - k)) % 5];
        }
      }

      // 先结算亲鱼（用下标，避免 push_back 后引用失效），再放入幼鱼。
      // 繁殖只消耗很少体力：不喂食时若每次产卵都扣 5 点，亲鱼很快会跌破繁殖线。
      M.fish[i].satiety = clampd(M.fish[i].satiety - 2.0, 0, 100);
      M.fish[j].satiety = clampd(M.fish[j].satiety - 2.0, 0, 100);
      // 低密度时缩短冷却，让最后两条能尽快把种群拉回安全区；
      // 常规密度下每次繁殖后都有一段全局间隔，避免一路补到上限。
      const double parentCd = scarce ? 60.0 : REPRODUCE_COOLDOWN;
      M.fish[i].reproduceCd = parentCd;
      M.fish[j].reproduceCd = parentCd;
      M.breedCd = scarce ? (REPRODUCE_GAP_SCARCE + rnd(0, 20))
                         : (REPRODUCE_GAP + rnd(0, 60));
      M.fish.push_back(kid);
      // 出生特效：小气泡 + 爱心
      spawnBubble(kid.x, kid.y - 0.2);
      spawnHeart(kid.x, kid.y - 0.5);
      bred = true;
      break;
    }
  }
}

// ---------------------------------------------------------------- 行为
static void pickMode(Fish& f) {
  // 按 temper 字段匹配品种
  const SpeciesDef* sp = nullptr;
  for (const SpeciesDef& s : SPECIES) {
    if (s.temper == f.temper) { sp = &s; break; }
  }
  if (!sp) sp = &SPECIES[std::min((int)f.temper, (int)SPECIES.size() - 1)];
  // 权重跟饥饿档走：饿的时候巡游、冲刺多，睡不踏实；吃饱了爱悬停、睡得沉。
  // 之前这里是常量，导致饿极了的鱼照样能睡满 16 秒。
  int tier = hungerTier(f);
  // 心情好睡得香、也爱悬停；心情差更爱乱窜
  double moodK = 0.65 + clampd(f.mood, 0, 100) / 100.0 * 0.70;
  double w[4] = {5 + tier * 1.5 + (1.0 - moodK) * 2.0, 3 - tier * 0.4 + moodK,
                 2 + tier * 0.8,
                 sp->sleepWeight * moodK * (tier >= 2 ? 0.45 : (tier == 1 ? 0.8 : 1.2))};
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
  if (f.dying > 0 || f.dead) return; // 濒死的鱼已经「叫不动」了
  double cx = f.x + f.len * 0.5;
  // 先掉头：朝远离惊吓点的方向冲，否则会迎着点击方向蹿一下
  if (M.cursor.inside && std::fabs(M.cursor.x - cx) > 0.5)
    f.dir = M.cursor.x > cx ? -1 : 1;
  f.scare = 1.1;
  f.scareDirY = 0;
  f.satiety = clampd(f.satiety - SAT_SCARE_COST, 0, 100);
  // 被吓会掉心情、掉亲密 —— 玩家「手欠」是有代价的
  f.mood = clampd(f.mood - 10.0, 0, 100);
  f.affinity = clampd(f.affinity - 1.5, 0, 100);
  f.mode = F_CRUISE;
  f.modeT = std::max(f.modeT, 1.0);
  M.scares++;

  // 炸群：附近同伴按距离延迟受惊，越远反应越慢，方向背离这条鱼。
  // 只有一条鱼被吓的话，看起来像「点了一只模型」；整群先后窜开才像一缸活鱼。
  for (Fish& o : M.fish) {
    if (&o == &f || o.scare > 0 || o.scareDelay > 0 || o.dying > 0 || o.dead) continue;
    double ox = o.x + o.len * 0.5;
    double d = std::hypot(ox - cx, o.y - f.y);
    if (d > 9.0) continue;
    o.scareDelay = 0.06 + (d / 9.0) * 0.22 + rnd(0, 0.06);
    o.scareDir = ox >= cx ? 1 : -1;
    o.scareDirY = o.y >= f.y ? 1 : -1;
  }
}

static void eat(Fish& f, Pellet& p) {
  BodySize bs = bodySizeFor(f.len);
  f.satiety = clampd(f.satiety + rnd(bs.foodMin, bs.foodMax), 0, 100);
  f.restT = (f.satiety > 99) ? rnd(DIGEST_MIN, DIGEST_MAX) : rnd(0.7, 1.6);
  // 吃饱让心情变好；被亲手喂大的鱼也会更亲人
  f.mood = clampd(f.mood + 5.0, 0, 100);
  f.affinity = clampd(f.affinity + 0.15, 0, 100);
  // 咬住这一口：嘴张满（随后 glyphFishStep 会让它合上），体节咀嚼几下，
  // 食物从喉部开始往下滑。三件事拼起来才是「吃」，只把粒子删掉读不出来。
  f.gMouth = 1.0;
  f.gChew = 0.12;
  f.gGulp = 0.02;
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
    // 小丑鱼好奇心最重：光标一进来就绕着转，靠得越近转得越急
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
  double lastX = f.x, lastY = f.y;
  // 群游的重心：只用来给候选点加权（见下面 0.5 那一项）
  double gcx = 0, gcy = 0;
  int gn = 0;
  for (const Fish& o : M.fish) {
    if (&o == &f || o.dying > 0) continue;
    gcx += o.x; gcy += o.y; ++gn;
  }
  if (gn) { gcx /= gn; gcy /= gn; }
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
    lastX = nx; lastY = ny; // 兜底候选：万一全被下面的前向过滤挡掉，用它顶上，别退化成「航点=自己」
    // 「挑最远的点」这条规则本身偏向身后：鱼正朝前游，最远的落点天然在反方向，
    // 换一次航点就有一半概率当场掉头（实测 47.5%）。正后方超过 2.5 格的候选直接丢掉，
    // 只留前向扇区（略偏后可以接受，转身幅度小、看上去像在打弯而不是折返）。
    if ((nx - f.x) * f.dir < -2.5) continue;
    double d = std::fabs(nx - f.x) + std::fabs(ny - f.y) * 0.85;
    if (gn) {
      // 群游：挑点时就往同伴重心那边偏一点，而不是巡游途中每帧改写航点。
      // 途中改写会把航点拖到鱼身后，鱼为了追群立刻掉头 —— 这是掉头的另一个来源。
      double dc = std::fabs(nx - gcx) + std::fabs(ny - gcy) * 0.85;
      d -= 0.5 * dc;
    }
    if (d > bestD) { bestD = d; bx = nx; by = ny; }
    if (d > 13) break; // 只跳出循环、不覆盖：多比较几个候选，避免「第一个够远的就是最终点」
  }
  if (bestD < 0) { bx = lastX; by = lastY; }
  f.wx = bx;
  f.wy = by;
  f.hasWay = true;
  f.wayT = rnd(8, 15);
}

// 速度朝「指向航点的目标速度」靠拢，但**朝向每帧被转向速率限制住** → 走弧线，
// 而且任何一次方向反转都必须是花时间的真转弯，不会当场折返。
static void steerTo(Fish& f, double sp, double dt, double accel, double turn, bool flock) {
  if (!f.hasWay || f.wayT <= 0) pickWay(f);
  double ux = f.wx - f.x, uy = f.wy - f.y;
  double d = std::sqrt(ux * ux + uy * uy);
  // 到点判定除了「进 1.1 格」，还要认「已经越过」：带着惯性的鱼会绕着航点转圈，
  // 永远进不去那 1.1 格半径，只能等 wayT 超时换点（实测超时 117 次 vs 到点 64 次）。
  // 换点频率翻倍 = 掉头机会翻倍。
  bool past = f.hasWay && (f.wx - f.x) * f.vx + (f.wy - f.y) * f.vy < 0 && d < 4.0;
  if (d < 1.1 || past) { pickWay(f); ux = f.wx - f.x; uy = f.wy - f.y; d = std::sqrt(ux * ux + uy * uy); }
  if (d < 0.001) { ux = (double)f.dir; uy = 0; d = 1; }
  ux /= d; uy /= d;

  // 群游：把 boids 的三条力叠到导航方向上，再重新单位化。
  // 这是整条链路里唯一「会改变去向」的地方，重心在后面时鱼也只是转个大弯过去。
  if (flock) {
    double gx = 0, gy = 0;
    flockForce(f, gx, gy);
    ux += gx;
    uy += gy;
    const double n = std::sqrt(ux * ux + uy * uy);
    if (n > 0.001) { ux /= n; uy /= n; }
  }

  const double tvx = ux * sp;
  const double tvy = uy * sp * 0.70; // 纵向给七成：横着游为主，但上下也敢走
  const double tvm = std::sqrt(tvx * tvx + tvy * tvy);

  const double vm = std::sqrt(f.vx * f.vx + f.vy * f.vy);
  if (vm < 0.02) {
    // 停住/刚出生的鱼没有可转的朝向，直接给目标速度
    f.vx = tvx;
    f.vy = tvy;
  } else {
    // 朝向：从当前速度角朝目标角转，每帧最多 turn*dt 弧度。
    const double a0 = std::atan2(f.vy, f.vx);
    const double a1 = std::atan2(tvy, tvx);
    double da = a1 - a0;
    while (da > kPi) da -= 2 * kPi;
    while (da < -kPi) da += 2 * kPi;
    const double maxTurn = turn * dt;
    if (da > maxTurn) da = maxTurn;
    else if (da < -maxTurn) da = -maxTurn;
    const double a = a0 + da;
    // 速率：单独朝目标速率靠拢，和转向解耦，这样「转弯时明显减速」不会发生
    const double k = 1.0 - std::exp(-accel * dt);
    const double spd = vm + (tvm - vm) * k;
    f.vx = std::cos(a) * spd;
    f.vy = std::sin(a) * spd;
  }
  f.x += f.vx * dt;
  f.y += f.vy * dt;
  f.wayT -= dt;
  // 朝向只在「横向速度确实指向另一边」时才改。阈值 0.22：vx 在 0 附近抖一抖就翻身的
  // 话，每次都要播 0.5 秒压缩动画，观感上就是「鱼老在掉头」。
  if (std::fabs(f.vx) > 0.22 && ((f.vx > 0 ? 1 : -1) != f.dir)) f.dir = f.vx > 0 ? 1 : -1;

  // 撞墙反弹不受转向限制：玻璃是真的硬，这里瞬间掉头才对。
  if (f.x < 0.4) { f.x = 0.4; f.vx = std::fabs(f.vx); pickWay(f); }
  else if (f.x > COLS - f.len - 0.4) { f.x = COLS - f.len - 0.4; f.vx = -std::fabs(f.vx); pickWay(f); }
  if (f.y < WATER_TOP + 1.3) { f.y = WATER_TOP + 1.3; if (f.vy < 0) f.vy = std::fabs(f.vy); }
  else if (f.y > WATER_BOTTOM - 0.4) { f.y = WATER_BOTTOM - 0.4; if (f.vy > 0) f.vy = -std::fabs(f.vy); }
}

// ---------------------------------------------------------------- 群游（boids）
// 三条力：分离 / 聚合 / 对齐。输出是「期望方向」上的一个偏置向量，由 steerTo 叠到
// 导航方向上，再统一过转向速率限制 —— 这样一来群游只会让鱼「打弯」，不会让它当场折返。
//
// 这里不再碰航点坐标。旧做法是每帧把 wx/wy 往同伴重心挪 26%，航点会一步跳到鱼身后，
// 鱼为了追它 vx 立刻穿零翻身，实测掉头 25 次/分，其中 85% 是「航点在身后」。
// 同性格的同伴贴得紧，异性格的只肯松松跟一段，胆小的不爱凑热闹（权重沿用旧值）。
void flockForce(const Fish& f, double& fx, double& fy) {
  fx = 0.0;
  fy = 0.0;
  double cx = 0, cy = 0, wsum = 0;
  double avx = 0, avy = 0;
  const double fcx = f.x + f.len * 0.5;
  for (const Fish& o : M.fish) {
    if (&o == &f) continue;
    if (o.mode == F_SLEEP || o.falling || o.returning || o.scare > 0 || o.petT > 0 || o.dying > 0)
      continue;
    const double dx = (o.x + o.len * 0.5) - fcx, dy = o.y - f.y;
    const double d = std::sqrt(dx * dx + dy * dy);
    if (d > FLOCK_RADIUS) continue;
    double w = (o.temper == f.temper) ? 1.0 : 0.45;
    if (f.temper == T_SHY) w *= 0.5;

    // 分离：个人空间内「越近越强」。半径跟体长走 —— 8 字符的鱼视觉长度就有 7.36 格，
    // 写死成 4.6 格两条大鱼照样叠在一起。
    const double personal = (f.len + o.len) * 0.5 * 0.92 * 1.02;
    if (d < personal && d > 0.001) {
      const double k = 1.0 - d / personal;
      fx -= dx / d * k * FLOCK_SEP_W;
      fy -= dy / d * k * FLOCK_SEP_W;
    }
    if (d <= 0.001) continue;
    cx += o.x * w;
    cy += o.y * w;
    // 对齐：朝同伴的「单位速度方向」聚合，而不是朝原始 vy 平均。
    // 旧写法 f.vy += (平均 vy - f.vy) 在两条鱼反相时会互相追对方的速度，形成正反馈：
    // 实测纵距在 3~7 格之间来回跳、根本不收敛（鱼少的时候最明显）。改成方向平均后
    // 这项只表示「大家往哪边游」，不会再自激。
    const double ov = std::sqrt(o.vx * o.vx + o.vy * o.vy);
    if (ov > 0.05) {
      avx += o.vx / ov * w;
      avy += o.vy / ov * w;
    }
    wsum += w;
  }
  if (wsum <= 0.0) return;

  // 聚合：朝同伴重心，越远拉得越狠（封顶 1，避免远距离时力大到失控）。
  cx /= wsum;
  cy /= wsum;
  const double gx = cx - f.x, gy = cy - f.y;
  const double gd = std::sqrt(gx * gx + gy * gy);
  if (gd > 0.001) {
    const double k = std::min(1.0, gd / 9.0);
    fx += gx / gd * k * FLOCK_COH_W;
    fy += gy / gd * k * FLOCK_COH_W;
  }
  // 对齐：同伴方向平均后单位化，量级与聚合同阶。
  const double an = std::sqrt(avx * avx + avy * avy);
  if (an > 0.05) {
    fx += avx / an * FLOCK_ALI_W;
    fy += avy / an * FLOCK_ALI_W;
  }
}

// 鱼的每帧步进（由 sim.cpp 的主循环调用）
void stepFish(Fish& f, double dt) {
  // ---- 生命周期：年龄、成长、心情缓慢回归
  f.age += dt;
  if (f.growth < 1.0) f.growth = std::min(1.0, f.growth + dt / GROW_SECONDS);
  {
    // 心情向「吃饱程度 + 亲密度」缓慢靠拢：不喂食时也能维持在可繁殖的水平
    double moodBase = 42 + f.satiety * 0.38 + f.affinity * 0.18;
    f.mood += (moodBase - f.mood) * std::min(1.0, dt * 0.02);
    // 亲密度自然积累：同一缸里待久了会慢慢信任环境，不喂食、不抚摸也能繁殖
    if (f.satiety > 5 && f.scare <= 0)
      f.affinity = clampd(f.affinity + dt * 0.08, 0, 100);
  }

  // ---- 濒死：不再进食/社交，缓慢沉底；倒计时结束后由 sim 主循环收走
  if (f.dying > 0) {
    f.dying -= dt;
    f.scare = 0;
    f.petT = 0;
    f.scareDelay = 0;
    f.vx *= std::exp(-2.0 * dt);
    f.vy = 0;
    f.y = std::min(f.y + 0.36 * dt, WATER_BOTTOM - 0.5);
    f.x += std::sin(M.t * 0.7 + f.seed) * 0.10 * dt;
    f.wag = 0.10;
    if (f.dying <= 0) { f.dying = 0; f.dead = true; }
    return;
  }

  // ---- 死亡判定：老死（永远生效，除了「不死亡」档）+ 长期饿死（只有温和档）
  if (M.deathRule != DR_NONE && f.age >= f.lifespan) startDying(f);
  if (M.deathRule == DR_GENTLE) {
    if (f.satiety <= 0.5) f.starveT += dt;
    else f.starveT = std::max(0.0, f.starveT - dt * 2.0);
    if (f.starveT >= STARVE_DEATH) startDying(f);
  } else {
    f.starveT = 0;
  }

  f.think -= dt;
  f.modeT -= dt;
  if (f.glowT > 0) f.glowT = std::max(0.0, f.glowT - dt);
  if (f.petCool > 0) f.petCool = std::max(0.0, f.petCool - dt);
  if (f.emoteLife > 0) f.emoteLife -= dt;
  if (f.restT > 0) f.restT -= dt;
  if (f.aimT > 0) { f.aimT -= dt; if (f.aimT <= 0) f.aimPellet = -1; }

  // 受惊传染到点：真正炸开（睡着的也会被惊醒）
  if (f.scareDelay > 0) {
    f.scareDelay -= dt;
    if (f.scareDelay <= 0) {
      f.scareDelay = 0;
      f.scare = 0.7 + rnd(0, 0.35);
      if (f.scareDir) f.dir = f.scareDir;
      f.satiety = clampd(f.satiety - SAT_SCARE_COST * 0.6, 0, 100);
      f.mode = F_CRUISE;
      f.modeT = std::max(f.modeT, 1.0);
      f.emoteLife = 0;
    }
  }

  int tier = hungerTier(f);
  // 心情与成长影响游速：小鱼略慢，心情好更有活力
  double moodK = 0.90 + clampd(f.mood, 0, 100) / 100.0 * 0.20;
  double speedMul = HUNGER_SPEED[tier] * FISH_SPEED * moodK;
  speedMul *= 0.86 + 0.14 * clampd(f.growth, 0, 1);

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
    if (f.scareDirY) f.y += f.scareDirY * 1.2 * speedMul * dt; // 炸群时上下也散开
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
    const double cx = f.x + f.len * 0.5;
    const double range = tier >= 2 ? 22 : (tier == 1 ? 14 : (f.satiety > 70 ? 5 : 9));
    Pellet* best = nullptr;
    double bestD = 1e9;
    // 认领了的鱼食只要还在（范围略放宽）就继续吃它，不重新挑：
    // 否则两条鱼距离一接近，互斥判定每帧翻一次，鱼会在两粒之间来回换目标。
    if (f.aimPellet >= 0) {
      for (Pellet& p : M.pellets) {
        if (p.id != f.aimPellet) continue;
        double d = std::fabs(p.x - cx) + std::fabs(p.y - f.y) * 0.6;
        if (d < range * 1.6) best = &p;
        break;
      }
      if (!best) { f.aimPellet = -1; f.aimT = 0; }
    }
    for (Pellet& p : M.pellets) {
      if (best) break; // 守着已认领的目标，不再重挑
      double d = std::fabs(p.x - cx) + std::fabs(p.y - f.y) * 0.6;
      if (d >= range) continue;
      // 抢食互斥：同伴明显更近就把这粒让出去，自己去吃别的。否则几条鱼会盯着
      // 同一粒叠在一起，吃掉时又一起消失 —— 看起来像只有一条鱼在吃。
      bool taken = false;
      for (const Fish& o : M.fish) {
        if (&o == &f || o.scare > 0 || o.falling || o.returning || o.petT > 0 || o.dying > 0) continue;
        if (o.satiety >= APPETITE_FULL || o.restT > 0) continue;
        double od = std::fabs(p.x - (o.x + o.len * 0.5)) + std::fabs(p.y - o.y) * 0.6;
        int ot = hungerTier(o);
        double orange = ot >= 2 ? 22 : (ot == 1 ? 14 : (o.satiety > 70 ? 5 : 9));
        // 对方已经认领：比我近就让；距离差不多时用 seed 定序决出唯一的主人
        // （不用 id —— 小丑鱼的 id 恒为 1，多条小丑之间定不出序）。
        if (o.aimPellet == p.id && o.aimT > 0) {
          if (od < d || (std::fabs(od - d) < 0.8 && o.seed < f.seed)) { taken = true; break; }
        }
        if (od < orange && od + 0.8 < d) { taken = true; break; }
      }
      if (taken) continue;
      if (d < bestD) { bestD = d; best = &p; }
    }
    if (best) {
      f.aimPellet = best->id;
      f.aimT = 0.55; // 每帧续约：只要还追着就一直持有，停下来 0.55s 后释放
      f.mode = F_CRUISE;
      // 朝向只由「食物在身体中心哪一侧」决定，并留 0.5 格回差。
      // 旧写法拿嘴的位置算方向、又拿嘴算位移：鱼和食物一水平重合，嘴就随朝向
      // 左右跳，dx 每帧变号，鱼原地抖着永远咬不到 —— 这是「吃不到食物」的根因。
      if (std::fabs(best->x - cx) > 0.5) f.dir = best->x > cx ? 1 : -1;

      const int pid = best->id; // 先留住 id：remove_if 会搬动元素，吃完再读 best 是野指针
      const double headX = f.x + (f.dir > 0 ? f.len - 1.0 : 0.0);
      const double bite = std::hypot(best->x - headX, best->y - f.y);
      const double ahead = (best->x - headX) * f.dir; // > 0：食物在头的正前方
      double sp = f.base * CHASE_SPEED[tier] * FISH_SPEED;

      // 到嘴边，或食物已经压在头这一侧的身体上（竖直方向也贴住了）就直接咬
      if (bite <= 0.95 || (ahead <= 0 && std::fabs(best->y - f.y) <= 0.9)) {
        eat(f, *best);
        f.aimPellet = -1;
        f.aimT = 0;
        M.pellets.erase(std::remove_if(M.pellets.begin(), M.pellets.end(),
                                       [pid](const Pellet& p) { return p.id == pid; }),
                        M.pellets.end());
        spawnBubble(headX, f.y - 0.2);
      } else if (ahead <= 0) {
        // 食物在身体上方：别横向倒车，只上下贴过去，像低头叼一口
        f.y += (best->y > f.y ? 1 : -1) * sp * 0.85 * dt;
      } else {
        // 食物在前方：把头对准它；最后一小段明显蹿一下，读成「咬」而不是「蹭」
        if (bite < 3.2) sp *= 1.45;
        const double tx = best->x - (f.dir > 0 ? f.len - 1.0 : 0.0);
        double dx = tx - f.x, dy = best->y - f.y;
        double dd = std::sqrt(dx * dx + dy * dy);
        if (dd > 0.001) {
          double stepLen = std::min(sp * dt, dd); // 不越过目标点，避免来回过冲
          f.x += dx / dd * stepLen;
          f.y += dy / dd * stepLen * (dd < 2.0 ? 1.0 : 0.78);
        }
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
      steerTo(f, f.base * speedMul * f.effort, dt, 2.6, TURN_RATE_CRUISE, true);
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
      steerTo(f, f.base * speedMul * 2.6, dt, 4.6, TURN_RATE_BURST, false);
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
