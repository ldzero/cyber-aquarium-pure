# 对比预览：当前「字形拼接」 vs 提案「参数化扫掠」
# 同一套调色板、同一尺寸（cellW=7, cellH=13, len=7 格），只换身体表示方式。
import math, os
from PIL import Image, ImageDraw, ImageFont

S = 4                      # 1 逻辑像素 = 4 屏幕像素
CELL_W, CELL_H = 7, 13     # 与 layoutFor("medium") 一致
NLEN = 7                   # 7 格长
L = NLEN * CELL_W          # 49 逻辑像素
FRAME_W, FRAME_H = 58, 32
GAP = 7
FRAMES = 4

BG   = (6, 20, 23)
WATER_TOP = (10, 44, 50)
WATER_BOT = (6, 26, 31)

# 青系 4 阶（对应 P::fishA = 0x6ef9ff 的明暗分层）
RAMP = [(24, 96, 112), (42, 148, 168), (74, 202, 220), (118, 250, 255)]
BAYER = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]

W = 6 + FRAMES * FRAME_W + (FRAMES - 1) * GAP + 6
H = 92

small = Image.new("RGB", (W, H), BG)
ds = ImageDraw.Draw(small)

# ---- 水色背景（按行渐变，一行一色，放大后是干净的色带）
for y in range(H):
    k = y / (H - 1)
    c = tuple(int(WATER_TOP[i] + (WATER_BOT[i] - WATER_TOP[i]) * k) for i in range(3))
    ds.line([(0, y), (W, y)], fill=c)

ROW1_Y = 20   # 字符鱼所在行的中心
ROW2_Y = 62   # 扫掠鱼所在行的中心


def ramp_color(v, x, y):
    """v∈[0,3] 连续值 → 4 阶抖动采样，制造点阵颗粒感"""
    i = int(v)
    if i >= 3:
        return RAMP[3]
    frac = v - i
    th = BAYER[y % 4][x % 4] / 16.0
    return RAMP[min(3, i + 1)] if frac > th else RAMP[i]


BH = 12.0  # 体高基准（逻辑像素）


def body_h(u):
    """体高剖面：尾柄收细 → 中段最厚 → 吻端椭圆收口"""
    if u < 0.12:
        return BH * (0.15 + 0.17 * (u / 0.12))
    if u < 0.62:
        k = (u - 0.12) / 0.50
        return BH * (0.32 + 0.68 * (k ** 0.70))
    if u < 0.90:
        k = (u - 0.62) / 0.28
        return BH * (1.0 - 0.15 * k)
    kk = min(1.0, (u - 0.90) / 0.10)
    return BH * (0.85 * math.sqrt(max(0.0, 1.0 - kk * kk)) + 0.02)


def spine_y(u, yc, phase, amp=5.8):
    """脊椎横向偏移：u=0 是尾、u=1 是头，摆幅从尾到头按幂次收敛"""
    return yc + amp * ((1.0 - u) ** 1.6) * math.sin(2 * math.pi * (u * 1.28) - phase)


def spine_slope(u, yc, phase, amp=5.8, du=1e-3):
    u0, u1 = max(0.0, u - du), min(1.0, u + du)
    return (spine_y(u1, yc, phase, amp) - spine_y(u0, yc, phase, amp)) / (u1 - u0)


