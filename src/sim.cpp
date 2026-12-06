// 模拟层 · 主调度
// 职责：simStep() 主循环、simInit() 初始化、stateSave/stateLoad 存档、
//       renderModeSet/Get 画法切换。
// 行为细节在 sim-fish.cpp / sim-crab.cpp / sim-env.cpp；常量与工具在 sim-core.cpp。
#include "aq.h"

// 由 sim-fish.cpp / sim-env.cpp 暴露
void stepFish(Fish& f, double dt);
void stepCrab(double dt);
void simStepEntities(double dt);
void stepReproduce(double dt);

// ---------------------------------------------------------------- 主步进
void simStep(double dt) {
  M.t += dt;
  LONGLONG t0 = 0, t1 = 0;
  QueryPerformanceCounter((LARGE_INTEGER*)&t0);

  simStepEntities(dt);
  for (Fish& f : M.fish) {
    double x0 = f.x, y0 = f.y;
    stepFish(f, dt);
    double speed = std::min(SAT_MAX_SPEED, std::sqrt((f.x - x0) * (f.x - x0) + (f.y - y0) * (f.y - y0)) / std::max(1e-6, dt));
    f.satiety = clampd(f.satiety - (SAT_DRAIN + speed * SAT_MOVE_DRAIN) * dt, 0, 100);
    // 摆尾：相位推进与实际游速挂钩，动得越快摆得越明显
    f.tailPhase += dt * (1.25 + speed * 1.55);
    f.wag = (f.mode == F_SLEEP || f.petT > 0) ? 0.15
                                              : clampd(0.38 + speed * 0.26, 0.38, WAG_MAX);
    // 符号鱼的视觉状态（张口/呼吸/眨眼/转身/吐泡）只跟画法有关，像素鱼模式下跳过
    if (!M.pixelFish && M.glyphMotion) glyphFishStep(f, dt);
  }

  // 繁殖：放在主循环末尾，保证每条鱼都已完成本帧的行为更新
  stepReproduce(dt);

  if (M.taggedFish > 0 && M.t > M.tagUntil) M.taggedFish = -1;
  // 濒死结束的鱼：先把鱼身拆成掉落碎片，再移除。倒序遍历，删除安全。
  for (int i = (int)M.fish.size() - 1; i >= 0; --i) {
    if (!M.fish[i].dead) continue;
    if (M.taggedFish == M.fish[i].id) M.taggedFish = -1;
    if (M.petFishId == M.fish[i].id) { M.petFishId = -1; M.petHold = 0; }
    spawnDeathGlyphs(M.fish[i]);
    M.fish.erase(M.fish.begin() + i);
  }
  M.frames++;
  QueryPerformanceCounter((LARGE_INTEGER*)&t1);
  M.lastStepMs = (t1 - t0) * 1000.0 / M.qpcFreq;
}

// ---------------------------------------------------------------- 初始化
static std::wstring statePath() {
  // 测试可以把它指到临时文件，免得自检/点击测试把用户真正的鱼缸状态覆盖掉
  const wchar_t* override = _wgetenv(L"CYBER_AQUARIUM_STATE");
  if (override && *override) return override;
  // 注意：MinGW 的 swprintf 里 %s 会被当成窄字符串，这里必须手工拼宽字符串
  const wchar_t* appdata = _wgetenv(L"APPDATA");
  std::wstring dir = appdata ? appdata : L".";
  dir += L"\\cyber-aquarium";
  CreateDirectoryW(dir.c_str(), nullptr);
  dir += L"\\native-state.txt";
  return dir;
}

