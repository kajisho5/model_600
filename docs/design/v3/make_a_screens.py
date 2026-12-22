#!/usr/bin/env python3
"""MODEL 600 GUI v3：採用した A（流れ）の全画面の見本を作る。

    python3 docs/design/v3/make_a_screens.py <chrome-headless-shell のパス>

svg/a/ に全画面、renders/ に一覧（a_units_ja・a_units_en・a_trouble・a_calibration・a_compact）。
"""
import math
import random
import subprocess
import sys

from PIL import ImageFont

from make_concepts import A as C, GAPS, HERE, Svg, button, segmented, signed, speech

N = 374
X0, X1, Y0, Y1 = 72, 820, 62, 292
YB = 330   # UNIT 02〜04 は操作が少ないので、帯を高くする
RX, RR = 852, 1068


FONTS = {w: ImageFont.truetype(str(HERE.parents[2] / "resources/fonts" / f), 100) for w, f in ((600, "Inter-SemiBold.otf"), (700, "Inter-Bold.otf"))}


def width(t, size, weight=600):
    """文字列の幅。英数字は同梱の Inter で測り、日本語は全角として数える。"""
    latin = "".join(ch for ch in t if ord(ch) < 0x2E80)
    return (FONTS[weight].getlength(latin) / 100 + sum(1 for ch in t if ord(ch) >= 0x2E80)) * size


def tr(lang, ja, en):
    return ja if lang == "ja" else en


def talk_curve(n=N):
    talk = [not any(a <= i / n < b for a, b in GAPS) for i in range(n)]
    out, d = [], 0.0
    for t in talk:
        d += ((1.0 if t else 0.0) - d) * (.35 if t else .10)
        out.append(d)
    return talk, out


# ---- 部品 -------------------------------------------------------------------
def header(s, lang, me, states=("on",) * 5, counts=(1,) * 5, warn=None):
    names = [("声", "VOICE"), ("通話", "CALL"), ("ゲーム", "GAME"), ("BGM", "BGM"), ("全体", "MASTER")]
    titles = [("ボーカル", "Vocal"), ("通話", "Call"), ("ゲーム", "Game"), ("BGM", "BGM"), ("配信全体", "Master")]
    title = tr(lang, *titles[me])
    s.text(32, 38, title, 22, C["ink"], 700)
    x = 32 + width(title, 22, 700) + 14
    s.text(x, 38, "MODEL 600", 13, C["sub"], 600)
    if warn:
        x += 92
        s.path([(x, 38), (x + 8, 24), (x + 16, 38)], C["warn"], close=True)
        s.text(x + 24, 38, warn, 14, C["warn"], 700)
    x = s.w - 32
    for i in reversed(range(5)):
        t = tr(lang, *names[i]) if lang == "ja" else names[i][1].capitalize() if names[i][1] != "BGM" else "BGM"
        if counts[i] > 1:
            t += f" ×{counts[i]}"
        st = states[i]
        s.text(x, 36, t, 13, C["ink"] if i == me else C["sub"], 700 if i == me else 500, "end", 0, 'opacity=".55"' if st == "none" else "")
        dx = x - width(t, 13) - 11
        col = C["ink"] if i == me else C["sub"]
        if st == "on":
            s.dot(dx, 31.5, 4, col)
        elif st == "silent":
            s.dot(dx, 31.5, 3.4, "none", f'stroke="{col}" stroke-width="1.4"')
        else:
            s.line(dx - 4, 31.5, dx + 4, 31.5, col, 1.4, 'opacity=".55"')
        x = dx - 20


def slide(s, x, y, w, v, lo, hi, base, alert=None):
    pos = lambda d: x + w * (d - lo) / (hi - lo)
    s.line(x, y, x + w, y, C["rule"], 4, 'stroke-linecap="round"')
    s.line(pos(base), y - 9, pos(base), y + 9, C["sub"], 1.5)
    s.line(pos(base), y, pos(v), y, alert or C["ink"], 4)
    s.rect(pos(v) - 7, y - 12, 14, 24, alert or C["ink"], 3)


def field(s, x, y, w, label, v, lo, hi, base, unit="dB", off=False):
    """名前と値を上、スライダーを下に置く 1 組。"""
    s.text(x, y, label, 14, C["sub"] if off else C["ink"], 600)
    val = signed(v) if unit == "dB" else f"{v:.1f}"
    s.text(x + w, y, f"{val} {unit}", 15, C["sub"] if off else C["ink"], 700, "end")
    if off:
        s.add('<g opacity=".45">')
    slide(s, x + 2, y + 28, w - 4, v, lo, hi, base)
    if off:
        s.add("</g>")


