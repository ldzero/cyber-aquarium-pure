// 右键菜单、鱼状态面板、用户手册：全部用位图字库画进帧缓冲，不用任何 GDI 控件。
// 菜单结构对齐 Electron 版 MENU_ITEMS（尺寸那一行是行内三选）。
#include "aq.h"

MenuState MENU;
bool g_helpOpen = false;
bool g_statusOpen = false;
bool g_wantQuit = false;
bool g_wantRelayout = false;

static const int FONT = 14;   // 菜单字号（像素）
static const int ROW_H = 25;
static const int SEP_H = 9;
static const int PAD = 10;
static const int DOT = 18;    // 尺寸选项圆点直径
static const int DOT_GAP = 8;

static std::u32string U32(const wchar_t* s) {
  std::u32string r;
  for (; *s; ++s) r.push_back((char32_t)(uint16_t)*s);
  return r;
}
static Atlas* at() { return propAtlas(FONT); }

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
  {R_SEP, 0, nullptr},
  {R_INLINE, MI_SIZE,     L"尺寸"},
  {R_SEP, 0, nullptr},
  {R_ACTION, MI_THEME,    L"主题设置"},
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

const wchar_t* menuLabel(int id) {
  for (int i = 0; i < ITEM_N; ++i) if (ITEMS[i].id == id) return ITEMS[i].text;
  return L"";
}

static const wchar_t* valueOf(int id) {
  switch (id) {
    case MI_THEME: return M.dark ? L"深色" : L"透明";
    case MI_SCANLINE: return M.scanline ? L"开" : L"关";
    case MI_PIXELFISH: return M.pixelFish ? L"像素" : L"字符";
    case MI_GLYPHMOTION: return M.glyphMotion ? L"开" : L"关";
    case MI_TOP: return M.alwaysOnTop ? L"开" : L"关";
    default: return L"";
  }
}

static int dotX(int i) { return i * (DOT + DOT_GAP); }

// 一行放不下时自动拆两列，避免菜单比窗口还高
struct Geom { int split; int colW; int gap; int w; int h; };

static int availH() {
  int top = L.pad + WATER_TOP * L.cellH + 6;
  return L.height - top - 8;
}
static int colH(int from, int to) {
  int h = 0;
  for (int i = from; i < to; ++i) h += ITEMS[i].kind == R_SEP ? SEP_H : ROW_H;
  return h + PAD * 2;
}

static Geom geom() {
  Atlas* a = at();
  int colW = 0;
  for (int i = 0; i < ITEM_N; ++i) {
    if (ITEMS[i].kind == R_SEP) continue;
    int lw = textWidth(U32(ITEMS[i].text), *a);
    if (ITEMS[i].kind == R_INLINE) colW = std::max(colW, lw + 30 + 3 * DOT + 2 * DOT_GAP);
    else colW = std::max(colW, (int)(lw + textWidth(U32(valueOf(ITEMS[i].id)), *a) + 40));
  }
  colW += PAD * 2;
  Geom g{0, colW, 0, colW, colH(0, ITEM_N)};
  if (g.h <= availH()) return g;
  // 找一处分隔行做断点，使两列高度尽量均衡
  int bestSplit = -1, bestMax = 1 << 30;
  for (int i = 1; i < ITEM_N; ++i) {
    if (ITEMS[i - 1].kind != R_SEP) continue;
    int hh = std::max(colH(0, i), colH(i, ITEM_N));
    if (hh < bestMax) { bestMax = hh; bestSplit = i; }
  }
  if (bestSplit > 0) {
    g.split = bestSplit;
    g.gap = 6;
    g.w = colW * 2 + g.gap;
    g.h = bestMax;
  }
  return g;
}

double menuWidth() { return geom().w; }
double menuHeight() { return geom().h; }

static Rect panelRect(double w, double h) {
  int W = (int)w, H = (int)h;
  int x = L.width - W - 8;
  int y = L.pad + WATER_TOP * L.cellH + 6;
  if (y + H > L.height - 8) y = std::max(8, L.height - 8 - H);
  if (x < 6) x = 6;
  return Rect{x, y, W, H};
}

// 依次算出每一行的矩形（绘制与命中都用它，保证一致）
static void buildRows(std::vector<Row>& out, const Rect& p) {
  out.clear();
  Geom g = geom();
  int y = p.y + PAD;
  int col = 0;
  for (int i = 0; i < ITEM_N; ++i) {
    if (g.split > 0 && i == g.split) { col = 1; y = p.y + PAD; }
    Row r;
    r.kind = ITEMS[i].kind;
    r.id = ITEMS[i].id;
    int h = (r.kind == R_SEP) ? SEP_H : ROW_H;
    int cx = g.split > 0 ? p.x + 4 + col * (g.colW + g.gap) : p.x + 4;
    int cw = g.split > 0 ? g.colW - 8 : p.w - 8;
    r.r = Rect{cx, y, cw, h};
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
    if (py < r.r.y || py >= r.r.y + r.r.h) continue;
    if (r.kind == R_SEP) { MENU.hover = -1; MENU.hoverSub = -1; return -1; }
    MENU.hover = i;
    if (r.kind == R_INLINE) {
      int base = r.r.x + r.r.w - PAD - (3 * DOT + 2 * DOT_GAP);
      int dy = r.r.y + (ROW_H - DOT) / 2;
      for (int k = 0; k < 3; ++k) {
        int dx = base + dotX(k);
        double cx = dx + DOT / 2.0, cy = dy + DOT / 2.0;
        if ((px - cx) * (px - cx) + (py - cy) * (py - cy) <= (DOT / 2.0 + 2) * (DOT / 2.0 + 2)) {
          MENU.hoverSub = k;
          if (subOut) *subOut = k;
          return r.id;
        }
      }
      MENU.hoverSub = -1;
      return -1;
    }
    MENU.hoverSub = -1;
    return r.id;
  }
  MENU.hover = -1;
  MENU.hoverSub = -1;
  return -1;
}

