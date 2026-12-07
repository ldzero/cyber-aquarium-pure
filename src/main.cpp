// 原生入口：无边框置顶分层窗口（逐像素 alpha）、15fps 固定步进、鼠标交互。
// 渲染完全走 32bpp 预乘帧缓冲 + UpdateLayeredWindow，不创建任何 GDI 控件。
#include "aq.h"
#include <windowsx.h>
#include <shellapi.h>

static HWND g_hwnd = nullptr;
static FrameBuffer g_fb;
static double g_qpf = 1000.0;
static double g_acc = 0;
static double g_last = 0;

// 拖拽状态
static bool g_down = false, g_dragging = false;
static bool g_downInMenu = false;   // 这一下按在菜单上：不许拖窗口
static POINT g_downPt = {0, 0};
static int g_winFromX = 0, g_winFromY = 0;
static POINT g_lastPt = {0, 0};
static bool g_trackingLeave = false;

// 帧内耗时统计（--profile 用）
static double g_paintMs = 0, g_presentMs = 0;
static int g_paintN = 0;
static int g_profileLeft = 0; // 剩余毫秒数，0 表示不统计

static double qnow() {
  LARGE_INTEGER t;
  QueryPerformanceCounter(&t);
  return (double)t.QuadPart;
}

static const wchar_t* sizeName(int i) {
  return i == 0 ? L"small" : (i == 2 ? L"large" : L"medium");
}

static void enableDpiAware() {
  HMODULE u = GetModuleHandleW(L"user32.dll");
  typedef BOOL(WINAPI * FnCtx)(void*);
  if (u) {
    FnCtx ctx = (FnCtx)GetProcAddress(u, "SetProcessDpiAwarenessContext");
    // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 == -4
    if (ctx && ctx((void*)(intptr_t)-4)) return;
  }
  typedef BOOL(WINAPI * FnAware)(void);
  if (u) {
    FnAware aw = (FnAware)GetProcAddress(u, "SetProcessDPIAware");
    if (aw) aw();
  }
}

// 根据系统 DPI 自动选初始尺寸档（只在首次启动、用户没手动选过时生效）。
// 高 DPI 屏（150%/200%）上小档字体会显得很小，自动抬一档。
static int autoSizeForDpi() {
  HDC dc = GetDC(nullptr);
  int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
  if (dc) ReleaseDC(nullptr, dc);
  if (dpi >= 144) return 2;   // 150%~200% DPI → large
  if (dpi >= 120) return 1;   // 125% DPI → medium
  return 0;                  // 100% DPI → small
}

static void relayout() {
  L = layoutFor(sizeName(M.sizeIdx));
  fbCreate(g_fb, L.width, L.height, nullptr);
  if (winX == INT32_MIN) {
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    winX = wa.right - L.width - 24;
    winY = wa.bottom - L.height - 24;
  }
}

static void present() {
  if (!g_hwnd) return;
  HDC sdc = GetDC(nullptr);
  POINT src = {0, 0}, dst = {winX, winY};
  SIZE sz = {L.width, L.height};
  BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
  UpdateLayeredWindow(g_hwnd, sdc, &dst, &sz, g_fb.dc, &src, 0, &bf, ULW_ALPHA);
  ReleaseDC(nullptr, sdc);
}


static void setTopmost() {
  if (!g_hwnd) return;
  static int applied = -1;
  int want = M.alwaysOnTop ? 1 : 0;
  if (applied == want) return;
  applied = want;
  SetWindowPos(g_hwnd, want ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
               SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

// 客户区像素 → 整数格坐标（与原版 cellAt 一致：floor）
static void toGrid(int mx, int my, int& gc, int& gr) {
  gc = (int)std::floor((mx - L.pad) / (double)L.cellW);
  gr = (int)std::floor((my - L.pad) / (double)L.cellH);
}
static bool inWater(int c, int r) {
  return c >= 0 && c < COLS && r >= WATER_TOP && r <= WATER_BOTTOM;
}

// ---------------------------------------------------------------- 窗口过程
static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_ERASEBKGND:
      return 1;

    case WM_MOUSEMOVE: {
      int mx = GET_X_LPARAM(lp), my = GET_Y_LPARAM(lp);
      int gc, gr;
      toGrid(mx, my, gc, gr);
      bool moved = (gc != (int)M.cursor.x) || (gr != (int)M.cursor.y);
      M.cursor.x = gc;
      M.cursor.y = gr;
      M.cursor.inside = inWater(gc, gr);
      if (moved) M.cursor.stamp = M.t;

      if (!g_trackingLeave) {
        TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, h, 0};
        TrackMouseEvent(&tme);
        g_trackingLeave = true;
      }
      if (MENU.open) {
        int sub = -1;
        menuHit(mx, my, &sub);
      }
      if (g_down && !g_downInMenu) {
        POINT cp;
        GetCursorPos(&cp);
        int dx = cp.x - g_downPt.x, dy = cp.y - g_downPt.y;
        if (!g_dragging && (abs(dx) > 5 || abs(dy) > 5)) g_dragging = true;
        if (g_dragging) {
          winX = g_winFromX + dx;
          winY = g_winFromY + dy;
          present();
        }
      }
      return 0;
    }

    case WM_MOUSELEAVE:
      g_trackingLeave = false;
      M.cursor.inside = false;
      return 0;

    case WM_LBUTTONDOWN: {
      SetCapture(h);
      g_down = true;
      g_dragging = false;
      g_downInMenu = menuHitPanel(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
      g_downPt.x = GET_X_LPARAM(lp);
      g_downPt.y = GET_Y_LPARAM(lp);
      ClientToScreen(h, &g_downPt);
      g_lastPt = g_downPt;
      g_winFromX = winX;
      g_winFromY = winY;
      return 0;
    }

    case WM_LBUTTONUP: {
      ReleaseCapture();
      bool wasDrag = g_dragging;
      g_down = false;
      g_dragging = false;
      g_downInMenu = false;
      int mx = GET_X_LPARAM(lp), my = GET_Y_LPARAM(lp);
      if (!wasDrag) {
        int gc, gr;
        toGrid(mx, my, gc, gr);
        if (MENU.open) {
          int sub = -1;
          int id = menuHit(mx, my, &sub);
          MENU.open = false;
          MENU.hover = -1;
          MENU.hoverSub = -1;
          if (id == MI_SIZE) { if (sub >= 0) menuSetSize(sub); }
          else if (id >= 0) menuInvoke(id);
        } else if (g_helpOpen) {
          g_helpOpen = false;
        } else if (g_statusOpen) {
          g_statusOpen = false;
        } else {
          clickAt(gc, gr);
        }
      }
      return 0;
    }

    case WM_RBUTTONUP: {
      if (g_helpOpen || g_statusOpen) {
        g_helpOpen = false;
        g_statusOpen = false;
        return 0;
      }
      if (MENU.open) {
        MENU.open = false;
        MENU.hover = -1;
        return 0;
      }
      int gc, gr;
      toGrid(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), gc, gr);
      // 右键一律开菜单：画布大部分是全透明的，鼠标只能落在鱼/气泡上
      // （分层窗口按 alpha 命中），「右键空白」几乎不发生 —— 若还要求点空白才开菜单，
      // 设置就永远打不开。压在鱼上时顺带浮出 SAT 标签，两个动作不冲突。
      if (Fish* f = fishAt(gc, gr)) {
        M.taggedFish = f->id;
        M.tagUntil = M.t + 4.0;
      }
      MENU.open = true;
      MENU.hover = -1;
      MENU.hoverSub = -1;
      MENU.openedAt = M.t;
      return 0;
    }

    case WM_TIMER: {
      double now = qnow();
      double dt = (now - g_last) / g_qpf;
      g_last = now;
      if (dt > 0.35) dt = 0.35; // 休眠/卡顿后不要一次跑太长
      g_acc += dt;

      if (MENU.open || g_helpOpen || g_statusOpen) {
        if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) {
          MENU.open = false;
          MENU.hover = -1;
          g_helpOpen = false;
          g_statusOpen = false;
        }
      }
      bool stepped = false;
      while (g_acc >= FRAME_MS / 1000.0) {
        simStep(FRAME_MS / 1000.0);
        g_acc -= FRAME_MS / 1000.0;
        stepped = true;
      }
      if (g_wantQuit) {
        DestroyWindow(h);
        return 0;
      }
      if (g_wantRelayout) {
        g_wantRelayout = false;
        relayout();
        stepped = true;
      }
      setTopmost();
      // 只在真正推进了模拟帧时才重绘：定时器 8ms 一跳，画面仍是 15fps
      if (stepped) {
        if (g_profileLeft > 0) {
          double a = qnow();
          paint(g_fb);
          double b = qnow();
          present();
          double c = qnow();
          g_paintMs += (b - a) * 1000.0 / g_qpf;
          g_presentMs += (c - b) * 1000.0 / g_qpf;
          g_paintN++;
          g_profileLeft -= (int)FRAME_MS;
          if (g_profileLeft <= 0) {
            printf("帧数 %d\n", g_paintN);
            printf("paint(纯软件合成)   %.3f ms/帧\n", g_paintMs / g_paintN);
            printf("present(UWL 提交)   %.3f ms/帧\n", g_presentMs / g_paintN);
            printf("合计                %.3f ms/帧\n", (g_paintMs + g_presentMs) / g_paintN);
            printf("每秒 CPU ≈ %.1f%% 单核（15fps 折算）\n",
                   100.0 * 15 * (g_paintMs + g_presentMs) / g_paintN / 1000.0);
            fflush(stdout);
            DestroyWindow(h);
          }
        } else {
          paint(g_fb);
          present();
        }
      }
      return 0;
    }

    case WM_DESTROY:
      stateSave();
      KillTimer(h, 1);
      fontShutdown();
      fbDestroy(g_fb);
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(h, msg, wp, lp);
}