def switch(s, x, y, label, on, lang, size=13):
    """左に名前、右にスイッチと「オン／オフ」。戻り値は右端。"""
    s.text(x, y + 4.5, label, size, C["ink"], 600)
    x += width(label, size) + 12
    s.rect(x, y - 10, 36, 20, C["ink"] if on else C["face"], 10, "" if on else f'stroke="{C["sub"]}" stroke-width="1.2"')
    s.dot(x + (26 if on else 10), y, 6.5, C["ground"] if on else C["sub"])
    t = tr(lang, "オン" if on else "オフ", "On" if on else "Off")
    s.text(x + 44, y + 4.5, t, size, C["ink"] if on else C["sub"], 600)
    return x + 44 + width(t, size)


def readout(s, value, rows, bad=False):
    s.text(RX - 4, 124, value, 66, C["stop"] if bad else C["ink"], 700, sp=-2.5)
    s.text(RR, 124, "dB", 18, C["sub"], 600, "end")
    for i, (k, v) in enumerate(rows):
        s.text(RX, 152 + i * 22, k, 13, C["sub"])
        s.text(RR, 152 + i * 22, v, 14, C["ink"], 700, "end")


def level(d, y0, y1):
    return y0 + (y1 - y0) * min(1, max(0, -d / 48))


def grid(s, lang, y0=Y0, y1=Y1, good=True, marks=(0, -9, -20, -40)):
    if good:
        s.rect(X0, level(-9, y0, y1), X1 - X0, level(-20, y0, y1) - level(-9, y0, y1), C["band"])
    for d in marks:
        s.line(X0, level(d, y0, y1), X1, level(d, y0, y1), C["rule"], 1)
        s.text(X0 - 10, level(d, y0, y1) + 4.5, d, 13, C["sub"], 500, "end")
    if good:
        s.text(X0 + 10, level(-9, y0, y1) + 20, tr(lang, "ちょうどいい", "Just right"), 13, C["ink"], 600)


def shape(vals, y0, y1, n=None):
    n = n or len(vals)
    return [(X0 + (X1 - X0) * i / (n - 1), level(min(v, -.4), y0, y1)) for i, v in enumerate(vals)]


def mountain(s, vals, y0, y1, fill, extra=""):
    s.path([(X0, y1)] + shape(vals, y0, y1) + [(X1, y1)], fill, close=True, extra=extra)


def talking(s, talk, y0, y1, x0=X0, x1=X1):
    start = None
    for i, t in enumerate(talk + [False]):
        if t and start is None:
            start = i
        if not t and start is not None:
            s.rect(x0 + (x1 - x0) * start / len(talk), y0, (x1 - x0) * (i - start) / len(talk), y1 - y0, C["band"])
            start = None


def axis(s, lang, y, note=None, x0=X0, x1=X1):
    s.text(x0, y + 20, tr(lang, "20秒前", "20 s ago"), 12, C["sub"])
    s.text(x1, y + 20, tr(lang, "いま", "Now"), 12, C["ink"], 700, "middle")
    if note:
        s.text((x0 + x1) / 2, y + 20, note, 12, C["sub"], 500, "middle")


def status(s, lang, text=None):
    s.text(RR, 460, text or tr(lang, "動作中   48 kHz   2 ch", "Running   48 kHz   2 ch"), 12, C["sub"], 500, "end")


