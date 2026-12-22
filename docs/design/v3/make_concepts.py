#!/usr/bin/env python3
"""MODEL 600 GUI v3：方向の違う 3 案の見本（SVG）を作る。

    python3 docs/design/v3/make_concepts.py [chrome-headless-shell のパス]

svg/ に 9 枚（3 案 × UNIT 01 正常・UNIT 01 異常・UNIT 05）。Chrome のパスを渡すと renders/ に案ごとの一覧画像も作る。
"""
import math
import random
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
FONT = "Inter, 'Noto Sans CJK JP', 'Noto Sans JP', sans-serif"
SOURCES = ["声", "通話", "ゲーム", "BGM", "全体"]


class Svg:
    def __init__(self, w, h, ground):
        self.w, self.h, self.o = w, h, [f'<rect width="{w}" height="{h}" fill="{ground}"/>']
        self.n = 0

    def add(self, s):
        self.o.append(s)

    def rect(self, x, y, w, h, fill, r=0, extra=""):
        self.add(f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" rx="{r}" fill="{fill}" {extra}/>')

    def line(self, x1, y1, x2, y2, c, w=1, extra=""):
        self.add(f'<line x1="{x1:g}" y1="{y1:g}" x2="{x2:g}" y2="{y2:g}" stroke="{c}" stroke-width="{w}" {extra}/>')

    def path(self, pts, fill="none", stroke="none", w=1, close=False, extra=""):
        d = "M" + " L".join(f"{x:.1f} {y:.1f}" for x, y in pts) + (" Z" if close else "")
        self.add(f'<path d="{d}" fill="{fill}" stroke="{stroke}" stroke-width="{w}" stroke-linejoin="round" {extra}/>')

    def dot(self, x, y, r, fill, extra=""):
        self.add(f'<circle cx="{x:g}" cy="{y:g}" r="{r}" fill="{fill}" {extra}/>')

    def text(self, x, y, s, size, fill, weight=500, anchor="start", sp=0, extra=""):
        s = str(s).replace("&", "&amp;").replace("<", "&lt;").replace("-", "\u2212") if isinstance(s, (int, float)) or _num(s) else str(s)
        s = s.replace("  ", "\u2002")   # 連続した空白は詰められるので、幅のある空白に替える
        self.add(f'<text x="{x:g}" y="{y:g}" font-size="{size}" fill="{fill}" font-weight="{weight}" text-anchor="{anchor}" '
                 f'letter-spacing="{sp}" {extra}>{s}</text>')

    def out(self):
        return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{self.w}" height="{self.h}" viewBox="0 0 {self.w} {self.h}" '
                f'font-family="{FONT}" style="font-variant-numeric: tabular-nums; white-space: pre">' + "\n".join(self.o) + "</svg>\n")


def _num(s):
    return all(c in "0123456789.-+ dBLUFS" for c in s)


def segmented(s, x, y, items, on, c, w=None, h=34, size=13):
    """横並びの選択。選んだ所だけ面を反転する。戻り値は右端。"""
    ws = w or [18 + size * max(2, sum(1 if ord(ch) > 255 else .6 for ch in t)) for t in items]
    s.rect(x, y, sum(ws), h, c["face"], c["r"])
    for i, (t, wi) in enumerate(zip(items, ws)):
        if i == on:
            s.rect(x, y, wi, h, c["ink"], c["r"])
        s.text(x + wi / 2, y + h / 2 + size * .36, t, size, c["ground"] if i == on else c["sub"], 700 if i == on else 500, "middle")
        x += wi
    return x


def slider(s, x, y, w, v, lo, hi, c, alert=None):
    """0 を基準にした横のつまみ。0 から今の値までを太く描く。"""
    pos = lambda d: x + w * (d - lo) / (hi - lo)
    s.line(x, y, x + w, y, c["rule"], 4, 'stroke-linecap="round"')
    s.line(pos(0), y - 9, pos(0), y + 9, c["sub"], 1.5)
    s.line(pos(0), y, pos(v), y, alert or c["ink"], 4)
    s.rect(pos(v) - 7, y - 12, 14, 24, alert or c["ink"], c["knob"])


def signed(v):
    return "0.0" if abs(v) < .05 else f"{v:+.1f}"