void simInit(bool fresh) {
  LONGLONG f = 0;
  QueryPerformanceFrequency((LARGE_INTEGER*)&f);
  M.qpcFreq = f > 0 ? (double)f : 1000.0;

  // 品种表：先确保有内置默认，再从 species.json 覆盖（JSON 成功时会自动替换）
  initDefaultSpecies();
  loadSpeciesFromJson();

  M.fish.clear();
  M.plants.clear();
  M.pellets.clear();
  M.bubbles.clear();
  M.hearts.clear();
  M.puffs.clear();
  M.breedCd = 0;
  M.deathGlyphs.clear();
  if (!fresh && stateLoad()) {
    // 有存档就严格按存档恢复：用户「捞走」某条鱼后，下一次启动不应该又被补回来。
    // 鱼的位置/朝向/行为模式等个体状态已随存档写回，重启后能接着游。
    seedDust();
    seedVents();
    return;
  }
  M.sandSeed = rndi(1, 999);
  seedPlants();
  seedDust();
  seedVents();
  // 首次启动（无存档）：保证开局就是 4 条不同品种的鱼。
  // 按品种表下标逐个出生，默认配置正好 4 种，就是 4 条互不相同的鱼。
  int kinds = std::min(4, (int)SPECIES.size());
  for (int i = 0; i < kinds; ++i) addFishSpecies(i, i == 0 ? 4 : rnd(18, 25));
  while ((int)M.fish.size() < 4) addFish(-1, rnd(18, 25)); // 品种表不足 4 种时补够 4 条
  // 开局不要一缸同龄幼鱼：给每条鱼一个不同的成长度和年龄，
  // 这样首次启动就能同时看到「小鱼、成鱼、快老的鱼」，生命周期一眼能读出来。
  for (Fish& fi : M.fish) {
    fi.growth = rnd(0.35, 0.95);
    fi.age = fi.lifespan * rnd(0.0, 0.30);
  }
  M.crab.x = rnd(2.5, 30);
  for (int i = 0; i < 2; ++i) spawnBubble(rnd(3, COLS - 4), rnd(WATER_TOP + 2, WATER_BOTTOM));
}

// ---------------------------------------------------------------- 存档
void stateSave() {
  FILE* f = _wfopen(statePath().c_str(), L"wb");
  if (!f) return;
  fprintf(f, "size=%d\n", M.sizeIdx);
  fprintf(f, "bg=%d\n", M.bgMode);
  fprintf(f, "dark=%d\n", M.dark ? 1 : 0);
  fprintf(f, "top=%d\n", M.alwaysOnTop ? 1 : 0);
  fprintf(f, "scanline=%d\n", M.scanline ? 1 : 0);
  fprintf(f, "pixel=%d\n", M.pixelFish ? 1 : 0);
  fprintf(f, "gmotion=%d\n", M.glyphMotion ? 1 : 0);
  fprintf(f, "minimal=%d\n", M.minimal ? 1 : 0);
  fprintf(f, "death=%d\n", M.deathRule);
  fprintf(f, "bodyOrder=head\n"); // body 字段的书写方向；读档时鱼身已一律按品种表重建，这行只给老版本/人看
  fprintf(f, "pos=%d,%d\n", winX, winY);
  fprintf(f, "sand=%d\n", M.sandSeed);
  fprintf(f, "breed=%.1f\n", M.breedCd);
  fprintf(f, "fishCount=%d\n", (int)M.fish.size());
  for (const Fish& fi : M.fish) {
    char body[64] = {};
    int bi = 0;
    for (int i = 0; i < fi.len; ++i) {
      char32_t c = fi.body[i];
      if (c < 128) body[bi++] = (char)c;
      else if (c == 0x00B7) { body[bi++] = (char)0xC2; body[bi++] = (char)0xB7; }
      else if (c == 0x00B0) { body[bi++] = (char)0xC2; body[bi++] = (char)0xB0; }
      else body[bi++] = '?';
    }
    body[bi] = 0;
    // 每条鱼尽量把「行为状态」也存下来，重启后鱼在原地按原状态接着游，
    // 而不是全部瞬移回随机位置、行为重置。字段顺序见 stateLoad 的 sscanf。
    // 老版本只写前 5 个字段（到 satiety），新版本向后追加，读档时按 got 判断。
    fprintf(f,
            "fish=%d|%d|%d|%s|%.3f|%.3f|%.3f|%d|%d|%.3f|%.3f|%.3f|%.3f|%.3f|%.3f|%.3f|%d|%.4f|%.3f|%.3f|%.3f|%d|%.3f|%d|%u|%.1f|%.1f|%.3f|%.1f|%.1f|%.1f\n",
            fi.id, (int)fi.temper, fi.len, body,
            fi.satiety,                                   // 5  饥饿
            fi.x, fi.y, fi.dir,                           // 6-8  位置/朝向
            (int)fi.mode, fi.modeT, fi.think,             // 9-11 行为模式与计时
            fi.vx, fi.vy,                                 // 12-13 速度
            fi.wx, fi.wy, fi.wayT, fi.hasWay ? 1 : 0,     // 14-17 巡游航点
            fi.seed, fi.tailPhase, fi.wag, fi.effort,     // 18-21 个体种子/摆尾
            fi.gFace, fi.gMouth,                          // 22-23 符号鱼朝向/张口
            (int)fi.paint, (unsigned)fi.idCol[0],         // 24-25 配色身份
            fi.age, fi.lifespan, fi.growth,               // 26-28 年龄/寿命/成长度
            fi.mood, fi.affinity, fi.reproduceCd);        // 29-31 心情/亲密/繁殖冷却
  }
  for (const Plant& p : M.plants)
    fprintf(f, "plant=%.2f|%.2f|%d|%.2f|%.2f|%d|%d|%d|%.2f\n",
            p.x, p.h, p.tone, p.amp, p.rate, p.buds, p.kind, p.layer, p.lean);
  fclose(f);
}