# ---- UNIT 01 ----------------------------------------------------------------
def unit01(lang="ja", bad=False, warn=None, silent=False):
    s = Svg(1100, 480, C["ground"])
    header(s, lang, 0, warn=warn)
    grid(s, lang)
    if silent:
        s.line(X0, Y1, X1, Y1, C["wave"], 2)
        s.text((X0 + X1) / 2, 236, tr(lang, "マイクの音が来ていません", "No sound from the mic"), 20, C["warn"], 700, "middle")
        s.text((X0 + X1) / 2, 262, tr(lang, "マイクのミュートと、OBS で選んだ入力を確認してください", "Check the mic mute and the input selected in OBS"), 14, C["ink"], 500, "middle")
    else:
        v = speech(7, N, -11, 9, GAPS)
        if bad:
            v = [d + 10 * min(1, max(0, (i / N - .52) / .03)) for i, d in enumerate(v)]
        mountain(s, v, Y0, Y1, C["wave"])
        if bad:
            s.add(f'<clipPath id="over"><rect x="{X0}" y="{Y0}" width="{X1 - X0}" height="{level(-9, Y0, Y1) - Y0}"/></clipPath>')
            mountain(s, v, Y0, Y1, C["stop"], 'clip-path="url(#over)"')
    s.line(X1, Y0 - 4, X1, Y1 + 4, C["ink"], 2)
    axis(s, lang, Y1)
    avg, cut = tr(lang, "直近3秒の平均", "Last 3 s"), tr(lang, "抑えた量", "Held back")
    if silent:
        readout(s, "—", [(avg, "–– LUFS"), (cut, "0.0 dB")])
    elif bad:
        readout(s, "-1.8", [(avg, "-6.2 LUFS"), (cut, "-8.2 dB")], True)
        s.text(RX, 200, tr(lang, "大きすぎます。入力を下げてください", "Too loud. Turn the mic down."), 12.5 if lang == "ja" else 14, C["stop"], 700)
    else:
        readout(s, "-12.4", [(avg, "-14.1 LUFS"), (cut, "-2.4 dB")])
    hold = tr(lang, "押している間", "while held")
    button(s, RX, 218, 104, 74, tr(lang, "ピー音", "Bleep"), C, 16, sub=hold)
    button(s, RX + 112, 218, 104, 74, tr(lang, "咳を消す", "Mute cough"), C, 16 if lang == "ja" else 14, sub=hold)
    y = 346
    s.text(32, y + 5, tr(lang, "マイクの入力", "Mic input"), 14, C["ink"], 600)
    slide(s, 140, y, 230, 6, -18, 24, 0, C["stop"] if bad else None)
    s.text(436, y + 5, "+6.0", 15, C["stop"] if bad else C["ink"], 700, "end")
    s.text(472, y + 5, tr(lang, "出力", "Output"), 14, C["ink"], 600)
    slide(s, 530, y, 226, 0, -24, 24, 0)
    s.text(804, y + 5, "0.0", 15, C["ink"], 700, "end")
    button(s, RX, y - 20, 216, 40, tr(lang, "10秒で自動調整", "Set up in 10 seconds"), C, 14, strong=True)
    y = 402
    s.text(32, y + 5, tr(lang, "声の感じ", "Voice"), 14, C["ink"], 600)
    if lang == "ja":
        segmented(s, 140, y - 17, ["やわらか", "放送", "大声"], 1, C, [84, 68, 68])
        s.text(396, y + 5, "響き", 14, C["ink"], 600)
        segmented(s, 432, y - 17, ["なし", "カラオケ", "お風呂", "ホール", "洞窟", "ラジオ"], 0, C, [54, 74, 64, 64, 52, 64])
    else:
        segmented(s, 96, y - 17, ["Soft", "Broadcast", "Loud"], 1, C, [58, 88, 58])
        s.text(334, y + 5, "Effect", 14, C["ink"], 600)
        segmented(s, 388, y - 17, ["None", "Karaoke", "Bath", "Hall", "Cave", "Radio"], 0, C, [64, 84, 62, 62, 66, 78])
    button(s, RX, y - 17, 216, 34, tr(lang, "加工前の音と比べる", "Compare with original"), C, 13)
    y = 453
    x = switch(s, 32, y, tr(lang, "片側だけの声を中央に", "Centre one-sided mic"), True, lang)
    s.text(x + 32, y + 4.5, tr(lang, "先読み", "Look-ahead"), 13, C["ink"], 600)
    x += 32 + width(tr(lang, "先読み", "Look-ahead"), 13) + 12
    x = segmented(s, x, y - 13, ["1.5 ms", "0 ms"], 0, C, [64, 56], 26, 12)
    s.text(x + 12, y + 4.5, tr(lang, "0 ms は音割れを防ぎにくくなります", "0 ms catches peaks less well"), 12, C["sub"])
    status(s, lang)
    return s


