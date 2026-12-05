// 模拟层 · 主调度
// 职责：simStep() 主循环、simInit() 初始化、stateSave/stateLoad 存档、
//       renderModeSet/Get 画法切换。
// 行为细节在 sim-fish.cpp / sim-crab.cpp / sim-env.cpp；常量与工具在 sim-core.cpp。
#include "aq.h"

// 由 sim-fish.cpp / sim-env.cpp 暴露
void stepFish(Fish& f, double dt);
void stepCrab(double dt);
void simStepEntities(double dt);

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

  if (M.taggedFish > 0 && M.t > M.tagUntil) M.taggedFish = -1;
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
  if (!fresh && stateLoad()) {
    // 离线饥饿
    seedDust();
    seedVents();
    return;
  }
  M.sandSeed = rndi(1, 999);
  seedPlants();
  seedDust();
  seedVents();
  // 开局每种鱼各来一条（最多 4 条），保证一上来就能看到不同种类
  int kinds = std::min(4, (int)SPECIES.size());
  for (int i = 0; i < kinds; ++i) addFishSpecies(i, i == 0 ? 4 : rnd(18, 25));
  while ((int)M.fish.size() < 4) addFish(-1, rnd(18, 25)); // 品种不足 4 种时随机补齐
  M.crab.x = rnd(2.5, 30);
  for (int i = 0; i < 2; ++i) spawnBubble(rnd(3, COLS - 4), rnd(WATER_TOP + 2, WATER_BOTTOM));
}

// ---------------------------------------------------------------- 存档
void stateSave() {
  FILE* f = _wfopen(statePath().c_str(), L"wb");
  if (!f) return;
  fprintf(f, "size=%d\n", M.sizeIdx);
  fprintf(f, "dark=%d\n", M.dark ? 1 : 0);
  fprintf(f, "top=%d\n", M.alwaysOnTop ? 1 : 0);
  fprintf(f, "scanline=%d\n", M.scanline ? 1 : 0);
  fprintf(f, "pixel=%d\n", M.pixelFish ? 1 : 0);
  fprintf(f, "gmotion=%d\n", M.glyphMotion ? 1 : 0);
  fprintf(f, "minimal=%d\n", M.minimal ? 1 : 0);
  fprintf(f, "bodyOrder=head\n"); // body 字段的书写方向；读档时鱼身已一律按品种表重建，这行只给老版本/人看
  fprintf(f, "pos=%d,%d\n", winX, winY);
  fprintf(f, "sand=%d\n", M.sandSeed);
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
    fprintf(f, "fish=%d|%d|%d|%s|%.2f\n", fi.id, (int)fi.temper, fi.len, body, fi.satiety);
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

bool stateLoad() {
  FILE* f = _wfopen(statePath().c_str(), L"rb");
  if (!f) return false;
  char line[512];
  bool any = false;
  bool hasMinimal = false;
  while (fgets(line, sizeof(line), f)) {
    if (!strncmp(line, "size=", 5)) { M.sizeIdx = atoi(line + 5); any = true; }
    else if (!strncmp(line, "dark=", 5)) M.dark = atoi(line + 5) != 0;
    else if (!strncmp(line, "top=", 4)) M.alwaysOnTop = atoi(line + 4) != 0;
    else if (!strncmp(line, "scanline=", 9)) M.scanline = atoi(line + 9) != 0;
    else if (!strncmp(line, "pixel=", 6)) M.pixelFish = atoi(line + 6) != 0;
    else if (!strncmp(line, "gmotion=", 8)) M.glyphMotion = atoi(line + 8) != 0;
    else if (!strncmp(line, "minimal=", 8)) { M.minimal = atoi(line + 8) != 0; hasMinimal = true; }
    else if (!strncmp(line, "pos=", 4)) sscanf(line + 4, "%d,%d", &winX, &winY);
    else if (!strncmp(line, "sand=", 5)) M.sandSeed = atoi(line + 5);
    else if (!strncmp(line, "fishCount=", 10)) { /* 只作参考，实际按 fish= 行重建 */ }
    else if (!strncmp(line, "fish=", 5)) {
      int id = 0, temper = 2, len = 3;
      double sat = 72;
      char body[64] = {};
      if (sscanf(line + 5, "%d|%d|%d|%63[^|]|%lf", &id, &temper, &len, body, &sat) >= 4) {
        Fish fi;
        fi.id = id;
        fi.temper = (Temper)std::max(0, std::min(3, temper));
        // 外观一律从品种表现取：species.json 才是「这条鱼长什么样」的唯一出处。
        // 存档里的 body 只是写入存档那一刻的样子，配置改过之后还拿它画，画面就和
        // 配置对不上（长度还会和 len 脱节）。所以鱼身按 temper 重新铺，存档只保留
        // 个体状态：位置、饥饿、条数。
        const SpeciesDef* sp = speciesForTemper((int)fi.temper);
        fi.len = std::max(2, std::min(12, sp->bodyLen));
        for (int i = 0; i < fi.len; ++i) fi.body[i] = sp->body[i];
        fi.base = sp->base;
        fi.greed = sp->greed;
        fi.satiety = sat;
        static const u32 CLOWN_BANDS[7] = {0xff2d00, 0xffe9a8, 0xff5a00, 0xff7a00, 0xffe9a8, 0x240800, 0xff8a1f};
        fi.paint = fi.temper == T_CLOWN ? PAINT_CLOWN : PAINT_MONO;
        // 色表按「尾 → 头」写，body 是「头 → 尾」，索引反过来取
        for (int i = 0; i < fi.len; ++i)
          fi.idCol[i] = fi.temper == T_CLOWN ? CLOWN_BANDS[std::min(6, fi.len - 1 - i)]
                                             : sp->color;
        fi.seed = rnd(0, 6.28);
        fi.x = rnd(2, COLS - fi.len - 2);
        fi.y = rnd(WATER_TOP + 1.6, WATER_BOTTOM - 1.0);
        fi.dir = rnd(0, 1) < 0.5 ? 1 : -1;
        fi.mode = F_CRUISE;
        fi.modeT = rnd(2, 5);
        if ((int)M.fish.size() < 8) M.fish.push_back(fi);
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
  if (M.fish.empty()) return false;
  if (M.plants.empty()) seedPlants();
  return any;
}
