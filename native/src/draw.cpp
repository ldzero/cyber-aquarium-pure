// 帧缓冲与合成：全部写进预乘 ARGB 的 DIB，最后交给 UpdateLayeredWindow。
// 场景绘制逐函数对照 renderer/app.js，字形全部走位图字库（无文本 API 调用）。
#include "aq.h"

// ---------------------------------------------------------------- 帧缓冲
bool fbCreate(FrameBuffer& fb, int w, int h, HDC refDC) {
  fbDestroy(fb);
  fb.w = w; fb.h = h;
  fb.dc = CreateCompatibleDC(refDC);
  BITMAPINFO bi = {};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  fb.bmp = CreateDIBSection(fb.dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!fb.bmp) return false;
  fb.px = (u32*)bits;
  fb.oldBmp = SelectObject(fb.dc, fb.bmp);
  fbClear(fb);
  return true;
}

void fbDestroy(FrameBuffer& fb) {
  if (fb.dc && fb.oldBmp) SelectObject(fb.dc, fb.oldBmp);
  if (fb.bmp) DeleteObject(fb.bmp);
  if (fb.dc) DeleteDC(fb.dc);
  fb.dc = nullptr; fb.bmp = nullptr; fb.px = nullptr; fb.oldBmp = nullptr;
}

static inline void blendOver(u32& dst, u32 c, int A) {
  if (A <= 0) return;
  int sr = (int)((c >> 16) & 0xFF) * A / 255;
  int sg = (int)((c >> 8) & 0xFF) * A / 255;
  int sb = (int)(c & 0xFF) * A / 255;
  int inv = 255 - A;
  int dr = (dst >> 16) & 0xFF, dg = (dst >> 8) & 0xFF, db = dst & 0xFF, da = (dst >> 24) & 0xFF;
  int r = sr + dr * inv / 255;
  int g = sg + dg * inv / 255;
  int b = sb + db * inv / 255;
  int a = A + da * inv / 255;
  dst = ((u32)a << 24) | ((u32)r << 16) | ((u32)g << 8) | (u32)b;
}

static inline void blendAdd(u32& dst, u32 c, int A) {
  if (A <= 0) return;
  int sr = (int)((c >> 16) & 0xFF) * A / 255;
  int sg = (int)((c >> 8) & 0xFF) * A / 255;
  int sb = (int)(c & 0xFF) * A / 255;
  int dr = (dst >> 16) & 0xFF, dg = (dst >> 8) & 0xFF, db = dst & 0xFF, da = (dst >> 24) & 0xFF;
  int r = std::min(255, dr + sr), g = std::min(255, dg + sg), b = std::min(255, db + sb);
  int a = std::min(255, da + A);
  dst = ((u32)a << 24) | ((u32)r << 16) | ((u32)g << 8) | (u32)b;
}

void fbBlend(FrameBuffer& fb, int x, int y, u32 color, double alpha) {
  if (x < 0 || y < 0 || x >= fb.w || y >= fb.h) return;
  blendOver(fb.px[(size_t)y * fb.w + x], color, (int)lround(clampd(alpha, 0, 1) * 255));
}

void fbBlendAdd(FrameBuffer& fb, int x, int y, u32 color, double alpha) {
  if (x < 0 || y < 0 || x >= fb.w || y >= fb.h) return;
  blendAdd(fb.px[(size_t)y * fb.w + x], color, (int)lround(clampd(alpha, 0, 1) * 255));
}

void fbFillRect(FrameBuffer& fb, int x, int y, int w, int h, u32 color, double alpha) {
  int A = (int)lround(clampd(alpha, 0, 1) * 255);
  for (int yy = y; yy < y + h; ++yy) {
    if (yy < 0 || yy >= fb.h) continue;
    for (int xx = x; xx < x + w; ++xx) {
      if (xx < 0 || xx >= fb.w) continue;
      blendOver(fb.px[(size_t)yy * fb.w + xx], color, A);
    }
  }
}

void fbEllipse(FrameBuffer& fb, double cx, double cy, double rx, double ry, u32 color, double alpha) {
  int A = (int)lround(clampd(alpha, 0, 1) * 255);
  int y0 = (int)std::floor(cy - ry), y1 = (int)std::ceil(cy + ry);
  int x0 = (int)std::floor(cx - rx), x1 = (int)std::ceil(cx + rx);
  for (int y = y0; y <= y1; ++y) {
    if (y < 0 || y >= fb.h) continue;
    for (int x = x0; x <= x1; ++x) {
      if (x < 0 || x >= fb.w) continue;
      double dx = (x + 0.5 - cx) / std::max(0.001, rx), dy = (y + 0.5 - cy) / std::max(0.001, ry);
      if (dx * dx + dy * dy <= 1.0) blendOver(fb.px[(size_t)y * fb.w + x], color, A);
    }
  }
}

