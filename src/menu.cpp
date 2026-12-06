// 右键菜单、鱼状态面板、用户手册：全部用位图字库画进帧缓冲，不用任何 GDI 控件。
// 菜单结构对齐 Electron 版 MENU_ITEMS（尺寸那一行是行内三选）。
//
// 布局原则：菜单面板必须完整落在鱼缸窗口内。字号从 DPI 基准开始，
// 逐步缩小直到面板放得下——小模式鱼缸窄，字就自动变小。
#include "aq.h"

MenuState MENU;
bool g_helpOpen = false;
bool g_statusOpen = false;
bool g_wantQuit = false;
bool g_wantRelayout = false;

// ---------------------------------------------------------------- 菜单结构
enum RowKind { R_ACTION = 0, R_SEP = 1, R_INLINE = 2 };
struct Rect { int x, y, w, h; };
struct Row { int kind; int id; Rect r; };

struct Item { int kind; int id; const wchar_t* text; };
static const Item ITEMS[] = {
  {R_ACTION, MI_STATUS,   L"查看鱼状态"},
  {R_SEP, 0, nullptr},
  {R_ACTION, MI_FEED,     L"撒一把鱼食"},
  {R_ACTION, MI_ADD,      L"再加一条鱼"},
  {R_ACTION, MI_REMOVE,   L"捞走一条鱼"},
  {R_SEP, 0, nullptr},
  {R_ACTION, MI_FRESH,    L"换一缸清水"},
  {R_ACTION, MI_PLANTS,   L"换一缸水草"},
  {R_ACTION, MI_DEATH,    L"死亡规则"},
  {R_SEP, 0, nullptr},
  {R_INLINE, MI_SIZE,     L"尺寸"},
  {R_SEP, 0, nullptr},
  {R_ACTION, MI_BGMODE,    L"背景"},
  {R_ACTION, MI_SCANLINE, L"扫描线"},
  {R_ACTION, MI_PIXELFISH,L"像素鱼"},
  {R_ACTION, MI_GLYPHMOTION,L"符号鱼动态"},
  {R_ACTION, MI_TOP,      L"总在最前"},
  {R_SEP, 0, nullptr},
  {R_ACTION, MI_HELP,     L"用户手册"},
  {R_SEP, 0, nullptr},
  {R_ACTION, MI_QUIT,     L"退出"},
};
static const int ITEM_N = (int)(sizeof(ITEMS) / sizeof(ITEMS[0]));

static const wchar_t* valueOf(int id) {
  switch (id) {
    case MI_BGMODE:
      return M.bgMode == 0 ? L"深色" : (M.bgMode == 1 ? L"玻璃" : L"全透明");
    case MI_DEATH:
      return M.deathRule == DR_GENTLE ? L"温和" : (M.deathRule == DR_OLD ? L"只老死" : L"不死亡");
    case MI_SCANLINE: return M.scanline ? L"开" : L"关";
    case MI_PIXELFISH: return renderModeGet() == 1 ? L"开" : L"关";
    case MI_GLYPHMOTION: return renderModeGet() == 2 ? L"开" : L"关";
    case MI_TOP: return M.alwaysOnTop ? L"开" : L"关";
    default: return L"";
  }
}

static std::u32string U32(const wchar_t* s) {
  std::u32string r;
  for (; *s; ++s) r.push_back((char32_t)(uint16_t)*s);
  return r;
}

// ---------------------------------------------------------------- 基础尺寸
// 从 DPI 算出基准字号，再逐步缩小直到菜单面板能放进鱼缸窗口。
static int g_menuFont = 0;
static int g_menuFontCachedForW = 0;
static int g_menuFontCachedForH = 0;
static int g_menuFontCachedForSize = -1;

static int dpiBaseFont() {
  HDC dc = GetDC(nullptr);
  int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
  if (dc) ReleaseDC(nullptr, dc);
  return (int)lround(14.0 * dpi / 96.0);
}

