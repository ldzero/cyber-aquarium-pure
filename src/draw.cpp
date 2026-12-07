
// 绘制层
// 职责：把 Model M 的状态画进帧缓冲——鱼（三种画法）、鱼食、气泡、爱心、表情、
// 死亡碎片、背景板、扫描线。
// 画面里只有鱼，没有缸体：水面、水草、沙床、螃蟹、HUD、边框都已删除。
// 底层混合原语在 fb.cpp，字形烘焙在 font.cpp，符号鱼位姿在 glyphfish.cpp。
#include "aq.h"

// ---------------------------------------------------------------- 配色数据
// 小丑鱼条纹 / 彩虹 / 强调色
static const u32 CLOWN_BANDS[7] = {0xff2d00, 0xffe9a8, 0xff5a00, 0xff7a00, 0xffe9a8, 0x240800, 0xff8a1f};

static u32 fishLookColor(const Fish& f, int i) {
  if (f.paint == PAINT_CLOWN) return CLOWN_BANDS[std::min(6, i)];
  return f.idCol[std::min(11, i)];
}

u32 fishCharColor(const Fish& f, int i) {
  if (f.scare > 0) return 0xffffff;
  u32 c = fishLookColor(f, i);
  double grey = HUNGER_GREY[hungerTier(f)];
  if (grey > 0) c = mixHex(c, HUNGER_GREY_TO, grey);
  // 衰老/濒死：逐渐褪成灰蓝，读成「老了」而不是换了个配色
  double old = fishAgeGrey(f);
  if (old > 0) c = mixHex(c, 0x8fa6a6, old);
  return c;
}

// 朝向翻转：字符表镜像 + 整串倒序（现在统一由 fishRender 处理，这里不再单独实现）

static double profileU(double u) {
  double k;
  if (u < 0.12) return 0.15 + 0.17 * (u / 0.12);
  if (u < 0.62) { k = (u - 0.12) / 0.50; return 0.32 + 0.68 * std::pow(k, 0.70); }
  if (u < 0.82) { k = (u - 0.62) / 0.20; return 1.0 - 0.12 * k; }
  // 吻端：用椭圆收口吃掉 18% 体长，头部才是圆的，不会截成方头
  k = std::min(1.0, (u - 0.82) / 0.18);
  return 0.88 * std::sqrt(std::max(0.0, 1.0 - k * k)) + 0.05;
}

static const double kPi = 3.14159265358979323846;

struct FishGeo {
  double headX = 0, headY = 0;   // 吻端像素坐标
  double len = 0;                // 体长（像素）
  double dirSign = 1;            // +1 朝右 / -1 朝左
  double cosP = 1, sinP = 0;     // 俯仰
  double wagPx = 0, bowPx = 0;   // 摆尾幅度 / 转向弯曲（像素）
  double phase = 0;
  double maxH = 0;               // 最厚处体高
};

static FishGeo fishGeo(const Fish& f) {
  FishGeo g;
  const int lenG = std::max(1, f.len);
  g.dirSign = f.dir > 0 ? 1.0 : -1.0;
  // 体型成长：整条脊椎按成长度等比缩放，幼鱼比成鱼短一截、瘦一圈
  const double bodyScale = fishBodyScale(f);
  g.len = lenG * L.cellW * 0.94 * bodyScale;
  g.maxH = L.cellH * clampd(0.60 + 0.060 * lenG, 0.66, 0.98) * (0.80 + 0.20 * bodyScale);
  // 吻端：包围盒在朝向那一侧的端点（围绕身体中心缩放，鱼不会「越长越往前顶」）
  const double centerX = L.pad + (f.x + lenG * 0.5) * L.cellW;
  g.headX = centerX + g.dirSign * g.len * 0.5;
  g.headY = L.pad + (f.y + 0.5) * L.cellH;

  // 俯仰：上浮/下潜时身体跟着倾一点；朝左时符号镜像。
  // 系数压得很小：真实鱼游动时体轴几乎水平，倾太多会变成「竖着漂」。
  double pitch = clampd(std::atan2(f.vy, std::max(0.45, std::fabs(f.vx))) * 0.30, -0.26, 0.26);
  if (f.mode == F_SLEEP) pitch *= 0.3;
  if (g.dirSign < 0) pitch = -pitch;
  g.cosP = std::cos(pitch);
  g.sinP = std::sin(pitch);

  g.wagPx = clampd(f.wag * g.maxH * 1.30 * (0.70 + 0.06 * lenG), 0.0, g.maxH * 1.25);
  if (f.mode == F_SLEEP) g.wagPx *= 0.34;
  g.bowPx = clampd(f.vy * L.cellH * 0.50, -L.cellH * 0.75, L.cellH * 0.75);
  g.phase = f.tailPhase;
  return g;
}