static bool createWindow(bool show = true) {
  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = WndProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = L"CyberAquariumNative";
  if (!RegisterClassExW(&wc)) return false;

  DWORD ex = WS_EX_LAYERED | WS_EX_TOOLWINDOW | (M.alwaysOnTop ? WS_EX_TOPMOST : 0);
  g_hwnd = CreateWindowExW(ex, wc.lpszClassName, L"赛博鱼缸", WS_POPUP,
                           winX, winY, L.width, L.height, nullptr, nullptr,
                           wc.hInstance, nullptr);
  if (!g_hwnd) return false;
  if (show) {
    ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
    present();
  }
  return true;
}

// 把存档改道到临时文件：自检/点击测试会写存档，不能污染用户真正的鱼缸状态
static std::wstring useTempState(const wchar_t* tag) {
  wchar_t dir[MAX_PATH] = {};
  GetTempPathW(MAX_PATH, dir);
  std::wstring path = std::wstring(dir) + L"cyber-aquarium-" + tag + L".txt";
  _wputenv_s(L"CYBER_AQUARIUM_STATE", path.c_str());
  DeleteFileW(path.c_str());
  return path;
}

// ---------------------------------------------------------------- 点击链路测试
// 不靠肉眼：直接往窗口过程灌鼠标消息，检查「点设置项 → 状态真的变了」。
// 这条链路（坐标 → menuHit → menuInvoke → 下一帧重绘）是唯一没法用
// 纯逻辑测试覆盖的一段，而它恰好是「设置点了没反应」的发生地。
static void clickAt2(HWND h, int x, int y, bool right) {
  LPARAM pt = MAKELPARAM(x, y);
  if (right) {
    SendMessageW(h, WM_RBUTTONUP, 0, pt);
  } else {
    SendMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON, pt);
    SendMessageW(h, WM_LBUTTONUP, 0, pt);
  }
}

static uint64_t fbHash(const FrameBuffer& fb) {
  uint64_t h = 1469598103934665603ull;
  for (size_t i = 0; i < (size_t)fb.w * fb.h; ++i) { h ^= fb.px[i]; h *= 1099511628211ull; }
  return h;
}

static int runClickTest() {
  std::wstring tmpState = useTempState(L"clicktest");
  int pass = 0, fail = 0;
  auto check = [&](bool ok, const char* what) {
    if (ok) { pass++; printf("  ok   %s\n", what); }
    else { fail++; printf("  FAIL %s\n", what); }
  };
  simInit(true);
  relayout();
  if (!createWindow(false)) { printf("建窗口失败\n"); return 1; }

  struct Toggle { int id; bool* field; const char* name; };
  bool d0 = M.dark, s0 = M.scanline, p0 = M.pixelFish, g0 = M.glyphMotion, t0 = M.alwaysOnTop;
  Toggle toggles[] = {
    {MI_SCANLINE,    &M.scanline,   "扫描线"},
    {MI_PIXELFISH,   &M.pixelFish,  "像素鱼"},
    {MI_GLYPHMOTION, &M.glyphMotion,"符号鱼动态"},
    {MI_TOP,         &M.alwaysOnTop,"总在最前"},
  };
  for (const Toggle& tg : toggles) {
    // 每轮都从同一个基线出发（互斥开关会顺手改别的字段）
    M.dark = d0; M.scanline = s0; M.pixelFish = p0; M.glyphMotion = g0; M.alwaysOnTop = t0;
    double cx = 0, cy = 0;
    bool found = menuRowCenter(tg.id, &cx, &cy);
    bool before = *tg.field;
    paint(g_fb);
    uint64_t h0 = fbHash(g_fb);              // 关掉菜单后的画面基线
    clickAt2(g_hwnd, 2, 2, true);            // 右键空白：开菜单
    bool opened = MENU.open && found;
    clickAt2(g_hwnd, (int)cx, (int)cy, false); // 左键点该项
    bool flipped = (*tg.field != before);
    char msg[128];
    snprintf(msg, 128, "%s 点一下就切换", tg.name);
    check(opened && flipped && !MENU.open, msg);
    if (tg.id != MI_TOP) {                   // 置顶只改 Z 序，画面本来就该一模一样
      paint(g_fb);
      snprintf(msg, 128, "%s 切换后画面真的变了", tg.name);
      check(fbHash(g_fb) != h0, msg);
    }
    paint(g_fb);
  }
  M.dark = d0; M.scanline = s0; M.pixelFish = p0; M.glyphMotion = g0; M.alwaysOnTop = t0;

  // 背景三档：深色(0) → 玻璃(1) → 全透明(2) → 深色(0)。
  // 不走上面的通用 Toggle 表 —— 它是循环切换，不是翻转单个 bool。
  {
    int bgSaved = M.bgMode;
    for (int round = 0; round < 3; ++round) {
      double cx = 0, cy = 0;
      M.bgMode = round; M.dark = (round != 2);   // 从第 round 档出发
      bool found = menuRowCenter(MI_BGMODE, &cx, &cy);
      int before = M.bgMode;
      paint(g_fb);
      uint64_t h0 = fbHash(g_fb);
      clickAt2(g_hwnd, 2, 2, true);
      bool opened = MENU.open && found;
      clickAt2(g_hwnd, (int)cx, (int)cy, false);
      int expect = (before + 1) % 3;
      char msg[128];
      snprintf(msg, 128, "背景档 %d→%d 点一下就切", before, M.bgMode);
      check(opened && M.bgMode == expect && M.dark == (M.bgMode != 2) && !MENU.open, msg);
      paint(g_fb);
      snprintf(msg, 128, "背景档 %d 切换后画面真的变了", before);
      check(fbHash(g_fb) != h0, msg);   // 玻璃 vs 深色 alpha 不同，全透明 vs 深色有无底板，hash 必然不同
      paint(g_fb);
    }
    M.bgMode = bgSaved; M.dark = (M.bgMode != 2);
  }

  // 尺寸：点「大」的圆点，应改档位并请求重排
  {
    double cx = 0, cy = 0;
    M.sizeIdx = 0;
    relayout();
    bool found = menuDotCenter(2, &cx, &cy);
    clickAt2(g_hwnd, 2, 2, true);
    clickAt2(g_hwnd, (int)cx, (int)cy, false);
    check(found && M.sizeIdx == 2 && g_wantRelayout, "尺寸圆点：点一下就换档");
    g_wantRelayout = false;
    relayout();
    check(L.width == layoutFor(L"large").width, "换档后画布尺寸跟着变");
  }

  // 点尺寸行的文字（不是圆点）不该改档位
  {
    double cx = 0, cy = 0;
    M.sizeIdx = 1;
    relayout();
    menuRowCenter(MI_SIZE, &cx, &cy);
    clickAt2(g_hwnd, 2, 2, true);
    clickAt2(g_hwnd, (int)(cx - 30), (int)cy, false);
    check(M.sizeIdx == 1, "尺寸行文字不误触发");
  }

  // 在菜单里按下后手一抖，不能变成「拖窗口」，点击也不能被吃掉
  {
    double cx = 0, cy = 0;
    M.dark = d0;
    clickAt2(g_hwnd, 2, 2, true);
    menuRowCenter(MI_BGMODE, &cx, &cy);
    int wx0 = winX, wy0 = winY;
    SendMessageW(g_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((int)cx, (int)cy));
    for (int i = 1; i <= 3; ++i)
      SendMessageW(g_hwnd, WM_MOUSEMOVE, MK_LBUTTON,
                   MAKELPARAM((int)cx + i * 4, (int)cy + i * 2));
    check(!g_dragging && winX == wx0 && winY == wy0, "菜单里按下手抖不拖窗口");
    SendMessageW(g_hwnd, WM_LBUTTONUP, 0, MAKELPARAM((int)cx, (int)cy));
    check(!MENU.open && M.dark != d0, "手抖之后设置项照样生效");
    M.dark = d0;
  }

  // 菜单关着时，普通点击照常生效（拖拽抑制不能波及到水面/鱼）
  {
    size_t p0 = M.pellets.size();
    MENU.open = false;
    int x = L.pad + 20 * L.cellW;
    int y = L.pad + WATER_TOP * L.cellH + 2;
    clickAt2(g_hwnd, x, y, false);
    check(M.pellets.size() > p0, "点水面照常撒鱼食");
  }

  // 菜单打开时能画出来，且不再点错项
  {
    MENU.open = true;
    paint(g_fb);
    check(g_fb.px != nullptr, "菜单可绘制");
    MENU.open = false;
  }

  M.dark = d0; M.scanline = s0; M.pixelFish = p0; M.glyphMotion = g0; M.alwaysOnTop = t0;
  DestroyWindow(g_hwnd);
  g_hwnd = nullptr;
  printf("\n点击链路: %d 通过, %d 失败\n", pass, fail);
  DeleteFileW(tmpState.c_str());
  return fail ? 1 : 0;
}