# ---- UNIT 02 ----------------------------------------------------------------
def unit02(lang="ja"):
    s = Svg(1100, 480, C["ground"])
    header(s, lang, 1)
    talk, duck = talk_curve()
    ym, yr0, yr1 = 242, 254, 330
    talking(s, talk, Y0, yr1)
    grid(s, lang, Y0, ym, False)
    guest = [v - 3.5 * k for v, k in zip(speech(21, N, -11, 8, [(.02, .11), (.2, .30), (.55, .70), (.86, .93)]), duck)]
    mountain(s, guest, Y0, ym, C["wave"])
    s.text(X0 - 10, (yr0 + yr1) / 2 + 4.5, "0", 13, C["sub"], 500, "end")
    mid = (yr0 + yr1) / 2
    ride = [4.2 * math.sin(i * .021 + 1) + 1.6 * math.sin(i * .058) - 3.2 * duck[i] for i in range(N)]
    pts = [(X0 + (X1 - X0) * i / (N - 1), mid - v * 3) for i, v in enumerate(ride)]
    s.path([(X0, mid)] + pts + [(X1, mid)], C["ink"], close=True, extra='opacity=".85"')
    s.line(X0, mid, X1, mid, C["sub"], 1)
    s.text(X0 + 10, yr0 + 13, tr(lang, "自動で上げた量", "Turned up"), 12, C["ink"], 600)
    s.text(X0 + 10, yr1 - 5, tr(lang, "自動で下げた量", "Turned down"), 12, C["ink"], 600)
    s.line(X1, Y0 - 4, X1, yr1 + 4, C["ink"], 2)
    axis(s, lang, yr1, tr(lang, "明るい所は、あなたが話している間", "Lighter: while you talk"))
    readout(s, "-20.6", [(tr(lang, "直近3秒の平均", "Last 3 s"), "-17.8 LUFS"), (tr(lang, "自動の補正", "Auto level"), "-3.2 dB")])
    s.text(RX, 226, tr(lang, "あなたが話しているので", "You are talking, so the"), 14, C["ink"], 600)
    s.text(RX, 247, tr(lang, "相手の声を下げています", "call is turned down"), 14, C["ink"], 600)
    field(s, 32, 392, 320, tr(lang, "そろえる大きさ", "Target level"), -14.5, -24, -8, -14.5, "LUFS")
    field(s, 390, 392, 320, tr(lang, "話している間に下げる", "Turn down while I talk"), -3.5, -12, 0, 0)
    field(s, 748, 392, 320, tr(lang, "出力", "Output"), 0, -24, 24, 0)
    status(s, lang)
    return s


# ---- UNIT 03 ----------------------------------------------------------------
def unit03(lang="ja"):
    s = Svg(1100, 480, C["ground"])
    header(s, lang, 2)
    talk, duck = talk_curve()
    talking(s, talk, Y0, YB)
    grid(s, lang, Y0, YB, False, marks=(0, -20, -40))
    r = random.Random(5)
    raw = [-19 - 3 * k + r.uniform(-3, 2) for k in duck]
    for c, h in ((38, 21), (128, 13), (171, 22), (250, 20), (331, 21)):
        for i in range(c, min(N, c + 34)):
            raw[i] += h * math.exp(-(i - c) / 9)
    mountain(s, raw, Y0, YB, C["wave"], 'opacity=".34"')
    mountain(s, [min(v, -6.0) for v in raw], Y0, YB, C["wave"])
    y = level(-6, Y0, YB)
    s.line(X0, y, X1, y, C["ink"], 1.6, 'stroke-dasharray="7 5"')
    s.text(X0 - 10, y + 4.5, -6, 13, C["ink"], 700, "end")
    s.text(X0 + 110, y - 8, tr(lang, "音の上限", "Limit"), 13, C["ink"], 600)
    s.line(X1, Y0 - 4, X1, YB + 4, C["ink"], 2)
    axis(s, lang, YB, tr(lang, "明るい所は、あなたが話している間。薄い所は抑えた分", "Lighter: while you talk. Faint: held back"))
    readout(s, "-6.0", [(tr(lang, "直近3秒の平均", "Last 3 s"), "-19.4 LUFS"), (tr(lang, "抑えた量", "Held back"), "-4.6 dB")])
    s.text(RX, 226, tr(lang, "大きな音を抑えています", "Holding back a loud sound"), 14, C["ink"], 600)
    s.text(RX, 247, tr(lang, "声の高さの音を下げています", "Making room for your voice"), 14, C["ink"], 600)
    field(s, 32, 392, 320, tr(lang, "音の上限", "Limit"), -6, -12, 0, 0)
    field(s, 390, 392, 320, tr(lang, "声のために空ける", "Room for my voice"), -5, -12, 0, 0)
    field(s, 748, 392, 320, tr(lang, "出力", "Output"), 0, -24, 24, 0)
    status(s, lang)
    return s