def button(s, x, y, w, h, label, c, size=14, strong=False, sub=None):
    s.rect(x, y, w, h, c["ink"] if strong else c["face"], c["r"])
    ink = c["ground"] if strong else c["ink"]
    cy = y + h / 2 + size * .36
    s.text(x + w / 2, cy - (9 if sub else 0), label, size, ink, 700, "middle")
    if sub:
        s.text(x + w / 2, cy + 12, sub, 11, ink if strong else c["sub"], 500, "middle", 0, 'opacity=".85"')


def links(s, right, y, c, me):
    """つながっているユニット。動いていれば塗り、なければ輪だけ。"""
    x = right
    for i in reversed(range(5)):
        t = SOURCES[i]
        tw = sum(13 if ord(ch) > 255 else 10.5 for ch in t)
        s.text(x, y, t, 13, c["ink"] if i == me else c["sub"], 700 if i == me else 500, "end")
        s.dot(x - tw - 9, y - 4.5, 4, c["ink"] if i == me else c["sub"])
        x -= tw + 32
    s.text(x - 4, y, "つながり", 13, c["sub"], 500, "end")


def speech(seed, n, base, depth, gaps):
    """話し声らしい大きさの並び（dB）。gaps は黙っている区間 (開始, 終了)。0〜1 の位置で書く。"""
    r = random.Random(seed)
    ph = [r.random() * 6.28 for _ in range(4)]
    out = []
    for i in range(n):
        t = i / n
        syll = .5 + .5 * math.sin(t * 150 + ph[0]) * math.sin(t * 47 + ph[1])
        phrase = .5 + .5 * math.sin(t * 19 + ph[2])
        v = base - depth * (1 - syll) - 4 * (1 - phrase) + r.uniform(-1.2, 1.2)
        for a, b in gaps:
            v -= 40 * max(0, min(1, (t - a) / .012, (b - t) / .012))
        out.append(v)
    return out


GAPS = [(.10, .19), (.41, .52), (.74, .83)]


# =============================================================================
#  A 流れ：時間の帯
# =============================================================================
A = dict(ground="#262B33", face="#343B45", ink="#F1F3F5", sub="#AAB4BF", rule="#4A535F", wave="#B9C4CF", band="#323943",
         warn="#F5B83D", stop="#FF7A66", r=6, knob=3)


def head(s, c, title, me, x=32, y=38):
    s.text(x, y, title, 22, c["ink"], 700)
    s.text(x + 22 * len(title) + 14, y, "MODEL 600", 13, c["sub"], 600)
    links(s, s.w - 32, y - 2, c, me)