// 给定字号，算出菜单面板的宽和高（单列）
static void panelSizeWithFont(int fontSize, int& outW, int& outH) {
  Atlas* a = propAtlas(fontSize);
  double sc = fontSize / 14.0;
  int pad = (int)lround(10.0 * sc);
  int rowH = (int)lround(25.0 * sc);
  int sepH = (int)lround(9.0 * sc);
  int dotSz = (int)lround(18.0 * sc);
  int dotGap = (int)lround(8.0 * sc);

  int colW = 0;
  for (int i = 0; i < ITEM_N; ++i) {
    if (ITEMS[i].kind == R_SEP) continue;
    int lw = textWidth(U32(ITEMS[i].text), *a);
    if (ITEMS[i].kind == R_INLINE) {
      colW = std::max(colW, lw + 30 + 3 * dotSz + 2 * dotGap);
    } else {
      int vw = textWidth(U32(valueOf(ITEMS[i].id)), *a);
      colW = std::max(colW, lw + vw + 40);
    }
  }
  colW += pad * 2;

  int h = pad * 2;
  for (int i = 0; i < ITEM_N; ++i)
    h += (ITEMS[i].kind == R_SEP) ? sepH : rowH;

  outW = colW;
  outH = h;
}

// 选字号：从 DPI 基准开始缩，直到面板放得下鱼缸窗口
static int menuFontSize() {
  if (g_menuFont > 0 &&
      g_menuFontCachedForW == L.width &&
      g_menuFontCachedForH == L.height &&
      g_menuFontCachedForSize == M.sizeIdx) return g_menuFont;

  int base = dpiBaseFont();
  int availW = L.width - 16;   // 左右各留 8px 边距
  int availH = L.height - 16;

  int best = 8;  // 最小字号兜底
  for (int fs = base; fs >= 8; --fs) {
    int pw, ph;
    panelSizeWithFont(fs, pw, ph);
    if (pw <= availW && ph <= availH) { best = fs; break; }
    if (fs == 8) best = 8;  // 到底了也用 8
  }

  g_menuFont = best;
  g_menuFontCachedForW = L.width;
  g_menuFontCachedForH = L.height;
  g_menuFontCachedForSize = M.sizeIdx;
  return best;
}

static double menuScale() { return menuFontSize() / 14.0; }
static int rowH()    { return (int)lround(25.0 * menuScale()); }
static int sepH()    { return (int)lround(9.0  * menuScale()); }
static int menuPad() { return (int)lround(10.0 * menuScale()); }
static int dotSize() { return (int)lround(18.0 * menuScale()); }
static int dotGap()  { return (int)lround(8.0  * menuScale()); }

static Atlas* at() { return propAtlas(menuFontSize()); }

// ---------------------------------------------------------------- 菜单结构
const wchar_t* menuLabel(int id) {
  for (int i = 0; i < ITEM_N; ++i) if (ITEMS[i].id == id) return ITEMS[i].text;
  return L"";
}

static int dotX(int i) { return i * (dotSize() + dotGap()); }

// ---------------------------------------------------------------- 面板几何
// 字号已经保证面板放得下，这里只需算出宽高和位置。
struct Geom { int w; int h; };

static Geom geom() {
  int pw, ph;
  panelSizeWithFont(menuFontSize(), pw, ph);
  return Geom{pw, ph};
}

double menuWidth() { return geom().w; }
double menuHeight() { return geom().h; }

static Rect panelRect(double w, double h) {
  int W = (int)w, H = (int)h;
  // 右对齐，垂直居中偏上
  int x = L.width - W - 8;
  if (x < 4) x = 4;
  int y = (L.height - H) / 2;
  if (y < 4) y = 4;
  return Rect{x, y, W, H};
}