# ---- UNIT 04 ----------------------------------------------------------------
def unit04(lang="ja", sing=False):
    s = Svg(1100, 480, C["ground"])
    header(s, lang, 3)
    talk, duck = talk_curve()
    talking(s, talk, Y0, YB)
    grid(s, lang, Y0, YB, False)
    r = random.Random(9)
    raw = [-14 + 2.2 * math.sin(i * .2) + 1.4 * math.sin(i * .47) + r.uniform(-1, 1) for i in range(N)]
    depth = 3.0 if sing else 8.5
    mountain(s, raw, Y0, YB, C["wave"], 'opacity=".34"')
    mountain(s, [v - depth * k for v, k in zip(raw, duck)], Y0, YB, C["wave"])
    s.line(X1, Y0 - 4, X1, YB + 4, C["ink"], 2)
    axis(s, lang, YB, tr(lang, "明るい所は、あなたが話している間。薄い所は下げた分", "Lighter: while you talk. Faint: how much was turned down"))
    readout(s, "-17.0" if sing else "-22.5", [(tr(lang, "直近3秒の平均", "Last 3 s"), "-20.1 LUFS" if sing else "-24.0 LUFS"),
                                             (tr(lang, "下げた量", "Turned down"), f"-{depth:.1f} dB")])
    s.text(RX, 226, tr(lang, "あなたが話しているので", "You are talking, so the"), 14, C["ink"], 600)
    s.text(RX, 247, tr(lang, "BGM を下げています", "music is turned down"), 14, C["ink"], 600)
    field(s, 32, 392, 320, tr(lang, "話している間に下げる", "Turn down while I talk"), -8.5, -12, 0, 0, off=sing)
    field(s, 390, 392, 320, tr(lang, "出力", "Output"), 0, -24, 24, 0)
    switch(s, 748, 388, tr(lang, "歌うとき（下げ幅を 3 dB に固定）", "Singing (turn down 3 dB only)"), sing, lang)
    switch(s, 748, 422, tr(lang, "離席中は BGM を戻す", "Bring music back while I'm away"), True, lang)
    status(s, lang)
    return s


