// 位图字库：启动时用 GDI 把字形烘焙成 8bpp 覆盖度掩码，之后每帧只做位图 blit，
// 不再有任何文本排版/栅格化开销。字形按需烘焙并缓存，GDI 只在这里出现。
//
// 两套字体：
//   mono  等宽（Consolas/Courier New）：一字符一格，保证 adv == cellW
//   prop  比例（微软雅黑/黑体/宋体）：右键菜单与手册的中文
#include "aq.h"

static std::map<int, Atlas*> g_atlases; // key = cw*1000+ch
static std::map<int, Atlas*> g_prop;    // key = 字号

// ---------------------------------------------------------------- 字体解析
// 用 GDI 自己的替换规则探测：请求某个 face，再用 GetTextFace 读回真实 face，
// 两者一致说明系统里确实有这个字体。
static bool probeFace(const wchar_t* name, wchar_t* out, int outLen) {
  HDC dc = CreateCompatibleDC(nullptr);
  if (!dc) return false;
  LOGFONTW lf = {};
  lf.lfHeight = -20;
  lf.lfWeight = FW_NORMAL;
  lf.lfCharSet = DEFAULT_CHARSET;
  lf.lfQuality = ANTIALIASED_QUALITY;
  wcsncpy(lf.lfFaceName, name, LF_FACESIZE - 1);
  HFONT f = CreateFontIndirectW(&lf);
  bool ok = false;
  if (f) {
    HGDIOBJ old = SelectObject(dc, f);
    wchar_t face[LF_FACESIZE] = {};
    GetTextFaceW(dc, LF_FACESIZE, face);
    SelectObject(dc, old);
    DeleteObject(f);
    if (face[0]) {
      wcsncpy(out, face, outLen - 1);
      out[outLen - 1] = 0;
      ok = _wcsicmp(face, name) == 0;
    }
  }
  DeleteDC(dc);
  return ok;
}

static const wchar_t* pickFace(const wchar_t* const* list, int n, std::wstring& store) {
  wchar_t got[LF_FACESIZE] = {};
  if (!store.empty()) return store.c_str();
  for (int i = 0; i < n; ++i) {
    if (probeFace(list[i], got, LF_FACESIZE)) { store = got; return store.c_str(); }
  }
  store = list[n - 1]; // 都探测不到就硬上最后一个，GDI 还会再替换一次
  return store.c_str();
}

static const wchar_t* monoFace() {
  static std::wstring s;
  static const wchar_t* cand[] = {L"Consolas", L"Courier New", L"Lucida Console", L"Fixedsys"};
  return pickFace(cand, 4, s);
}

static const wchar_t* propFace() {
  static std::wstring s;
  static const wchar_t* cand[] = {L"Microsoft YaHei UI", L"Microsoft YaHei", L"SimHei",
                                  L"SimSun", L"Segoe UI"};
  return pickFace(cand, 5, s);
}

static HFONT makeFont(int height, int weight, bool mono) {
  LOGFONTW lf = {};
  lf.lfHeight = -height;
  lf.lfWeight = weight;
  lf.lfCharSet = DEFAULT_CHARSET;
  lf.lfQuality = ANTIALIASED_QUALITY;
  lf.lfPitchAndFamily = mono ? (FIXED_PITCH | FF_MODERN) : (VARIABLE_PITCH | FF_SWISS);
  wcsncpy(lf.lfFaceName, mono ? monoFace() : propFace(), LF_FACESIZE - 1);
  return CreateFontIndirectW(&lf);
}

// 挑一个字号，使 'M' 的步进等于格宽；mono 模式下这是"一格一字"的前提
static int tuneHeight(HDC dc, int cellW, int start) {
  int best = start, bestErr = 1 << 30;
  int h = start;
  for (int it = 0; it < 10; ++it) {
    HFONT f = makeFont(h, FW_NORMAL, true);
    if (!f) break;
    HGDIOBJ old = SelectObject(dc, f);
    SIZE sz;
    GetTextExtentPoint32W(dc, L"M", 1, &sz);
    SelectObject(dc, old);
    DeleteObject(f);
    if (sz.cx <= 0) break;
    int err = abs(sz.cx - cellW);
    if (err < bestErr) { bestErr = err; best = h; }
    if (err == 0) break;
    int nh = (int)lround((double)h * cellW / sz.cx);
    if (nh == h) nh = h + (sz.cx > cellW ? -1 : 1);
    h = std::max(6, std::min(96, nh));
  }
  return best;
}