def a_unit01(bad):
    c, s = A, Svg(1100, 480, A["ground"])
    head(s, c, "ボーカル", 0)
    x0, x1, y0, y1 = 72, 820, 62, 292
    yy = lambda d: y0 + (y1 - y0) * min(1, max(0, -d / 48))
    s.rect(x0, yy(-9), x1 - x0, yy(-20) - yy(-9), c["band"])
    for d in (0, -9, -20, -40):
        s.line(x0, yy(d), x1, yy(d), c["rule"], 1)
        s.text(x0 - 10, yy(d) + 4.5, d, 13, c["sub"], 500, "end")
    n = 374
    v = speech(7, n, -11, 9, GAPS)
    if bad:
        v = [d + 10 * min(1, max(0, (i / n - .52) / .03)) for i, d in enumerate(v)]
    pts = [(x0 + (x1 - x0) * i / (n - 1), yy(min(d, -.4))) for i, d in enumerate(v)]
    s.path([(x0, y1)] + pts + [(x1, y1)], c["wave"], close=True)
    if bad:
        s.add(f'<clipPath id="over"><rect x="{x0}" y="{y0}" width="{x1 - x0}" height="{yy(-9) - y0}"/></clipPath>')
        s.path([(x0, y1)] + pts + [(x1, y1)], c["stop"], close=True, extra='clip-path="url(#over)"')
    s.text(x0 + 10, yy(-9) + 20, "ちょうどいい", 13, c["ink"], 600)
    s.line(x1, y0 - 4, x1, y1 + 4, c["ink"], 2)
    s.text(x0, y1 + 20, "20秒前", 12, c["sub"])
    s.text(x1, y1 + 20, "いま", 12, c["ink"], 700, "middle")

    rx = 852
    s.text(rx - 4, 132, "-1.8" if bad else "-12.4", 68, c["stop"] if bad else c["ink"], 700, sp=-2.5)
    s.text(1068, 132, "dB", 18, c["sub"], 600, "end")
    if bad:
        s.text(rx, 162, "大きすぎます", 16, c["stop"], 700)
        s.text(rx, 184, "マイクの入力を下げてください", 14, c["ink"])
    else:
        s.text(rx, 162, "配信での平均", 14, c["sub"])
        s.text(1068, 162, "-14.1 LUFS", 14, c["ink"], 600, "end")
        segmented(s, rx, 176, ["出力", "抑えた量"], 0, c, [108, 108], 30)
    button(s, rx, 222, 104, 70, "ピー音", c, 16, sub="押している間")
    button(s, rx + 112, 222, 104, 70, "咳を消す", c, 16, sub="押している間")

    y = 350
    gain = 6.0
    s.text(32, y + 5, "マイクの入力", 14, c["ink"], 600)
    slider(s, 140, y, 230, gain, -18, 24, c, c["stop"] if bad else None)
    s.text(436, y + 5, signed(gain), 15, c["stop"] if bad else c["ink"], 700, "end")
    s.text(476, y + 5, "出力", 14, c["ink"], 600)
    slider(s, 524, y, 230, 0, -24, 24, c)
    s.text(804, y + 5, "0.0", 15, c["ink"], 700, "end")
    button(s, rx, y - 20, 216, 40, "10秒で自動調整", c, 14, strong=True)

    y = 412
    s.text(32, y + 5, "声の感じ", 14, c["ink"], 600)
    segmented(s, 140, y - 17, ["やわらか", "放送", "大声"], 1, c, [84, 68, 68])
    s.text(396, y + 5, "響き", 14, c["ink"], 600)
    segmented(s, 440, y - 17, ["なし", "カラオケ", "お風呂", "ホール", "洞窟", "ラジオ"], 0, c, [54, 74, 64, 64, 52, 64])
    button(s, rx, y - 17, 216, 34, "加工前の音と比べる", c, 13)
    s.text(32, 460, "片耳マイク救済  オン", 13, c["sub"])
    s.text(186, 460, "先読み  1.5 ms", 13, c["sub"])
    s.text(1068, 460, "48 kHz  2 ch", 13, c["sub"], 500, "end")
    return s


