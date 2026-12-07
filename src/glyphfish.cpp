// 符号鱼：把 preview/fishlab.html 里那套「逐字位移 + 旋转 + 等比缩放」的动作算法
// 搬到原生端。和像素鱼一样，它只换身体的画法，行为状态（f.x/f.y/f.dir/f.wag…）
// 还是 sim.cpp 那一份，所以切换开关不会改变鱼的行为。
//
// 七条要点（都是 preview 里踩过坑才定下来的）：
//   1. 每个字符只做**等比**缩放。没有 sx/sy —— 一旦分轴缩放，'°' 和 '4' 就会被拉成招牌。
//   2. 摆幅沿体轴按 pow(u, 1.38) 增长：1.7 只有尾鳍动，1.0 全身平移，1.38 才像鱼。
//   3. 位置沿**弧长**累积（每段按切线取 cos），不是等距排点。等距排的话身体一弯
//      弦长变短，体节之间会时裂时合，读起来就是「散架」。
//   4. 每个字符的旋转角 = 脊椎切线角 × 角色权重（头 0.25、体节 0.9、尾 1.0）。
//   5. 朝右 = 逐字换反向字符 + 位置镜像 + 旋转取反。不要用负缩放翻字形。
//   6. 转身做成横向透视压缩 k=|cos(π·phase)|，压到 0 那一帧换朝向。
//   7. 气泡出口锚在「嘴尖」（头字符墨迹外缘），不是鱼心。
#include "aq.h"