// 依次算出每一行的矩形（绘制与命中都用它，保证一致）
static void buildRows(std::vector<Row>& out, const Rect& p) {
  out.clear();
  int y = p.y + menuPad();
  for (int i = 0; i < ITEM_N; ++i) {
    Row r;
    r.kind = ITEMS[i].kind;
    r.id = ITEMS[i].id;
    int h = (r.kind == R_SEP) ? sepH() : rowH();
    r.r = Rect{p.x + 4, y, p.w - 8, h};
    out.push_back(r);
    y += h;
  }
}

int menuHit(double px, double py, int* subOut) {
  if (subOut) *subOut = -1;
  if (!MENU.open) return -1;
  Rect p = panelRect(menuWidth(), menuHeight());
  if (px < p.x || py < p.y || px >= p.x + p.w || py >= p.y + p.h) {
    MENU.hover = -1;
    MENU.hoverSub = -1;
    return -1;
  }
  std::vector<Row> rows;
  buildRows(rows, p);
  for (int i = 0; i < (int)rows.size(); ++i) {
    const Row& r = rows[i];
    if (px < r.r.x || px >= r.r.x + r.r.w) continue;
    if (py < r.r.y || py >= r.r.y + r.r.h) continue;
    if (r.kind == R_SEP) { MENU.hover = -1; MENU.hoverSub = -1; return -1; }
    MENU.hover = i;
    if (r.kind == R_INLINE) {
      int base = r.r.x + r.r.w - menuPad() - (3 * dotSize() + 2 * dotGap());
      int dy = r.r.y + (rowH() - dotSize()) / 2;
      for (int k = 0; k < 3; ++k) {
        int dx = base + dotX(k);
        double cx = dx + dotSize() / 2.0, cy = dy + dotSize() / 2.0;
        if ((px - cx) * (px - cx) + (py - cy) * (py - cy) <= (dotSize() / 2.0 + 2) * (dotSize() / 2.0 + 2)) {
          MENU.hoverSub = k;
          if (subOut) *subOut = k;
          return r.id;
        }
      }
      MENU.hoverSub = -1;
      return r.id;
    }
    MENU.hoverSub = -1;
    return r.id;
  }
  MENU.hover = -1;
  MENU.hoverSub = -1;
  return -1;
}

void menuSetSize(int idx) {
  if (idx < 0 || idx > 2) return;
  if (idx == M.sizeIdx) return;
  M.sizeIdx = idx;
  g_wantRelayout = true;
  g_menuFontCachedForSize = -1;  // 强制重算字号
}

void menuInvoke(int id) {
  switch (id) {
    case MI_STATUS: g_statusOpen = true; break;
    case MI_FEED:
      for (int i = 0; i < 5; ++i) feedAt(rnd(6, COLS - 6), WATER_TOP + 1.5);
      break;
    case MI_ADD: addFish(-1, -1); break;
    case MI_REMOVE:
      if (M.fish.size() > 1) M.fish.pop_back();
      break;
    case MI_FRESH: pourAll(); break;
    case MI_PLANTS: seedPlants(); seedDust(); break;
    case MI_DEATH:
      // 温和 → 只老死 → 不死亡 → 温和
      M.deathRule = (M.deathRule + 1) % 3;
      break;
    case MI_BGMODE:
      // 深色(0) → 玻璃(1) → 全透明(2) → 深色(0)
      M.bgMode = (M.bgMode + 1) % 3;
      M.dark = (M.bgMode != 2);   // 全透明档不铺底板，其余两档都铺（透明度不同）
      break;
    case MI_SCANLINE: M.scanline = !M.scanline; break;
    case MI_PIXELFISH: renderModeSet(renderModeGet() == 1 ? 2 : 1); break;
    case MI_GLYPHMOTION: renderModeSet(renderModeGet() == 2 ? 1 : 2); break;
    case MI_TOP: M.alwaysOnTop = !M.alwaysOnTop; break;
    case MI_HELP: g_helpOpen = true; break;
    case MI_QUIT: g_wantQuit = true; break;
    default: break;
  }
}

