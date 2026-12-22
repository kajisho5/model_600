#!/usr/bin/env python3
# =============================================================================
#  MODEL 600 - "LICENSE" module (key entry for UNIT 05). Design samples, Step 2.
#
#  Draws every state as a self-contained SVG (svg/) and a 2x PNG (renders/).
#  Lamps, LEDs and buttons are the shipped sprites from resources/hw/; the plate
#  and bezels are drawn here and become a Blender render in Step 3.
#
#    CHROME=/path/to/headless_shell python3 docs/design/license/make_license.py
# =============================================================================
import base64
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "docs", "design", "v2"))
import make_textures as mt  # noqa: E402  (shared drawing helpers)

HW = os.path.join(ROOT, "resources", "hw")
SVG = os.path.join(HERE, "svg")
OUT = os.path.join(HERE, "renders")
W, H = 640, 450
LCD = "#FFB347"
LCD_DIM = "#8A5A1E"
CELL, GROUP_GAP, KEY_X, KEY_Y = 20, 18, 127, 160


def uri(path):
    with open(path, "rb") as f:
        return "data:image/png;base64," + base64.b64encode(f.read()).decode()


def sprite(name, cx, cy, w, h):
    return (f'<image href="{uri(os.path.join(HW, name + ".png"))}" x="{cx - w / 2:.1f}" y="{cy - h / 2:.1f}" '
            f'width="{w}" height="{h}"/>')


def lines(x, y, rows, size, fill, weight=600, lh=1.5):
    return "".join(mt.text(x, y + i * size * lh, r, size, fill, weight, "start", 0.2) for i, r in enumerate(rows))


def screw(x, y):
    return (f'<circle cx="{x}" cy="{y}" r="8" fill="url(#screw)" stroke="#08090A"/>'
            f'<path d="M{x - 4} {y - 4}L{x + 4} {y + 4}M{x + 4} {y - 4}L{x - 4} {y + 4}" stroke="#25282B" stroke-width="1.8"/>')


def window(x, y, w, h):
    return (f'<rect x="{x}" y="{y + 3}" width="{w}" height="{h}" rx="3" fill="#000" opacity=".45" filter="url(#soft)"/>'
            f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="2" fill="url(#bezel)" stroke="#0A0B0C"/>'
            f'<path d="M{x + 1} {y + h - 1}V{y + 1}H{x + w - 1}" fill="none" stroke="#7B7B78" stroke-opacity=".55"/>'
            f'<rect x="{x + 11}" y="{y + 11}" width="{w - 22}" height="{h - 22}" fill="#0B0805" stroke="#000"/>')


DEFS = ('<defs>'
        '<linearGradient id="plate" x1="0" y1="0" x2=".55" y2="1"><stop offset="0" stop-color="#565859"/>'
        '<stop offset=".28" stop-color="#2B2D2F"/><stop offset=".62" stop-color="#131518"/><stop offset="1" stop-color="#11151C"/></linearGradient>'
        '<linearGradient id="bezel" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#45464A"/>'
        '<stop offset=".5" stop-color="#292A2C"/><stop offset="1" stop-color="#1B1C1E"/></linearGradient>'
        '<radialGradient id="screw" cx=".35" cy=".3" r=".8"><stop offset="0" stop-color="#C9C9C5"/>'
        '<stop offset="1" stop-color="#5B5D5F"/></radialGradient>'
        '<filter id="soft" x="-10%" y="-10%" width="120%" height="130%"><feGaussianBlur stdDeviation="4"/></filter>'
        '<filter id="brush" x="0" y="0" width="100%" height="100%"><feTurbulence type="fractalNoise" baseFrequency="0.006 0.9" '
        'numOctaves="2" seed="6"/><feColorMatrix values="0 0 0 0 1  0 0 0 0 1  0 0 0 0 1  .55 0 0 0 -.2"/></filter></defs>')