void renderModeSet(int m) {
  M.pixelFish = (m == 1);
  M.glyphMotion = (m == 2);
}

int renderModeGet() { return M.pixelFish ? 1 : (M.glyphMotion ? 2 : 0); }

// 按 temper 找品种。品种表的下标和 temper 没有对应关系（配置里可以任意排序），
// 拿下标当 temper 用会取到别的品种，颜色、鱼身全跟着错。
static const SpeciesDef* speciesForTemper(int t) {
  for (const SpeciesDef& s : SPECIES)
    if ((int)s.temper == t) return &s;
  int i = std::max(0, std::min(t, (int)SPECIES.size() - 1));
  return &SPECIES[i];
}

// 按存档里的「配色模式 + 主色」重建身份色表。老存档没有这两项时给默认（单色）。
// 出生时的精确 accent 颜色没有逐个存，这里按模式近似还原，主色调保持不变即可。
static void applyFishPaint(Fish& fi, int paintMode, u32 color0, const SpeciesDef* sp) {
  static const u32 CLOWN_BANDS[7] = {0xff2d00, 0xffe9a8, 0xff5a00, 0xff7a00, 0xffe9a8, 0x240800, 0xff8a1f};
  static const u32 RAIN[5] = {0x6ef9ff, 0x8affd0, 0xffe28a, 0xff8ada, 0xb7a4ff};
  fi.paint = (Paint)std::max(0, std::min(3, paintMode));
  switch (fi.paint) {
    case PAINT_CLOWN:
      for (int i = 0; i < fi.len; ++i)
        fi.idCol[i] = CLOWN_BANDS[std::min(6, fi.len - 1 - i)];
      break;
    case PAINT_MONO:
      for (int i = 0; i < fi.len; ++i) fi.idCol[i] = color0;
      break;
    case PAINT_DUO:
      for (int i = 0; i < fi.len; ++i)
        fi.idCol[i] = (i == 0 || i == fi.len - 1) ? sp->color : color0;
      break;
    case PAINT_RAINBOW:
    default:
      for (int i = 0; i < fi.len; ++i) fi.idCol[i] = RAIN[i % 5];
      break;
  }
}