def a_unit05():
    c, s = A, Svg(1100, 660, A["ground"])
    head(s, c, "全体", 4)
    x0, x1 = 148, 820
    n = 336
    voice = speech(7, n, -11, 9, GAPS)
    talk = [not any(a <= i / n < b for a, b in GAPS) for i in range(n)]
    # ならした「声が出ているか」。ほかの音はこれに合わせて下がる。
    duck, d = [], 0.0
    for t in talk:
        d += ((1.0 if t else 0.0) - d) * (.35 if t else .12)
        duck.append(d)
    lanes = [("声", voice, -12.4, 0.0, 122),
             ("通話", [v - 5 - 3.5 * k for v, k in zip(speech(21, n, -14, 8, [(0, .11), (.2, .42), (.55, .75), (.86, 1.1)]), duck)], -42.0, 1.5, 78),
             ("ゲーム", [-17 - 5 * k + random.Random(i).uniform(-4, 2) + 5 * math.exp(-((i % 61) / 7)) for i, k in enumerate(duck)], -19.3, 0.0, 78),
             ("BGM", [-16 - 11 * k + 1.6 * math.sin(i * .42) + random.Random(i + 900).uniform(-1, 1) for i, k in enumerate(duck)], -26.5, -2.0, 78)]
    y = 66
    top = y
    bottom = y + sum(l[4] for l in lanes) + 14 * 3
    start = None
    for i, t in enumerate(talk + [False]):
        if t and start is None:
            start = i
        if not t and start is not None:
            s.rect(x0 + (x1 - x0) * start / n, top, (x1 - x0) * (i - start) / n, bottom - top, c["band"])
            start = None
    for name, vals, now, trim, h in lanes:
        yy = lambda d, y=y, h=h: y + h * min(1, max(0, -d / 48))
        pts = [(x0 + (x1 - x0) * i / (n - 1), yy(min(v, -.4))) for i, v in enumerate(vals)]
        s.path([(x0, y + h)] + pts + [(x1, y + h)], c["ink"] if name == "声" else c["wave"], close=True, extra="" if name == "声" else 'opacity=".72"')
        s.line(x0, y + h, x1, y + h, c["rule"], 1)
        s.text(32, y + h / 2 + 1, name, 17 if name != "声" else 20, c["ink"], 700)
        s.text(32, y + h / 2 + 22, f"{now:.1f} dB", 14, c["sub"], 600)
        s.text(852, y + h / 2 - 12, "音量の調整", 13, c["sub"])
        s.text(1068, y + h / 2 - 12, signed(trim), 15, c["ink"], 700, "end")
        slider(s, 856, y + h / 2 + 12, 208, trim, -12, 12, c)
        y += h + 14
    s.line(x1, top - 4, x1, bottom + 4, c["ink"], 2)
    s.text(x0, bottom + 20, "20秒前", 12, c["sub"])
    s.text(x0 + (x1 - x0) * .295, bottom + 20, "明るい所は、あなたが話している間", 12, c["sub"], 500, "middle")
    s.text(x1, bottom + 20, "いま", 12, c["ink"], 700, "middle")

    y = 552
    s.text(32, y + 1, "-12.1", 44, c["ink"], 700, sp=-1.5)
    s.text(162, y - 15, "LUFS", 13, c["sub"], 600)
    s.text(162, y + 1, "配信全体の平均", 13, c["sub"])
    bx, bw = 290, 250
    px = lambda v: bx + bw * (v + 20) / 14
    s.line(bx, y - 12, bx + bw, y - 12, c["rule"], 4, 'stroke-linecap="round"')
    s.line(px(-13.5), y - 12, px(-10.5), y - 12, c["wave"], 12)
    s.path([(px(-12.1), y - 20), (px(-12.1) - 6, y - 30), (px(-12.1) + 6, y - 30)], c["ink"], close=True)
    s.text((px(-13.5) + px(-10.5)) / 2, y + 12, "YouTube の目安", 12, c["sub"], 500, "middle")
    for i, (k, v) in enumerate([("ピーク", "-5.0 dB"), ("直近3秒", "-12.0 LUFS"), ("左右のずれ", "なし")]):
        s.text(600 + i * 160, y - 15, k, 13, c["sub"])
        s.text(600 + i * 160, y + 5, v, 16, c["ink"], 700)
    y = 612
    s.text(32, y + 5, "場面", 14, c["ink"], 600)
    segmented(s, 78, y - 18, ["FPS", "雑談", "歌枠", "ASMR"], 1, c, [72, 72, 72, 72], 36)
    for i, (t, w) in enumerate([("チャプターを打つ", 164), ("配信レポート", 132), ("モノラルで確認", 140), ("表示をリセット", 140)]):
        button(s, [448, 622, 764, 914][i], y - 18, w, 36, t, c, 13, strong=i == 0)
    return s


# =============================================================================
#  B ものさし：1 本の目盛り
# =============================================================================
B = dict(ground="#E6EAED", face="#F8FAFB", ink="#1D2429", sub="#56616A", rule="#BCC5CC", band="#F8FAFB", bar="#3A474F",
         warn="#B96A00", stop="#C93420", r=18, knob=7)


def b_scale(s, c, x0, x1, y, h, labels=True):
    xx = lambda d: x0 + (x1 - x0) * (1 + max(-60, d) / 60)
    for d in sorted(set(range(-60, 1, 2)) - {-10, -8} | {-9}):
        big = d == -9 or d % 10 == 0
        s.line(xx(d), y, xx(d), y + (12 if big else 6), c["sub"] if big else c["rule"], 1.5 if big else 1)
    for d in (-60, -50, -40, -30, -20, -9, 0):
        s.text(xx(d), y + 30, d, 14, c["sub"], 600, "middle")
    return xx