// ---------------------------------------------------------------- 绘制
static void drawPanel(FrameBuffer& fb, Rect r) {
  fbRoundRect(fb, r.x, r.y, r.w, r.h, 9, 0x05120f, 0.90, true);
  fbRoundRect(fb, r.x, r.y, r.w, r.h, 9, 0x2dbeba, 0.85, false);
  fbRoundRect(fb, r.x + 2, r.y + 2, r.w - 4, r.h - 4, 7, 0x8ffff8, 0.10, false);
}

static void drawMenu(FrameBuffer& fb) {
  Rect p = panelRect(menuWidth(), menuHeight());
  drawPanel(fb, p);
  Atlas* a = at();
  std::vector<Row> rows;
  buildRows(rows, p);

  for (int i = 0; i < (int)rows.size(); ++i) {
    const Row& r = rows[i];
    if (r.kind == R_SEP) {
      fbFillRect(fb, r.r.x + menuPad(), r.r.y + r.r.h / 2, r.r.w - menuPad() * 2, 1, 0x2dbeba, 0.30);
      continue;
    }
    int ty = r.r.y + (rowH() - a->ch) / 2 + 1;
    if (MENU.hover == i) {
      fbFillRect(fb, r.r.x, r.r.y + 1, r.r.w, rowH() - 2, 0x1a6f6f, 0.55);
      fbFillRect(fb, r.r.x, r.r.y + 1, 2, rowH() - 2, 0x9cfffb, 0.95);
    }
    u32 lc = (r.id == MI_QUIT) ? 0xffb0a8 : ((MENU.hover == i) ? 0xe8fffc : 0x93dcd6);
    fbText(fb, r.r.x + menuPad(), ty, U32(ITEMS[i].text), lc, *a, 1.0);

    if (r.kind == R_INLINE) {
      int base = r.r.x + r.r.w - menuPad() - (3 * dotSize() + 2 * dotGap());
      int dy = r.r.y + (rowH() - dotSize()) / 2;
      static const wchar_t* NAMES[3] = {L"小", L"中", L"大"};
      for (int k = 0; k < 3; ++k) {
        int dx = base + dotX(k);
        bool on = (k == M.sizeIdx);
        bool hot = (MENU.hover == i && MENU.hoverSub == k);
        fbRoundRect(fb, dx, dy, dotSize(), dotSize(), 3, on ? 0x2dbeba : 0x1a4a4a, on ? 0.85 : 0.55, true);
        if (on) fbRoundRect(fb, dx, dy, dotSize(), dotSize(), 3, 0x9cfffb, hot ? 1.0 : 0.8, false);
        int tw = textWidth(U32(NAMES[k]), *a);
        fbText(fb, dx + (dotSize() - tw) / 2, dy + (dotSize() - a->ch) / 2 + 1, U32(NAMES[k]),
               on ? 0x06231f : 0x7fc4bf, *a, 1.0);
      }
    } else {
      std::u32string val = U32(valueOf(r.id));
      if (!val.empty()) {
        int vw = textWidth(val, *a);
        fbText(fb, r.r.x + r.r.w - menuPad() - vw, ty, val, 0xffe28a, *a, 0.95);
      }
    }
  }
}

// ---------------------------------------------------------------- 状态面板
int statusPanelRows() { return (int)M.fish.size() + 3; }

static const wchar_t* temperName(int t) {
  switch (t) {
    case T_SHY: return L"胆小";
    case T_STILL: return L"好奇";
    case T_CALM: return L"被动";
    default: return L"小丑";
  }
}

// 年龄阶段：幼鱼 / 成年 / 老年 / 濒死。看「成长度 + 寿命进度」一起判断，
// 刚出生的鱼即使寿命进度很小，也先显示幼鱼。
static const wchar_t* ageName(const Fish& f) {
  if (f.dying > 0 || f.dead) return L"濒死";
  if (f.growth < 0.45) return L"幼鱼";
  if (f.lifespan > 1 && f.age / f.lifespan > AGE_GREY_FROM) return L"老年";
  return L"成年";
}