void fbRoundRect(FrameBuffer& fb, int x, int y, int w, int h, int r, u32 color, double alpha, bool fill) {
  for (int yy = 0; yy < h; ++yy) {
    for (int xx = 0; xx < w; ++xx) {
      int dx = xx < r ? r - xx : (xx >= w - r ? xx - (w - r - 1) : 0);
      int dy = yy < r ? r - yy : (yy >= h - r ? yy - (h - r - 1) : 0);
      bool outside = false;
      if (dx > 0 && dy > 0) {
        double d = std::sqrt((double)dx * dx + (double)dy * dy);
        outside = d > r;
        if (fill) { if (outside) continue; }
        else {
          if (std::fabs(d - r) > 0.9) continue;
        }
      } else if (!fill) {
        bool edge = (xx < 1 || xx >= w - 1 || yy < 1 || yy >= h - 1);
        if (!edge) continue;
      }
      fbBlend(fb, x + xx, y + yy, color, alpha);
    }
  }
}

void fbLine(FrameBuffer& fb, int x0, int y0, int x1, int y1, u32 color, double alpha) {
  int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
  int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  for (;;) {
    fbBlend(fb, x0, y0, color, alpha);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}

void fbGlyph(FrameBuffer& fb, int x, int y, const Glyph& g, u32 color, double alpha, bool add) {
  int A0 = (int)lround(clampd(alpha, 0, 1) * 255);
  if (A0 <= 0) return;
  for (int yy = 0; yy < g.h; ++yy) {
    int py = y + yy;
    if (py < 0 || py >= fb.h) continue;
    const uint8_t* row = &g.a[(size_t)yy * g.w];
    for (int xx = 0; xx < g.w; ++xx) {
      int cov = row[xx];
      if (!cov) continue;
      int px = x + xx;
      if (px < 0 || px >= fb.w) continue;
      int A = cov * A0 / 255;
      if (add) blendAdd(fb.px[(size_t)py * fb.w + px], color, A);
      else blendOver(fb.px[(size_t)py * fb.w + px], color, A);
    }
  }
}

void fbAddMask(FrameBuffer& fb, int x, int y, const Glow& gl, u32 color, double alpha) {
  int A0 = (int)lround(clampd(alpha, 0, 1) * 255);
  if (A0 <= 0) return;
  for (int yy = 0; yy < gl.h; ++yy) {
    int py = y + yy;
    if (py < 0 || py >= fb.h) continue;
    const uint8_t* row = &gl.a[(size_t)yy * gl.w];
    for (int xx = 0; xx < gl.w; ++xx) {
      int cov = row[xx];
      if (!cov) continue;
      int px = x + xx;
      if (px < 0 || px >= fb.w) continue;
      blendAdd(fb.px[(size_t)py * fb.w + px], color, cov * A0 / 255);
    }
  }
}

// 掩码仿射绘制：等比缩放 s、旋转 rot、把掩码里的 (mcx,mcy) 钉到 (cx,cy)。
// 用「目标像素反查源掩码 + 双线性采样」而不是正向扫描，避免旋转后出现空洞。
void fbMaskXform(FrameBuffer& fb, const uint8_t* a, int w, int h, double mcx, double mcy,
                 double cx, double cy, double rot, double s, u32 color, double alpha, bool add) {
  int A0 = (int)lround(clampd(alpha, 0, 1) * 255);
  if (!a || w <= 0 || h <= 0 || A0 <= 0 || s < 0.02) return;
  double cs = std::cos(rot), sn = std::sin(rot);
  // 四角变换后取包围盒
  double xs[4], ys[4];
  const double px[4] = {0, (double)w, 0, (double)w};
  const double py[4] = {0, 0, (double)h, (double)h};
  for (int i = 0; i < 4; ++i) {
    double u = px[i] - mcx, v = py[i] - mcy;
    xs[i] = cx + s * (cs * u - sn * v);
    ys[i] = cy + s * (sn * u + cs * v);
  }
  int x0 = (int)std::floor(std::min({xs[0], xs[1], xs[2], xs[3]}));
  int x1 = (int)std::ceil(std::max({xs[0], xs[1], xs[2], xs[3]}));
  int y0 = (int)std::floor(std::min({ys[0], ys[1], ys[2], ys[3]}));
  int y1 = (int)std::ceil(std::max({ys[0], ys[1], ys[2], ys[3]}));
  x0 = std::max(0, x0); y0 = std::max(0, y0);
  x1 = std::min(fb.w - 1, x1); y1 = std::min(fb.h - 1, y1);
  double inv = 1.0 / s;
  for (int y = y0; y <= y1; ++y) {
    double dy = y + 0.5 - cy;
    for (int x = x0; x <= x1; ++x) {
      double dx = x + 0.5 - cx;
      double u = (cs * dx + sn * dy) * inv + mcx;
      double v = (-sn * dx + cs * dy) * inv + mcy;
      if (u < -1 || v < -1 || u > w || v > h) continue;
      double uu = clampd(u, 0, w - 1.001), vv = clampd(v, 0, h - 1.001);
      int iu = (int)uu, iv = (int)vv;
      int iu1 = std::min(iu + 1, w - 1), iv1 = std::min(iv + 1, h - 1);
      double fu = uu - iu, fv = vv - iv;
      double c = a[(size_t)iv * w + iu] * (1 - fu) * (1 - fv) +
                 a[(size_t)iv * w + iu1] * fu * (1 - fv) +
                 a[(size_t)iv1 * w + iu] * (1 - fu) * fv +
                 a[(size_t)iv1 * w + iu1] * fu * fv;
      int A = (int)lround(c * A0 / 255.0);
      if (A <= 0) continue;
      if (add) blendAdd(fb.px[(size_t)y * fb.w + x], color, A);
      else blendOver(fb.px[(size_t)y * fb.w + x], color, A);
    }
  }
}

void fbText(FrameBuffer& fb, int x, int y, const std::u32string& s, u32 color, Atlas& at, double alpha) {
  int cx = x;
  for (cpt cp : s) {
    const Glyph* g = at.get(cp);
    if (g) {
      fbGlyph(fb, cx, y, *g, color, alpha);
      cx += g->adv;
    }
  }
}

int textWidth(const std::u32string& s, Atlas& at) {
  int w = 0;
  for (cpt cp : s) {
    const Glyph* g = at.get(cp);
    if (g) w += g->adv;
  }
  return w;
}

// ---------------------------------------------------------------- 字符网格
namespace {
// lay=0 背景层（水面/浮尘/远草/鱼食/远气泡），lay=1 前景层（近草/近气泡/爱心/螃蟹）。
// 像素鱼要插在这两层之间，才能继续被前景水草挡住——「鱼从草后穿过」的纵深感不能丢。
struct Cell { char32_t ch = 0; u32 col = 0xffffff; bool outline = true; int lay = 0; };
Cell g_buf[ROWS * COLS];

inline void put(int c, int r, char32_t ch, u32 col, bool outline = true, int lay = 0) {
  if (c < 0 || c >= COLS || r < 0 || r >= ROWS) return;
  Cell& cell = g_buf[r * COLS + c];
  cell.ch = ch; cell.col = col; cell.outline = outline; cell.lay = lay;
}
inline void putText(int c, int r, const std::u32string& s, u32 col) {
  for (size_t i = 0; i < s.size(); ++i) put(c + (int)i, r, s[i], col, false);
}
inline void clearGrid() {
  for (int i = 0; i < ROWS * COLS; ++i) { g_buf[i].ch = 0; g_buf[i].outline = true; g_buf[i].lay = 0; }
}
} // namespace

// ---------------------------------------------------------------- 场景数据
static const char32_t SURF_GLYPHS[6] = {U'~', U'-', U'~', U'\'', U'~', U'`'};

// 水草配色（对应 PLANT_TONES）
struct Tone { u32 color, dim; };
static const Tone PLANT_TONES[4] = {
  {0x2fbf8f, 0x1c6f5e},
  {0x3fae7c, 0x1f6a55},
  {0x4fbf95, 0x276e56},
  {0x2fa9a0, 0x1b5f5c},
};

// 小丑鱼条纹 / 彩虹 / 强调色
static const u32 CLOWN_BANDS[7] = {0xff2d00, 0xffe9a8, 0xff5a00, 0xff7a00, 0xffe9a8, 0x240800, 0xff8a1f};

// ---------------------------------------------------------------- 水面
static void drawSurface() {
  double s = M.t * 2.1;
  for (int c = 2; c < COLS - 2; ++c) {
    double p = c - s;
    double jitter = std::sin(c * 12.9898 + 78.233) * 43758.5453;
    double j = jitter - std::floor(jitter);
    double base = std::sin(p * 0.52) + std::sin(p * 1.63 + 1.2) * 0.55 + std::sin(p * 0.27 + 4.1) * 0.85;
    double tilt = M.tilt * ((c - COLS / 2.0) / (COLS / 2.0));
    double kick = M.surfaceKick;
    double dx = c - M.surfaceCenter;
    double env = kick > 0 ? kick * std::exp(-(dx * dx) / 36.0) : 0;
    double n = base + tilt + M.heave + (j - 0.5) * 0.9 * (1 + env * 1.1) +
               std::sin(M.t * 9 + c * 1.3) * env * 0.6;

    if (n > 0.6) put(c, WATER_TOP, SURF_GLYPHS[c % 6], 0x2a8f8a);
    else if (n > 0.2) put(c, WATER_TOP, SURF_GLYPHS[(c * 5 + 1) % 6], 0x1c5f63);

    double q = p + 3.1;
    double n2 = std::sin(q * 0.52) + std::sin(q * 1.63 + 1.2) * 0.55 + std::sin(q * 0.27 + 4.1) * 0.85 +
                (j - 0.5) * 0.9 + M.heave * 0.7;
    if (n2 > 0.95) put(c, WATER_TOP + 1, SURF_GLYPHS[(c * 3 + 1) % 6], 0x174d52);
  }
}

static void drawDust() {
  // 每粒浮尘的透明度不同（d.a），但字符格没有 alpha，用「向水色混合」近似，
  // 否则 26 粒实色点会变成一片噪点
  u32 water = M.dark ? 0x08262d : 0x0a2c32;
  for (const Dust& d : M.dust)
    put((int)lround(d.x), (int)lround(d.y), U'\u00B7', mixHex(water, P::dust, 0.30 + d.a * 0.62));
}

// 水草：整根是一条连续曲线——每行的横向偏移由同一个平滑函数算出来，
// 相邻两行的偏移最多差 1 格，所以茎不会左右乱跳，字形也只由「坡度」决定：
// 上行为右 → '/'，左 → '\'，直 → '|'。原来那版把若干独立的 wave 取整后
// 逐行比较，才会出现 ( 和 ) 在同一根草的中间交错。
static void drawPlants(int layer) {
  for (const Plant& pl : M.plants) {
    if (pl.layer != layer) continue;
    const Tone& tn = PLANT_TONES[(pl.tone >= 0 && pl.tone < 4) ? pl.tone : 0];
    u32 plantColor = layer ? tn.color : mixHex(tn.dim, tn.color, 0.55);
    u32 plantDim = mixHex(tn.dim, plantColor, layer ? 0.30 : 0.12);
    int h = std::max(2, (int)lround(pl.h));
    int baseX = (int)lround(pl.x);
    int prev = 0;
    for (int k = 0; k < h; ++k) {
      double t = (k + 1) / (double)h;
      int off = (int)lround(plantBend(pl, t));
      int d = off - prev;
      prev = off;
      int r = SEABED_ROW - 1 - k;

      // 字形只由坡度决定：同向连续弯曲就得到一串同向的括号，看起来是一段弧，
      // 而不是原来那样在直茎中间随机插 ( 和 )
      char32_t ch = U'|';
      if (k > 0) ch = d > 0 ? U')' : (d < 0 ? U'(' : U'|');
      if (k == h - 1) {
        if (pl.buds) ch = pl.kind == 2 ? U'\u00B0' : U'*';
        else if (pl.kind == 1) ch = U'\'';
      }
      put(baseX + off, r, ch, t < 0.45 ? plantDim : plantColor, true, layer);

      // 叶片：隔一行、左右交替、越靠近梢部越稀 —— 有规律，才不像杂草
      int leafStep = pl.kind == 2 ? 1 : 2;
      if (pl.kind != 0 && k > 0 && k < h - 1 && (k % leafStep) == 1) {
        int side = ((k / 2) % 2) ? 1 : -1;
        put(baseX + off + side, r, side > 0 ? U',' : U'\'', t < 0.45 ? plantDim : mixHex(plantColor, plantDim, 0.45),
            true, layer);
      }
    }
  }
}

// 气泡按 depth 分两层：远景小而暗、上升慢，近景大而亮、摆得明显
static void drawBubbles(int layer) {
  for (const Bubble& b : M.bubbles) {
    bool front = b.depth >= 0.5;
    if ((int)front != layer) continue;
    char32_t ch = b.r < 1.15 ? U'\u00B0' : (b.r < 1.75 ? U'o' : U'O');
    put((int)lround(b.x), (int)lround(b.y), ch, front ? P::bubble : 0x356f86, true, layer);
  }
}

// ---------------------------------------------------------------- 螃蟹
// 三行 9 格：钳子 V / 壳 (_^_) 与折角腿 _/ \_ / 脚 v
struct CrabGlyph { int c, r; char32_t ch; u32 col; };
static std::vector<CrabGlyph> g_crabGlyphs;

static void drawCrab() {
  g_crabGlyphs.clear();
  const Crab& cr = M.crab;
  int x = (int)lround(cr.x);
  int y = (int)lround(cr.y - cr.air);
  bool asleep = cr.mode == C_SLEEP && cr.pinch <= 0;
  int by = asleep ? y + 1 : y;
  bool pinching = cr.pinch > 0;
  bool snap = ((int)(cr.pinch * 16)) % 2 == 1;
  bool blink = !pinching && ((int)(M.t * 3.2 + 2)) % 9 == 3;
  bool flail = ((int)(M.t * 8)) % 2 == 0;

  u32 crabBody = P::crabBody;
  u32 crabLeg = mixHex(P::crabLeg, crabBody, 0.3);
  u32 crabClaw = mixHex(P::crabClaw, crabBody, 0.3);
  u32 clawFlash = mixHex(P::crabFlash, crabBody, 0.2);
  u32 crabEye = mixHex(P::crabEye, crabBody, 0.15);
  u32 crabEyeDim = mixHex(P::crabEyeDim, crabBody, 0.2);

  char32_t left = U'V', right = U'V';
  if (asleep) { left = U'>'; right = U'<'; }
  else if (pinching) { left = snap ? U'>' : U'V'; right = snap ? U'<' : U'V'; }
  else if (cr.mode == C_CHASE) {
    bool towardLeft = M.cursor.inside && M.cursor.x < x + 4.5;
    left = towardLeft ? U'<' : U'V';
    right = towardLeft ? U'V' : U'>';
  } else if (cr.mode == C_FLEE) {
    left = flail ? U'\\' : U'/';
    right = flail ? U'/' : U'\\';
  }
  u32 clawCo = pinching ? clawFlash : crabClaw;

  auto gl = [&](int gx, int gy, char32_t ch, u32 color) {
    put(gx, gy, ch, color, true, 1);
    g_crabGlyphs.push_back({gx, gy, ch, color});
  };

  gl(x, by, U'_', crabLeg);
  gl(x + 1, by, U'/', crabLeg);
  gl(x + 7, by, U'\\', crabLeg);
  gl(x + 8, by, U'_', crabLeg);
  gl(x + 2, by, U'(', crabBody);
  gl(x + 3, by, U'_', crabBody);
  gl(x + 4, by, U'^', crabBody);
  gl(x + 5, by, U'_', crabBody);
  gl(x + 6, by, U')', crabBody);
  gl(x, by - 1, left, clawCo);
  gl(x + 8, by - 1, right, clawCo);
  if (asleep) {
    gl(x + 3, by - 1, U'-', crabEyeDim);
    gl(x + 5, by - 1, U'-', crabEyeDim);
  } else if (!blink) {
    gl(x + 3, by - 1, U'.', crabEye);
    gl(x + 5, by - 1, U'.', crabEye);
  }
  if (!asleep) {
    bool stepping = std::fabs(cr.speed) > 0.15;
    bool stepPhase = ((int)cr.stride) % 2 == 0;
    gl(x + 2, by + 1, (stepping && stepPhase) ? U'\'' : U'v', crabLeg);
    gl(x + 6, by + 1, (stepping && !stepPhase) ? U'\'' : U'v', crabLeg);
  }
}

// ---------------------------------------------------------------- 鱼
static u32 fishLookColor(const Fish& f, int i) {
  if (f.paint == PAINT_CLOWN) return CLOWN_BANDS[std::min(6, i)];
  return f.idCol[std::min(11, i)];
}

u32 fishCharColor(const Fish& f, int i) {
  if (f.scare > 0) return 0xffffff;
  u32 c = fishLookColor(f, i);
  double grey = HUNGER_GREY[hungerTier(f)];
  return grey > 0 ? mixHex(c, HUNGER_GREY_TO, grey) : c;
}

// 朝向翻转：字符表镜像 + 整串倒序（现在统一由 fishRender 处理，这里不再单独实现）

static void composeFish() {
  char32_t body[12];
  int dr[12];
  for (const Fish& f : M.fish) {
    bool asleep = f.mode == F_SLEEP;
    int c0 = (int)lround(f.x);
    int r0 = (int)lround(f.y);
    int n = fishRender(f, body, dr);
    // 像素鱼模式下身体不进字符网格；符号鱼动态模式下身体由 drawGlyphFish 直接画进位图，
    // 也不进网格（否则会和带旋转/缩放的版本重叠成双影）。
    bool bodyInGrid = !M.pixelFish && !M.glyphMotion;
    if (bodyInGrid) {
      for (int i = 0; i < n; ++i) put(c0 + i, r0 + dr[i], body[i], fishCharColor(f, i));
    }
    if (asleep) put(c0 + n + 1, r0 - 1, ((int)(M.t * 0.8) % 2 == 0) ? U'z' : U'Z', 0x2f8e89);
    if (f.emote && f.emoteLife > 0) {
      double k = std::min(1.0, f.emoteLife / 1.2);
      put(c0 + n / 2, r0 - 1, f.emote, mixHex(0x2b4a4a, 0xc9f7f2, k));
    }
  }
}

// ---------------------------------------------------------------- 像素鱼
// 身体不再是「7 个字形」，而是一条连续的脊椎曲线。运动状态（位置/朝向/摆幅）
// 全部沿用 Fish 里已有的量，所以切换开关只换画法，不改变行为。
// s∈[0,1]：0 = 吻端，1 = 尾柄。体高剖面按 u = 1-s 查表（u=0 尾、u=1 头）。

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
  g.len = lenG * L.cellW * 0.94;
  g.maxH = L.cellH * clampd(0.60 + 0.060 * lenG, 0.66, 0.98);
  // 吻端：包围盒在朝向那一侧的端点
  g.headX = L.pad + (g.dirSign > 0 ? (f.x + lenG) * L.cellW : f.x * L.cellW);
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
    int n = std::max(1, f.len);
    double fi = (1.0 - s) * (n - 1);
    int i0 = (int)std::floor(fi);
    int i1 = std::min(n - 1, i0 + 1);
    u32 c0 = fishLookColor(f, std::max(0, std::min(11, i0)));
    u32 c1 = fishLookColor(f, std::max(0, std::min(11, i1)));
    c = mixHex(c0, c1, fi - i0);
  }
  if (f.scare > 0) return 0xffffff;
  double grey = HUNGER_GREY[hungerTier(f)];
  return grey > 0 ? mixHex(c, HUNGER_GREY_TO, grey) : c;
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