// ---------------------------------------------------------------- 自检 / 基准 / 截图
static int runSelfTest(bool glyphMode) {
  int pass = 0, fail = 0;
  auto check = [&](bool ok, const char* what) {
    if (ok) { pass++; printf("  ok   %s\n", what); }
    else { fail++; printf("  FAIL %s\n", what); }
  };

  simInit(true);
  // 符号鱼模式下把画法也跑一遍：自检里的 paint() 会走逐字变换那条路
  renderModeSet(glyphMode ? 2 : 1);
  check(M.fish.size() == 4, "初始 4 条鱼（品种各异）");

  double sat0 = M.fish[0].satiety;
  size_t pf0 = M.pellets.size();
  feedAt(20, 3);
  check(M.pellets.size() > pf0 && M.feeds == 1, "喂食生成鱼食");
  for (int i = 0; i < 200; ++i) simStep(FRAME_MS / 1000.0);
  check(M.fish[0].satiety >= sat0 - 1.0, "吃食后饥饿不下降");

  // 追食闭环：鱼食落在鱼身中段、还偏下一点（嘴不会正好对着）。旧逻辑拿嘴算方向
  // 又拿嘴算位移，这种位置会左右抖着永远咬不到，这条断言就是防它复发。
  // 只留一条鱼，免得同伴抢食让结果不稳定。
  {
    std::vector<Fish> saved = M.fish;
    M.fish.clear();
    Fish fe = saved[0];
    fe.x = 20; fe.y = 8; fe.dir = 1; fe.gFace = 1;
    fe.mode = F_CRUISE; fe.modeT = 5;
    fe.satiety = 20; fe.restT = 0; fe.scare = 0;
    fe.falling = false; fe.returning = false; fe.bumpT = 0; fe.petT = 0;
    M.fish.push_back(fe);
    M.pellets.clear();
    spawnPellet(fe.x + fe.len * 0.5, fe.y + 1.5);
    double satEat = fe.satiety;
    for (int i = 0; i < 90; ++i) simStep(FRAME_MS / 1000.0);
    check(M.pellets.empty() && M.fish[0].satiety > satEat, "能吃掉落在身上/身下的鱼食");
    M.fish = saved;
  }

  // 群游：直接测 boids 的力，不测「鱼有没有游过去」。
  // 转向被限制在 89°/秒，两条鱼要真的并到一处至少得跑两三秒，而这个断言只有 150 帧；
  // 更要紧的是：那种写法的失败原因是「转向速率」而不是「群游」，测出来的东西是错的
  // （旧版断言的是「每帧全量改写航点」，改任何实现都会挂，已经踩过一次）。
  // 初距取 11 格：舒适带是 个人空间(~7.5 格) < d < 感知半径(13)，落在带内才有聚合。
  {
    std::vector<Fish> saved = M.fish;
    bool curIn = M.cursor.inside;
    M.cursor.inside = false;
    M.fish.clear();
    Fish a = saved[0];
    a.x = 24; a.y = 10; a.dir = 1; a.mode = F_CRUISE; a.modeT = 99;
    a.scare = 0; a.petT = 0; a.falling = false; a.returning = false; a.bumpT = 0;
    a.satiety = 90; a.restT = 0;
    a.vx = 1.0; a.vy = 0.0;
    Fish b = a;
    b.x = 35; b.dir = -1;
    M.fish.push_back(a);
    M.fish.push_back(b);
    M.pellets.clear();

    double fx = 0, fy = 0;
    flockForce(M.fish[0], fx, fy);
    check(fx > 0.15, "群游会把鱼往同伴那一侧拉");

    // 反向：同伴挪到感知半径之外，三条力应当全部归零。
    // 这一条防的是「半径判断被写坏」——比如把 continue 挪到累加之后，
    // 远处同伴仍然会把鱼拽过去，表现为整缸鱼莫名其妙朝一个方向汇聚。
    b.x = 24 + FLOCK_RADIUS + 8;
    M.fish[1] = b;
    flockForce(M.fish[0], fx, fy);
    check(std::fabs(fx) < 0.02 && std::fabs(fy) < 0.02, "超出感知半径后不再理会同伴");

    // 反向：两条鱼都睡着时必须也能分开。
    // 早先 stepBumps 里有一句 if (as && bs) continue，完全跳过 —— 睡着不动的重叠
    // 是画面上最扎眼的一种，实测占了全部重叠的四分之一。这里直接把两条重叠的鱼
    // 都设成睡眠态，只跑分离、不跑行为，验证它们确实会挪开。
    {
      std::vector<Fish> keep = M.fish;
      M.fish.clear();
      Fish s1 = saved[0], s2 = saved[0];
      s1.x = 24; s1.y = 10; s1.mode = F_SLEEP;
      s2.x = 24; s2.y = 10; s2.mode = F_SLEEP;
      s1.dying = s2.dying = 0;
      s1.dead = s2.dead = false;
      s1.falling = s2.falling = false;
      s1.returning = s2.returning = false;
      M.fish.push_back(s1);
      M.fish.push_back(s2);
      for (int i = 0; i < 40; ++i) separateFish(FRAME_MS / 1000.0, 1.0);
      double dEnd = std::fabs(M.fish[0].x - M.fish[1].x) + std::fabs(M.fish[0].y - M.fish[1].y);
      // 分离的目标是「刚好不重叠」：竖直判据 minY = 1.30 行，所以总位移到 1.3 就停。
      // 断言取 1.0，只要确实推开了即可，不必要求推开更多。
      check(dEnd > 1.0, "两条睡着的鱼也会被分开，不会叠在一处");
      M.fish = keep;
    }
    M.cursor.inside = curIn;
    M.fish = saved;
  }

  // 惊吓
  double x0 = M.fish[0].x;
  scareFish(M.fish[0]);
  for (int i = 0; i < 12; ++i) simStep(FRAME_MS / 1000.0);
  check(std::fabs(M.fish[0].x - x0) > 1.0, "受惊后位移");

  // 炸群：惊吓要传染给附近同伴（延迟一小会儿再炸）
  if (M.fish.size() >= 2) {
    for (Fish& fi : M.fish) { fi.scare = 0; fi.scareDelay = 0; fi.scareDir = 0; fi.scareDirY = 0; }
    Fish& a = M.fish[0];
    Fish& b = M.fish[1];
    a.x = 20; a.y = 10; a.mode = F_CRUISE; a.modeT = 3;
    b.x = 25; b.y = 10.5; b.mode = F_CRUISE; b.modeT = 3;
    M.cursor.inside = false;
    scareFish(a);
    bool queued = b.scareDelay > 0;
    for (int i = 0; i < 8; ++i) simStep(FRAME_MS / 1000.0);
    // 用下标重新取：繁殖可能让 M.fish 扩容，之前的引用会失效
    bool reacted = M.fish.size() >= 2 && (M.fish[1].scare > 0 || M.fish[1].scareDelay > 0);
    check(queued && reacted, "受惊会传染给附近同伴");
  }

  // 软分离：完全重叠的两条鱼会被上下推开，不再穿模
  if (M.fish.size() >= 2) {
    M.pellets.clear(); // 避免追食把鱼带走，干扰这条断言
    Fish& a = M.fish[0];
    Fish& b = M.fish[1];
    for (Fish& fi : M.fish) {
      fi.scare = 0; fi.scareDelay = 0; fi.petT = 0; fi.bumpT = 0;
      fi.falling = false; fi.returning = false;
    }
    a.x = 20; a.y = 10; a.mode = F_IDLE; a.modeT = 5;
    b.x = 22; b.y = 10; b.mode = F_IDLE; b.modeT = 5;
    // 固定悬停相位，否则这条断言靠运气过。
    // idle 状态下鱼会按 seed 做正弦漂移（每秒最多 0.55 格），而软分离在 10 帧里
    // 只推得开 0.3 格出头 —— 两条鱼正好同向漂的时候，漂移把分离效果抵掉一半，
    // 总增量就卡在 0.8 这条线上下。seed 差 π 让两者相位相反，漂移必定互相拉开，
    // 这时候测出来的才是「分离」本身，而不是随机漂移的巧合。
    a.seed = 0.0;
    b.seed = 3.14159265;
    M.cursor.inside = false;
    double d0 = std::fabs(a.y - b.y) + std::fabs(a.x - b.x);
    for (int i = 0; i < 10; ++i) simStep(FRAME_MS / 1000.0);
    double d1 = std::fabs(M.fish[0].y - M.fish[1].y) + std::fabs(M.fish[0].x - M.fish[1].x);
    check(d1 > d0 + 0.8, "重叠的鱼会被软分离推开");
  }

  // 换水
  pourAll();
  check(M.fish[0].falling, "换水后鱼下落");
  for (int i = 0; i < 120; ++i) simStep(FRAME_MS / 1000.0);
  check(!M.fish[0].falling, "鱼落回水中");

  // 抚摸：光标压在鱼身上不动
  M.cursor.inside = true;
  M.cursor.stamp = M.t;
  {
    Fish& f0 = M.fish[0];
    f0.satiety = 90;
    f0.petCool = 0;
    f0.mode = F_CRUISE;
    f0.modeT = 5;
  }
  int hearts0 = M.pets;
  for (int i = 0; i < 90; ++i) {
    if (M.fish.empty()) break;
    // 每帧重新取引用：繁殖会让 M.fish 扩容，长期持有的引用会失效
    const Fish& ft = M.fish[0];
    M.cursor.x = (int)lround(ft.x + ft.len / 2.0);
    M.cursor.y = (int)lround(ft.y);
    M.cursor.stamp = M.t; // 静止
    simStep(FRAME_MS / 1000.0);
  }
  // 爱心 1.15 秒就飘散，所以看累计数而不是当前数组长度
  check(M.pets > hearts0, "抚摸出爱心");
  check(!M.fish.empty() && M.fish[0].petCool > 0, "摸满 2.5 秒后进冷却");

  // 边界与数值
  for (int i = 0; i < 900; ++i) simStep(FRAME_MS / 1000.0);
  bool bounds = true, sane = true;
  for (const Fish& fi : M.fish) {
    if (fi.x < -40 || fi.x > COLS + 40) bounds = false;
    if (fi.satiety < 0 || fi.satiety > 100) sane = false;
  }
  check(bounds, "鱼坐标未逃逸");
  check(sane, "饥饿值在 0~100");

  // 渲染：只画鱼（唯一模式）。必须「有鱼」——画面里至少有像素亮起来。
  relayout();
  auto litPixels = [&]() {
    int n = 0;
    for (size_t i = 0; i < (size_t)g_fb.w * g_fb.h; ++i)
      if ((g_fb.px[i] >> 24) & 0xFF) ++n;
    return n;
  };
  paint(g_fb);
  int litPure = litPixels();
  check(g_fb.px != nullptr && litPure > 0, "纯净画面画得出鱼");

  // ---- 生命周期：成长 → 衰老濒死 → 死亡碎片 → 落地淡出；三档死亡规则
  {
    std::vector<Fish> saved = M.fish;
    int savedRule = M.deathRule;
    M.fish.clear();
    M.deathGlyphs.clear();
    M.pellets.clear();
    M.cursor.inside = false;

    Fish baby = saved[0];
    baby.x = 20; baby.y = 9;
    baby.growth = 0; baby.age = 0;
    baby.dying = 0; baby.dead = false;
    baby.scare = 0; baby.falling = false; baby.returning = false;
    M.deathRule = DR_OLD;
    M.fish.push_back(baby);
    double g0 = M.fish[0].growth;
    for (int i = 0; i < 60; ++i) simStep(FRAME_MS / 1000.0);
    check(M.fish.size() == 1 && M.fish[0].growth > g0, "幼鱼会慢慢长大");

    // 到寿：先进入濒死，再变成符号碎片
    M.fish[0].age = M.fish[0].lifespan + 1;
    simStep(FRAME_MS / 1000.0);
    check(M.fish.size() == 1 && M.fish[0].dying > 0, "到寿的鱼进入濒死");
    size_t glyphs0 = M.deathGlyphs.size();
    int guard = 0;
    while (!M.fish.empty() && guard++ < 300) simStep(FRAME_MS / 1000.0);
    check(M.fish.empty(), "濒死结束后鱼被移除");
    check(M.deathGlyphs.size() > glyphs0, "死后鱼身拆成符号碎片");
    bool landed = false;
    for (int i = 0; i < 120 && !landed; ++i) {
      simStep(FRAME_MS / 1000.0);
      for (const DeathGlyph& d : M.deathGlyphs) if (d.landed) landed = true;
    }
    check(landed, "碎片会落到缸底");
    for (int i = 0; i < 900; ++i) simStep(FRAME_MS / 1000.0);
    check(M.deathGlyphs.empty(), "落地后碎片淡出消失");

    // 不死亡档：只衰老，不会进入濒死
    M.deathRule = DR_NONE;
    Fish old = saved[0];
    old.age = old.lifespan + 5; old.dying = 0; old.dead = false;
    M.fish.clear();
    M.fish.push_back(old);
    for (int i = 0; i < 30; ++i) simStep(FRAME_MS / 1000.0);
    check(M.fish.size() == 1 && M.fish[0].dying <= 0, "不死亡档只衰老不死亡");

    M.deathRule = savedRule;
    M.fish = saved;
    M.deathGlyphs.clear();
  }

  // ---- 繁殖：跨品种可配对、幼鱼出生、亲密度不靠抚摸也会自然增长
  {
    std::vector<Fish> saved = M.fish;
    int savedRule = M.deathRule;
    M.deathRule = DR_NONE;
    M.pellets.clear();
    M.deathGlyphs.clear();
    M.cursor.inside = false;

    Fish a = saved[0];
    Fish b = saved[0];
    for (const Fish& s : saved) if (s.temper != a.temper) { b = s; break; }
    if (b.temper == a.temper) {
      // 兜底：从品种表里找一种不同性格的鱼，确保测试的是「跨品种」
      for (const SpeciesDef& s : SPECIES) {
        if (s.temper != a.temper) {
          b.temper = (Temper)s.temper;
          b.len = s.bodyLen;
          for (int k = 0; k < b.len; ++k) b.body[k] = s.body[k];
          break;
        }
      }
    }
    auto prime = [](Fish& f, double x) {
      f.x = x; f.y = 10;
      f.growth = 1; f.mood = 80; f.satiety = 60; f.affinity = 60;
      f.age = 0; f.lifespan = 99999; f.reproduceCd = 0;
      f.dying = 0; f.dead = false; f.scare = 0; f.scareDelay = 0;
      f.petT = 0; f.falling = false; f.returning = false;
      f.mode = F_IDLE; f.modeT = 5;
    };
    prime(a, 20);
    prime(b, 22);
    M.fish.clear();
    M.fish.push_back(a);
    M.fish.push_back(b);
    M.breedCd = 0; // 清掉前面长时间模拟留下的全局繁殖间隔
    size_t before = M.fish.size();
    for (int i = 0; i < 60 && M.fish.size() == before; ++i) simStep(FRAME_MS / 1000.0);
    check(M.fish.size() > before, "两条成鱼会繁殖（允许跨品种）");
    if (M.fish.size() > before) check(M.fish[before].growth < 0.1, "新生鱼是幼鱼");

    // 亲密度自然增长：不喂食、不抚摸，10 秒也该涨
    Fish solo = a;
    solo.affinity = 10;
    solo.satiety = 50;
    solo.reproduceCd = 0;
    M.fish.clear();
    M.fish.push_back(solo);
    for (int i = 0; i < 150; ++i) simStep(FRAME_MS / 1000.0);
    check(!M.fish.empty() && M.fish[0].affinity > 10.2, "亲密度会自然增长");

    // 繁殖上限：4 条成鱼反复满足条件，10 分钟内数量不应超过自然繁殖上限
    M.fish.clear();
    for (int i = 0; i < 4; ++i) {
      Fish f = (i % 2 == 0) ? a : b;
      prime(f, 18.0 + i * 2.0);
      f.id = i + 1;
      M.fish.push_back(f);
    }
    M.breedCd = 0;
    int maxN = (int)M.fish.size();
    for (int i = 0; i < 9000; ++i) {
      simStep(FRAME_MS / 1000.0);
      maxN = std::max(maxN, (int)M.fish.size());
    }
    check(maxN > 4, "条件合适时仍会繁殖");
    check(maxN <= FISH_BREED_MAX, "自然繁殖不超过 6 条");

    M.deathRule = savedRule;
    M.fish = saved;
  }

  // 字形烘焙：UI 文字走比例字体（propAtlas，格宽为 0），鱼身走等宽字体（atlasFor）。
  // 这两条路都得真的烘出墨迹。曾经有一版把 propAtlas 的 cw=0 当成非法值直接返回
  // 空指针，菜单/帮助/状态栏一个字都画不出来，而 --menutest 只量几何，完全测不出来。
  {
    const char32_t probes[] = {U'A', U'0', U'(', U'\u4E2D', U'\u67E5'}; // 含两个中文
    int missing = 0;
    auto covered = [](const Glyph* gl) {
      long sum = 0;
      if (gl)
        for (unsigned char v : gl->a) sum += v;
      return sum > 0;
    };
    for (int sz : {11, 13, 16})
      for (char32_t cp : probes)
        if (!covered(propAtlas(sz)->get(cp))) ++missing;
    for (char32_t cp : probes)
      if (!covered(atlasFor(10, 19)->get(cp))) ++missing;
    check(missing == 0, "菜单与鱼身的字形都能烘出墨迹");
  }

  printf("\n自检结果: %d 通过, %d 失败\n", pass, fail);
  return fail ? 1 : 0;
}