static void drawStatus(FrameBuffer& fb) {
  Atlas* a = at();
  int rows = statusPanelRows();
  double sc = menuScale();
  int rowStep = (int)lround(22.0 * sc);
  // 列偏移用同一个基准算，表头与数值一定对齐
  const int cId = 0;
  const int cKind = (int)lround(34.0 * sc);
  const int cSat = (int)lround(92.0 * sc);
  const int cMood = (int)lround(138.0 * sc);
  const int cAff = (int)lround(182.0 * sc);
  const int cAge = (int)lround(226.0 * sc);
  int w = menuPad() * 2 + cAge + textWidth(U32(L"老年"), *a) + (int)lround(6.0 * sc);
  int h = rows * rowStep + menuPad() * 2;
  Rect r{(L.width - w) / 2, (L.height - h) / 2, w, h};
  if (r.y < 6) r.y = 6;
  drawPanel(fb, r);
  static const wchar_t* HDR[6] = {L"编号", L"品种", L"饥饿", L"心情", L"亲密", L"年龄"};
  const int HX[6] = {cId, cKind, cSat, cMood, cAff, cAge};
  for (int k = 0; k < 6; ++k)
    fbText(fb, r.x + menuPad() + HX[k], r.y + menuPad(), U32(HDR[k]), 0x9cfffb, *a, 1.0);
  fbFillRect(fb, r.x + menuPad(), r.y + menuPad() + (int)lround(20.0 * sc), r.w - menuPad() * 2, 1, 0x2dbeba, 0.5);
  for (int i = 0; i < (int)M.fish.size(); ++i) {
    const Fish& f = M.fish[i];
    int y = r.y + menuPad() + (int)lround(24.0 * sc) + i * rowStep;
    int x0 = r.x + menuPad();
    wchar_t id[16];
    swprintf(id, 16, L"%02d", f.id);
    fbText(fb, x0 + cId, y, U32(id), 0x7fc4bf, *a, 1.0);
    const wchar_t* tn = f.dying > 0 ? L"濒死" : temperName(f.temper);
    fbText(fb, x0 + cKind, y, U32(tn), 0x9fe6e0, *a, 1.0);
    wchar_t sat[16];
    swprintf(sat, 16, L"%d%%", (int)lround(f.satiety));
    fbText(fb, x0 + cSat, y, U32(sat), satToneOf(f.satiety), *a, 1.0);
    wchar_t mood[16];
    swprintf(mood, 16, L"%d", (int)lround(f.mood));
    fbText(fb, x0 + cMood, y, U32(mood), satToneOf(f.mood), *a, 1.0);
    wchar_t aff[24];
    swprintf(aff, 24, L"\u2665%d", (int)lround(f.affinity));
    fbText(fb, x0 + cAff, y, U32(aff), 0xff9fc4, *a, 1.0);
    bool dying = f.dying > 0 || f.dead;
    fbText(fb, x0 + cAge, y, U32(ageName(f)), dying ? 0xffb0a8 : 0x9fe6e0, *a, 1.0);
  }
  fbText(fb, r.x + menuPad(), r.y + h - menuPad() - (int)lround(18.0 * sc), U32(L"右键或点击关闭"), 0x4f8f8b, *a, 1.0);
}

// ---------------------------------------------------------------- 手册
static const wchar_t* HELP_LINES[] = {
  L"点水面     撒 1~3 颗鱼食",
  L"点鱼       受惊窜走，闪白",
  L"按住鱼     摸 0.5 秒出爱心",
  L"点螃蟹     夹人，85% 顺手换行",
  L"按住空白   拖动整个窗口（带水流）",
  L"右键鱼     浮出 SAT 标签 4 秒",
  L"右键空白   打开这堆菜单",
  L"Esc        关闭菜单与面板",
};
static const int HELP_N = 8;