# ---- UNIT 05 ----------------------------------------------------------------
def unit05(lang="ja", trouble=False):
    s = Svg(1100, 660, C["ground"])
    header(s, lang, 4, ("on", "on", "on", "none", "on") if trouble else ("on",) * 5, (1, 2, 1, 1, 1) if trouble else (1,) * 5)
    x0, x1, n = 148, 820, 336
    talk, duck = talk_curve(n)
    lanes = [(("声", "Voice"), speech(7, n, -11, 9, GAPS), "-12.4", 0.0, 122),
             (("通話", "Call"), [v - 3.5 * k for v, k in zip(speech(21, n, -14, 8, [(.02, .11), (.2, .30), (.55, .70), (.86, .93)]), duck)], "-20.6", 1.5, 78),
             (("ゲーム", "Game"), [-17 - 5 * k + random.Random(i).uniform(-4, 2) + 5 * math.exp(-((i % 61) / 7)) for i, k in enumerate(duck)], "-19.3", 0.0, 78),
             (("BGM", "Music"), [-14 - 8.5 * k + 1.6 * math.sin(i * .42) + random.Random(i + 900).uniform(-1, 1) for i, k in enumerate(duck)], "-22.5", -2.0, 78)]
    top, bottom = 66, 66 + 122 + 78 * 3 + 14 * 3
    talking(s, talk, top, bottom, x0, x1)
    y = top
    for k, (name, vals, now, trim, h) in enumerate(lanes):
        gone = trouble and k == 3
        cy = y + h / 2
        s.text(32, cy + 1, tr(lang, *name), 20 if k == 0 else 17, C["sub"] if gone else C["ink"], 700)
        s.line(x0, y + h, x1, y + h, C["rule"], 1)
        if gone:
            s.text(32, cy + 22, "–– dB", 14, C["sub"], 600)
            s.rect(x0, y, x1 - x0, h, C["ground"])
            s.line(x0, y + h, x1, y + h, C["rule"], 1)
            s.text((x0 + x1) / 2, cy + 5, tr(lang, "つながっていません。BGM の音源に「BGM」のフィルタを追加してください",
                                             "Not connected. Add the BGM filter to your music source"), 14, C["ink"], 500, "middle")
        else:
            pts = [(x0 + (x1 - x0) * i / (n - 1), level(min(v, -.4), y, y + h)) for i, v in enumerate(vals)]
            s.path([(x0, y + h)] + pts + [(x1, y + h)], C["ink"] if k == 0 else C["wave"], close=True, extra="" if k == 0 else 'opacity=".72"')
            s.text(32, cy + 22, f"{now} dB", 14, C["sub"], 600)
        if not gone:
            s.text(RX, cy - 12, tr(lang, "音量の調整", "Volume"), 13, C["sub"])
            s.text(RR, cy - 12, signed(trim), 15, C["ink"], 700, "end")
            slide(s, RX + 4, cy + 12, 208, trim, -12, 12, 0)
        y += h + 14
    s.line(x1, top - 4, x1, bottom + 4, C["ink"], 2)
    axis(s, lang, bottom, tr(lang, "明るい所は、あなたが話している間", "Lighter: while you talk"), x0, x1)
    y = 556
    lufs = -8.6 if trouble else -12.1
    col = C["stop"] if trouble else C["ink"]
    s.text(32, y + 1, f"{lufs}", 44, col, 700, sp=-1.5)
    s.text(162, y - 15, "LUFS", 13, C["sub"], 600)
    s.text(162, y + 1, tr(lang, "配信全体の平均", "Whole stream"), 13, C["sub"])
    bx, bw = 290, 250
    px = lambda v: bx + bw * (v + 20) / 14
    s.line(bx, y - 12, bx + bw, y - 12, C["rule"], 4, 'stroke-linecap="round"')
    s.line(px(-13.5), y - 12, px(-10.5), y - 12, C["wave"], 12)
    s.path([(px(lufs), y - 20), (px(lufs) - 6, y - 30), (px(lufs) + 6, y - 30)], col, close=True)
    if trouble:
        s.text(bx + bw / 2, y + 12, tr(lang, "YouTube の目安より大きいです", "Louder than the YouTube guide"), 12.5, col, 700, "middle")
    else:
        s.text(px(-12), y + 12, tr(lang, "YouTube の目安", "YouTube guide"), 12, C["sub"], 500, "middle")
    rows = [(tr(lang, "ピーク", "Peak"), "-0.4 dB" if trouble else "-5.0 dB", trouble), (tr(lang, "直近3秒", "Last 3 s"), "-8.1 LUFS" if trouble else "-12.0 LUFS", False),
            (tr(lang, "左右のずれ", "Left / right"), tr(lang, "逆になっています", "Out of phase") if trouble else tr(lang, "なし", "OK"), trouble)]
    for i, (k, v, b) in enumerate(rows):
        s.text(600 + i * 160, y - 15, k, 13, C["sub"])
        s.text(600 + i * 160, y + 5, v, 16, C["stop"] if b else C["ink"], 700)
    y = 606
    s.text(32, y + 5, tr(lang, "場面", "Scene"), 14, C["ink"], 600)
    segmented(s, 82, y - 18, ["FPS", tr(lang, "雑談", "Talk"), tr(lang, "歌枠", "Singing"), "ASMR"], 1, C, [72, 72, 72, 72], 36)
    for i, t in enumerate([("チャプターを打つ", "Add chapter"), ("配信レポート", "Report"), ("モノラルで確認", "Check in mono"), ("表示をリセット", "Reset meters")]):
        button(s, [444, 604, 756, 912][i], y - 18, [152, 144, 148, 156][i], 36, tr(lang, *t), C, 13, strong=i == 0)
    s.text(32, 645, tr(lang, "合計が大きいので、全体を少し下げています" if trouble else "4 つの音とつながっています",
                       "Total is loud, so everything is turned down a little" if trouble else "Connected to 4 sounds"), 12, C["ink"] if trouble else C["sub"], 600 if trouble else 500)
    s.text(RR, 645, tr(lang, "先読み 1.5 ms   48 kHz   2 ch", "Look-ahead 1.5 ms   48 kHz   2 ch"), 12, C["sub"], 500, "end")
    return s