static int runBench(int fishCount) {
  simInit(true);
  while ((int)M.fish.size() < fishCount) addFish(-1, rnd(40, 90));
  relayout();
  const int N = 400;
  double outPaint[3] = {0, 0, 0};
  const char* names[3] = {"网格字符", "像素鱼", "符号动态"};
  for (int mode = 0; mode < 3; ++mode) {
    // 三档画法都跑在同一个画面上（只有鱼），差别只在「身体怎么画」
    renderModeSet(mode);   // 0 网格 / 1 像素 / 2 符号
    for (int i = 0; i < 30; ++i) { simStep(FRAME_MS / 1000.0); paint(g_fb); } // 预热
    double stepSum = 0, paintSum = 0;
    for (int i = 0; i < N; ++i) {
      double a = qnow();
      simStep(FRAME_MS / 1000.0);
      double b = qnow();
      paint(g_fb);
      double c = qnow();
      stepSum += (b - a) * 1000.0 / g_qpf;
      paintSum += (c - b) * 1000.0 / g_qpf;
      if (i % 90 == 0) feedAt(rnd(8, COLS - 8), WATER_TOP + 1);
    }
    outPaint[mode] = paintSum / N;
    printf("%s  绘制 %.3f ms/帧  模拟 %.3f ms/帧\n", names[mode], paintSum / N, stepSum / N);
  }
  printf("网格 %dx%d  画布 %dx%d  %d 帧\n", COLS, ROWS, L.width, L.height, N);
  for (int m = 1; m < 3; ++m)
    printf("%s相对网格字符：%+.1f%%\n", names[m], 100.0 * (outPaint[m] - outPaint[0]) / std::max(0.001, outPaint[0]));
  printf("15fps 预算 66.7ms 下最重的一档占 %.1f%%\n",
         100.0 * std::max({outPaint[0], outPaint[1], outPaint[2]}) / FRAME_MS);
  return 0;
}