// 横向位移：行波（从头向尾传播，推进波）+ 转向弯曲项
// 弯曲项是「灵动」的一半——上浮时身体上弓、下潜时下凹，不再是刚体平移
static double spineWave(const FishGeo& g, double s) {
  return g.wagPx * std::pow(s, 1.70) * std::sin(g.phase - s * 6.4) + g.bowPx * std::pow(s, 1.25);
}

static void spineAt(const FishGeo& g, double s, double& x, double& y, double& h) {
  x = g.headX - g.dirSign * s * g.len * g.cosP;
  y = g.headY + s * g.len * g.sinP + spineWave(g, s);
  h = g.maxH * profileU(1.0 - s);
}

void fishSpine(const Fish& f, int n, double* sx, double* sy, double* sh) {
  FishGeo g = fishGeo(f);
  n = std::max(2, n);
  for (int i = 0; i < n; ++i) {
    double x, y, h;
    spineAt(g, i / (double)(n - 1), x, y, h);
    if (sx) sx[i] = x;
    if (sy) sy[i] = y;
    if (sh) sh[i] = h;
  }
}

// 三角形填充（尾鳍/背鳍/胸鳍都用它）
static void fbTri(FrameBuffer& fb, double ax, double ay, double bx, double by, double cx, double cy,
                  u32 col, double alpha) {
  double d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy);
  if (std::fabs(d) < 1e-9) return;
  int x0 = (int)std::floor(std::min({ax, bx, cx})), x1 = (int)std::ceil(std::max({ax, bx, cx}));
  int y0 = (int)std::floor(std::min({ay, by, cy})), y1 = (int)std::ceil(std::max({ay, by, cy}));
  for (int y = y0; y <= y1; ++y) {
    for (int x = x0; x <= x1; ++x) {
      double px = x + 0.5, py = y + 0.5;
      double w0 = ((by - cy) * (px - cx) + (cx - bx) * (py - cy)) / d;
      double w1 = ((cy - ay) * (px - cx) + (ax - cx) * (py - cy)) / d;
      double w2 = 1.0 - w0 - w1;
      if (w0 < -0.04 || w1 < -0.04 || w2 < -0.04) continue;
      fbBlend(fb, x, y, col, alpha);
    }
  }
}

// 取色：字符版按「第 i 格」取色，连续身体没有格子，改成按体轴参数 s 取。
// 小丑鱼不能沿用逐格配色——那个色表里有一格近黑（原本只是一个字符），
// 映射到连续身体上会变成一条横贯全身的黑带。这里直接画两条白带。
static u32 pixelBase(const Fish& f, double s) {
  u32 c;
  if (f.paint == PAINT_CLOWN) {
    c = 0xff5a00;
    if ((s > 0.16 && s < 0.27) || (s > 0.53 && s < 0.63)) c = 0xffe9a8;
    if (s < 0.05) c = 0xff9a3f;
  } else {
    // 按体轴平滑插值：直接取第 i 格会在连续身体上留下一条条色带（彩虹鱼尤其明显）
    // body 是「头 → 尾」，s 的 0 端也是吻端，所以下标从 s 正向取
    int n = std::max(1, f.len);
    double fi = s * (n - 1);
    int i0 = (int)std::floor(fi);
    int i1 = std::min(n - 1, i0 + 1);
    u32 c0 = fishLookColor(f, std::max(0, std::min(11, i0)));
    u32 c1 = fishLookColor(f, std::max(0, std::min(11, i1)));
    c = mixHex(c0, c1, fi - i0);
  }
  if (f.scare > 0) return 0xffffff;
  double grey = HUNGER_GREY[hungerTier(f)];
  if (grey > 0) c = mixHex(c, HUNGER_GREY_TO, grey);
  double old = fishAgeGrey(f);
  if (old > 0) c = mixHex(c, 0x8fa6a6, old);
  return c;
}