static void drawHud() {
  double avg = tankSat();
  double low = lowestSat();
  int tier = satTierOf(low);
  u32 c1 = tier >= 2 ? P::hudAlarm : (tier == 1 ? 0xb98a4a : 0x2f8e89);
  putText(2, HUD_ROW, U"SAT AVG", c1);
  // 数字是平均值；颜色和闪动跟最低的那条鱼走
  std::u32string pct;
  int v = (int)lround(avg);
  if (v >= 100) pct.push_back(U'1'), pct.push_back(U'0'), pct.push_back(U'0');
  else {
    if (v >= 10) pct.push_back((char32_t)(U'0' + v / 10));
    pct.push_back((char32_t)(U'0' + v % 10));
  }
  pct.push_back(U'%');
  putText(10, HUD_ROW, pct, satToneOf(low));
  std::u32string tail = U"><> \u00D7 ";
  tail.push_back((char32_t)(U'0' + (int)M.fish.size()));
  putText(COLS - 2 - (int)tail.size(), HUD_ROW, tail, 0x2f8e89);
}

static void compose() {
  clearGrid();
  drawSurface();
  drawDust();
  // 分层：远草/远气泡 → 鱼食 → 鱼 → 近气泡/近草 → 螃蟹 → HUD
  drawPlants(0);
  drawBubbles(0);
  for (const Pellet& p : M.pellets) {
    bool fade = p.age > 42 && ((int)(M.t * 4) % 2 == 0);
    put((int)lround(p.x), (int)lround(p.y), fade ? U'\u00B7' : U'*', P::pellet);
  }
  composeFish();
  drawBubbles(1);
  drawPlants(1); // 前景水草压在鱼身上，鱼从草后穿过去——这一层就是「纵深」
  for (const Heart& h : M.hearts) {
    double k = h.age / HEART_LIFE;
    put((int)lround(h.x), (int)lround(h.y), U'\u2665', mixHex(0xd93a78, 0xffe4ef, std::min(0.85, k)), false, 1);
  }
  for (const Puff& p : M.puffs) put((int)lround(p.x), (int)lround(p.y), U'\u00B7', P::crabSand, true, 1);
  drawCrab();
  drawHud();
}