// ---------------------------------------------------------------- 烘焙
const Glyph* Atlas::get(cpt cp) {
  auto it = g.find(cp);
  if (it != g.end()) return &it->second;

  static HDC sdc = nullptr;
  if (!sdc) sdc = CreateCompatibleDC(nullptr);
  // 只查格高。注意不能查 cw：比例字体（菜单/帮助/状态栏）本来就是按字形步进走的，
  // propAtlas 里 cw 有意留 0，当成非法值会把整套 UI 文字全部干掉。
  if (ch <= 0) return nullptr;

  // 先选上字体量一下这个字符到底多宽，再决定位图开多大。
  // 等宽字库里绝大多数字符正好占满一格，但不是全部 —— 原因见下面 W 那段。
  wchar_t buf[2] = {(wchar_t)(cp & 0xFFFF), 0};
  HFONT f = makeFont(height, FW_NORMAL, mono);
  HGDIOBJ oldF = SelectObject(sdc, f);
  SIZE gsz = {0, 0};
  GetTextExtentPoint32W(sdc, buf, 1, &gsz);
  // 宽度超过一格 = 走了 font linking，步进是整两格。这类字形在这个像素高度下
  // 笔画极细（彡 就是三根 1px 的斜线），符号鱼又要按墨迹高度往下缩，缩完就没了。
  // 所以一律用粗体重烘一次，画出来才立得住；等宽字符宽度正好一格，不受影响。
  if (mono && (int)gsz.cx > cw) {
    HFONT fb = makeFont(height, FW_BOLD, mono);
    if (fb) {
      SelectObject(sdc, fb);
      DeleteObject(f);
      f = fb;
      gsz.cx = 0;
      GetTextExtentPoint32W(sdc, buf, 1, &gsz);
    }
  }
  int adv = mono ? cw : std::max(1, (int)gsz.cx);
  int H = ch;

  // mono 的位图宽度不能死锁在 cw。Consolas 里没有的字形（゜ U+309C、彡 U+5F61
  // 这类 CJK / 假名区字符）GDI 会 font linking 到中文字体去画，步进是整整两格；
  // 只给一格宽，右半边就被裁掉了 —— 小圆圈整个变白，三撇只剩左边一撇。
  // 位图开够才画得全。adv 仍然报 cw（网格对齐不变），符号鱼那边是按墨迹中心
  // 定位的，也不依赖这个宽度。
  // 比例字体走另一条路：它本来就按字形步进画，没有「一格」的概念，只按高度开框。
  int W;
  if (mono) {
    W = std::max(cw, (int)gsz.cx);
    int cap = std::max(cw * 3, 64); // 兜底：再宽的字形也只给三格
    if (W > cap) W = cap;
  } else {
    W = std::max(cw + 2, ch);
  }
  if (W <= 0 || H <= 0) { SelectObject(sdc, oldF); DeleteObject(f); return nullptr; }

  BITMAPINFO bi = {};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = W;
  bi.bmiHeader.biHeight = -H; // top-down
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HBITMAP bmp = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!bmp) { SelectObject(sdc, oldF); DeleteObject(f); return nullptr; }
  HGDIOBJ oldBmp = SelectObject(sdc, bmp);
  memset(bits, 0, (size_t)W * H * 4);

  SetBkMode(sdc, TRANSPARENT);
  SetTextColor(sdc, RGB(255, 255, 255));
  SetBkColor(sdc, RGB(0, 0, 0));

  TEXTMETRICW tm = {};
  GetTextMetricsW(sdc, &tm);

  int textH = tm.tmAscent + tm.tmDescent;
  int y = (H - textH) / 2;
  // 居中按字形真实宽度算。位图被放宽到两格时 x 就是 0，不会把字推到框外去。
  int x = mono ? std::max(0, (W - std::min((int)gsz.cx, W)) / 2) : 0;
  TextOutW(sdc, x, y, buf, 1);

  // 取覆盖度：GDI 抗锯齿写的是灰度，取任一通道即可
  Glyph gl;
  gl.w = mono ? W : std::min(W, adv);
  gl.h = H;
  gl.adv = mono ? cw : adv;
  gl.a.assign((size_t)gl.w * gl.h, 0);
  const uint8_t* src = (const uint8_t*)bits;
  int srcStride = W * 4;
  for (int yy = 0; yy < gl.h; ++yy)
    for (int xx = 0; xx < gl.w; ++xx)
      gl.a[(size_t)yy * gl.w + xx] = src[(size_t)yy * srcStride + xx * 4]; // B 通道

  // 墨迹外框：符号鱼按墨高做等比拟合要用到，烘焙时算一次就够
  int ix0 = 1 << 30, iy0 = 1 << 30, ix1 = -1, iy1 = -1;
  for (int yy = 0; yy < gl.h; ++yy)
    for (int xx = 0; xx < gl.w; ++xx)
      if (gl.a[(size_t)yy * gl.w + xx] > 12) {
        if (xx < ix0) ix0 = xx;
        if (xx > ix1) ix1 = xx;
        if (yy < iy0) iy0 = yy;
        if (yy > iy1) iy1 = yy;
      }
  if (ix1 < 0) { // 空白字形（空格之类）给一个占位框，别让后续除零
    gl.ix = gl.w / 2; gl.iy = gl.h / 2; gl.iw = 1; gl.ih = 1;
  } else {
    gl.ix = ix0; gl.iy = iy0; gl.iw = ix1 - ix0 + 1; gl.ih = iy1 - iy0 + 1;
  }

  SelectObject(sdc, oldF);
  DeleteObject(f);
  SelectObject(sdc, oldBmp);
  DeleteObject(bmp);

  auto res = g.emplace(cp, std::move(gl));
  return &res.first->second;
}