// 存档往返：写盘后重新按存档初始化，检查关键字段是否保住
static int runStateTest() {
  std::wstring tmpState = useTempState(L"statetest");
  int pass = 0, fail = 0;
  auto check = [&](bool ok, const char* what) {
    if (ok) { pass++; printf("  ok   %s\n", what); }
    else { fail++; printf("  FAIL %s\n", what); }
  };
  simInit(true);
  addFish(T_SHY, 12.5);
  M.sizeIdx = 2;
  M.dark = true;
  M.scanline = true;
  M.deathRule = DR_OLD;
  winX = 123;
  winY = 456;
  int n0 = (int)M.fish.size();
  int firstId = M.fish.empty() ? -1 : M.fish[0].id;
  if (!M.fish.empty()) {
    M.fish[0].age = 123.5;
    M.fish[0].lifespan = 777.0;
    M.fish[0].growth = 0.5;
    M.fish[0].mood = 44.0;
    M.fish[0].affinity = 66.0;
  }
  // 模拟「配置改过、存档里还是旧鱼身」：把 body 改脏再存。读档后鱼身必须按品种表
  // 重建，否则画面上显示的符号会和 species.json 对不上。
  for (Fish& fi : M.fish)
    for (int i = 0; i < fi.len; ++i) fi.body[i] = U'#';
  stateSave();

  simInit(false); // 只从存档恢复
  check((int)M.fish.size() == n0, "鱼数量恢复");
  check(M.sizeIdx == 2, "尺寸恢复");
  check(M.dark && M.scanline, "主题与效果恢复");
  check(M.deathRule == DR_OLD, "死亡规则恢复");
  bool lifeOk = false;
  for (const Fish& f : M.fish)
    if (f.id == firstId)
      lifeOk = std::fabs(f.age - 123.5) < 0.2 && std::fabs(f.lifespan - 777.0) < 0.2 &&
               std::fabs(f.growth - 0.5) < 0.01 && std::fabs(f.mood - 44.0) < 0.2 &&
               std::fabs(f.affinity - 66.0) < 0.2;
  check(lifeOk, "年龄/寿命/成长/心情/亲密恢复");
  check(winX == 123 && winY == 456, "窗口位置恢复");
  bool satOk = false;
  for (const Fish& f : M.fish) if (f.temper == T_SHY && std::fabs(f.satiety - 12.5) < 0.6) satOk = true;
  check(satOk, "最后加的那条鱼饱和度恢复");
  bool bodyOk = true;
  for (const Fish& fi : M.fish) {
    const SpeciesDef* sp = nullptr;
    for (const SpeciesDef& s : SPECIES)
      if ((int)s.temper == (int)fi.temper) { sp = &s; break; }
    if (!sp || fi.len != std::max(2, std::min(12, sp->bodyLen))) { bodyOk = false; break; }
    for (int i = 0; i < fi.len; ++i)
      if (fi.body[i] != sp->body[i]) { bodyOk = false; break; }
  }
  check(bodyOk, "读档后鱼身按品种表重建");

  printf("\n存档往返: %d 通过, %d 失败\n", pass, fail);
  DeleteFileW(tmpState.c_str());
  return fail ? 1 : 0;
}