STATES = {
    "1_enter": dict(
        steps=("now", "off", "off"), key="7K4QX2M9RT", lamp=("amber", True), title="キーを入力してください",
        body=["購入時に届いた SWL- で始まるキーです。", "まとめて貼り付けることもできます。"],
        note="10 / 20", seats=None, hint=["キーがない場合も、UNIT 01〜04 はそのまま使えます。"],
        buttons=(("閉じる", False), ("認証", None))),
    "2_verifying": dict(
        steps=("done", "now", "off"), key="7K4QX2M9RT5BHW8N3CVD", lamp=("amber", True), title="確認しています",
        body=["認証サーバーに問い合わせています。", "配信の音声には影響しません。"],
        note="VERIFYING", seats=None, hint=["接続先  sw-audio.seventh-well.com"],
        buttons=(("中止", False), ("認証", None))),
    "3_success": dict(
        steps=("done", "done", "done"), key="7K4QX2M9RT5BHW8N3CVD", lamp=("green", True), title="認証しました",
        body=["UNIT 05 が使えるようになりました。", "次回からはネット接続なしで起動できます。"],
        note="ACCEPTED", seats=1, hint=["あと 2 台の PC で使えます。"],
        buttons=(("", None), ("完了", True))),
    "4_typo": dict(
        steps=("done", "now", "off"), key="7K4QX2M9RT5BHW8N3CVE", lamp=("red", True), title="キーが見つかりません",
        body=["サーバーに登録のないキーです。", "届いたキーと見比べて直してください。"],
        note="CHECK KEY", seats=None, hint=["O は 0、I と L は 1 に自動で直します。"],
        buttons=(("閉じる", False), ("認証", None))),
    "5_seat_limit": dict(
        steps=("done", "now", "off"), key="7K4QX2M9RT5BHW8N3CVD", lamp=("red", True), title="3 台の PC で使用中です",
        body=["使わない方の PC でこの画面を開き、", "［解除］を押してから再試行してください。"],
        note="PC LIMIT", seats=3, hint=["手元にない PC は、次のページで解除できます。", "sw-audio.seventh-well.com/manage"],
        buttons=(("閉じる", False), ("再試行", True))),
    "6_offline": dict(
        steps=("done", "now", "off"), key="7K4QX2M9RT5BHW8N3CVD", lamp=("red", True), title="サーバーに接続できません",
        body=["ネット接続を確認して、", "もう一度お試しください。"],
        note="NO CONNECTION", seats=None, hint=["入力したキーはそのまま残ります。"],
        buttons=(("閉じる", False), ("再試行", True))),
    "7_registered": dict(
        steps=("done", "done", "done"), key="*" * 15 + "N3CVD", lamp=("green", True), title="登録済みです",
        body=["この PC で UNIT 05 が使えます。", "別の PC に移すときは［解除］を押します。"],
        note="LICENSED", seats=None, hint=["解除にはネット接続が必要です。", "1 つのキーで 1 年に 3 回まで解除できます。"],
        buttons=(("解除", False), ("閉じる", True))),
    "8_seat_limit_en": dict(
        steps=("done", "now", "off"), key="7K4QX2M9RT5BHW8N3CVD", lamp=("red", True), title="In use on 3 PCs",
        body=["Open this window on the PC you no longer", "use, press Deactivate, then try again."],
        note="PC LIMIT", seats=3, hint=["No longer have that PC? Free it at", "sw-audio.seventh-well.com/manage"],
        buttons=(("Close", False), ("Retry", True))),
}