// ---------------------------------------------------------------- 缸内背景
// pure = 纯净画面用：只铺一块暗色玻璃板 + 水色下沉，不画水面线和沙床。
// 这样「主题设置」在纯净画面下依然有肉眼可见的结果（深色 = 有底板，透明 = 全透明）。
static void drawBackdrop(FrameBuffer& fb, bool pure = false) {
  int x = L.pad - 4;
  int right = L.pad + COLS * L.cellW + 4;
  int waterTop = pure ? (L.pad - 4) : (L.pad + WATER_TOP * L.cellH);
  int bottom = L.pad + ROWS * L.cellH + 4;
  // 深色主题：整块缸内铺底色 rgba(6,20,23,0.78)，跟原版 shell.background 一致
  if (M.dark) {
    fbRoundRect(fb, x, L.pad - 4, right - x, bottom - (L.pad - 4), pure ? 14 : 7, 0x061417, 0.78, true);
  }
  // 水面以下铺一层很淡的水色，越深越重（深色主题更重）
  double a0 = M.dark ? 0.055 : 0.015;
  double a1 = M.dark ? 0.27 : 0.14;
  u32 col = M.dark ? 0x08262d : 0x0a2c32;
  for (int y = waterTop; y < bottom; ++y) {
    double k = (double)(y - waterTop) / std::max(1, bottom - waterTop);
    double a = a0 + (a1 - a0) * (k * k * 0.5 + k * 0.5);
    fbFillRect(fb, x, y, right - x, 1, col, a);
  }
  if (!pure) fbLine(fb, x, waterTop, right - 1, waterTop, M.dark ? 0x82fff4 : 0x78fff4, M.dark ? 0.16 : 0.08);
}