// ---------------------------------------------------------------- 运动质感诊断
// 量化「活不活」：轨迹曲率、速度起伏、转身频率、纵向利用率、摆尾换行、
// 水草相邻行跳格、气泡峰值。用来对比改动前后，而不是靠肉眼说感觉。
static int runMotion() {
  simInit(true);
  relayout();
  const int N = 900;           // 60 秒 @15fps
  const double DTF = FRAME_MS / 1000.0;
  size_t n = M.fish.size();

  struct Acc {
    double path = 0, speedSum = 0, speedSq = 0;
    double minY = 1e9, maxY = -1e9;
    int turns = 0, lastDir = 0;
    // 3 秒窗口的「路径长度 / 位移」，=1 表示直线
    double wx = 0, wy = 0, wpath = 0, curv = 0;
    int windows = 0;
  };
  std::vector<Acc> a(n);
  struct P { double x, y; };
  std::vector<P> prev(n);
  for (size_t i = 0; i < n; ++i) {
    prev[i] = {M.fish[i].x, M.fish[i].y};
    a[i].wx = M.fish[i].x;
    a[i].wy = M.fish[i].y;
    a[i].lastDir = M.fish[i].dir;
  }

  int tailFlips = 0;
  int prevDr0[8];
  for (size_t i = 0; i < n; ++i) prevDr0[i] = -99;

  int modeFrames[4] = {0, 0, 0, 0};
  int movingFrames = 0, totalFrames = 0;
  int bubbleMax = 0;
  double bubbleSum = 0;
  char32_t body[12];
  int dr[12];

  for (int f = 0; f < N; ++f) {
    simStep(DTF);
    for (size_t i = 0; i < n && i < M.fish.size(); ++i) {
      Fish& fi = M.fish[i];
      double dx = fi.x - prev[i].x, dy = fi.y - prev[i].y;
      double d = std::sqrt(dx * dx + dy * dy);
      a[i].path += d;
      a[i].wpath += d;
      double sp = d / DTF;
      a[i].speedSum += sp;
      a[i].speedSq += sp * sp;
      if (fi.mode >= 0 && fi.mode <= 3) modeFrames[fi.mode]++;
      totalFrames++;
      if (sp > 0.35) movingFrames++;
      a[i].minY = std::min(a[i].minY, fi.y);
      a[i].maxY = std::max(a[i].maxY, fi.y);
      if (fi.dir != a[i].lastDir) { a[i].turns++; a[i].lastDir = fi.dir; }
      prev[i] = {fi.x, fi.y};

      if ((f + 1) % 45 == 0) {
        double net = std::sqrt((fi.x - a[i].wx) * (fi.x - a[i].wx) + (fi.y - a[i].wy) * (fi.y - a[i].wy));
        if (net > 0.8) { a[i].curv += a[i].wpath / net; a[i].windows++; }
        a[i].wx = fi.x; a[i].wy = fi.y; a[i].wpath = 0;
      }

      // 摆尾：头部不动，尾部每换一行算一次「摆」
      fishRender(fi, body, dr);
      if (prevDr0[i] != -99 && dr[0] != prevDr0[i]) tailFlips++;
      prevDr0[i] = dr[0];
    }
    bubbleMax = std::max(bubbleMax, (int)M.bubbles.size());
    bubbleSum += (int)M.bubbles.size();
  }

  printf("样本 %d 帧（60 秒），%d 条鱼\n\n", N, (int)n);
  printf("%-4s %8s %8s %8s %8s %8s\n", "鱼", "均速", "速度变异", "转身/分", "纵向跨度", "弯曲度");
  for (size_t i = 0; i < n; ++i) {
    double mean = a[i].speedSum / N;
    double var = std::max(0.0, a[i].speedSq / N - mean * mean);
    double cv = mean > 0.01 ? std::sqrt(var) / mean : 0;
    printf("#%-3d %8.2f %7.0f%% %8.1f %8.1f %8.2f\n", (int)i, mean, cv * 100,
           a[i].turns * 60.0 / (N * DTF), a[i].maxY - a[i].minY,
           a[i].windows ? a[i].curv / a[i].windows : 0);
  }
  printf("\n行为占比      巡游 %.0f%% / 悬停 %.0f%% / 冲刺 %.0f%% / 睡觉 %.0f%%\n",
         100.0 * modeFrames[0] / totalFrames, 100.0 * modeFrames[1] / totalFrames,
         100.0 * modeFrames[2] / totalFrames, 100.0 * modeFrames[3] / totalFrames);
  printf("真正在游       %.0f%% 的时间（速度 > 0.35 格/秒）\n", 100.0 * movingFrames / totalFrames);
  printf("\n摆尾换行      %.1f 次/秒（旧实现恒为 0：整串字钉死在一行）\n", tailFlips / (N * DTF));
  printf("气泡峰值      %d 颗，平均 %.1f 颗（旧实现上限 40，实测常驻 20+）\n",
         bubbleMax, bubbleSum / N);

  // 摆尾样例：直接打印每条鱼的字形与纵向偏移，肉眼可核
  printf("\n摆尾样例（鱼#0 强制巡游，连续 10 帧；括号内为该字符相对基准行的偏移）\n");
  if (!M.fish.empty()) { M.fish[0].mode = F_CRUISE; M.fish[0].modeT = 9; }
  for (int i = 0; i < 10; ++i) {
    simStep(DTF);
    if (M.fish.empty()) break;
    fishRender(M.fish[0], body, dr);
    printf("  ");
    for (int c = 0; c < M.fish[0].len; ++c) {
      char u8[8] = {};
      WideCharToMultiByte(CP_UTF8, 0, (LPCWCH)&body[c], 1, u8, 8, nullptr, nullptr);
      printf("%s(%+d) ", u8, dr[c]);
    }
    printf("\n");
  }
  return 0;
}