namespace {

constexpr double kPi = 3.14159265358979323846;

enum GRole { GR_HEAD = 0, GR_EYE, GR_GILL, GR_BODY, GR_TAILA, GR_TAILB };

// 每个角色的目标墨迹高度（×格高）。只定高度，宽度由字形自身比例决定。
const double TGT[6] = {0.62, 0.50, 0.85, 0.85, 0.50, 0.55};
// 旋转权重：头几乎不转（不然鱼头会甩），体节跟切线走，尾鳍最灵
const double ROTW[6] = {0.25, 0.45, 0.90, 0.95, 0.65, 0.65};

constexpr double WAVE_P = 1.38;   // 摆幅沿体轴的幂次
constexpr double WAVE_K = 4.0;    // 相位沿体轴的滞后量（一个体长里几个波）
constexpr double PITCH_K = 0.92;  // 字距（×格宽）：略小于一格，体节才连成一条鱼
constexpr double AMP_K = 0.32;    // 摆幅（×格高）
constexpr double TURN_T = 0.50;   // 转身时长

// 鱼身按「头朝左」书写（<O)))><）；朝右时逐字镜像。镜像表在 sim-fish.cpp 的 mirrorFishChar。

struct View { int face; double k; };

// 转身：横向透视压缩。k 从 1 压到 0 再回到 1，在压到 0 的那一帧换朝向，
// 等于鱼原地拧了个身、正面朝镜头被压成一条线，接缝看不见。
View viewOf(const Fish& f) {
  int face = f.gFace ? f.gFace : (f.dir >= 0 ? 1 : -1);
  if (!(f.gTurnT > 0)) return {face, 1.0};
  double ph = 1.0 - f.gTurnT / TURN_T;
  double c = std::cos(kPi * clampd(ph, 0, 1));
  return {c >= 0 ? face : (f.gTurnTo ? f.gTurnTo : f.dir), std::fabs(c)};
}

struct Pose {
  char32_t ch = 0;
  int role = GR_BODY;
  int bodyIdx = 0;   // f.body 的下标（取色用）
  double x = 0, y = 0, rot = 0, s = 1, u = 0;
};

struct Geo {
  double cellW = 7, cellH = 13;
  double pitch = 6, len = 0;    // len = 头到尾的横向跨度（像素）
  double cx = 0, cy = 0;        // 鱼心
  int n = 0;
  int face = 1;
  double vk = 1;                // 转身压缩系数
};

Geo geoOf(const Fish& f) {
  Geo g;
  g.cellW = L.cellW;
  g.cellH = L.cellH;
  g.n = std::max(1, std::min(12, f.len));
  // 体型成长：幼鱼的字符间距与字号一起收小，整条鱼看起来就是小一号的成鱼
  const double bodyScale = fishBodyScale(f);
  g.pitch = g.cellW * PITCH_K * bodyScale;
  g.len = g.pitch * std::max(0, g.n - 1);
  // 鱼心：不用鱼头做锚点 —— 一掉头整条身体就甩到画布外面去了
  g.cx = L.pad + (f.x + g.n * 0.5) * g.cellW;
  g.cy = L.pad + (f.y + 0.5) * g.cellH;
  View v = viewOf(f);
  g.face = v.face >= 0 ? 1 : -1;
  g.vk = v.k;
  return g;
}

// 部位只由「从头往尾数第几个字符」决定，不再看字形本身：
//   第 1 个 = 鱼头，第 2 个 = 鱼眼，第 3 个 = 鱼鳃，最后 2 个 = 鱼尾，其余 = 鱼身。
// 这样 '0' 放在身体中段就只是普通鱼身，'*' 放在第 2 位就会被当成眼睛。
int roleOf(int i, int n) {
  if (i == 0) return GR_HEAD;
  if (i == 1 && n >= 3) return GR_EYE;
  if (i == 2 && n >= 5) return GR_GILL;
  if (i == n - 1) return GR_TAILB;
  if (i == n - 2 && n >= 4) return GR_TAILA;
  return GR_BODY;
}

// 吞咽包块：一个沿身体下滑的高斯鼓包（s 上放大），是「吃」这个动作的读点
double gulpBump(const Fish& f, double u) {
  if (f.gGulp < 0) return 0;
  double d = (u - f.gGulp) / 0.16;
  return 0.42 * std::exp(-d * d);
}

// 摆尾压低：进食和吐泡泡时口部位置要稳，否则「咬」的形变被摆尾相位盖过去
double wagDamp(const Fish& f) {
  if (f.gPuffN > 0) return 0.55;
  if (f.gGulp >= 0 || f.gChew > 0.004) return 0.45;
  return 1.0;
}

// 把头到尾的摆动算成每个字符的位姿。only >= 0 时只算那一个体节
// （嘴尖只需要头部，不必为了一颗头把整条鱼的 pow/atan2 都跑一遍）。
static int buildPosesImpl(const Fish& f, Pose* out, int only) {
  Geo g = geoOf(f);
  const int n = g.n;
  const double span = std::max(1, n - 1);
  // 摆幅跟「当前在干什么」挂钩：睡觉几乎不摆，冲刺炸尾，巡航按划水强度起伏
  double wagMul = f.mode == F_SLEEP ? 0.15
                : (f.mode == F_BURST ? 1.5
                : (0.6 + 0.4 * f.effort));
  const double bodyScale = fishBodyScale(f);
  const double A = g.cellH * AMP_K * wagDamp(f) * wagMul * bodyScale;
  const double ph = f.tailPhase;

  auto waveAt = [&](double u) {
    return A * std::pow(u, WAVE_P) * std::sin(ph - WAVE_K * u);
  };
  auto slopeAt = [&](double u) {
    double p = std::pow(std::max(0.0, u), WAVE_P - 1.0);
    double q = std::pow(std::max(0.0, u), WAVE_P);
    return A * (WAVE_P * p * std::sin(ph - WAVE_K * u) - q * WAVE_K * std::cos(ph - WAVE_K * u));
  };

  // 弧长累积：x 方向推进量按当段切线取 cos。
  // 只算头部时 arc[0] 恒为 0，可以直接跳过整段积分。
  double arc[12] = {0};
  if (only != 0) {
    for (int k = 1; k < n; ++k) {
      double uMid = (k - 0.5) / span;
      arc[k] = arc[k - 1] + g.pitch * std::cos(std::atan2(slopeAt(uMid), g.len));
    }
  }

  Atlas* at = atlasFor(L.cellW, L.cellH);
  int cnt = 0;
  for (int k = 0; k < n; ++k) {
    if (only >= 0 && k != only) continue;
    double u = k / span;
    int bodyIdx = k;                               // body[] 是「头 → 尾」，k 也是从头数
    char32_t raw = f.body[bodyIdx];
    char32_t ch = g.face > 0 ? mirrorFishChar(raw) : raw;
    int role = roleOf(k, n);
    char32_t baseCh = ch;
    // 张口时把鱼头 '<' 换成 '≤'：下面那根横杠就是下颌。横杠和头是同一套字形的
    // 笔画，粗细、宽度天然一致，位置也自动对齐在头的正下方，不用再摆一件挂件。
    // 咀嚼期间（gChew）保持张开，避免嘴的小幅开合让头和 ≤ 来回闪。
    if (role == GR_HEAD && (f.gMouth > 0.32 || f.gChew > 0.01)) {
      if (ch == U'<') ch = U'≤';
      else if (ch == U'>') ch = U'≥';
    }

    const Glyph* gl = at->get(ch);
    double inkH = gl ? std::max(1, gl->ih) : 1;
    // 换字后 '≤' 的墨迹框比 '<' 高（多了一根横杠），而绘制是按墨迹框等比缩放、
    // 以墨迹中心对位的；直接换会让 '<' 那一半在换的瞬间缩小并上跳。所以缩放基准
    // 仍用原来的 '<'，再把两套墨迹中心的差按当前缩放补回去：'<' 不动，只多出
    // 一根往下张开的横杠。
    double jdx = 0, jdy = 0;
    if (ch != baseCh) {
      const Glyph* gb = at->get(baseCh);
      if (gb) {
        inkH = std::max(1, gb->ih);
        jdx = (gl->ix + gl->iw * 0.5) - (gb->ix + gb->iw * 0.5);
        jdy = (gl->iy + gl->ih * 0.5) - (gb->iy + gb->ih * 0.5);
      }
    }

    // 头在 -L/2、尾在 +L/2；g.vk 负责转身时的横向压缩
    double x = g.cx - g.face * (arc[k] - g.len * 0.5) * g.vk;
    double y = g.cy + waveAt(u);
    double base = clampd(std::atan2(slopeAt(u), std::max(1.0, g.len)), -0.55, 0.55);
    double rot = -g.face * base * ROTW[role];

    // 等比基准：先把该角色的墨迹高度拟合到 TGT，再让体节从前往后收细
    double s = (TGT[role] * g.cellH) / inkH * bodyScale;
    if (role == GR_GILL) s *= 1.00 - 0.22 * u;
    else if (role == GR_BODY) s *= 1.00 - 0.18 * u;

    double m = f.gMouth;
    if (role == GR_HEAD) {
      // 张口 = 整颗头等比涨大 + 往前探（下颌开合由 '≤' 那根横杠表达）。
      // 方向：头在鱼体最前面，往前探是 +face（朝左时 face=-1，即往 -x 走）。
      // 早先这里写反了，头一张嘴就往后缩、退进鱼眼里，看起来头和眼糊成一坨。
      s *= 1 + 0.16 * m;
      rot += g.face * 0.14 * m;
      x += g.face * g.cellH * 0.30 * m;
      y += g.cellH * 0.06 * m;
      // 换字补偿（墨迹中心差）：按当前旋转/缩放折到屏幕向量上
      double cr = std::cos(rot), sr = std::sin(rot);
      x += (jdx * cr - jdy * sr) * s;
      y += (jdx * sr + jdy * cr) * s;
    } else if (role == GR_EYE) {
      // 眨眼 = 整颗眼等比缩到几乎看不见
      s *= 1 - 0.86 * f.gBlink;
      y -= g.cellH * 0.02;
      rot += -g.face * 0.10 * std::sin(f.tailPhase * 0.7);
    } else if (role == GR_TAILA || role == GR_TAILB) {
      double lag = std::sin(ph - WAVE_K * 1.15 + 0.9);
      // 转身时尾巴多甩一下，把「掉头」这件事讲清楚
      rot += -g.face * (role == GR_TAILB ? 0.22 : 0.16) * lag * (1 + 1.5 * f.gTurnKick);
      s *= 1 + 0.10 * lag;
    } else {
      // 体节：呼吸鼓起 + 吞咽包块 + 咀嚼
      s *= 1 + f.gBreathe * 1.6 + gulpBump(f, u) + f.gChew;
    }

    Pose& p = out[cnt++];
    p.ch = ch;
    p.role = role;
    p.bodyIdx = bodyIdx;
    p.x = x;
    p.y = y;
    p.rot = rot;
    p.s = s;
    p.u = u;
  }
  return cnt;
}

int buildPoses(const Fish& f, Pose* out) { return buildPosesImpl(f, out, -1); }

// 绘制顺序：尾 → 体 → 头 → 眼（重叠时头压体、眼压头）
void drawOrder(const Pose* ps, int n, int* order) {
  int m = 0;
  for (int k = n - 1; k >= 1; --k)
    if (ps[k].role == GR_TAILA || ps[k].role == GR_TAILB) order[m++] = k; // 尾鳍：从尾尖往里画
  for (int k = 0; k < n; ++k)
    if (ps[k].role == GR_GILL || ps[k].role == GR_BODY) order[m++] = k;   // 体节
  for (int k = 0; k < n; ++k)
    if (ps[k].role == GR_HEAD) order[m++] = k;                            // 头压体
  for (int k = 0; k < n; ++k)
    if (ps[k].role == GR_EYE) order[m++] = k;                             // 眼压头
}

void paintOne(FrameBuffer& fb, Atlas* at, const Fish& f, const Pose& p, const Geo& g, double alpha, bool glow) {
  const Glyph* gl = at->get(p.ch);
  if (!gl) return;
  // 眼睛不跟条纹走：小丑鱼第 6 条是近黑色条纹，拿它当眼就完全看不见了
  u32 col = p.role == GR_EYE ? 0xbfe9e4 : fishCharColor(f, p.bodyIdx);
  double s = p.s;
  // 受惊：整条鱼炸白 + 微微胀大。行为层只是猛冲，这里补上「吓炸毛」的读点
  if (f.scare > 0) {
    double k = clampd(f.scare / 1.1, 0, 1);
    col = mixHex(col, 0xfff0b8, 0.55 * k);
    s *= 1 + 0.12 * k;
  }
  double ia = 0.35 + 0.65 * g.vk;   // 压得越扁越透，读成「侧身掠过去」而不是「画面崩了一下」
  if (glow) {
    int R = std::max(4, (int)lround(g.cellW * 1.1));
    const Glow* gw = at->glow(p.ch, R);
    if (!gw) return;
    // 辉光掩码里，字形位图的 (0,0) 落在 (R,R)
    fbMaskXform(fb, gw->a.data(), gw->w, gw->h,
                gl->ix + R + gl->iw * 0.5, gl->iy + R + gl->ih * 0.5,
                p.x, p.y, p.rot, s, col, 0.30 * ia, true);
    return;
  }
  // 描边：浅色壁纸下没有它就糊成一片。和网格渲染一致——暗色掩码先压 1px。
  // 旋转/缩放过的字形不能靠 put() 的整格偏移，所以这里单独画一遍。
  // 画面里没有水草和深色缸底垫背，鱼直接贴在壁纸上，描边要实一点才立得住。
  const double edge = 0.80;
  fbMaskXform(fb, gl->a.data(), gl->w, gl->h,
              gl->ix + gl->iw * 0.5, gl->iy + gl->ih * 0.5,
              p.x, p.y + 1.0, p.rot, s, 0x02080b, edge * alpha * ia, false);
  fbMaskXform(fb, gl->a.data(), gl->w, gl->h,
              gl->ix + gl->iw * 0.5, gl->iy + gl->ih * 0.5,
              p.x, p.y, p.rot, s, col, alpha * ia, false);
}

// 嘴尖（像素坐标）：头字符墨迹的外缘。直接拿鱼心当嘴会偏一整颗头。
void mouthPx(const Fish& f, double& mx, double& my) {
  Geo g = geoOf(f);
  Pose ps[1];
  // 只要鱼头：整条鱼的姿态留给本帧的绘制层去算
  int n = buildPosesImpl(f, ps, 0);
  if (!n) { mx = g.cx; my = g.cy; return; }
  Atlas* at = atlasFor(L.cellW, L.cellH);
  const Glyph* gl = at->get(ps[0].ch);
  double iw = gl ? gl->iw : 1, ih = gl ? gl->ih : 1;
  mx = ps[0].x + g.face * (iw * ps[0].s * 0.5 + 2.0);
  my = ps[0].y + ih * ps[0].s * 0.17;
}

} // namespace