# ---- 10 秒の自動調整 ----------------------------------------------------------
def calibration(state, lang="ja"):
    s = Svg(640, 450, C["ground"])
    T = lambda ja, en: tr(lang, ja, en)
    s.text(32, 40, T("10秒で自動調整", "Set up in 10 seconds"), 18, C["ink"], 700)
    head, body = {
        "measuring": (T("この文を、いつもの声で読み続けてください", "Keep reading this in your normal voice"),
                      [T("「みなさんこんばんは、配信へようこそ。", "“Hello everyone, welcome back to the stream."), T("　今日も楽しい時間にしていきましょう。」", "  Let's make today a great one.”")]),
        "done": (T("調整できました", "All set"), [T("マイクの入力を +6.0 dB にしました。", "Mic input is now +6.0 dB."), T("このまま配信を始められます。", "You are ready to go live.")]),
        "clip": (T("声が大きすぎて、割れています", "Your voice is distorting"), [T("オーディオインターフェースの GAIN を左へ回して下げ、", "Turn the GAIN knob on your audio interface to the left,"), T("もう一度測ってください。設定は変えていません。", "then try again. Nothing was changed.")]),
        "silent": (T("声が聞こえませんでした", "We could not hear you"), [T("マイクのミュートと、OBS で選んだ入力を確認して、", "Check the mic mute and the input selected in OBS,"), T("もう一度測ってください。設定は変えていません。", "then try again. Nothing was changed.")]),
    }[state]
    col = {"clip": C["stop"], "silent": C["warn"]}.get(state, C["ink"])
    meas = state == "measuring"
    s.text(32, 88, head, 15 if meas else 24, C["sub"] if meas else col, 600 if meas else 700)
    for i, t in enumerate(body):
        s.text(32, (122 if meas else 120) + i * (32 if meas else 24), t, 22 if meas and lang == "ja" else 20 if meas else 15, C["ink"], 700 if meas else 500)
    x0, x1, y0, y1 = 66, 608, 186, 318
    yy = lambda d: level(d, y0, y1)
    s.rect(x0, yy(-9), x1 - x0, yy(-20) - yy(-9), C["band"])
    for d in (0, -9, -20, -40):
        s.line(x0, yy(d), x1, yy(d), C["rule"], 1)
        s.text(x0 - 8, yy(d) + 4.5, d, 12, C["sub"], 500, "end")
    n = 270
    base = {"measuring": -17, "done": -11, "clip": 1.5, "silent": -44}[state]
    vals = speech(33, n, base, 9 if state != "silent" else 3, [(.18, .23), (.47, .52), (.78, .82)] if state != "silent" else [])
    m = int(n * .62) if meas else n
    pts = [(x0 + (x1 - x0) * i / (n - 1), yy(min(v, 0))) for i, v in enumerate(vals[:m])]
    s.path([(x0, y1)] + pts + [(pts[-1][0], y1)], C["wave"], close=True)
    if state == "clip":
        s.add(f'<clipPath id="o"><rect x="{x0}" y="{y0}" width="{x1 - x0}" height="{yy(-3) - y0}"/></clipPath>')
        s.path([(x0, y1)] + pts + [(pts[-1][0], y1)], C["stop"], close=True, extra='clip-path="url(#o)"')
    if meas:
        s.line(pts[-1][0], y0 - 4, pts[-1][0], y1 + 4, C["ink"], 2)
    s.text(x0, y1 + 20, T("0秒", "0 s"), 12, C["sub"])
    s.text(x1, y1 + 20, T("10秒", "10 s"), 12, C["sub"], 500, "end")
    if meas:
        s.text(pts[-1][0], y1 + 20, T("6.2秒", "6.2 s"), 12, C["ink"], 700, "middle")
    facts = {"measuring": [(T("あと", "Left"), T("3.8 秒", "3.8 s")), (T("いまの声", "Voice now"), "-17.6 dB"), (T("声の割合", "Voice heard"), "78 %")],
             "done": [(T("声の大きさ", "Your voice"), "-17.4 dB"), (T("そろえた大きさ", "Set to"), "-11.4 dB"), (T("声の割合", "Voice heard"), "82 %")],
             "clip": [(T("割れた時間", "Distorted for"), T("1.8 秒", "1.8 s")), (T("マイクの入力", "Mic input"), T("変更なし", "Unchanged"))],
             "silent": [(T("声の割合", "Voice heard"), "3 %"), (T("必要な割合", "Needed"), "20 %"), (T("マイクの入力", "Mic input"), T("変更なし", "Unchanged"))]}[state]
    for i, (k, v) in enumerate(facts):
        s.text(32 + i * 116, 378, k, 13, C["sub"])
        s.text(32 + i * 116, 402, v, 17, C["ink"], 700)
    if state == "done":
        s.text(32, 432, T("オーディオインターフェースの GAIN は、1〜2 時の向きが目安です", "On your audio interface, set GAIN to about 1 to 2 o'clock"), 12, C["sub"])
    if meas:
        button(s, 484, 370, 124, 40, T("中止", "Cancel"), C, 14)
    else:
        a, b = (T("もう一度", "Again"), T("完了", "Done")) if state == "done" else (T("閉じる", "Close"), T("もう一度測る", "Try again"))
        button(s, 384, 370, 100, 40, a, C, 14)
        button(s, 492, 370, 116, 40, b, C, 14, strong=True)
    return s