static int runShots(const wchar_t* dir, bool glyph = false) {
  simInit(true);
  if (glyph) renderModeSet(2);
  relayout();
  for (int i = 0; i < 260; ++i) simStep(FRAME_MS / 1000.0);
  feedAt(18, 3.5);
  feedAt(36, 2.5);
  for (int i = 0; i < 20; ++i) simStep(FRAME_MS / 1000.0);
  M.cursor.inside = true;
  M.cursor.x = 26;
  M.cursor.y = 8;

  std::wstring p(dir);
  u32 bg = 0xf2f5f6; // 浅色壁纸，跟原版截图可比
  paint(g_fb);
  saveBmp(g_fb, (p + L"\\shot-1-transparent.bmp").c_str(), bg);

  M.dark = true;
  paint(g_fb);
  saveBmp(g_fb, (p + L"\\shot-2-dark.bmp").c_str(), bg);

  M.scanline = true;
  paint(g_fb);
  saveBmp(g_fb, (p + L"\\shot-3-scanline.bmp").c_str(), bg);

  M.scanline = false;
  M.dark = false;
  MENU.open = true;
  MENU.hover = 3;   // 行索引（不是菜单 id）：高亮「再加一条鱼」
  paint(g_fb);
  saveBmp(g_fb, (p + L"\\shot-4-menu.bmp").c_str(), bg);

  // 右列（设置项）悬停：两列布局下高亮必须落在右列，不能跑到左列同高度的行上
  MENU.hover = 11;
  paint(g_fb);
  saveBmp(g_fb, (p + L"\\shot-10-menu-right.bmp").c_str(), bg);

  MENU.open = false;
  g_helpOpen = true;
  paint(g_fb);
  saveBmp(g_fb, (p + L"\\shot-5-help.bmp").c_str(), bg);

  g_helpOpen = false;
  for (int sz = 0; sz < 3; ++sz) {
    M.sizeIdx = sz;
    relayout();
    paint(g_fb);
    saveBmp(g_fb, (p + (sz == 0 ? L"\\shot-6-small.bmp" : sz == 2 ? L"\\shot-8-large.bmp"
                                                                  : L"\\shot-7-medium.bmp"))
                     .c_str(),
            bg);
  }

  // 满缸状态（8 条鱼，中尺寸）——跟仓库里那份 8 条鱼的原版截图可直接对比
  M.sizeIdx = 1;
  relayout();
  M.cursor.inside = false; // 别让光标把鱼都吸到一处，否则看不出自然分布
  while ((int)M.fish.size() < 8) addFish(-1, rnd(50, 90));
  for (int i = 0; i < 150; ++i) simStep(FRAME_MS / 1000.0);
  paint(g_fb);
  saveBmp(g_fb, (p + L"\\shot-9-busy.bmp").c_str(), bg);

  printf("截图已写入 %ls\n", p.c_str());
  return 0;
}

// ---------------------------------------------------------------- 入口
// 像素鱼的「相位条」：同一条鱼排 8 个摆尾相位，用来肉眼确认波形在身体上传播。
static int runPixelSheet(const wchar_t* path) {
  simInit(true);
  relayout();
  M.dark = true;
  renderModeSet(1);
  for (int i = 0; i < 200; ++i) simStep(FRAME_MS / 1000.0);
  M.fish.clear();
  M.cursor.inside = false;
  paint(g_fb); // 先铺背景（水草/气泡/沙床），鱼随后单独画
  for (int i = 0; i < 8; ++i) {
    Fish f;
    f.id = i + 1;
    f.temper = T_CLOWN;
    f.paint = i < 4 ? PAINT_CLOWN : PAINT_RAINBOW;
    f.len = 7;
    for (int k = 0; k < 7; ++k) f.idCol[k] = 0x6ef9ff;
    f.x = 8;
    f.y = 3.0 + i * 1.95;
    f.dir = 1;
    f.mode = F_CRUISE;
    f.tailPhase = i * (6.2831853 / 8.0);
    f.wag = 0.58;
    f.vx = 1.0;
    f.vy = (i - 3.5) * 0.12; // 轻微上浮/下潜，顺便看俯仰
    drawPixelFish(g_fb, f);
  }
  bool ok = saveBmp(g_fb, path, 0x061417);
  printf(ok ? "相位条已写入 %ls\n" : "写入失败 %ls\n", path);
  return ok ? 0 : 1;
}

// 符号鱼的相位条：同一串字符排 8 个摆尾相位，加上不同体长的品种各一条。
// 单帧截图经常正好截到 sin≈0，看起来像「根本没动」——这条专门排除这种误判。
static int runGlyphSheet(const wchar_t* path) {
  simInit(true);
  relayout();
  M.dark = true;
  renderModeSet(2);
  for (int i = 0; i < 120; ++i) simStep(FRAME_MS / 1000.0);
  M.fish.clear();
  M.cursor.inside = false;
  paint(g_fb);
  for (int i = 0; i < 8; ++i) {
    Fish f;
    f.id = i + 1;
    f.temper = T_CLOWN;
    f.paint = PAINT_CLOWN;
    const SpeciesDef* sp = speciesByTemper(T_CLOWN);
    f.len = sp ? sp->bodyLen : 0;
    for (int k = 0; k < f.len; ++k) f.body[k] = sp->body[k];
    for (int k = 0; k < f.len; ++k) f.idCol[k] = 0xff8a1f;
    f.x = 7;
    f.y = 2.6 + i * 1.95;
    f.dir = 1;
    f.gFace = 1;
    f.mode = F_CRUISE;
    f.tailPhase = i * (6.2831853 / 8.0);
    f.gMouth = (i % 3 == 0) ? 0.85 : 0.08;
    drawGlyphFish(g_fb, f);
  }
  bool ok = saveBmp(g_fb, path, 0x061417);
  printf(ok ? "符号鱼相位条已写入 %ls\n" : "写入失败 %ls\n", path);
  return ok ? 0 : 1;
}

// 符号鱼的品种/朝向对照：三种体长 × 左右两个朝向，外加一张张口/转身压缩的姿态
static int runGlyphSheet2(const wchar_t* path) {
  simInit(true);
  relayout();
  M.dark = true;
  renderModeSet(2);
  for (int i = 0; i < 120; ++i) simStep(FRAME_MS / 1000.0);
  M.fish.clear();
  M.cursor.inside = false;
  paint(g_fb);
  const int lens[4] = {3, 4, 6, 7};
  for (int r = 0; r < 4; ++r) {
    for (int c = 0; c < 2; ++c) {
      Fish f;
      f.id = r * 2 + c + 1;
      f.temper = T_CLOWN;
      f.paint = PAINT_CLOWN;
      f.len = lens[r];
      // body 是「头 → 尾」且按朝左写：0 头、1 眼、末 2 位尾
      f.body[0] = U'<';
      for (int k = 1; k < f.len - 1; ++k) f.body[k] = U')';
      if (f.len >= 2) f.body[1] = U'\u00B0';       // 眼睛紧挨鱼头
      f.body[f.len - 1] = U'<';                    // 尾尖
      if (f.len >= 4) f.body[f.len - 2] = U'>';    // 尾叉
      for (int k = 0; k < f.len; ++k) f.idCol[k] = 0xff8a1f;
      f.x = c == 0 ? 7 : 32;
      f.y = 3.0 + r * 3.6;
      f.dir = c == 0 ? 1 : -1;
      f.gFace = f.dir;
      f.tailPhase = 1.1 + r * 0.7;
      f.gMouth = (r == 3 && c == 1) ? 0.9 : 0.1;
      drawGlyphFish(g_fb, f);
    }
  }
  bool ok = saveBmp(g_fb, path, 0x061417);
  printf(ok ? "品种对照已写入 %ls\n" : "写入失败 %ls\n", path);
  return ok ? 0 : 1;
}

// 符号鱼实机定格：固定种子 + 固定摆位，跑 N 秒后存一帧。
// 同一个种子下「跑 1.0s / 1.1s / 1.2s」三张是连续的，可以拼时序图看转身、吞咽、吐泡。
static int runGlyphShot(const wchar_t* path, double seconds, bool oldStyle, bool turn, bool eat) {
  simSeed(20261204);
  simInit(true);
  relayout();
  M.dark = true;
  renderModeSet(oldStyle ? 0 : 2);
  M.fish.clear();
  M.pellets.clear();
  addFish(T_CLOWN, 62);
  addFish(T_STILL, 55);
  addFish(T_SHY, 48);
  if (M.fish.size() >= 3) {
    M.fish[0].x = turn ? 1.0 : 5;  M.fish[0].y = 6;  M.fish[0].dir = -1;
    M.fish[1].x = 24; M.fish[1].y = 10; M.fish[1].dir = 1;
    M.fish[2].x = 41; M.fish[2].y = 14; M.fish[2].dir = 1;
    for (Fish& f : M.fish) {
      f.gFace = f.dir;
      f.gTurnT = 0;
      f.gPuffT = 1.2 + f.id * 0.8;
    }
  }
  if (eat && !M.fish.empty()) {
    // 鱼食丢在第一条鱼正前方几格，留出追、张口、咬、吞咽的完整时序
    const Fish& f1 = M.fish[0];
    spawnPellet(f1.x + f1.len * 0.5 + f1.dir * 6.0, f1.y - 0.8);
  }
  double t = 0;
  while (t < seconds) {
    double dt = std::min(1.0 / 15.0, seconds - t);
    simStep(dt);
    t += dt;
  }
  paint(g_fb);
  bool ok = saveBmp(g_fb, path, 0x061417);
  printf(ok ? "符号鱼定格已写入 %ls（t=%.2fs）\n" : "写入失败 %ls\n", path, seconds);
  return ok ? 0 : 1;
}