static void drawHelp(FrameBuffer& fb) {
  Atlas* a = at();
  double sc = menuScale();
  int rowStep = (int)lround(22.0 * sc);
  int w = 0;
  for (int i = 0; i < HELP_N; ++i) w = std::max(w, textWidth(U32(HELP_LINES[i]), *a));
  int titleW = textWidth(U32(L"用户手册"), *a);
  w = std::max(w, titleW) + (int)lround(44.0 * sc);
  int h = HELP_N * rowStep + (int)lround(60.0 * sc);
  Rect r{(L.width - w) / 2, (L.height - h) / 2, w, h};
  if (r.y < 6) r.y = 6;
  drawPanel(fb, r);
  fbText(fb, r.x + (r.w - titleW) / 2, r.y + (int)lround(12.0 * sc), U32(L"用户手册"), 0xe8fffc, *a, 1.0);
  fbFillRect(fb, r.x + (int)lround(16.0 * sc), r.y + (int)lround(38.0 * sc), r.w - (int)lround(32.0 * sc), 1, 0x2dbeba, 0.6);
  for (int i = 0; i < HELP_N; ++i)
    fbText(fb, r.x + (int)lround(22.0 * sc), r.y + (int)lround(46.0 * sc) + i * rowStep, U32(HELP_LINES[i]), 0x9fe6e0, *a, 0.95);
}

// 右键鱼浮出的 SAT 标签（4 秒消失）
static void drawTag(FrameBuffer& fb) {
  if (M.taggedFish <= 0 || M.t > M.tagUntil) return;
  for (const Fish& f : M.fish) {
    if (f.id != M.taggedFish) continue;
    Atlas* a = at();
    wchar_t buf[32];
    swprintf(buf, 32, L"%02d  SAT %d%%", f.id, (int)lround(f.satiety));
    std::u32string s = U32(buf);
    int tw = textWidth(s, *a);
    int x = L.pad + (int)lround(f.x) * L.cellW;
    int y = L.pad + (int)lround(f.y) * L.cellH - a->ch - 8;
    if (y < 2) y = 2;
    if (x + tw + 8 > L.width) x = L.width - tw - 12;
    fbRoundRect(fb, x - 5, y - 3, tw + 10, a->ch + 6, 4, 0x05120f, 0.90, true);
    fbRoundRect(fb, x - 5, y - 3, tw + 10, a->ch + 6, 4, 0x2dbeba, 0.70, false);
    fbText(fb, x, y, s, satToneOf(f.satiety), *a, 1.0);
    return;
  }
}

void drawOverlay(FrameBuffer& fb) {
  drawTag(fb);
  if (MENU.open) drawMenu(fb);
  if (g_helpOpen) drawHelp(fb);
  if (g_statusOpen) drawStatus(fb);
}

bool menuHitPanel(double px, double py) {
  if (!MENU.open) return false;
  Rect p = panelRect(menuWidth(), menuHeight());
  return px >= p.x && py >= p.y && px < p.x + p.w && py < p.y + p.h;
}

// 测试用：给出某个菜单项所在行的中心点（客户端像素）。找不到返回 false。
bool menuRowCenter(int id, double* cx, double* cy) {
  Rect p = panelRect(menuWidth(), menuHeight());
  std::vector<Row> rows;
  buildRows(rows, p);
  for (const Row& r : rows) {
    if (r.kind == R_SEP || r.id != id) continue;
    if (cx) *cx = r.r.x + r.r.w / 2.0;
    if (cy) *cy = r.r.y + r.r.h / 2.0;
    return true;
  }
  return false;
}

// 测试用：尺寸行第 k 个圆点的中心
bool menuDotCenter(int k, double* cx, double* cy) {
  Rect p = panelRect(menuWidth(), menuHeight());
  std::vector<Row> rows;
  buildRows(rows, p);
  for (const Row& r : rows) {
    if (r.kind != R_INLINE) continue;
    int base = r.r.x + r.r.w - menuPad() - (3 * dotSize() + 2 * dotGap());
    int dy = r.r.y + (rowH() - dotSize()) / 2;
    if (cx) *cx = base + dotX(k) + dotSize() / 2.0;
    if (cy) *cy = dy + dotSize() / 2.0;
    return true;
  }
  return false;
}