def draw_sweep(ds, x_tail, yc, phase):
    amp = 5.8
    # ---- 身体：逐列竖直扫描（鱼近水平，列扫描不会漏列）
    for x in range(int(x_tail) - 1, int(x_tail + L) + 2):
        if x < 0 or x >= W:
            continue
        u = (x - x_tail) / L
        if u < 0 or u > 1:
            continue
        yc_c = spine_y(u, yc, phase, amp)
        hh = body_h(u) * 0.5
        y0, y1 = int(math.floor(yc_c - hh)), int(math.ceil(yc_c + hh))
        for y in range(y0, y1 + 1):
            if y < 0 or y >= H:
                continue
            dy = (y - yc_c) / max(0.6, hh)
            dist = abs(dy)
            if dist > 1.0:
                continue
            # 圆柱明暗：背侧压暗、中轴亮、腹侧回亮（鱼腹反光，是「层次」的来源）
            k = 1.0 - dist ** 1.7
            if dy > 0.25:
                k = min(1.0, k + 0.34 * (dy - 0.25))
            k *= 0.74 + 0.26 * math.sin(math.pi * min(1.0, u * 1.12))
            ds.point((x, y), ramp_color(k * 3.3, x, y))

    # ---- 背鳍：贴在体背中后段的一片薄鳍，隔点填充做出鳍条质感
    fin_wave = 0.7 + 0.3 * math.sin(phase * 1.0)
    up, dn = [], []
    for i in range(9):
        u = 0.32 + 0.30 * i / 8.0
        x = x_tail + u * L
        yb = spine_y(u, yc, phase, amp) - body_h(u) * 0.5
        up.append((x, yb - 2.1 * fin_wave * math.sin(math.pi * i / 8.0) ** 0.8))
        dn.append((x, yb))
    ds.polygon(dn + up[::-1], fill=RAMP[0])
    for i in range(9):
        if i % 2 == 0:
            ds.line([dn[i], up[i]], fill=RAMP[1])

    # ---- 尾鳍：绕尾柄根部旋转的燕尾分叉
    ut = 0.02
    xt, yt = x_tail + ut * L, spine_y(ut, yc, phase, amp)
    ang = math.atan(spine_slope(ut, yc, phase, amp))
    tail_swing = 0.24 * math.sin(2 * math.pi * (ut * 1.28) - phase + 1.1)
    for sgn in (-1, 1):
        a = ang + tail_swing + sgn * 0.62
        tip = (xt - 9.5 * math.cos(a), yt - 9.5 * math.sin(a))
        notch = (xt - 4.6 * math.cos(ang + tail_swing), yt - 4.6 * math.sin(ang + tail_swing))
        ds.polygon([(xt, yt + sgn * 2.0), notch, tip], fill=RAMP[1])
        ds.line([(xt, yt + sgn * 2.0), tip], fill=RAMP[0])
        ds.line([(xt, yt + sgn * 2.0), notch], fill=RAMP[0])

    # ---- 胸鳍：贴着体侧上下扇动
    uf = 0.72
    xf, yf = x_tail + uf * L, spine_y(uf, yc, phase, amp) + body_h(uf) * 0.30
    flap = 1.7 * math.sin(phase * 2.0)
    ds.polygon([(xf - 2.2, yf), (xf + 2.6, yf), (xf - 0.4, yf + 3.6 + flap)], fill=RAMP[0])
    ds.line([(xf - 2.2, yf), (xf - 0.4, yf + 3.6 + flap)], fill=RAMP[2])

    # ---- 鳃盖：一道深色界缝，把头和躯干分开
    ug = 0.80
    xg = x_tail + ug * L
    span = body_h(ug) * 0.38
    for y in range(int(spine_y(ug, yc, phase, amp) - span), int(spine_y(ug, yc, phase, amp) + span) + 1):
        ds.point((int(xg), y), fill=RAMP[0])

    # ---- 眼睛：深色瞳 + 一点高光
    ue = 0.875
    xe = x_tail + ue * L
    ye = spine_y(ue, yc, phase, amp) - body_h(ue) * 0.18
    ds.rectangle([xe - 1.2, ye - 1.2, xe + 0.4, ye + 0.4], fill=(8, 34, 42))
    ds.rectangle([xe - 0.2, ye - 0.2, xe + 0.4, ye + 0.4], fill=(236, 255, 255))


for f in range(FRAMES):
    phase = f * 1.15
    x_tail = 6 + f * (FRAME_W + GAP) + 5
    draw_sweep(ds, x_tail, ROW2_Y, phase)

# 放大到屏幕分辨率（最近邻，保住像素颗粒）
img = small.resize((W * S, H * S), Image.NEAREST)
d = ImageDraw.Draw(img)

# ---- 字符鱼（当前实现）：7 个字形，只能整格跳行
try:
    fbody = ImageFont.truetype("C:/Windows/Fonts/consola.ttf", int(CELL_H * S * 0.82))
except OSError:
    fbody = ImageFont.load_default()
BODY = "><(((·>"
for f in range(FRAMES):
    phase = f * 1.15
    c0 = 6 + f * (FRAME_W + GAP) + 5
    for i in range(NLEN):
        k = 1.0 - i / (NLEN - 1)
        dr = round(math.sin(phase - i * 0.85) * 0.62 * (k ** 3.2))
        cx = (c0 + i * CELL_W + CELL_W * 0.5) * S
        cy = (ROW1_Y + dr * CELL_H) * S
        tone = (110, 249, 255) if i >= NLEN - 3 else (78, 190, 205)
        d.text((cx, cy), BODY[i], font=fbody, fill=tone, anchor="mm")

# ---- 标签
try:
    fzh = ImageFont.truetype("C:/Windows/Fonts/msyh.ttc", 15 * 2)
    fzh_s = ImageFont.truetype("C:/Windows/Fonts/msyh.ttc", 13 * 2)
except OSError:
    fzh = fzh_s = fbody

d.text((6 * S, 4 * S), "现在：字形拼接", font=fzh, fill=(140, 165, 165))
d.text((6 * S, 44 * S), "提案：参数化扫掠", font=fzh, fill=(150, 245, 235))

os.makedirs(os.path.join(os.path.dirname(__file__), "out"), exist_ok=True)
out = os.path.join(os.path.dirname(__file__), "out", "sweep_compare.png")
img.save(out)
print(out, img.size)