// ---------------------------------------------------------------- 沙床
static void drawSand(FrameBuffer& fb) {
  int x0 = L.pad + 1, x1 = L.pad + COLS * L.cellW - 1;
  double baseY = L.pad + 19.0 * L.cellH;
  int bottom = L.pad + HUD_ROW * L.cellH;
  int seed = M.sandSeed ? M.sandSeed : 1;
  double ph1 = (seed % 97) * 0.13, ph2 = (seed % 53) * 0.21;

  std::vector<int> ridge(x1 - x0 + 1);
  for (int x = x0; x <= x1; ++x) {
    double t = (double)(x - x0) / std::max(1, x1 - x0);
    double y = baseY + std::sin(t * 11 + 1.3 + ph1) * L.cellH * 0.22 + std::sin(t * 27 + ph2) * L.cellH * 0.1;
    ridge[x - x0] = (int)lround(y);
  }
  // 竖向渐变：沙面 0.30 / 中段 0.22 / 缸底 0.06
  for (int x = x0; x <= x1; ++x) {
    int ry = ridge[x - x0];
    for (int y = ry; y < bottom; ++y) {
      double k = (double)(y - ry) / std::max(1, bottom - ry);
      u32 col; double a;
      if (k < 0.55) {
        double u = k / 0.55;
        col = mixHex(0x3ac4b0, 0x22827a, u);
        a = 0.30 + (0.22 - 0.30) * u;
      } else {
        double u = (k - 0.55) / 0.45;
        col = mixHex(0x22827a, 0x0a3c3c, u);
        a = 0.22 + (0.06 - 0.22) * u;
      }
      fbBlend(fb, x, y, col, a);
    }
    fbBlend(fb, x, ry, 0x82fadc, 0.38); // 沙脊高光
  }
  // 石子
  auto fr = [](double v) { return v - std::floor(v); };
  for (int i = 0; i < 5; ++i) {
    double r1 = fr(std::sin(seed * 12.9898 + i * 78.233) * 43758.5453);
    double r2 = fr(std::sin(seed * 39.3467 + i * 11.135) * 24634.6345);
    double cx = x0 + (x1 - x0) * (0.12 + r1 * 0.78);
    double cy = baseY + (bottom - baseY) * (0.48 + r2 * 0.42);
    fbEllipse(fb, cx, cy, 2.6, 1.3, 0x104e4a, 0.32);
  }
}