bool stateLoad() {
  FILE* f = _wfopen(statePath().c_str(), L"rb");
  if (!f) return false;
  char line[512];
  bool any = false;
  bool hasMinimal = false;
  while (fgets(line, sizeof(line), f)) {
    if (!strncmp(line, "size=", 5)) { M.sizeIdx = atoi(line + 5); any = true; }
    else if (!strncmp(line, "bg=", 3)) M.bgMode = std::max(0, std::min(2, atoi(line + 3)));
    else if (!strncmp(line, "dark=", 5)) M.dark = atoi(line + 5) != 0;
    else if (!strncmp(line, "top=", 4)) M.alwaysOnTop = atoi(line + 4) != 0;
    else if (!strncmp(line, "scanline=", 9)) M.scanline = atoi(line + 9) != 0;
    else if (!strncmp(line, "pixel=", 6)) M.pixelFish = atoi(line + 6) != 0;
    else if (!strncmp(line, "gmotion=", 8)) M.glyphMotion = atoi(line + 8) != 0;
    else if (!strncmp(line, "minimal=", 8)) { M.minimal = atoi(line + 8) != 0; hasMinimal = true; }
    else if (!strncmp(line, "death=", 6)) M.deathRule = std::max(0, std::min(2, atoi(line + 6)));
    else if (!strncmp(line, "pos=", 4)) sscanf(line + 4, "%d,%d", &winX, &winY);
    else if (!strncmp(line, "sand=", 5)) M.sandSeed = atoi(line + 5);
    else if (!strncmp(line, "breed=", 6)) M.breedCd = clampd(atof(line + 6), 0, 600);
    else if (!strncmp(line, "fishCount=", 10)) { /* 只作参考，实际按 fish= 行重建 */ }
    else if (!strncmp(line, "fish=", 5)) {
      int id = 0, temper = 2, len = 3;
      int dir = 0, mode = F_CRUISE, hasWay = 0, gFace = 0, paint = -1;
      double sat = 72, x = 0, y = 0, modeT = -1, think = 0;
      double vx = 0, vy = 0, wx = 0, wy = 0, wayT = 0;
      double seed = -1, tailPhase = 0, wag = 0.18, effort = 1, gMouth = 0;
      unsigned color0 = 0;
      double age = 0, lifespan = 900, growth = 1, mood = 70, affinity = 20, reproduceCd = 0;
      char body[64] = {};
      // 老版本只写到 satiety（got=5）；之后一路追加，新版到 reproduceCd（got=31）。
      int got = sscanf(line + 5,
                       "%d|%d|%d|%63[^|]|%lf|%lf|%lf|%d|%d|%lf|%lf|%lf|%lf|%lf|%lf|%lf|%d|%lf|%lf|%lf|%lf|%d|%lf|%d|%u|%lf|%lf|%lf|%lf|%lf|%lf",
                       &id, &temper, &len, body, &sat,
                       &x, &y, &dir, &mode, &modeT, &think,
                       &vx, &vy, &wx, &wy, &wayT, &hasWay,
                       &seed, &tailPhase, &wag, &effort,
                       &gFace, &gMouth, &paint, &color0,
                       &age, &lifespan, &growth, &mood, &affinity, &reproduceCd);
      if (got >= 4) {
        Fish fi;
        fi.id = id;
        fi.temper = (Temper)std::max(0, std::min(3, temper));
        // 外观一律从品种表现取：species.json 才是「这条鱼长什么样」的唯一出处。
        // 存档里的 body 只是写入那一刻的样子，配置改过就不能再拿它画。
        const SpeciesDef* sp = speciesForTemper((int)fi.temper);
        fi.len = std::max(2, std::min(12, sp->bodyLen));
        for (int i = 0; i < fi.len; ++i) fi.body[i] = sp->body[i];
        fi.base = sp->base;
        fi.greed = sp->greed;
        fi.satiety = (got >= 5) ? sat : 72;
        // ---- 行为状态：有就精确恢复，没有（老存档）就随机初始化 ----
        if (got >= 7) {
          fi.x = std::max(1.0, std::min((double)(COLS - fi.len - 1), x));
          fi.y = std::max(WATER_TOP + 0.5, std::min(WATER_BOTTOM - 0.5, y));
        } else {
          fi.x = rnd(2, COLS - fi.len - 2);
          fi.y = rnd(WATER_TOP + 1.6, WATER_BOTTOM - 1.0);
        }
        fi.dir = (got >= 8) ? (dir >= 0 ? 1 : -1) : (rnd(0, 1) < 0.5 ? 1 : -1);
        fi.mode = (got >= 9) ? (FishMode)std::max(0, std::min(3, mode)) : F_CRUISE;
        fi.modeT = (got >= 10) ? modeT : rnd(2, 5);
        if (got >= 11) fi.think = think;
        if (got >= 13) { fi.vx = vx; fi.vy = vy; }
        if (got >= 15) { fi.wx = wx; fi.wy = wy; }
        if (got >= 16) fi.wayT = wayT;
        if (got >= 17) fi.hasWay = hasWay != 0;
        fi.seed = (got >= 18) ? seed : rnd(0, 6.28);
        if (got >= 19) fi.tailPhase = tailPhase;
        if (got >= 20) fi.wag = wag;
        if (got >= 21) fi.effort = effort;
        if (got >= 22) fi.gFace = gFace;
        if (got >= 23) fi.gMouth = gMouth;
        // 配色身份：新存档按 paint + 主色还原，老存档退回单色（小丑鱼保持条纹）
        if (got >= 24) applyFishPaint(fi, paint, (u32)color0, sp);
        else applyFishPaint(fi, fi.temper == T_CLOWN ? PAINT_CLOWN : PAINT_MONO, sp->color, sp);
        // 生命周期：老存档没有这些字段，给一条「刚成年」的鱼补上；
        // 寿命/成长度随机，避免整缸鱼同时老死。
        if (got >= 27 && lifespan > 1) fi.lifespan = lifespan;
        else fi.lifespan = rnd(600, 1080);
        if (got >= 26) fi.age = std::max(0.0, age);
        else fi.age = fi.lifespan * rnd(0.0, 0.30);
        if (got >= 28) fi.growth = clampd(growth, 0, 1);
        else fi.growth = rnd(0.55, 1.0);
        if (got >= 29) fi.mood = clampd(mood, 0, 100);
        if (got >= 30) fi.affinity = clampd(affinity, 0, 100);
        if (got >= 31) fi.reproduceCd = clampd(reproduceCd, 0, REPRODUCE_COOLDOWN);
        if ((int)M.fish.size() < FISH_MAX) { M.fish.push_back(fi); any = true; }
      }
    } else if (!strncmp(line, "plant=", 6)) {
      Plant p;
      // 老存档只有 6 个字段：kind/layer/lean 用默认值补上，保证能读
      int kind = 0, layer = 1;
      double lean = 0;
      int got = sscanf(line + 6, "%lf|%lf|%d|%lf|%lf|%d|%d|%d|%lf",
                       &p.x, &p.h, &p.tone, &p.amp, &p.rate, &p.buds, &kind, &layer, &lean);
      if (got >= 6) {
        if (got >= 9) { p.kind = kind; p.layer = layer; p.lean = lean; }
        M.plants.push_back(p);
        any = true;
      }
    }
  }
  fclose(f);
  // 老存档没有 minimal 这一行：那时默认画法是「像素鱼 + 完整缸」。
  // 直接沿用会把用户永远留在旧画面上，所以这里做一次性迁移 ——
  // 老存档升级成「纯净画面 + 符号鱼」；用户之后自己关掉，就会写成 minimal=0。
  if (!hasMinimal) {
    M.minimal = true;
    renderModeSet(2);
  }
  // 老存档可能两个开关注都是 1（那时像素鱼会静默压掉符号动态），统一归到符号鱼
  if (M.pixelFish && M.glyphMotion) renderModeSet(2);
  // 老存档没有 bg= 这一行（那时只有 dark 二档）：dark=0 用户当初用的是「全透明」，
  // 映射到新三档的全透明(2)；dark=1 保持深色(0)。新存档有 bg= 行就以它为准。
  M.dark = (M.bgMode != 2);
  if (M.fish.empty()) return false;
  if (M.plants.empty()) seedPlants();
  return any;
}