# ---- 小さい表示 ---------------------------------------------------------------
def compact(lang, master=False, bad=False):
    s = Svg(1100, 76, C["ground"])
    s.text(24, 46, tr(lang, *(("配信全体", "Master") if master else ("ボーカル", "Vocal"))), 18, C["ink"], 700)
    x0, x1, y0, y1 = 124, 700, 10, 66
    s.rect(x0, level(-9, y0, y1), x1 - x0, level(-20, y0, y1) - level(-9, y0, y1), C["band"])
    s.line(x0, y1, x1, y1, C["rule"], 1)
    v = speech(7, 288, -11, 9, GAPS if not master else [])
    if bad:
        v = [d + 10 * min(1, max(0, (i / 288 - .52) / .03)) for i, d in enumerate(v)]
    pts = [(x0 + (x1 - x0) * i / 287, level(min(d, -.4), y0, y1)) for i, d in enumerate(v)]
    s.path([(x0, y1)] + pts + [(x1, y1)], C["wave"], close=True)
    if bad:
        s.add(f'<clipPath id="k"><rect x="{x0}" y="{y0}" width="{x1 - x0}" height="{level(-9, y0, y1) - y0}"/></clipPath>')
        s.path([(x0, y1)] + pts + [(x1, y1)], C["stop"], close=True, extra='clip-path="url(#k)"')
    s.line(x1, y0 - 2, x1, y1 + 2, C["ink"], 2)
    s.text(842, 51, "-1.8" if bad else "-5.0" if master else "-12.4", 38, C["stop"] if bad else C["ink"], 700, "end", -1.5)
    s.text(850, 51, "dB", 14, C["sub"], 600)
    rows = [(tr(lang, "直近3秒", "Last 3 s"), "-6.2 LUFS" if bad else "-12.0 LUFS" if master else "-14.1 LUFS"),
            (tr(lang, "全体の平均", "Whole stream"), "-12.1 LUFS") if master else (tr(lang, "抑えた量", "Held back"), "-8.2 dB" if bad else "-2.4 dB")]
    if bad:
        s.text(892, 32, tr(lang, "大きすぎます", "Too loud"), 14, C["stop"], 700)
        s.text(892, 54, tr(lang, "マイクの入力を下げてください", "Turn the mic down"), 13, C["ink"])
    else:
        for i, (k, val) in enumerate(rows):
            s.text(892, 32 + i * 22, k, 13, C["sub"])
            s.text(1076, 32 + i * 22, val, 14, C["ink"], 700, "end")
    return s


def main():
    sheets = {
        "a_units_ja": (1148, [unit01(), unit02(), unit03(), unit04(), unit05()]),
        "a_units_en": (1148, [unit01("en"), unit02("en"), unit03("en"), unit04("en"), unit05("en")]),
        "a_trouble": (1148, [unit01(bad=True), unit01(silent=True), unit01(warn="音楽が入っています。「BGM」のフィルタを使ってください"), unit04(sing=True), unit05(trouble=True)]),
        "a_calibration": (688, [calibration(k) for k in ("measuring", "done", "clip", "silent")] + [calibration("clip", "en")]),
        "a_compact": (1148, [compact("ja"), compact("ja", bad=True), compact("ja", master=True), compact("en")]),
    }
    out = HERE / "svg" / "a"
    out.mkdir(parents=True, exist_ok=True)
    for name, (w, boards) in sheets.items():
        imgs = []
        for i, b in enumerate(boards, 1):
            (out / f"{name}_{i}.svg").write_text(b.out(), encoding="utf-8")
            imgs.append(f'<img src="../svg/a/{name}_{i}.svg" style="display:block;margin:0 0 24px">')
        html = HERE / "renders" / f"{name}.html"
        html.write_text(f'<body style="margin:24px 24px 0;background:#8b9096">{"".join(imgs)}</body>', encoding="utf-8")
        h = 24 + sum(b.h + 24 for b in boards)
        subprocess.run([sys.argv[1], "--headless", "--no-sandbox", "--hide-scrollbars", "--allow-file-access-from-files", "--force-device-scale-factor=2",
                        f"--window-size={w},{h}", f"--screenshot={HERE / 'renders' / (name + '.png')}", html.as_uri()],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        html.unlink()


if __name__ == "__main__":
    main()