void menuSetSize(int idx) {
  idx = std::max(0, std::min(2, idx));
  if (idx == M.sizeIdx) return;
  M.sizeIdx = idx;
  g_wantRelayout = true;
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
    case MI_THEME: M.dark = !M.dark; break;
    case MI_SCANLINE: M.scanline = !M.scanline; break;
    case MI_PIXELFISH: M.pixelFish = !M.pixelFish; break;
    case MI_GLYPHMOTION: M.glyphMotion = !M.glyphMotion; break;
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
      fbFillRect(fb, r.r.x + PAD, r.r.y + r.r.h / 2, r.r.w - PAD * 2, 1, 0x2dbeba, 0.30);
      continue;
    }
    int ty = r.r.y + (ROW_H - a->ch) / 2 + 1;
    if (MENU.hover == i) {
      fbFillRect(fb, r.r.x, r.r.y + 1, r.r.w, ROW_H - 2, 0x1a6f6f, 0.55);
      fbFillRect(fb, r.r.x, r.r.y + 1, 2, ROW_H - 2, 0x9cfffb, 0.95);
    }
    u32 lc = (r.id == MI_QUIT) ? 0xffb0a8 : ((MENU.hover == i) ? 0xe8fffc : 0x93dcd6);
    fbText(fb, r.r.x + PAD, ty, U32(ITEMS[i].text), lc, *a, 1.0);

    if (r.kind == R_INLINE) {
      int base = r.r.x + r.r.w - PAD - (3 * DOT + 2 * DOT_GAP);
      int dy = r.r.y + (ROW_H - DOT) / 2;
      static const wchar_t* NAMES[3] = {L"小", L"中", L"大"};
      for (int k = 0; k < 3; ++k) {
        int dx = base + dotX(k);
        bool on = (k == M.sizeIdx);
        bool hot = (MENU.hover == i && MENU.hoverSub == k);
        fbRoundRect(fb, dx, dy, DOT, DOT, 3, on ? 0x2dbeba : 0x1a4a4a, on ? 0.85 : 0.55, true);
        if (on) fbRoundRect(fb, dx, dy, DOT, DOT, 3, 0x9cfffb, hot ? 1.0 : 0.8, false);
        int tw = textWidth(U32(NAMES[k]), *a);
        fbText(fb, dx + (DOT - tw) / 2, dy + (DOT - a->ch) / 2 + 1, U32(NAMES[k]),
               on ? 0x06231f : 0x7fc4bf, *a, 1.0);
      }
    } else {
      std::u32string val = U32(valueOf(r.id));
      if (!val.empty()) {
        int vw = textWidth(val, *a);
        fbText(fb, r.r.x + r.r.w - PAD - vw, ty, val, 0xffe28a, *a, 0.95);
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

static void drawStatus(FrameBuffer& fb) {
  Atlas* a = at();
  int rows = statusPanelRows();
  int w = textWidth(U32(L"编号     品种     饥饿状态"), *a) + 40;
  int h = rows * 22 + PAD * 2;
  Rect r{(L.width - w) / 2, (L.height - h) / 2, w, h};
  if (r.y < 6) r.y = 6;
  drawPanel(fb, r);
  fbText(fb, r.x + PAD, r.y + PAD, U32(L"编号  品种  饱和度"), 0x9cfffb, *a, 1.0);
  fbFillRect(fb, r.x + PAD, r.y + PAD + 20, r.w - PAD * 2, 1, 0x2dbeba, 0.5);
  for (int i = 0; i < (int)M.fish.size(); ++i) {
    const Fish& f = M.fish[i];
    int y = r.y + PAD + 24 + i * 22;
    wchar_t id[16];
    swprintf(id, 16, L"%02d", f.id);
    fbText(fb, r.x + PAD, y, U32(id), 0x7fc4bf, *a, 1.0);
    fbText(fb, r.x + PAD + 42, y, U32(temperName(f.temper)), 0x9fe6e0, *a, 1.0);
    wchar_t sat[16];
    swprintf(sat, 16, L"%d%%", (int)lround(f.satiety));
    fbText(fb, r.x + r.w - PAD - textWidth(U32(sat), *a), y, U32(sat), satToneOf(f.satiety), *a, 1.0);
  }
  fbText(fb, r.x + PAD, r.y + h - PAD - 18, U32(L"右键或点击关闭"), 0x4f8f8b, *a, 1.0);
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
  int w = 0;
  for (int i = 0; i < HELP_N; ++i) w = std::max(w, textWidth(U32(HELP_LINES[i]), *a));
  int titleW = textWidth(U32(L"用户手册"), *a);
  w = std::max(w, titleW) + 44;
  int h = HELP_N * 22 + 60;
  Rect r{(L.width - w) / 2, (L.height - h) / 2, w, h};
  if (r.y < 6) r.y = 6;
  drawPanel(fb, r);
  fbText(fb, r.x + (r.w - titleW) / 2, r.y + 12, U32(L"用户手册"), 0xe8fffc, *a, 1.0);
  fbFillRect(fb, r.x + 16, r.y + 38, r.w - 32, 1, 0x2dbeba, 0.6);
  for (int i = 0; i < HELP_N; ++i)
    fbText(fb, r.x + 22, r.y + 46 + i * 22, U32(HELP_LINES[i]), 0x9fe6e0, *a, 0.95);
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