// ---------------------------------------------------------------- 每帧视觉状态
// 只改「视觉」字段，不动 f.x/f.y/f.dir —— 行为层完全不用关心这里。
void glyphFishStep(Fish& f, double dt) {
  if (!f.gFace) f.gFace = f.dir >= 0 ? 1 : -1;

  // 朝向：行为层 f.dir 是目标，gFace 是画面上的实际朝向，两者不同就播转身
  if (f.gTurnT > 0) {
    f.gTurnT -= dt;
    if (f.gTurnT <= 0) { f.gTurnT = 0; f.gFace = f.gTurnTo; }
  } else if (f.dir != f.gFace) {
    f.gTurnT = TURN_T;
    f.gTurnTo = f.dir;
    f.gTurnKick = 1;
  }
  f.gTurnKick = std::max(0.0, f.gTurnKick - dt * 1.9);

  // 呼吸：睡着更慢更深
  bool asleep = f.mode == F_SLEEP;
  double rate = asleep ? 0.10 : 0.19;
  f.gBreathe = 0.095 * std::sin(2 * kPi * rate * (M.t + f.seed)) * (asleep ? 1.4 : 0.6);

  // 眨眼
  f.gBlinkT -= dt;
  if (f.gBlinkT <= 0) { f.gBlink = 1; f.gBlinkT = 2.6 + rnd(0, 2.6); }
  f.gBlink = std::max(0.0, f.gBlink - dt * 7.5);

  // 吞咽包块往下滑；速度按体长缩放——同样时长里大鱼要吞过更多字符，不然读成卡住
  if (f.gGulp >= 0) {
    f.gGulp += dt * (1.25 * (f.len / 7.0));
    if (f.gGulp > 1.15) f.gGulp = -1;
  }
  f.gChew = std::max(0.0, f.gChew - dt * 0.55);

  // 吐泡泡：悬停 → 张口 → 连吐 1~3 个 → 闭口 → 等下一口
  double mouthTarget;
  if (asleep || f.scare > 0) {
    mouthTarget = 0;
  } else if (f.gPuffN > 0) {
    f.gPuffTmr += dt;
    f.gMouth = 0.70 + 0.30 * std::cos(f.gPuffTmr * 9.0);
    if (f.gPuffDone < f.gPuffN && f.gPuffTmr > f.gPuffDone * 0.16) {
      double mx, my;
      mouthPx(f, mx, my);
      spawnBubble((mx - L.pad) / L.cellW, (my - L.pad) / L.cellH);
      f.gPuffDone++;
    }
    if (f.gPuffDone >= f.gPuffN && f.gPuffTmr > f.gPuffN * 0.16 + 0.12) {
      f.gPuffN = 0;
      f.gPuffDone = 0;
      f.gPuffT = rnd(3.2, 7.0);
    }
    mouthTarget = f.gMouth;
  } else {
    f.gPuffT -= dt;
    if (f.gPuffT <= 0) { f.gPuffN = 1 + rndi(0, 2); f.gPuffDone = 0; f.gPuffTmr = 0; }
    // 平时口部随呼吸微开微合；鱼食就在嘴边时张开等咬。
    // 5 格外闭嘴、1.2 格内张满：贴到嘴边才张到最大，咬合那一下才读得出来
    mouthTarget = 0.08 + 0.07 * std::sin(M.t * 1.4 + f.seed);
    double mx, my;
    mouthPx(f, mx, my);
    double mcx = (mx - L.pad) / L.cellW, mcy = (my - L.pad) / L.cellH;
    for (const Pellet& p : M.pellets) {
      double d = std::hypot(p.x - mcx, p.y - mcy);
      mouthTarget = std::max(mouthTarget, clampd((5.0 - d) / 3.8, 0, 1));
    }
    // 咀嚼：咬完的零点几秒里嘴保持半张、一顿一顿地动
    if (f.gChew > 0.01)
      mouthTarget = std::max(mouthTarget, 0.25 + 0.20 * std::sin(M.t * 18.0));
  }
  f.gMouth += (clampd(mouthTarget, 0, 1) - f.gMouth) * std::min(1.0, dt * 12.0);
}

