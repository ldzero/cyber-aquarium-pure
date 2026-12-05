// 模拟层 · 螃蟹
// 职责：螃蟹的生成、心情状态机（睡/溜达/跟随/躲开/闪避）、夹人、让路。
// 螃蟹的绘制在 draw.cpp 的 drawCrab()。
#include "aq.h"

double crabCX() { return M.crab.x + 4.5; }

// 螃蟹 9 格：身子行 ± 钳子行 ± 短腿行都算
bool crabAt(int col, int row) {
  int y = (int)lround(M.crab.y - M.crab.air);
  if (row != y && row != y - 1 && row != y + 1) return false;
  double x0 = (int)lround(M.crab.x);
  return col >= x0 - 0.4 && col <= x0 + 9 - 0.6;
}

bool teasingCrab() {
  const Crab& cr = M.crab;
  if (cr.pinch > 0) return true;
  if (!M.cursor.inside) return false;
  return std::fabs(M.cursor.x - (cr.x + 4.5)) <= 7 && M.cursor.y >= cr.y - 3;
}

void pinchCrab() {
  Crab& cr = M.crab;
  cr.pinch = 0.75;
  cr.mode = C_FLEE;
  cr.modeT = 1.6;
  cr.dir = rnd(0, 1) < 0.5 ? -1 : 1;
  if (rnd(0, 1) < 0.85) { cr.escapeRow = true; cr.yTarget = (cr.y < 18.5) ? 19 : 18; }
  M.pinches++;
}

static void pickCrabMode() {
  Crab& cr = M.crab;
  double cx = crabCX();
  bool nearby = M.cursor.inside && std::fabs(M.cursor.x - cx) <= 12;
  if (cr.exciteT > 0) {
    cr.mode = nearby ? C_CHASE : C_WANDER;
    cr.modeT = nearby ? rnd(1.0, 2.0) : rnd(2, 4);
    return;
  }
  double r = rnd(0, 1);
  if (r < 0.32) { cr.mode = C_SLEEP; cr.modeT = rnd(7, 16); }
  else if (r < 0.76) { cr.mode = C_WANDER; cr.modeT = rnd(5, 11); }
  else if (nearby && r < 0.91) { cr.mode = C_CHASE; cr.modeT = rnd(1.2, 2.4); }
  else if (nearby) { cr.mode = C_FLEE; cr.modeT = rnd(0.8, 1.6); }
  else { cr.mode = C_WANDER; cr.modeT = rnd(3, 6); }
}

void stepCrab(double dt) {
  Crab& cr = M.crab;
  double cx = crabCX();
  cr.modeT -= dt;
  if (cr.pinch > 0) cr.pinch = std::max(0.0, cr.pinch - dt);
  if (cr.exciteT > 0) cr.exciteT = std::max(0.0, cr.exciteT - dt);

  // 逃跑时换行
  if (cr.escapeRow && cr.mode != C_FLEE) { cr.escapeRow = false; cr.yTarget = cr.y; cr.rowT = rnd(20, 40); }
  if (cr.escapeRow && cr.pinch <= 0) {
    double dy = cr.yTarget - cr.y;
    cr.y += (dy > 0 ? 1 : -1) * std::min(std::fabs(dy), 1.8 * dt);
    cr.y = clampd(cr.y, 18, 19);
    if (std::fabs(cr.yTarget - cr.y) <= 0.01) { cr.y = cr.yTarget; cr.escapeRow = false; cr.rowT = rnd(20, 40); }
  } else if (cr.mode != C_SLEEP && cr.pinch <= 0) {
    cr.rowT -= dt;
    if (cr.rowT <= 0) { cr.rowT = rnd(20, 40); cr.yTarget = (cr.yTarget == 18) ? 19 : 18; }
    double dy = cr.yTarget - cr.y;
    if (std::fabs(dy) > 0.01) cr.y += (dy > 0 ? 1 : -1) * std::min(std::fabs(dy), 0.25 * dt);
  }

  if (cr.modeT <= 0) pickCrabMode();

  double speed = 0;
  switch (cr.mode) {
    case C_SLEEP: speed = 0; break;
    case C_WANDER:
      speed = 0.75;
      if (rnd(0, 1) < dt * 0.4) cr.dir = -cr.dir;
      break;
    case C_CHASE: speed = 2.0; cr.dir = M.cursor.x > cx ? 1 : -1; break;
    case C_FLEE: speed = 3.4; cr.dir = M.cursor.x > cx ? -1 : 1; break;
    case C_DODGE: speed = 1.6; if (cr.dodgeDir) cr.dir = cr.dodgeDir; break;
  }
  if (cr.pinch > 0) speed = 0;
  cr.speed = speed;
  cr.x += cr.dir * speed * dt;
  cr.x = clampd(cr.x, 1.5, COLS - 2.5 - 9);
  cr.walk += speed * dt;
  if (speed > 0 && cr.mode != C_SLEEP) {
    cr.stride += speed * dt;
    if (cr.stride > 1.2) {
      cr.stride = 0;
      Puff p;
      p.x = cr.x + (cr.dir > 0 ? 0 : 8);
      p.y = cr.y + 1;
      p.age = 0;
      M.puffs.push_back(p);
    }
  }
  // 让路
  if (cr.mode != C_DODGE && cr.pinch <= 0) {
    for (const Fish& f : M.fish) {
      if (f.mode == F_SLEEP) continue;
      if (f.y < cr.y - 2.2) continue;
      double dx = f.x + f.len / 2.0 - cx;
      if (std::fabs(dx) > 5.5) continue;
      double p = (cr.mode == C_SLEEP) ? dt * 0.18 : dt * 2.2;
      if (rnd(0, 1) < p) {
        cr.mode = C_DODGE;
        cr.modeT = rnd(0.6, 1.2);
        cr.dodgeDir = dx > 0 ? -1 : 1;
        break;
      }
    }
  }
}