// ---------------------------------------------------------------- 预烘焙辉光
// 用两轮分离式盒模糊逼近高斯，等价于 Canvas 的 shadowBlur，
// 但每个字形只需算一次，之后每帧是一次加法混合的位图叠加。
static void boxH(const std::vector<float>& src, std::vector<float>& dst, int w, int h, int r) {
  float inv = 1.0f / (2 * r + 1);
  for (int y = 0; y < h; ++y) {
    const float* s = &src[(size_t)y * w];
    float* d = &dst[(size_t)y * w];
    float sum = 0;
    for (int x = -r; x <= r; ++x) sum += s[std::max(0, std::min(w - 1, x))];
    for (int x = 0; x < w; ++x) {
      d[x] = sum * inv;
      sum -= s[std::max(0, std::min(w - 1, x - r))];
      sum += s[std::max(0, std::min(w - 1, x + r + 1))];
    }
  }
}
static void boxV(const std::vector<float>& src, std::vector<float>& dst, int w, int h, int r) {
  float inv = 1.0f / (2 * r + 1);
  for (int x = 0; x < w; ++x) {
    float sum = 0;
    for (int y = -r; y <= r; ++y) sum += src[(size_t)std::max(0, std::min(h - 1, y)) * w + x];
    for (int y = 0; y < h; ++y) {
      dst[(size_t)y * w + x] = sum * inv;
      sum -= src[(size_t)std::max(0, std::min(h - 1, y - r)) * w + x];
      sum += src[(size_t)std::max(0, std::min(h - 1, y + r + 1)) * w + x];
    }
  }
}

const Glow* Atlas::glow(cpt cp, int radius) {
  auto& m = glows[radius];
  auto it = m.find(cp);
  if (it != m.end()) return &it->second;
  const Glyph* g = get(cp);
  if (!g) return nullptr;

  int R = std::max(1, radius);
  int W = g->w + R * 2, H = g->h + R * 2;
  std::vector<float> a((size_t)W * H, 0.f), b((size_t)W * H, 0.f);
  for (int y = 0; y < g->h; ++y)
    for (int x = 0; x < g->w; ++x)
      a[(size_t)(y + R) * W + x + R] = g->a[(size_t)y * g->w + x] / 255.f;

  int rr = std::max(1, (int)lround(R * 0.5));
  for (int pass = 0; pass < 2; ++pass) {
    boxH(a, b, W, H, rr);
    boxV(b, a, W, H, rr);
  }

  Glow gl;
  gl.w = W; gl.h = H; gl.r = R;
  gl.a.resize((size_t)W * H);
  for (size_t i = 0; i < a.size(); ++i)
    gl.a[i] = (uint8_t)std::min(255.f, a[i] * 255.f * 2.6f);
  auto res = m.emplace(cp, std::move(gl));
  return &res.first->second;
}

Atlas* atlasFor(int cellW, int cellH) {
  int key = cellW * 1000 + cellH;
  auto it = g_atlases.find(key);
  if (it != g_atlases.end()) return it->second;

  HDC dc = CreateCompatibleDC(nullptr);
  int h = tuneHeight(dc, cellW, (int)lround(cellH * 1.12));
  DeleteDC(dc);

  Atlas* a = new Atlas();
  a->cw = cellW;
  a->ch = cellH;
  a->mono = true;
  a->height = h;
  g_atlases[key] = a;
  return a;
}

// 比例字体（菜单/标签）：高度给定，字宽按字形实际步进
Atlas* propAtlas(int height) {
  auto it = g_prop.find(height);
  if (it != g_prop.end()) return it->second;
  Atlas* a = new Atlas();
  a->cw = 0;
  a->ch = (int)lround(height * 1.5);
  a->mono = false;
  a->height = height;
  g_prop[height] = a;
  return a;
}

void fontShutdown() {
  for (auto& kv : g_atlases) delete kv.second;
  for (auto& kv : g_prop) delete kv.second;
  g_atlases.clear();
  g_prop.clear();
}