// ---------------------------------------------------------------- 辉光
static void drawGlow(FrameBuffer& fb) {
  Atlas* at = atlasFor(L.cellW, L.cellH);
  int R = std::max(4, (int)lround(L.cellW * 1.1));
  char32_t body[12];
  int dr[12];
  for (const Fish& f : M.fish) {
    if (M.pixelFish) break;                 // 像素鱼走自己的径向辉光，见 drawPixelFishGlow
    if (M.glyphMotion) break;               // 符号鱼动态走逐字变换辉光，见 drawGlyphFishGlow
    int c0 = (int)lround(f.x), r0 = (int)lround(f.y);
    int n = fishRender(f, body, dr); // 与 composeFish 用同一份展开结果，辉光才不会错位
    // 受惊时整条鱼炸白
    double burst = f.scare > 0 ? 1.0 : 0.0;
    for (int i = 0; i < n; ++i) {
      const Glow* g = at->glow(body[i], R);
      if (!g) continue;
      u32 col = burst > 0 ? 0xfff0b8 : fishCharColor(f, i);
      int bx = L.pad + (c0 + i) * L.cellW - g->r;
      int by = L.pad + (r0 + dr[i]) * L.cellH - g->r;
      fbAddMask(fb, bx, by, *g, col, burst > 0 ? 0.50 : 0.32);
    }
  }
  // 螃蟹统一暖橙
  for (const CrabGlyph& g : g_crabGlyphs) {
    const Glow* gl = at->glow(g.ch, std::max(4, (int)lround(L.cellW * 1.15)));
    if (!gl) continue;
    int bx = L.pad + g.c * L.cellW - gl->r;
    int by = L.pad + g.r * L.cellH - gl->r;
    fbAddMask(fb, bx, by, *gl, 0xff8a4a, 0.40);
  }
}