def b_unit01(bad):
    c, s = B, Svg(1100, 480, B["ground"])
    head(s, c, "ボーカル", 0)
    x0, x1, y = 40, 1060, 170
    xx = lambda d: x0 + (x1 - x0) * (1 + d / 60)
    now = -1.8 if bad else -12.4
    s.rect(xx(-20), y - 16, xx(-9) - xx(-20), 96, c["face"], 10)
    s.rect(x0, y, xx(0) - x0, 64, c["rule"], 8, 'opacity=".55"')
    if bad:
        s.rect(x0, y, xx(-9) - x0 + 8, 64, c["bar"], 8)
        s.rect(xx(-9), y, xx(now) - xx(-9), 64, c["stop"])
    else:
        s.rect(x0, y, xx(now) - x0, 64, c["bar"], 8)
        s.rect(xx(now) - 10, y, 10, 64, c["bar"])
    s.line(xx(-10.9 if not bad else -.6), y, xx(-10.9 if not bad else -.6), y + 64, c["stop"] if bad else c["ink"], 3)
    b_scale(s, c, x0, x1, y + 86, 0)
    mid = (xx(-20) + xx(-9)) / 2
    if bad:
        s.text(xx(-9) - 170, 134, "-1.8", 84, c["stop"], 700, "end", -3)
        s.text(xx(-9) - 156, 98, "大きすぎます", 19, c["stop"], 700)
        s.text(xx(-9) - 156, 126, "下の「マイクの入力」を左へ動かしてください", 15, c["ink"], 500)
    else:
        s.text(mid, 134, "-12.4", 84, c["ink"], 700, "middle", -3)
        s.text(mid + 122, 134, "dB", 20, c["sub"], 600)
        s.text(mid - 118, 116, "いまの声", 15, c["sub"], 600, "end")
        s.text(mid - 118, 136, "ちょうどいい", 15, c["ink"], 700, "end")

    s.text(x0, 116, "配信での平均", 15, c["sub"])
    s.text(x0, 138, "-6.2 LUFS" if bad else "-14.1 LUFS", 17, c["ink"], 700)
    y = 330
    s.text(40, y + 5, "マイクの入力", 15, c["ink"], 700)
    slider(s, 152, y, 216, 6, -18, 24, c, c["stop"] if bad else None)
    s.text(434, y + 6, "+6.0", 17, c["stop"] if bad else c["ink"], 700, "end")
    s.text(40, y + 57, "出力", 15, c["ink"], 700)
    slider(s, 152, y + 52, 216, 0, -24, 24, c)
    s.text(434, y + 58, "0.0", 17, c["ink"], 700, "end")
    s.text(478, y + 5, "声の感じ", 15, c["ink"], 700)
    segmented(s, 556, y - 18, ["やわらか", "放送", "大声"], 1, c, [88, 72, 72], 36, 14)
    s.text(478, y + 57, "響き", 15, c["ink"], 700)
    segmented(s, 556, y + 34, ["なし", "カラオケ", "お風呂", "ホール", "洞窟", "ラジオ"], 0, c, [46, 68, 60, 60, 46, 60], 36, 13)
    button(s, 796 + 124, y - 18, 140, 36, "10秒で自動調整", c, 14, strong=True)
    button(s, 920, y + 34, 140, 36, "加工前と比べる", c, 14)
    y = 422
    s.text(40, y + 22, "片耳マイク救済  オン", 14, c["sub"])
    s.text(206, y + 22, "先読み  1.5 ms", 14, c["sub"])
    s.text(330, y + 22, "48 kHz  2 ch", 14, c["sub"])
    segmented(s, 478, y, ["出力を表示", "抑えた量を表示"], 0, c, [100, 126], 36, 13)
    button(s, 740, y - 4, 154, 44, "ピー音", c, 16)
    button(s, 906, y - 4, 154, 44, "咳を消す", c, 16)
    return s