// 6 级色阶 + 4×4 Bayer 抖动：保住点阵颗粒感，和字符缸的调性一致
static inline double ditherQ(double v, int x, int y) {
  static const int B[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
  const int N = 6;
  double q = clampd(v, 0.0, 1.0) * (N - 1);
  int i = (int)q;
  if (i >= N - 1) return 1.0;
  if ((q - i) * 16.0 > B[((y & 3) << 2) | (x & 3)]) ++i;
  return i / (double)(N - 1);
}

void drawPixelFish(FrameBuffer& fb, const Fish& f) {
  const FishGeo g = fishGeo(f);
  const bool burst = f.scare > 0;

  // ---- 鳍先画：被身体压住根部，才像长在身上
  {
    // 尾柄方向（向尾的单位向量）
    double x0, y0, h0, x1, y1, h1;
    spineAt(g, 0.90, x0, y0, h0);
    spineAt(g, 0.985, x1, y1, h1);
    double ux = x1 - x0, uy = y1 - y0;
    double m = std::hypot(ux, uy);
    if (m < 1e-6) { ux = g.dirSign; uy = 0; m = 1; }
    ux /= m; uy /= m;
    const double baseA = std::atan2(uy, ux);
    const double swing = 0.42 * std::sin(g.phase - 6.4 + 1.1);
    const double Lf = g.len * 0.24;
    u32 finCol = mixHex(pixelBase(f, 0.98), burst ? 0xffffff : 0x08282e, 0.28);
    const double hw = h1 * 0.5;
    for (int sg = -1; sg <= 1; sg += 2) {
      double a = baseA + swing + sg * 0.55;
      double tipx = x1 + std::cos(a) * Lf, tipy = y1 + std::sin(a) * Lf;
      // 两片交叉成燕尾：底边跨过尾柄两侧，尖端朝后张开
      fbTri(fb, x1, y1 - sg * hw * 1.8, x1, y1 + sg * hw * 0.9, tipx, tipy, finCol, 0.92);
    }
  }
  {
    // 背鳍：中后段贴着背线鼓出的一片
    u32 finCol = mixHex(pixelBase(f, 0.45), burst ? 0xffffff : 0x061f24, 0.34);
    const int N = 7;
    double px[8], py[8], qx[8], qy[8];
    for (int i = 0; i < N; ++i) {
      double s = 0.36 + 0.26 * i / (double)(N - 1);
      double x, y, h;
      spineAt(g, s, x, y, h);
      px[i] = x; py[i] = y - h * 0.5;
      double bump = h * 0.42 * std::sin(kPi * i / (double)(N - 1));
      qx[i] = x; qy[i] = py[i] - bump;
    }
    for (int i = 0; i < N - 1; ++i) {
      fbTri(fb, px[i], py[i], px[i + 1], py[i + 1], qx[i], qy[i], finCol, 0.90);
      fbTri(fb, qx[i], qy[i], px[i + 1], py[i + 1], qx[i + 1], qy[i + 1], finCol, 0.90);
    }
  }
  {
    // 胸鳍：贴着体侧扇动
    double x, y, h;
    spineAt(g, 0.30, x, y, h);
    double flap = 0.30 * std::sin(g.phase * 2.0);
    u32 finCol = mixHex(pixelBase(f, 0.70), burst ? 0xffffff : 0x04181d, 0.34);
    fbTri(fb, x - g.dirSign * h * 0.30, y + h * 0.30,
          x + g.dirSign * h * 0.22, y + h * 0.34,
          x - g.dirSign * h * (0.10 + flap), y + h * 0.86, finCol, 0.88);
  }

  // ---- 身体：逐列竖直扫描。鱼近水平，每列求一次中心线与半高即可，没有接缝
  const int xs = (int)std::floor(std::min(g.headX, g.headX - g.dirSign * g.len) - 2);
  const int xe = (int)std::ceil(std::max(g.headX, g.headX - g.dirSign * g.len) + 2);
  for (int x = xs; x <= xe; ++x) {
    const double dist = (g.headX - (x + 0.5)) * g.dirSign;
    const double s = dist / (g.len * g.cosP);
    if (s < 0.0 || s > 1.0) continue;
    const double cy = g.headY + s * g.len * g.sinP + spineWave(g, s);
    const double hh = g.maxH * profileU(1.0 - s) * 0.5;
    if (hh < 0.35) continue;
    const u32 base = pixelBase(f, s);
    const u32 deep = burst ? 0xfff0b8 : mixHex(base, 0x03191d, 0.40);
    const int ya = (int)std::floor(cy - hh), yb = (int)std::ceil(cy + hh);
    for (int y = ya; y <= yb; ++y) {
      const double dy = (y + 0.5 - cy) / hh;
      const double ad = std::fabs(dy);
      if (ad > 1.0) continue;
      u32 col;
      if (ad > 0.82) {
        // 轮廓固定用深青黑，不掺体色——浅色壁纸下这圈是鱼和背景唯一的分界
        col = burst ? 0xffffff : 0x04191f;
      } else {
        double k = 1.0 - ad * ad * 0.42;                        // 身体大面积保持原色，只有边缘转暗
        if (dy > 0.10) k += (1.0 - k) * 0.46 * (1.0 - ad);      // 腹侧反光
        else k *= 0.92;                                          // 背侧略压暗
        col = mixHex(deep, base, ditherQ(k, x, y));
      }
      fbBlend(fb, x, y, col, 1.0);
    }
  }

  // ---- 鳃盖：一道深色界缝，把头和躯干分开
  {
    double x, y, h;
    spineAt(g, 0.215, x, y, h);
    u32 line = mixHex(pixelBase(f, 0.22), 0x021115, 0.55);
    for (int i = -3; i <= 3; ++i) fbBlend(fb, (int)lround(x), (int)lround(y + h * 0.115 * i), line, 0.85);
  }
  // ---- 眼睛：深色瞳 + 一点高光
  {
    double x, y, h;
    spineAt(g, 0.125, x, y, h);
    int ex = (int)lround(x), ey = (int)lround(y - h * 0.20);
    u32 iris = f.mode == F_SLEEP ? mixHex(pixelBase(f, 0.1), 0x021115, 0.7) : 0x061c22;
    for (int j = 0; j < 2; ++j)
      for (int i = 0; i < 2; ++i) fbBlend(fb, ex - 1 + i, ey - 1 + j, iris, 1.0);
    if (f.mode != F_SLEEP && !burst) fbBlend(fb, ex, ey, 0xe8ffff, 0.95);
  }
  // ---- 吻端：一小段前缘高光，指示朝向
  {
    double x, y, h;
    spineAt(g, 0.045, x, y, h);
    fbBlend(fb, (int)lround(x), (int)lround(y), 0xd8ffff, 0.55);
  }
}

// 辉光：沿脊椎取 7 个点叠径向衰减盘。比逐字形烘焙更省，也不会和身体错位。
static const Glow* radialMask(int r) {
  static std::map<int, Glow> cache;
  auto it = cache.find(r);
  if (it != cache.end()) return &it->second;
  Glow gl;
  gl.r = r; gl.w = r * 2 + 1; gl.h = r * 2 + 1;
  gl.a.resize((size_t)gl.w * gl.h);
  for (int y = 0; y < gl.h; ++y) {
    for (int x = 0; x < gl.w; ++x) {
      double dx = x - r, dy = y - r;
      double d = std::sqrt(dx * dx + dy * dy) / r;
      double v = std::max(0.0, 1.0 - d);
      gl.a[(size_t)y * gl.w + x] = (uint8_t)lround(v * v * 255);
    }
  }
  return &(cache[r] = gl);
}

void drawPixelFishGlow(FrameBuffer& fb) {
  const int R = std::max(5, (int)lround(L.cellW * 1.35));
  const Glow* gl = radialMask(R);
  static const double SS[7] = {0.10, 0.25, 0.40, 0.55, 0.70, 0.85, 0.97};
  for (const Fish& f : M.fish) {
    FishGeo g = fishGeo(f);
    double burst = f.scare > 0 ? 1.0 : 0.0;
    for (double s : SS) {
      double x, y, h;
      spineAt(g, s, x, y, h);
      u32 col = burst > 0 ? 0xfff0b8 : pixelBase(f, s);
      fbAddMask(fb, (int)lround(x) - R, (int)lround(y) - R, *gl, col,
                (burst > 0 ? 0.20 : 0.12) * (1.0 - 0.4 * s));
    }
  }
}


// ---------------------------------------------------------------- 背景板
// 只铺一块圆角暗色玻璃板 + 一点自上而下的水色下沉，没有水面线、没有沙床。
// 「背景」三档在这里体现：深色 = 不透明底板；玻璃 = 0.78 的半透明；全透明 = 根本不画。
static void drawBackdrop(FrameBuffer& fb) {
  int x = L.pad - 4;
  int right = L.pad + COLS * L.cellW + 4;
  int waterTop = L.pad - 4;
  int bottom = L.pad + ROWS * L.cellH + 4;
  // 深色档(bgMode=0)：alpha=1.0，不透明 —— 底板只要带 alpha，桌面上的亮窗口/浅色壁纸
  //   就会透上来，整块背景随机"变浅"，看起来像 bug。
  // 玻璃档(bgMode=1)：alpha=0.78，保留玻璃感，桌面隐约透出（用户主动选择的效果）。
  if (M.dark) {
    double baseA = (M.bgMode == 1) ? 0.78 : 1.0;
    fbRoundRect(fb, x, L.pad - 4, right - x, bottom - (L.pad - 4), 14, 0x061417, baseA, true);
  }
  // 自上而下铺一层很淡的水色，越深越重（深色主题更重）
  double a0 = M.dark ? 0.055 : 0.015;
  double a1 = M.dark ? 0.27 : 0.14;
  u32 col = M.dark ? 0x08262d : 0x0a2c32;
  for (int y = waterTop; y < bottom; ++y) {
    double k = (double)(y - waterTop) / std::max(1, bottom - waterTop);
    double a = a0 + (a1 - a0) * (k * k * 0.5 + k * 0.5);
    fbFillRect(fb, x, y, right - x, 1, col, a);
  }
}

// ---------------------------------------------------------------- 沙床
static void drawFishSpritePure(FrameBuffer& fb) {
  // 网格字符那一档：直接落帧缓冲，不走 g_buf（没有网格层要合成了），
  // 这样三种画法在纯净画面下都能用，切换开关不会突然一片空白。
  Atlas* at = atlasFor(L.cellW, L.cellH);
  char32_t body[12];
  int dr[12];
  for (const Fish& f : M.fish) {
    int c0 = (int)lround(f.x), r0 = (int)lround(f.y);
    int n = fishRender(f, body, dr);
    for (int i = 0; i < n; ++i) {
      const Glyph* g = at->get(body[i]);
      if (!g) continue;
      int gx = L.pad + (c0 + i) * L.cellW;
      int gy = L.pad + (r0 + dr[i]) * L.cellH;
      fbGlyph(fb, gx, gy + 1, *g, 0x02080b, 0.80);   // 纯净画面：描边压得更实（见 glyphfish.cpp）
      fbGlyph(fb, gx, gy, *g, fishCharColor(f, fishCellBodyIdx(f, i)), 1.0);
    }
  }
}

static void drawPelletsPure(FrameBuffer& fb) {
  Atlas* at = atlasFor(L.cellW, L.cellH);
  const Glyph* g = at->get(U'*');
  if (!g) return;
  for (const Pellet& p : M.pellets) {
    int px = L.pad + (int)lround(p.x * L.cellW);
    int py = L.pad + (int)lround(p.y * L.cellH);
    fbGlyph(fb, px, py + 1, *g, 0x02080b, 0.45);
    fbGlyph(fb, px, py, *g, P::pellet, 0.90);
  }
}

// 鱼吐的泡画在鱼之后：先吐的泡应该被后来的鱼身压住半颗，而不是挂在鱼前面
static void drawFishBubblesPure(FrameBuffer& fb) {
  Atlas* at = atlasFor(L.cellW, L.cellH);
  for (const Bubble& b : M.bubbles) {
    char32_t ch = b.r < 1.15 ? U'\u00B0' : (b.r < 1.75 ? U'o' : U'O');
    const Glyph* g = at->get(ch);
    if (!g) continue;
    int px = L.pad + (int)lround(b.x * L.cellW);
    int py = L.pad + (int)lround(b.y * L.cellH);
    fbGlyph(fb, px, py + 1, *g, 0x02080b, 0.50);
    fbGlyph(fb, px, py, *g, P::bubble, 0.92);
  }
}

// 鱼自己的「小记号」：睡着时的 z Z、吃完/受惊的 emote、摸出来的爱心。
// 这些不是布景，是鱼身上发出来的反馈，纯净画面照样要画 —— 否则摸鱼就是「按了没反应」。
static void drawFishMarksPure(FrameBuffer& fb) {
  Atlas* at = atlasFor(L.cellW, L.cellH);
  for (const Fish& f : M.fish) {
    int c0 = (int)lround(f.x), r0 = (int)lround(f.y);
    if (f.mode == F_SLEEP) {
      char32_t z = ((int)(M.t * 0.8) % 2 == 0) ? U'z' : U'Z';
      const Glyph* g = at->get(z);
      if (g) fbGlyph(fb, L.pad + (c0 + f.len + 1) * L.cellW, L.pad + (r0 - 1) * L.cellH, *g, 0x2f8e89, 0.90);
    }
    if (f.emote && f.emoteLife > 0) {
      double k = std::min(1.0, f.emoteLife / 1.2);
      const Glyph* g = at->get(f.emote);
      if (g)
        fbGlyph(fb, L.pad + (c0 + f.len / 2) * L.cellW, L.pad + (r0 - 1) * L.cellH, *g,
                mixHex(0x2b4a4a, 0xc9f7f2, k), 0.95);
    }
  }
  for (const Heart& h : M.hearts) {
    double k = h.age / HEART_LIFE;
    const Glyph* g = at->get(U'\u2665');
    if (!g) continue;
    fbGlyph(fb, L.pad + (int)lround(h.x) * L.cellW, L.pad + (int)lround(h.y) * L.cellH, *g,
            mixHex(0xd93a78, 0xffe4ef, std::min(0.85, k)), 0.95);
  }
}

// 死亡碎片：鱼死后，组成它的符号一个个落向缸底，落地后停一会儿再淡出。
// 用和鱼身同一套字形与身份色，读起来才是「这条鱼散架了」，而不是掉了一堆无关字符。
static void drawDeathGlyphsPure(FrameBuffer& fb) {
  Atlas* at = atlasFor(L.cellW, L.cellH);
  for (const DeathGlyph& d : M.deathGlyphs) {
    const Glyph* g = at->get(d.ch);
    if (!g) continue;
    double a = clampd(d.fade, 0, 1);
    if (a <= 0.001) continue;
    // 走掩码仿射：碎片会翻滚、单片大小略有差异，落地时像散落的符号，
    // 而不是一排整整齐齐的字符一起下坠。
    double cx = L.pad + d.x * L.cellW + g->ix + g->iw * 0.5;
    double cy = L.pad + d.y * L.cellH + g->iy + g->ih * 0.5;
    double s = d.scale * (0.90 + 0.10 * a); // 淡出时略微收缩
    fbMaskXform(fb, g->a.data(), g->w, g->h, g->ix + g->iw * 0.5, g->iy + g->ih * 0.5,
                cx, cy + 1.0, d.rot, s, 0x02080b, 0.55 * a, false);
    fbMaskXform(fb, g->a.data(), g->w, g->h, g->ix + g->iw * 0.5, g->iy + g->ih * 0.5,
                cx, cy, d.rot, s, d.col, 0.95 * a, false);
  }
}

static void drawPureScene(FrameBuffer& fb) {
  drawPelletsPure(fb);
  drawDeathGlyphsPure(fb);
  switch (renderModeGet()) {
    case 1:
      drawPixelFishGlow(fb);
      for (const Fish& f : M.fish) drawPixelFish(fb, f);
      break;
    case 2:
      // 整层绘制：姿态只算一次，辉光和鱼身共用（顺序仍是先全体辉光再全体鱼身）
      drawGlyphFishLayer(fb);
      break;
    default:
      drawFishSpritePure(fb);
      break;
  }
  drawFishMarksPure(fb);
  drawFishBubblesPure(fb);
}

// ---------------------------------------------------------------- 背景板缓存
// 深色/玻璃主题那块底板只跟（画布尺寸, 主题）有关，烘一张离屏图，每帧 memcpy 过来。
static FrameBuffer g_bg;
static int g_bgW = -1, g_bgH = -1;
static bool g_bgDark = false;
static int g_bgMode = -1;

static bool ensureBackdrop(int w, int h) {
  if (g_bgW == w && g_bgH == h && g_bgDark == M.dark && g_bgMode == M.bgMode) return true;
  if (!fbCreate(g_bg, w, h, nullptr)) return false;
  drawBackdrop(g_bg);
  g_bgW = w; g_bgH = h; g_bgDark = M.dark; g_bgMode = M.bgMode;
  return true;
}

// ---------------------------------------------------------------- 主绘制
// 扫描线：每 3 行压暗 + 轻微提亮。
// 关键：只处理已经有内容的像素（a>0）。否则在透明画布上会给整条扫描线
// 刷上 alpha=40 的黑，画面变成一片横条纹方块 —— 纯净画面下尤其明显。
static void scanlinePass(FrameBuffer& fb) {
  // 压暗和提亮合成一遍遍历：原本两遍全屏扫描，内存访问量减半。
  for (int y = 0; y < fb.h; ++y) {
    const bool darkRow = (y % 3 == 0);
    for (int x = 0; x < fb.w; ++x) {
      u32& p = fb.px[(size_t)y * fb.w + x];
      if (!((p >> 24) & 0xFF)) continue;
      if (darkRow) blendOver(p, 0x000000, 40);
      // 压暗会改变 alpha/RGB，提亮必须基于压暗后的值 —— 与原来两遍遍历等价
      int a = (p >> 24) & 0xFF;
      if (!a) continue;
      int r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
      p = ((u32)a << 24) | ((u32)std::min(255, r * 11 / 10) << 16) | ((u32)g << 8) |
          (u32)std::min(255, b * 11 / 10);
    }
  }
}

void paint(FrameBuffer& fb) {
  LONGLONG t0 = 0;
  QueryPerformanceCounter((LARGE_INTEGER*)&t0);

  // 唯一画面：画布透明，只画鱼（+ 鱼吐的泡 + 落下的鱼食 + 摸鱼出的爱心）。
  // 深色/玻璃主题才铺那块底板，全透明档就真的是贴在壁纸上。
  //
  // 底板是一整张离屏图：直接整块 memcpy 覆盖，此时不需要先 fbClear
  // （那会白白多写一整帧）；只有全透明档或底板创建失败时才清。
  bool bgCopied = false;
  if (M.dark && ensureBackdrop(fb.w, fb.h)) {
    for (int y = 0; y < fb.h; ++y)
      memcpy(fb.px + (size_t)y * fb.w, g_bg.px + (size_t)y * g_bg.w, (size_t)fb.w * 4);
    bgCopied = true;
  }
  if (!bgCopied) {
    fbClear(fb);
    // 离屏底板建不出来（GDI 失败）时退回现画，避免整块背景莫名其妙“变浅”。
    if (M.dark) drawBackdrop(fb);
  }
  drawPureScene(fb);
  drawOverlay(fb);
  if (M.scanline) scanlinePass(fb);

  LONGLONG t1 = 0;
  QueryPerformanceCounter((LARGE_INTEGER*)&t1);
  if (M.frames > 0) M.lastPaintMs = (t1 - t0) * 1000.0 / M.qpcFreq;
}

bool saveBmp(const FrameBuffer& fb, const wchar_t* path, u32 bg) {
  BITMAPFILEHEADER fh = {};
  BITMAPINFOHEADER ih = {};
  int rowBytes = (fb.w * 3 + 3) & ~3;
  ih.biSize = sizeof(ih);
  ih.biWidth = fb.w;
  ih.biHeight = fb.h;
  ih.biPlanes = 1;
  ih.biBitCount = 24;
  ih.biCompression = BI_RGB;
  ih.biSizeImage = rowBytes * fb.h;
  fh.bfType = 0x4D42;
  fh.bfOffBits = sizeof(fh) + sizeof(ih);
  fh.bfSize = fh.bfOffBits + ih.biSizeImage;
  FILE* f = _wfopen(path, L"wb");
  if (!f) return false;
  fwrite(&fh, sizeof(fh), 1, f);
  fwrite(&ih, sizeof(ih), 1, f);
  std::vector<uint8_t> row(rowBytes, 0);
  for (int y = fb.h - 1; y >= 0; --y) {
    for (int x = 0; x < fb.w; ++x) {
      u32 p = fb.px[(size_t)y * fb.w + x];
      int a = (p >> 24) & 0xFF;
      int r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
      int br = (bg >> 16) & 0xFF, bgc = (bg >> 8) & 0xFF, bb = bg & 0xFF;
      int inv = 255 - a;
      row[x * 3 + 0] = (uint8_t)std::min(255, b + bb * inv / 255);
      row[x * 3 + 1] = (uint8_t)std::min(255, g + bgc * inv / 255);
      row[x * 3 + 2] = (uint8_t)std::min(255, r + br * inv / 255);
    }
    fwrite(row.data(), rowBytes, 1, f);
  }
  fclose(f);
  return true;
}
