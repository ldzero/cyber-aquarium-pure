// 帧缓冲原语层
// 职责：32bpp 预乘 ARGB DIB 的创建/销毁、over/add 混合、矩形/椭圆/线/字形/掩码仿射绘制。
// 本层不知道鱼缸是什么；只提供「往一块透明位图上画东西」的原子操作。
// 场景合成在 draw.cpp，字形烘焙在 font.cpp。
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

void blendOver(u32& dst, u32 c, int A) {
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

void blendAdd(u32& dst, u32 c, int A) {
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