def b_unit05():
    c, s = B, Svg(1100, 660, B["ground"])
    head(s, c, "全体", 4)
    x0, x1 = 128, 780
    xx = lambda d: x0 + (x1 - x0) * (1 + d / 60)
    rows = [("声", -12.4, 0, 0.0), ("通話", -20.6, 3.5, 1.5), ("ゲーム", -19.3, 5.0, 0.0), ("BGM", -26.5, 8.5, -2.0)]
    y = 74
    s.rect(xx(-20), y - 6, xx(-9) - xx(-20), 4 * 72 - 8, c["face"], 10)
    s.add(f'<pattern id="gave" width="7" height="7" patternUnits="userSpaceOnUse" patternTransform="rotate(45)"><rect width="7" height="7" fill="{c["ground"]}"/><rect width="2.4" height="7" fill="{c["sub"]}"/></pattern>')
    for name, now, gave, trim in rows:
        h = 48 if name == "声" else 34
        cy = y + 28
        s.rect(x0, cy - h / 2, xx(0) - x0, h, c["rule"], 6, 'opacity=".5"')
        s.rect(x0, cy - h / 2, xx(now) - x0, h, c["ink"] if name == "声" else c["bar"], 6)
        s.rect(xx(now) - 8, cy - h / 2, 8, h, c["ink"] if name == "声" else c["bar"])
        if gave:
            s.rect(xx(now), cy - h / 2, xx(now + gave) - xx(now), h, "url(#gave)")
            s.text(xx(now + gave) + 10, cy + 5, f"声に {gave:.1f} dB 譲る", 13, c["ink"], 600)
        s.text(40, cy + 6, name, 18, c["ink"], 700)
        s.text(xx(now) - 12, cy + 6, f"{now:.1f}", 17 if name != "声" else 20, c["face"], 700, "end")
        s.text(820, cy + 5, "調整", 13, c["sub"])
        slider(s, 862, cy, 134, trim, -12, 12, c)
        s.text(1060, cy + 6, signed(trim), 16, c["ink"], 700, "end")
        y += 72
    b_scale(s, c, x0, x1, y + 2, 0)
    s.line(40, 420, 1060, 420, c["rule"], 1.5)
    s.text(40, 476, "配信全体", 18, c["ink"], 700)
    s.text(40, 498, "平均の大きさ", 13, c["sub"])
    s.text(334, 500, "-12.1", 68, c["ink"], 700, "end", -2.5)
    s.text(344, 500, "LUFS", 16, c["sub"], 600)
    bx, bw = 440, 340
    px = lambda v: bx + bw * (v + 20) / 14
    s.rect(px(-13.5), 454, px(-10.5) - px(-13.5), 34, c["face"], 6)
    s.line(bx, 488, bx + bw, 488, c["sub"], 1.5)
    for v in range(-20, -5, 2):
        s.line(px(v), 482, px(v), 488, c["sub"], 1.5)
        s.text(px(v), 508, v, 13, c["sub"], 500, "middle")
    s.path([(px(-12.1), 484), (px(-12.1) - 8, 466), (px(-12.1) + 8, 466)], c["ink"], close=True)
    s.text(px(-12), 446, "YouTube の目安に入っています", 13, c["ink"], 600, "middle")
    for i, (k, v) in enumerate([("ピーク", "-5.0 dB"), ("直近3秒", "-12.0 LUFS"), ("左右のずれ", "なし")]):
        s.text(840, 456 + i * 26, k, 14, c["sub"])
        s.text(1060, 456 + i * 26, v, 15, c["ink"], 700, "end")
    y = 566
    s.text(40, y + 25, "場面", 15, c["ink"], 700)
    segmented(s, 92, y, ["FPS", "雑談", "歌枠", "ASMR"], 1, c, [76, 76, 76, 76], 40, 14)
    xs = 428
    for i, (t, w) in enumerate([("チャプターを打つ", 164), ("配信レポート", 142), ("モノラルで確認", 150), ("表示をリセット", 146)]):
        button(s, xs, y, w, 40, t, c, 14, strong=i == 0)
        xs += w + 10
    s.text(40, 638, "48 kHz  2 ch  先読み 1.5 ms", 13, c["sub"])
    return s


# =============================================================================
#  C 合流：音の通り道
# =============================================================================
C = dict(ground="#17383F", face="#24505A", ink="#F2F7F5", sub="#A9C6C7", rule="#3B6670", band="#1D444C", flow="#D5E5E1",
         warn="#FFC658", stop="#FF8673", r=17, knob=12)


def smooth(t):
    t = min(1, max(0, t))
    return t * t * (3 - 2 * t)


def c_stage(s, c, x, y0, y1, title, alert=False):
    s.line(x, y0, x, y1, c["stop"] if alert else c["sub"], 1.5)
    s.text(x + 12, y1 - 2, title, 16, c["stop"] if alert else c["ink"], 700)