// ---------------------------------------------------------------- 几何自检
int menuSelfTest() {
  int pass = 0, fail = 0;
  auto check = [&](bool ok, const char* what, const char* detail) {
    if (ok) { pass++; printf("  ok   %s\n", what); return 0; }
    fail++;
    printf("  FAIL %s  [%s]\n", what, detail);
    return 0;
  };

  const wchar_t* names[3] = {L"small", L"medium", L"large"};
  int savedSize = M.sizeIdx;
  for (int sz = 0; sz < 3; ++sz) {
    L = layoutFor(names[sz]);
    M.sizeIdx = sz;
    g_menuFont = 0; g_menuFontCachedForSize = -1;  // 强制重算
    MENU.open = true;
    MENU.hover = -1;
    MENU.hoverSub = -1;
    Geom g = geom();
    Rect p = panelRect(menuWidth(), menuHeight());
    std::vector<Row> rows;
    buildRows(rows, p);
    printf("\n[%ls] 画布 %dx%d  面板 %d,%d %dx%d  字号=%d\n", names[sz], L.width, L.height,
           p.x, p.y, p.w, p.h, menuFontSize());

    char detail[256];
    snprintf(detail, 256, "right=%d>W%d bottom=%d>H%d", p.x + p.w, L.width, p.y + p.h, L.height);
    check(p.x >= 0 && p.y >= 0 && p.x + p.w <= L.width && p.y + p.h <= L.height,
          "面板在窗口内", detail);

    for (int i = 0; i < (int)rows.size(); ++i) {
      const Row& r = rows[i];
      if (r.kind == R_SEP) continue;
      int cy = r.r.y + r.r.h / 2;
      if (r.kind == R_INLINE) {
        int base = r.r.x + r.r.w - menuPad() - (3 * dotSize() + 2 * dotGap());
        int dy = r.r.y + (rowH() - dotSize()) / 2;
        for (int k = 0; k < 3; ++k) {
          int sub = -1;
          int id = menuHit(base + dotX(k) + dotSize() / 2.0, dy + dotSize() / 2.0, &sub);
          snprintf(detail, 256, "row%d dot%d -> id=%d sub=%d", i, k, id, sub);
          check(id == MI_SIZE && sub == k, "尺寸行圆点命中", detail);
        }
        int sub = -1;
        int id = menuHit(r.r.x + 2, cy, &sub);
        snprintf(detail, 256, "row%d label -> id=%d sub=%d", i, id, sub);
        check(id == MI_SIZE && sub < 0, "尺寸行标签不触发选项", detail);
        continue;
      }
      for (int pass2 = 0; pass2 < 3; ++pass2) {
        double x = pass2 == 0 ? r.r.x + 2 : (pass2 == 1 ? r.r.x + r.r.w / 2.0 : r.r.x + r.r.w - 2);
        int sub = -1;
        int id = menuHit(x, cy, &sub);
        snprintf(detail, 256, "row%d (x=%.0f) -> id=%d expect %d", i, x, id, r.id);
        check(id == r.id, pass2 == 1 ? "行中心命中" : "行内左右边缘命中", detail);
      }
    }

    int sub = -1;
    int id = menuHit(p.x - 6, p.y + 4, &sub);
    snprintf(detail, 256, "id=%d", id);
    check(id == -1, "面板外不命中", detail);
  }

  M.sizeIdx = savedSize;
  L = layoutFor(savedSize == 0 ? L"small" : savedSize == 2 ? L"large" : L"medium");
  g_menuFont = 0; g_menuFontCachedForSize = -1;
  MENU.open = false;
  printf("\n菜单几何: %d 通过, %d 失败\n", pass, fail);
  return fail ? 1 : 0;
}