void drawGlyphFish(FrameBuffer& fb, const Fish& f) {
  Geo g = geoOf(f);
  if (g.n < 2) return;
  Atlas* at = atlasFor(L.cellW, L.cellH);
  Pose ps[12];
  int n = buildPoses(f, ps);
  int order[12];
  drawOrder(ps, n, order);
  // 濒死时整体慢慢变淡：配合灰化，读成「生命力在流失」
  double alpha = f.dying > 0 ? clampd(0.55 + 0.45 * (f.dying / DYING_SECONDS), 0, 1) : 1.0;
  for (int i = 0; i < n; ++i) paintOne(fb, at, f, ps[order[i]], g, alpha, false);
}

void drawGlyphFishGlow(FrameBuffer& fb) {
  Atlas* at = atlasFor(L.cellW, L.cellH);
  Pose ps[12];
  int order[12];
  for (const Fish& f : M.fish) {
    Geo g = geoOf(f);
    if (g.n < 2) continue;
    int n = buildPoses(f, ps);
    drawOrder(ps, n, order);
    for (int i = 0; i < n; ++i) paintOne(fb, at, f, ps[order[i]], g, 1.0, true);
  }
}

// 整层绘制：一次算好所有鱼的姿态，辉光与鱼身共用。
// 绘制顺序保持原样（先所有辉光、再所有鱼身），画面与逐条绘制完全一致，
// 但每条鱼每帧的 pow/atan2/字形查表从 2 次降到 1 次。
void drawGlyphFishLayer(FrameBuffer& fb) {
  struct Entry {
    const Fish* f;
    Geo g;
    Pose ps[12];
    int n;
    double alpha;
  } es[FISH_MAX];
  int en = 0;
  for (const Fish& f : M.fish) {
    if (en >= FISH_MAX) break;
    Geo g = geoOf(f);
    if (g.n < 2) continue;
    Entry& e = es[en];
    e.f = &f;
    e.g = g;
    e.n = buildPoses(f, e.ps);
    e.alpha = f.dying > 0 ? clampd(0.55 + 0.45 * (f.dying / DYING_SECONDS), 0, 1) : 1.0;
    ++en;
  }
  Atlas* at = atlasFor(L.cellW, L.cellH);
  int order[12];
  for (int i = 0; i < en; ++i) {
    drawOrder(es[i].ps, es[i].n, order);
    for (int k = 0; k < es[i].n; ++k) paintOne(fb, at, *es[i].f, es[i].ps[order[k]], es[i].g, 1.0, true);
  }
  for (int i = 0; i < en; ++i) {
    drawOrder(es[i].ps, es[i].n, order);
    for (int k = 0; k < es[i].n; ++k) paintOne(fb, at, *es[i].f, es[i].ps[order[k]], es[i].g, es[i].alpha, false);
  }
}