// ---------------------------------------------------------------- 网格与边框
static void drawGridInto(FrameBuffer& fb, int lay) {
  Atlas* at = atlasFor(L.cellW, L.cellH);
  // 描边：浅色壁纸下也读得清（只对需要描边的字形，整格下移 1px）
  for (int r = 0; r < ROWS; ++r) {
    for (int c = 0; c < COLS; ++c) {
      const Cell& cell = g_buf[r * COLS + c];
      if (!cell.ch || !cell.outline || cell.lay != lay) continue;
      const Glyph* g = at->get(cell.ch);
      if (g) fbGlyph(fb, L.pad + c * L.cellW, L.pad + r * L.cellH + 1, *g, 0x02080b, 0.62);
    }
  }
  for (int r = 0; r < ROWS; ++r) {
    for (int c = 0; c < COLS; ++c) {
      const Cell& cell = g_buf[r * COLS + c];
      if (!cell.ch || cell.lay != lay) continue;
      const Glyph* g = at->get(cell.ch);
      if (g) fbGlyph(fb, L.pad + c * L.cellW, L.pad + r * L.cellH, *g, cell.col, 1.0);
    }
  }
}

static void drawFrameInto(FrameBuffer& fb) {
  int x = L.pad - 6, y = L.pad - 6;
  int w = COLS * L.cellW + 11, h = ROWS * L.cellH + 11;
  fbRoundRect(fb, x, y, w, h, 9, 0x2dbeba, 0.95, false);
  fbRoundRect(fb, x + 3, y + 3, w - 6, h - 6, 6, 0x78fff4, 0.16, false);
  int Lc = 10;
  fbLine(fb, x, y, x + Lc, y, 0x96fff8, 0.8);
  fbLine(fb, x, y, x, y + Lc, 0x96fff8, 0.8);
  fbLine(fb, x + w, y, x + w - Lc, y, 0x96fff8, 0.8);
  fbLine(fb, x + w, y, x + w, y + Lc, 0x96fff8, 0.8);
  fbLine(fb, x, y + h, x + Lc, y + h, 0x96fff8, 0.8);
  fbLine(fb, x, y + h, x, y + h - Lc, 0x96fff8, 0.8);
  fbLine(fb, x + w, y + h, x + w - Lc, y + h, 0x96fff8, 0.8);
  fbLine(fb, x + w, y + h, x + w, y + h - Lc, 0x96fff8, 0.8);
}

// ---------------------------------------------------------------- 纯净画面
// 只画鱼。没有水面、浮尘、水草、沙床、螃蟹、HUD 和边框。
// 底色是透明的（窗口本身就是分层窗口），鱼靠 1px 暗描边 + 弱辉光在浅色壁纸上站住；
// 留着的那点「杂物」只有两样，都是鱼自己产生的：嘴里吐的泡、点水面撒下的鱼食。
// 气石冒的泡不画 —— 没有沙床之后，凭空从底部上浮的泡会读成「画面漏了」。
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
      fbGlyph(fb, gx, gy, *g, fishCharColor(f, i), 1.0);
    }
  }
}