def c_unit01(bad):
    c, s = C, Svg(1100, 480, C["ground"])
    head(s, c, "ボーカル", 0)
    cy, xa, xb = 152, 40, 1100
    r = random.Random(4)
    ph = [r.random() * 6 for _ in range(3)]
    top, bot = [], []
    for x in range(xa, xb + 1, 3):
        raw = 30 + 15 * math.sin(x * .052 + ph[0]) + 11 * math.sin(x * .117 + ph[1]) + 5 * math.sin(x * .29 + ph[2])
        raw = max(6, raw) * (1.0 if not bad else 1.75)
        even = 33 + 2.5 * math.sin(x * .06)
        k = smooth((x - 330) / 130)
        w = raw * (1 - k) + (even if not bad else 52 + 2 * math.sin(x * .3)) * k
        w = min(w, 74 if x < 210 or not bad else 54)
        top.append((x, cy - w)); bot.append((x, cy + w))
    s.path(top + bot[::-1], c["flow"], close=True)
    if bad:
        s.add(f'<clipPath id="hot"><rect x="210" y="50" width="{1100 - 210}" height="220"/></clipPath>')
        s.path(top + bot[::-1], c["stop"], close=True, extra='clip-path="url(#hot)"')
    s.text(52, cy + 6, "マイク", 16, c["ground"], 700)
    s.text(868, cy + 21, "-1.8" if bad else "-12.4", 62, c["ground"], 700, "start", -2)
    s.text(1062, cy + 21, "dB", 16, c["ground"], 700, "end")
    y1 = 268
    for x, t in ((210, "入力"), (430, "声の感じ"), (640, "響き"), (850, "出力")):
        c_stage(s, c, x, 72, y1, t, bad and t == "入力")

    slider(s, 226, 302, 130, 6, -18, 24, c, c["stop"] if bad else None)
    s.text(408, 308, "+6.0", 17, c["stop"] if bad else c["ink"], 700, "end")
    if bad:
        s.text(222, 342, "ここで割れています。", 14, c["stop"], 700)
        s.text(222, 364, "左へ動かしてください", 14, c["ink"])
    button(s, 40, 282, 150, 40, "10秒で自動調整", c, 14, strong=True)
    s.text(40, 348, "片耳マイク救済", 13, c["sub"]); s.text(190, 348, "オン", 13, c["ink"], 700, "end")
    for i, t in enumerate(["やわらか", "放送", "大声"]):
        s.rect(442, 282 + i * 38, 160, 34, c["ink"] if i == 1 else c["face"], c["r"])
        s.text(522, 304 + i * 38, t, 14, c["ground"] if i == 1 else c["ink"], 700 if i == 1 else 500, "middle")
    for i, t in enumerate(["なし", "カラオケ", "お風呂", "ホール", "洞窟", "ラジオ"]):
        xx, yy = 652 + (i % 2) * 88, 282 + (i // 2) * 38
        s.rect(xx, yy, 82, 34, c["ink"] if i == 0 else c["face"], c["r"])
        s.text(xx + 41, yy + 22, t, 13, c["ground"] if i == 0 else c["ink"], 700 if i == 0 else 500, "middle")
    slider(s, 866, 302, 130, 0, -24, 24, c)
    s.text(1062, 308, "0.0", 17, c["ink"], 700, "end")
    s.text(862, 348, "配信での平均", 13, c["sub"]); s.text(1062, 348, "-6.2 LUFS" if bad else "-14.1 LUFS", 14, c["ink"], 700, "end")
    s.text(862, 372, "抑えた量", 13, c["sub"]); s.text(1062, 372, "-8.2 dB" if bad else "-2.4 dB", 14, c["ink"], 700, "end")
    button(s, 40, 428, 200, 36, "加工前の音と比べる", c, 13)
    s.text(264, 451, "先読み 1.5 ms   48 kHz   2 ch", 13, c["sub"])
    s.text(706, 451, "押している間だけ", 13, c["sub"], 500, "end")
    button(s, 722, 422, 162, 44, "ピー音", c, 16)
    button(s, 898, 422, 164, 44, "咳を消す", c, 16)
    return s


def c_unit05():
    c, s = C, Svg(1100, 660, C["ground"])
    head(s, c, "全体", 4)
    x0, xm, x1 = 330, 800, 1100
    src = [("声", 122, 42, 0.0, 0.0, "-12.4"), ("通話", 230, 23, 3.5, 1.5, "-20.6"), ("ゲーム", 318, 25, 5.0, 0.0, "-19.3"), ("BGM", 408, 23, 8.5, -2.0, "-26.5")]
    # 合流後の並び：各帯の太さを足して 1 本にする
    keep = [w * (1 - g / 14) for _, _, w, g, _, _ in src]
    total = sum(keep) * 2
    cy = 256
    acc = cy - total / 2
    shades = ["#F2F7F5", "#B9D2CF", "#93B7B6", "#719C9E"]
    for i, (name, y, w, gave, trim, now) in enumerate(src):
        end = acc + keep[i]
        acc += keep[i] * 2
        top, bot = [], []
        for x in range(x0, x1 + 1, 4):
            k = smooth((x - 560) / (xm - 560))
            g = smooth((x - 420) / 70)
            ww = w + (keep[i] - w) * g + (1.8 * math.sin(x * .07 + i * 2) + 1.2 * math.sin(x * .19 + i)) * (1 - k)
            m = y + (end - y) * k
            top.append((x, m - ww - (.6 if k > .9 else 0))); bot.append((x, m + ww))
        s.path(top + bot[::-1], shades[i], close=True)
        s.text(40, y - 4, name, 20 if i == 0 else 17, c["ink"], 700)
        s.text(40, y + 17, f"{now} dB", 14, c["sub"], 600)
        slider(s, 142, y + 1, 112, trim, -12, 12, c)
        s.text(312, y + 7, signed(trim), 15, c["ink"], 700, "end")
        if gave:
            s.text(x0 + 10, y + 5, f"声に譲る", 13, c["ground"], 700)
            s.text(490, y + w + 17, f"-{gave:.1f} dB", 13, c["ink"], 600, "middle")
    s.text(864, cy - 26, "配信全体", 15, c["ground"], 700)
    s.text(856, cy + 36, "-12.1", 56, c["ground"], 700, "start", -2.5)
    s.text(1062, cy + 36, "LUFS", 15, c["ground"], 700, "end")
    bx, bw = 842, 220
    px = lambda v: bx + bw * (v + 20) / 14
    s.line(bx, 402, bx + bw, 402, c["rule"], 5, 'stroke-linecap="round"')
    s.line(px(-13.5), 402, px(-10.5), 402, c["flow"], 12)
    s.path([(px(-12.1), 393), (px(-12.1) - 7, 381), (px(-12.1) + 7, 381)], c["ink"], close=True)
    s.text(px(-12), 428, "YouTube の目安", 13, c["sub"], 500, "middle")
    s.line(40, 472, 1060, 472, c["rule"], 1.5)
    for i, (k, v) in enumerate([("ピーク", "-5.0 dB"), ("直近3秒", "-12.0 LUFS"), ("左右のずれ", "なし"), ("先読み", "1.5 ms"), ("形式", "48 kHz  2 ch")]):
        s.text(40 + i * 208, 502, k, 13, c["sub"])
        s.text(40 + i * 208, 526, v, 17, c["ink"], 700)
    y = 576
    s.text(40, y + 26, "場面", 15, c["ink"], 700)
    segmented(s, 92, y, ["FPS", "雑談", "歌枠", "ASMR"], 1, c, [76, 76, 76, 76], 40, 14)
    xs = 428
    for i, (t, w) in enumerate([("チャプターを打つ", 164), ("配信レポート", 142), ("モノラルで確認", 150), ("表示をリセット", 146)]):
        button(s, xs, y, w, 40, t, c, 14, strong=i == 0)
        xs += w + 10
    return s


def main():
    boards = {"a_flow": (a_unit01, a_unit05), "b_ruler": (b_unit01, b_unit05), "c_merge": (c_unit01, c_unit05)}
    (HERE / "svg").mkdir(exist_ok=True)
    for key, (u1, u5) in boards.items():
        for name, svg in ((f"{key}_unit01", u1(False)), (f"{key}_unit01_too_loud", u1(True)), (f"{key}_unit05", u5())):
            (HERE / "svg" / f"{name}.svg").write_text(svg.out(), encoding="utf-8")
    if len(sys.argv) < 2:
        return
    (HERE / "renders").mkdir(exist_ok=True)
    for key in boards:
        html = HERE / "renders" / f"{key}.html"
        imgs = "".join(f'<img src="../svg/{key}_{n}.svg" style="display:block;margin:0 0 24px">' for n in ("unit01", "unit01_too_loud", "unit05"))
        html.write_text(f'<body style="margin:24px 24px 0;background:#8b9096">{imgs}</body>', encoding="utf-8")
        subprocess.run([sys.argv[1], "--headless", "--no-sandbox", "--hide-scrollbars", "--allow-file-access-from-files",
                        "--force-device-scale-factor=2", "--window-size=1148,1716", f"--screenshot={HERE / 'renders' / (key + '.png')}", html.as_uri()],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        html.unlink()


if __name__ == "__main__":
    main()