// 纯净画面定格：只留鱼。深底 / 浅底各存一张 —— 浅色壁纸是描边能不能站住的唯一考验。
static int runPureShot(const wchar_t* path, double seconds) {
  simSeed(20261204);
  simInit(true);
  relayout();
  renderModeSet(2);
  M.fish.clear();
  M.pellets.clear();
  addFish(T_CLOWN, 62);
  addFish(T_STILL, 55);
  addFish(T_SHY, 48);
  if ((int)M.fish.size() >= 3) {
    M.fish[0].x = 6;  M.fish[0].y = 6;  M.fish[0].dir = 1;
    M.fish[1].x = 22; M.fish[1].y = 10; M.fish[1].dir = -1;
    M.fish[2].x = 38; M.fish[2].y = 14; M.fish[2].dir = 1;
    for (Fish& f : M.fish) {
      f.gFace = f.dir;
      f.gTurnT = 0;
      f.gPuffT = 0.6 + f.id * 0.5;
    }
  }
  double t = 0;
  while (t < seconds) {
    double dt = std::min(1.0 / 15.0, seconds - t);
    simStep(dt);
    t += dt;
  }
  paint(g_fb);
  bool ok = saveBmp(g_fb, path, 0x0a1416);
  std::wstring light(path);
  light += L"-light.bmp";
  ok = saveBmp(g_fb, light.c_str(), 0xf2f5f6) && ok;
  // 深色主题：纯净画面下才铺那块暗色玻璃板，单独存一张确认「主题」没变成空开关
  M.dark = true;
  paint(g_fb);
  std::wstring dark(path);
  dark += L"-dark.bmp";
  ok = saveBmp(g_fb, dark.c_str(), 0x14181a) && ok;
  M.dark = false;
  printf(ok ? "纯净画面已写入 %ls（t=%.2fs，另附 -light / -dark 版）\n" : "写入失败 %ls\n", path, seconds);
  return ok ? 0 : 1;
}

int main() {
  LARGE_INTEGER freq;
  QueryPerformanceFrequency(&freq);
  g_qpf = freq.QuadPart > 0 ? (double)freq.QuadPart : 1000.0;
  g_last = qnow();

  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);

  // GUI 子系统下没有现成控制台。只有「带 -- 子命令」且确实没有可用的 stdout 时，
  // 才给自己申请一个控制台窗口（双击 exe 跑自检的场景）。
  // 从 cmd / PowerShell / 重定向里跑时 stdout 是继承来的控制台或管道，直接 printf，
  // 不能 AllocConsole —— 否则输出会被拐进新窗口，管道里什么都收不到。
  if (argc > 1 && argv[1][0] == L'-' && argv[1][1] == L'-') {
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    bool usable = hOut && hOut != INVALID_HANDLE_VALUE && GetFileType(hOut) != FILE_TYPE_UNKNOWN;
    if (!usable && GetConsoleWindow() == nullptr) {
      AllocConsole();
      freopen("CONOUT$", "w", stdout);
      freopen("CONOUT$", "w", stderr);
    }
  }

  if (argc > 1) {
    if (!wcscmp(argv[1], L"--selftest")) {
      int rc = runSelfTest(argc > 2 && !wcscmp(argv[2], L"glyph"));
      LocalFree(argv);
      return rc;
    }
    if (!wcscmp(argv[1], L"--bench")) {
      int rc = runBench(argc > 2 ? _wtoi(argv[2]) : 3);
      LocalFree(argv);
      return rc;
    }
    if (!wcscmp(argv[1], L"--motion")) {
      int rc = runMotion();
      LocalFree(argv);
      return rc;
    }
    if (!wcscmp(argv[1], L"--statetest")) {
      int rc = runStateTest();
      LocalFree(argv);
      return rc;
    }
    if (!wcscmp(argv[1], L"--clicktest")) {
      int rc = runClickTest();
      LocalFree(argv);
      return rc;
    }
    if (!wcscmp(argv[1], L"--menutest")) {
      simInit(true);
      relayout();
      int rc = menuSelfTest();
      LocalFree(argv);
      return rc;
    }
    if (!wcscmp(argv[1], L"--profile")) {
      g_profileLeft = (argc > 2 ? _wtoi(argv[2]) : 15) * 1000;
      // 落到正常启动流程：建窗口跑循环，统计结束后自动退出
    }
    if (!wcscmp(argv[1], L"--shot")) {
      int rc = runShots(argc > 2 ? argv[2] : L".");
      LocalFree(argv);
      return rc;
    }
    if (!wcscmp(argv[1], L"--glyphshots")) {
      int rc = runShots(argc > 2 ? argv[2] : L".", true);
      LocalFree(argv);
      return rc;
    }
    if (!wcscmp(argv[1], L"--pixeltest")) {
      int rc = runPixelSheet(argc > 2 ? argv[2] : L"pixeltest.bmp");
      LocalFree(argv);
      return rc;
    }
    if (!wcscmp(argv[1], L"--glyphtest")) {
      int rc = runGlyphSheet(argc > 2 ? argv[2] : L"glyphtest.bmp");
      LocalFree(argv);
      return rc;
    }
    if (!wcscmp(argv[1], L"--glyphtest2")) {
      int rc = runGlyphSheet2(argc > 2 ? argv[2] : L"glyphtest2.bmp");
      LocalFree(argv);
      return rc;
    }
    if (!wcscmp(argv[1], L"--glyphdump")) {
      simInit(true);
      relayout();
      Fish f;
      const SpeciesDef* sp = speciesByTemper(T_CLOWN);
      if (!sp) { LocalFree(argv); return 1; }
      f.len = sp->bodyLen;
      for (int k = 0; k < f.len; ++k) f.body[k] = sp->body[k];
      f.x = 20; f.y = 10; f.dir = -1; f.gFace = -1;
      glyphFishDump(f);
      f.dir = 1; f.gFace = 1;
      glyphFishDump(f);
      LocalFree(argv);
      return 0;
    }
    if (!wcscmp(argv[1], L"--pureshot")) {
      int rc = runPureShot(argc > 2 ? argv[2] : L"pureshot.bmp",
                           argc > 3 ? _wtof(argv[3]) : 2.0);
      LocalFree(argv);
      return rc;
    }
    if (!wcscmp(argv[1], L"--glyphshot")) {
      int rc = runGlyphShot(argc > 2 ? argv[2] : L"glyphshot.bmp",
                            argc > 3 ? _wtof(argv[3]) : 2.0,
                            argc > 4 && !wcscmp(argv[4], L"old"),
                            argc > 5 && !wcscmp(argv[5], L"turn"),
                            argc > 6 && !wcscmp(argv[6], L"eat"));
      LocalFree(argv);
      return rc;
    }
  }
  // GUI 子系统：正常双击启动不分配控制台，也不会闪黑框。命令行自检模式的
  // 控制台已在 main 开头按 "--" 前缀分配好了，这里不再处理。
  LocalFree(argv);

  enableDpiAware();
  simInit(false); // 会尝试读存档
  // 首次启动（无存档）时按系统 DPI 自动选尺寸档；用户手动切过的会写入存档，不会被覆盖
  if (winX == INT32_MIN && M.sizeIdx == 1) {
    int autoSz = autoSizeForDpi();
    if (autoSz != M.sizeIdx) M.sizeIdx = autoSz;
  }
  relayout();
  if (!createWindow()) return 1;

  SetTimer(g_hwnd, 1, 8, nullptr);
  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0)) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  return 0;
}