static void drawPelletsPure(FrameBuffer& fb) {
  Atlas* at = atlasFor(L.cellW, L.cellH);
  for (const Pellet& p : M.pellets) {
    const Glyph* g = at->get(U'*');
    if (!g) continue;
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
    if (!b.fromFish) continue;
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

static void drawPureScene(FrameBuffer& fb) {
  drawPelletsPure(fb);
  switch (renderModeGet()) {
    case 1:
      drawPixelFishGlow(fb);
      for (const Fish& f : M.fish) drawPixelFish(fb, f);
      break;
    case 2:
      drawGlyphFishGlow(fb);
      for (const Fish& f : M.fish) drawGlyphFish(fb, f);
      break;
    default:
      drawFishSpritePure(fb);
      break;
  }
  drawFishMarksPure(fb);
  drawFishBubblesPure(fb);
}

// ---------------------------------------------------------------- 静态层缓存
// 缸底色与沙床只跟（尺寸, 主题, sandSeed）有关，烘一张离屏图，每帧 memcpy 过来。
static FrameBuffer g_bg;
static int g_bgW = -1, g_bgH = -1, g_bgSeed = -1;
static bool g_bgDark = false;
static bool g_bgPure = false;

static bool ensureBackdrop(int w, int h, bool pure) {
  bool dirty = (g_bgW != w || g_bgH != h || g_bgSeed != M.sandSeed || g_bgDark != M.dark ||
                g_bgPure != pure);
  if (!dirty) return true;
  if (!fbCreate(g_bg, w, h, nullptr)) return false;
  drawBackdrop(g_bg, pure);
  if (!pure) drawSand(g_bg);   // 纯净画面没有沙床
  g_bgW = w; g_bgH = h; g_bgSeed = M.sandSeed; g_bgDark = M.dark; g_bgPure = pure;
  return true;
}

// ---------------------------------------------------------------- 主绘制
// 扫描线：每 3 行压暗 + 轻微提亮。
// 关键：只处理已经有内容的像素（a>0）。否则在透明画布上会给整条扫描线
// 刷上 alpha=40 的黑，画面变成一片横条纹方块 —— 纯净画面下尤其明显。
static void scanlinePass(FrameBuffer& fb) {
  for (int y = 0; y < fb.h; y += 3)
    for (int x = 0; x < fb.w; ++x) {
      u32& p = fb.px[(size_t)y * fb.w + x];
      if (!((p >> 24) & 0xFF)) continue;
      blendOver(p, 0x000000, 40);
    }
  for (int y = 0; y < fb.h; ++y)
    for (int x = 0; x < fb.w; ++x) {
      u32& p = fb.px[(size_t)y * fb.w + x];
      int a = (p >> 24) & 0xFF;
      if (!a) continue;
      int r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
      p = ((u32)a << 24) | ((u32)std::min(255, r * 11 / 10) << 16) | ((u32)g << 8) |
          (u32)std::min(255, b * 11 / 10);
    }
}

void paint(FrameBuffer& fb) {
  LONGLONG t0 = 0;
  QueryPerformanceCounter((LARGE_INTEGER*)&t0);
  fbClear(fb);

  if (M.minimal) {
    // 纯净画面：画布透明，只画鱼（+ 鱼吐的泡 + 落下的鱼食）。
    // 深色主题才铺那块暗色玻璃板，透明主题就真的是全透明贴在壁纸上。
    if (M.dark && ensureBackdrop(fb.w, fb.h, true)) {
      for (int y = 0; y < fb.h; ++y)
        memcpy(fb.px + (size_t)y * fb.w, g_bg.px + (size_t)y * g_bg.w, (size_t)fb.w * 4);
    }
    drawPureScene(fb);
    drawOverlay(fb);
    if (M.scanline) scanlinePass(fb);
  } else {
    // 静态背景（含沙床）一次拷贝即可；沙床在字符层之下，视觉与原版等价
    if (ensureBackdrop(fb.w, fb.h, false)) {
      for (int y = 0; y < fb.h; ++y)
        memcpy(fb.px + (size_t)y * fb.w, g_bg.px + (size_t)y * g_bg.w, (size_t)fb.w * 4);
    } else {
      drawBackdrop(fb);
      drawSand(fb);
    }
    compose();
    drawGlow(fb);
    drawGridInto(fb, 0);   // 背景层字符（水面/浮尘/远草/鱼食/远气泡）
    if (M.pixelFish) {
      // 像素鱼夹在两层字符之间：先辉光后身体，再让前景水草压上来
      drawPixelFishGlow(fb);
      for (const Fish& f : M.fish) drawPixelFish(fb, f);
    } else if (M.glyphMotion) {
      // 符号鱼同理，只是身体由「逐字等比缩放 + 旋转」拼出来
      drawGlyphFishGlow(fb);
      for (const Fish& f : M.fish) drawGlyphFish(fb, f);
    }
    drawGridInto(fb, 1);   // 前景层字符（近草/近气泡/爱心/螃蟹/HUD）
    drawFrameInto(fb); // 最后画边框：鱼游出缸时从框线后面消失
    drawOverlay(fb);   // 菜单/手册/状态面板画在最上层

    if (M.scanline) scanlinePass(fb);
  }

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