def panel(s):
    o = [DEFS, f'<rect width="{W}" height="{H}" fill="url(#plate)"/>',
         f'<rect width="{W}" height="{H}" filter="url(#brush)" opacity=".28"/>',
         f'<rect x=".5" y=".5" width="{W - 1}" height="{H - 1}" fill="none" stroke="#000"/>']
    o += [screw(*p) for p in ((18, 18), (622, 18), (18, 432), (622, 432))]
    o += [mt.text(32, 38, "SEVENTHWELL", 9, mt.AMBER, 700, "start", 2.6),
          mt.text(31, 64, "LICENSE", 22, mt.INK, 800, "start", 1.2),
          mt.text(32, 80, "MODEL 600 PRO  ·  UNIT 05 ACTIVATION", 7.5, mt.INK_DIM, 600, "start", 1.6)]
    for i, (x, lab, st) in enumerate(zip((458, 522, 586), ("ENTER", "VERIFY", "READY"), s["steps"])):
        o.append(sprite({"done": "led_on", "now": "led_idle", "off": "led_off"}[st], x, 40, 16, 16))
        o.append(mt.text(x, 64, f"{i + 1}  {lab}", 7.5, mt.INK, 700, "middle", 1.2))

    # Key window: fixed SWL prefix, then four groups of five cells.
    o.append(window(32, 100, 576, 100))
    o.append(mt.text(56, 128, "LICENSE KEY", 8.5, LCD_DIM, 700, "start", 1.4))
    o.append(mt.text(584, 128, s["note"], 8.5, LCD_DIM, 700, "end", 1.4))
    o.append(mt.text(54, KEY_Y + 7, "SWL", 20, LCD_DIM, 700, "start", 0.6))
    for i in range(20):
        x = KEY_X + i * CELL + (i // 5) * GROUP_GAP + CELL / 2
        if i % 5 == 0:
            o.append(f'<rect x="{x - CELL / 2 - 12.5:.1f}" y="{KEY_Y - 1}" width="7" height="2" fill="{LCD_DIM}"/>')
        ch = s["key"][i] if i < len(s["key"]) else None
        if ch == "*":
            o.append(f'<circle cx="{x}" cy="{KEY_Y}" r="3" fill="{LCD_DIM}"/>')
        elif ch:
            o.append(mt.text(x, KEY_Y + 7, ch, 19, LCD, 700, "middle", 0))
        cur = i == len(s["key"])
        o.append(f'<rect x="{x - 7}" y="{KEY_Y + 16}" width="14" height="2" fill="{LCD if cur else "#3A270F"}"/>')

    # Status, left.
    c, lit = s["lamp"]
    o.append(sprite(f"lamp_{c}_{'on' if lit else 'off'}", 48, 246, 28, 28))
    o.append(mt.text(74, 252, s["title"], 16, mt.INK, 700, "start", 0.4))
    o.append(lines(74, 279, s["body"], 11, "#C4BFB1"))

    # How many PCs use this key, right.
    o.append(mt.text(540, 230, "ACTIVE PCs", 8.5, mt.INK_DIM, 700, "middle", 1.6))
    o.append(window(472, 240, 136, 66))
    n = s["seats"]
    seg = mt.seg_svg({"w": 38, "h": 46, "text": "-" if n is None else str(n)})
    o.append(f'<image href="data:image/svg+xml;base64,{base64.b64encode(seg.encode()).decode()}" x="495" y="250" width="38" height="46"/>')
    o.append(mt.text(566, 281, "/ 3", 18, LCD_DIM, 700, "middle", 1))

    o.append(f'<path d="M32 338H608" stroke="{mt.INK_DIM}" stroke-opacity=".3"/>')
    o.append(lines(32, 382 if len(s["hint"]) > 1 else 390, s["hint"], 11, mt.INK_DIM))
    for (label, lit), x in zip(s["buttons"], (492, 572)):
        if not label:
            continue
        o.append(sprite(f"cap_amber_{'on' if lit else 'off'}_54x34", x, 378, 64, 44))
        o.append(mt.text(x, 417, label, 11, mt.INK_DIM if lit is None else mt.INK, 700, "middle", 0.6))
    return wrap(o, W, H)


def wrap(o, w, h):
    return f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="0 0 {w} {h}">' + "".join(o) + "</svg>"


def locked_console():
    """UNIT 05 without a licence: the real panel with every display dark."""
    w, h = 1100, 660
    shot = "../../../gui-samples/07_console_director_ja.png"
    o = [f'<image id="s" href="{shot}" width="{w}" height="{h}"/>']
    for x, y, ww, hh in ((440, 68, 112, 56), (584, 68, 112, 56), (730, 68, 152, 56), (84, 230, 188, 120),
                         (332, 230, 188, 120), (580, 230, 188, 120), (828, 230, 188, 120), (350, 502, 140, 76)):
        o.append(f'<rect x="{x}" y="{y}" width="{ww}" height="{hh}" fill="#0B0805"/>')
    for cx in (178, 426, 674, 922):
        o.append(mt.text(cx, 288, "LICENSE", 12, LCD_DIM, 700, "middle", 2))
        o.append(mt.text(cx, 306, "REQUIRED", 12, LCD_DIM, 700, "middle", 2))
    o.append(sprite("lamp_green_off", 190, 544, 28, 28))
    # Repaint the status line with a clean strip of the same plate, then the new text.
    o.append(f'<svg x="360" y="624" width="370" height="30" viewBox="100 588 230 30" preserveAspectRatio="none"><use href="#s"/></svg>')
    o.append('<circle cx="376" cy="639" r="3" fill="#FFB347"/>')
    o.append(mt.text(387, 642.5, "ライセンス未登録  ·  表示窓をクリックしてキーを入力", 10, mt.INK, 700, "start", 0.8))
    return wrap(o, w, h), w, h


def save(name, svg, w, h, scale=2):
    p = os.path.join(SVG, name + ".svg")
    with open(p, "w", encoding="utf-8") as f:
        f.write(svg)
    mt.render(p, os.path.join(OUT, name + ".png"), w, h, scale)
    print("wrote", name)


if __name__ == "__main__":
    os.makedirs(SVG, exist_ok=True)
    os.makedirs(OUT, exist_ok=True)
    for name, st in STATES.items():
        save("license_" + name, panel(st), W, H)
    svg, w, h = locked_console()
    save("unit05_locked", svg, w, h, 1)