// 调试用：把一个字符鱼的位姿全打印出来，核对「谁在左、谁在右、角色有没有认错」
// 注意：fish 的 body 里合法字符不全是 ASCII（`·` 是 U+00B7），超出 ASCII 的一律
// 打成 U+XXXX 而不是 `?` —— 否则「有个字符不认得」和「这里真出坏字符」看起来一样。
void glyphFishDump(const Fish& f) {
  Geo g = geoOf(f);
  Pose ps[12];
  int n = buildPoses(f, ps);
  printf("fish len=%d dir=%d face=%d vk=%.2f cx=%.1f cy=%.1f cell=%dx%d\n",
         f.len, f.dir, g.face, g.vk, g.cx, g.cy, L.cellW, L.cellH);
  for (int k = 0; k < n; ++k) {
    char buf[16] = {0};
    char32_t c = ps[k].ch;
    if (c >= 0x20 && c < 127) {
      buf[0] = (char)c;
    } else {
      snprintf(buf, sizeof(buf), "U+%04X", (unsigned)c);
    }
    printf("  k=%d role=%d ch=%s bodyIdx=%d x=%.2f y=%.2f rot=%.2f s=%.2f\n",
           k, ps[k].role, buf, ps[k].bodyIdx, ps[k].x, ps[k].y, ps[k].rot, ps[k].s);
  }
}
