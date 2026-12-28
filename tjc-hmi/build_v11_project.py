#!/usr/bin/env python3
"""Build KaliOS TJC4827X243_011R HMI V11 project:
- Full 480x272 bold high-contrast typography (Hiragino Sans GB W6 Bold) across all 11 interactive pages
- Larger/brighter dynamic widgets (font24 upgrades + pure white pco=65535)
- Retract page: fix 'm/s' -> 'mm/s', persistent Auto ON/OFF toggle highlighting (vAuto),
  new T0/T1 nozzle switcher (mRT0/mRT1 synced with move.vTool), page.loadend.s
- Crisp pressed sheets (*_p.png) for all 11 interactive pages
- Click beep (printh 07) on every interactive button
- Version badge bumped to V11
"""
from __future__ import annotations
import os, shutil, tomllib
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

SRC = Path(os.environ.get("HMI_SRC", "./v10_project"))
DST = Path(os.environ.get("HMI_DST", "./v11_project"))

W, H = 480, 272

# High-contrast 4.3" TN/TFT matte-dark palette
BG          = (17, 19, 23)     # #111317
CARD        = (25, 28, 34)     # #191C22
SLOT        = (18, 21, 26)     # #12151A
KEY         = (38, 44, 54)     # #262C36
BORDER      = (72, 84, 104)    # #485468 (crisper visible button border)
CARD_BORDER = (58, 68, 84)     # #3A4454
DIVIDER     = (52, 60, 74)
SLOT_BORDER = (54, 64, 80)

WHITE       = (255, 255, 255)
LABEL       = (212, 224, 238)  # #D4E0EE (replaces dim gray)

BLUE        = (45, 136, 240)
BLUE_BRD    = (125, 211, 252)
BLUE_PRESS  = (34, 96, 174)
ORANGE      = (235, 121, 60)
ORA_BRD     = (253, 186, 116)
GREEN       = (22, 163, 74)
GRN_BRD     = (74, 222, 128)
GRN_ACCENT  = (52, 211, 153)
RED         = (218, 76, 76)
RED_BRD     = (252, 165, 165)
RED_PRESS   = (140, 36, 42)
GRAY_BAR    = (170, 186, 206)

CYAN_GLOW   = (32, 72, 112)
CYAN_BRD    = (56, 189, 248)
SIDE_PRESS  = (38, 62, 88)

FONT_PATH = "/System/Library/Fonts/Hiragino Sans GB.ttc"
FONT_INDEX = 2  # W6 Bold

def load_bold(size: int) -> ImageFont.FreeTypeFont:
    f = ImageFont.truetype(FONT_PATH, size, index=FONT_INDEX)
    assert f.getname() == ("Hiragino Sans GB", "W6"), f"Unexpected font: {f.getname()}"
    return f

F10 = load_bold(10)
F11 = load_bold(11)
F12 = load_bold(12)
F13 = load_bold(13)
F14 = load_bold(14)
F15 = load_bold(15)
F16 = load_bold(16)
F22 = load_bold(22)

def text_center(draw: ImageDraw.ImageDraw, box, txt: str, font, fill=WHITE):
    x1, y1, x2, y2 = box
    bb = draw.textbbox((0, 0), txt, font=font)
    tw, th = bb[2] - bb[0], bb[3] - bb[1]
    tx = x1 + (x2 - x1 - tw) / 2 - bb[0]
    ty = y1 + (y2 - y1 - th) / 2 - bb[1]
    draw.text((tx, ty), txt, font=font, fill=fill)

def text_vcenter_left(draw: ImageDraw.ImageDraw, x: int, y1: int, y2: int, txt: str, font, fill=LABEL):
    bb = draw.textbbox((0, 0), txt, font=font)
    th = bb[3] - bb[1]
    ty = y1 + (y2 - y1 - th) / 2 - bb[1]
    draw.text((x - bb[0], ty), txt, font=font, fill=fill)

def draw_card(draw: ImageDraw.ImageDraw, x1: int, y1: int, x2: int, y2: int, radius: int = 6):
    draw.rounded_rectangle([x1, y1, x2, y2], radius=radius, fill=CARD, outline=CARD_BORDER, width=1)

def draw_accent_title(draw: ImageDraw.ImageDraw, x: int, y: int, title: str, bar_col=None, font=F13, fill=LABEL, bar_h: int = 14):
    tx = x
    if bar_col is not None:
        draw.rectangle([x, y, x + 3, y + bar_h], fill=bar_col)
        tx = x + 9
    text_vcenter_left(draw, tx, y, y + bar_h, title, font, fill=fill)

def draw_btn(draw: ImageDraw.ImageDraw, x: int, y: int, w: int, h: int, label: str,
             fill=KEY, outline=BORDER, text_fill=WHITE, font=F14, radius: int = 5, width: int = 1):
    draw.rounded_rectangle([x, y, x + w - 1, y + h - 1], radius=radius, fill=fill, outline=outline, width=width)
    if label:
        text_center(draw, [x, y, x + w, y + h], label, font, text_fill)

def draw_header(draw: ImageDraw.ImageDraw, title: str, sidebar: bool = True):
    x0 = 56 if sidebar else 0
    draw.rectangle([x0, 0, W - 1, 35], fill=BG)
    draw.line([(x0, 36), (W - 1, 36)], fill=DIVIDER, width=1)
    if sidebar:
        text_vcenter_left(draw, 68, 4, 34, title, F16, fill=WHITE)

def keep_sidebar(src_path: Path) -> Image.Image:
    base = Image.open(src_path).convert("RGB")
    img = Image.new("RGB", (W, H), BG)
    # Copy sidebar x=0..56 intact (preserves KaliOS logo, crisp nav icons, active blue indicator)
    img.paste(base.crop((0, 0, 56, H)), (0, 0))
    return img

def tint_press_rect(base_img: Image.Image, draw: ImageDraw.ImageDraw, x: int, y: int, w: int, h: int,
                    kind: str = "normal", radius: int = 5):
    """Apply crisp pressed feedback overlay onto a button region without erasing its bold text."""
    # Tint non-white interior pixels slightly while keeping white text sharp
    if kind == "danger":
        tint = RED_PRESS
        brd = RED_BRD
        alpha = 0.55
    elif kind == "sidebar":
        tint = SIDE_PRESS
        brd = CYAN_BRD
        alpha = 0.40
        radius = 4
    elif kind == "primary":
        tint = BLUE_PRESS
        brd = BLUE_BRD
        alpha = 0.45
    else:
        tint = CYAN_GLOW
        brd = CYAN_BRD
        alpha = 0.48

    px = base_img.load()
    for yy in range(max(0, y), min(H, y + h)):
        for xx in range(max(0, x), min(W, x + w)):
            r, g, b = px[xx, yy]
            lum = 0.299 * r + 0.587 * g + 0.114 * b
            if lum > 205:
                # Keep crisp white text/icons pure white
                px[xx, yy] = (255, 255, 255)
            else:
                nr = int(r * (1 - alpha) + tint[0] * alpha)
                ng = int(g * (1 - alpha) + tint[1] * alpha)
                nb = int(b * (1 - alpha) + tint[2] * alpha)
                px[xx, yy] = (min(255, nr), min(255, ng), min(255, nb))
    draw.rounded_rectangle([x, y, x + w - 1, y + h - 1], radius=radius, fill=None, outline=brd, width=2)

# ---------------- Page Renderers ----------------

def render_main(src_img: Path) -> Image.Image:
    img = keep_sidebar(src_img)
    d = ImageDraw.Draw(img)
    draw_header(d, "仪表盘 · D3 IDEX")
    # mEstop (416, 6, 56, 24)
    draw_btn(d, 416, 6, 56, 24, "急停", fill=RED, outline=RED_BRD, text_fill=WHITE, font=F13, radius=4)

    # Top 3 temp cards: tE0(74,72,114,34), tE1(210,72,114,34), tBed(346,72,118,34)
    cards = [
        (66, 44, 196, 114, "E0 喷头 (℃)", ORANGE),
        (202, 44, 332, 114, "E1 喷头 (℃)", BLUE),
        (338, 44, 472, 114, "热床 (℃)", GRN_ACCENT),
    ]
    for x1, y1, x2, y2, lbl, col in cards:
        draw_card(d, x1, y1, x2, y2)
        draw_accent_title(d, x1 + 9, y1 + 8, lbl, bar_col=col, font=F13, fill=LABEL, bar_h=14)

    # Middle coordinates & steps card: tX(74,152,72,26)..tE1s(394,152,72,26)
    draw_card(d, 66, 122, 472, 188)
    mid_cols = [
        (74,  72, "X (mm)"),
        (154, 72, "Y (mm)"),
        (234, 72, "Z (mm)"),
        (314, 72, "E0 脉冲"),
        (394, 72, "E1 脉冲"),
    ]
    for cx, cw, lbl in mid_cols:
        text_center(d, [cx, 128, cx + cw, 148], lbl, F12, fill=LABEL)

    # Bottom 4 big buttons
    draw_btn(d, 66,  198, 96, 62, "文件打印", fill=BLUE, outline=BLUE_BRD, text_fill=WHITE, font=F15)
    draw_btn(d, 170, 198, 96, 62, "全轴归零", fill=KEY, outline=BORDER, text_fill=WHITE, font=F15)
    draw_btn(d, 274, 198, 96, 62, "PLA 预热", fill=KEY, outline=ORANGE, text_fill=WHITE, font=F15)
    draw_btn(d, 378, 198, 94, 62, "全部降温", fill=KEY, outline=RED, text_fill=RED_BRD, font=F15)
    return img

def render_files(src_img: Path) -> Image.Image:
    img = keep_sidebar(src_img)
    d = ImageDraw.Draw(img)
    draw_header(d, "SD 卡文件打印")
    draw_btn(d, 416, 6, 56, 24, "刷新", fill=KEY, outline=BLUE, text_fill=WHITE, font=F13, radius=4)

    for i in range(5):
        ry = 44 + i * 36
        draw_card(d, 66, ry, 472, ry + 32, radius=5)
        draw_btn(d, 414, ry + 4, 52, 24, "打印", fill=BLUE, outline=BLUE_BRD, text_fill=WHITE, font=F13, radius=4)

    draw_btn(d, 66,  228, 100, 34, "上一页", fill=KEY, outline=BORDER, text_fill=WHITE, font=F14)
    draw_card(d, 174, 228, 364, 261, radius=5)
    draw_btn(d, 372, 228, 100, 34, "下一页", fill=KEY, outline=BORDER, text_fill=WHITE, font=F14)
    return img

def render_temp(src_img: Path) -> Image.Image:
    img = keep_sidebar(src_img)
    d = ImageDraw.Draw(img)
    draw_header(d, "温度与风扇控制")
    draw_btn(d, 416, 6, 56, 24, "全关", fill=RED, outline=RED_BRD, text_fill=WHITE, font=F13, radius=4)

    rows = [
        ("E0 喷头", ORANGE,     44, "heater"),
        ("E1 喷头", BLUE,       86, "heater"),
        ("热床",    GRN_ACCENT, 128, "heater"),
        ("吹料扇",  GRAY_BAR,   170, "fan"),
    ]
    for label, bar_col, ry, kind in rows:
        rh = 36
        draw_card(d, 66, ry, 472, ry + rh, radius=6)
        d.rectangle([72, ry + 8, 75, ry + rh - 8], fill=bar_col)
        text_vcenter_left(d, 80, ry, ry + rh, label, F13, fill=LABEL)
        d.rounded_rectangle([136, ry + 4, 244, ry + rh - 4], radius=4, fill=SLOT, outline=SLOT_BORDER, width=1)
        if kind == "heater":
            draw_btn(d, 252, ry + 4, 132, 28, "输入温度", fill=KEY, outline=BLUE, text_fill=WHITE, font=F14)
            draw_btn(d, 390, ry + 4, 74,  28, "关闭",     fill=KEY, outline=RED,  text_fill=RED_BRD, font=F14)
        else:
            draw_btn(d, 252, ry + 4, 86, 28, "输入 %", fill=KEY, outline=BLUE, text_fill=WHITE, font=F14)
            draw_btn(d, 344, ry + 4, 56, 28, "关",     fill=KEY, outline=BORDER, text_fill=WHITE, font=F14)
            draw_btn(d, 406, ry + 4, 58, 28, "满速",   fill=KEY, outline=GRN_BRD, text_fill=(167, 243, 208), font=F14)

    draw_btn(d, 66,  216, 96, 44, "PLA 200/60",   fill=KEY, outline=BORDER, text_fill=WHITE, font=F12)
    draw_btn(d, 170, 216, 96, 44, "PETG 235/75",  fill=KEY, outline=BORDER, text_fill=WHITE, font=F12)
    draw_btn(d, 274, 216, 96, 44, "ABS 245/95",   fill=KEY, outline=BORDER, text_fill=WHITE, font=F12)
    draw_btn(d, 378, 216, 94, 44, "退料 200℃",   fill=KEY, outline=ORANGE, text_fill=WHITE, font=F12)
    return img

def render_move(src_img: Path, sel: bool = False) -> Image.Image:
    img = keep_sidebar(src_img)
    d = ImageDraw.Draw(img)
    draw_header(d, "运动与双头控制")
    draw_btn(d, 416, 6, 56, 24, "释放", fill=KEY, outline=BORDER, text_fill=WHITE, font=F13, radius=4)

    # Left XY pad card
    draw_card(d, 66, 44, 270, 206)
    draw_btn(d, 138, 54,  60, 42, "Y+",   fill=KEY,  outline=BORDER,   text_fill=WHITE, font=F15)
    draw_btn(d, 76,  104, 56, 42, "X-",   fill=KEY,  outline=BORDER,   text_fill=WHITE, font=F15)
    draw_btn(d, 138, 104, 60, 42, "归零", fill=BLUE, outline=BLUE_BRD, text_fill=WHITE, font=F14)
    draw_btn(d, 204, 104, 56, 42, "X+",   fill=KEY,  outline=BORDER,   text_fill=WHITE, font=F15)
    draw_btn(d, 138, 154, 60, 42, "Y-",   fill=KEY,  outline=BORDER,   text_fill=WHITE, font=F15)

    # Right Z & Tool card
    draw_card(d, 278, 44, 472, 206)
    draw_btn(d, 288, 54,  84, 42, "Z+ 升",  fill=KEY, outline=BORDER, text_fill=WHITE, font=F14)
    draw_btn(d, 288, 104, 84, 42, "Z 归零", fill=KEY, outline=BORDER, text_fill=WHITE, font=F14)
    draw_btn(d, 288, 154, 84, 42, "Z- 降",  fill=KEY, outline=BORDER, text_fill=WHITE, font=F14)
    draw_btn(d, 382, 154, 80, 42, "回抽页", fill=KEY, outline=BORDER, text_fill=WHITE, font=F14)

    # Toggles: mT0, mT1
    if sel:
        draw_btn(d, 382, 54,  80, 42, "切 T0", fill=ORANGE, outline=ORA_BRD,  text_fill=WHITE, font=F14, width=2)
        draw_btn(d, 382, 104, 80, 42, "切 T1", fill=BLUE,   outline=BLUE_BRD, text_fill=WHITE, font=F14, width=2)
    else:
        draw_btn(d, 382, 54,  80, 42, "切 T0", fill=KEY,    outline=BORDER,   text_fill=WHITE, font=F14, width=1)
        draw_btn(d, 382, 104, 80, 42, "切 T1", fill=KEY,    outline=BORDER,   text_fill=WHITE, font=F14, width=1)

    # Bottom step bar
    draw_card(d, 66, 214, 472, 264)
    for x, label in [(74, "1 mm"), (154, "10 mm"), (234, "50 mm")]:
        if sel:
            draw_btn(d, x, 224, 72, 32, label, fill=BLUE, outline=BLUE_BRD, text_fill=WHITE, font=F13, width=2)
        else:
            draw_btn(d, x, 224, 72, 32, label, fill=KEY,  outline=BORDER,   text_fill=WHITE, font=F13, width=1)
    draw_btn(d, 318, 224, 72, 32, "X 归零", fill=KEY, outline=BORDER, text_fill=WHITE, font=F13)
    draw_btn(d, 396, 224, 68, 32, "Y 归零", fill=KEY, outline=BORDER, text_fill=WHITE, font=F13)
    return img

def render_settings(src_img: Path) -> Image.Image:
    img = keep_sidebar(src_img)
    d = ImageDraw.Draw(img)
    draw_header(d, "机器配置")
    draw_btn(d, 416, 6, 56, 24, "保存", fill=BLUE, outline=BLUE_BRD, text_fill=WHITE, font=F13, radius=4)

    for title, bar_col, x1, x2 in [
        ("E0 脉冲 (M92 T0)", ORANGE, 66, 266),
        ("E1 脉冲 (M92 T1)", BLUE,  274, 472),
    ]:
        draw_card(d, x1, 42, x2, 130)
        draw_accent_title(d, x1 + 8, 49, title, bar_col=bar_col, font=F13, fill=LABEL, bar_h=15)
        draw_btn(d, x1 + 10, 94, (x2 - x1) - 20, 30, "点击输入数值", fill=KEY, outline=BLUE, text_fill=WHITE, font=F14)

    draw_card(d, 66, 138, 266, 192)
    draw_accent_title(d, 76, 145, "T1 X/Y 偏移 (mm)", font=F12, fill=LABEL, bar_h=14)
    draw_card(d, 274, 138, 472, 192)
    draw_accent_title(d, 284, 145, "WiFi IP 地址", font=F12, fill=LABEL, bar_h=14)

    draw_btn(d, 66,  200, 130, 60, "偏移与调平校准", fill=KEY,  outline=BORDER,   text_fill=WHITE, font=F14)
    draw_btn(d, 204, 200, 130, 60, "固件回抽设置",   fill=KEY,  outline=BORDER,   text_fill=WHITE, font=F14)
    draw_btn(d, 342, 200, 130, 60, "WiFi 网络配置",  fill=BLUE, outline=BLUE_BRD, text_fill=WHITE, font=F14)
    return img

def render_printing(src_img: Path) -> Image.Image:
    img = keep_sidebar(src_img)
    d = ImageDraw.Draw(img)
    draw_header(d, "正在打印")

    draw_card(d, 66, 44, 472, 124)
    draw_accent_title(d, 76, 51, "当前文件", bar_col=BLUE, font=F13, fill=LABEL, bar_h=14)

    draw_card(d, 66, 132, 472, 190)
    for cx, cw, lbl in [(76, 84, "E0 ℃"), (166, 84, "E1 ℃"), (256, 84, "热床 ℃"), (356, 106, "已用时间")]:
        text_vcenter_left(d, cx, 138, 154, lbl, F12, fill=LABEL)

    draw_btn(d, 66,  198, 76, 62, "暂停",    fill=KEY,  outline=BORDER,   text_fill=WHITE, font=F15)
    draw_btn(d, 148, 198, 76, 62, "继续",    fill=BLUE, outline=BLUE_BRD, text_fill=WHITE, font=F15)
    draw_btn(d, 230, 198, 76, 62, "停止",    fill=RED,  outline=RED_BRD,  text_fill=WHITE, font=F15)
    draw_btn(d, 316, 198, 74, 62, "Z -0.02", fill=KEY,  outline=BORDER,   text_fill=WHITE, font=F13)
    draw_btn(d, 396, 198, 76, 62, "Z +0.02", fill=KEY,  outline=BORDER,   text_fill=WHITE, font=F13)
    return img

def render_calib(src_img: Path) -> Image.Image:
    img = keep_sidebar(src_img)
    d = ImageDraw.Draw(img)
    draw_header(d, "偏移与调平校准")
    draw_btn(d, 354, 6, 56, 24, "返回", fill=KEY,  outline=BORDER,   text_fill=WHITE, font=F13, radius=4)
    draw_btn(d, 416, 6, 56, 24, "保存", fill=BLUE, outline=BLUE_BRD, text_fill=WHITE, font=F13, radius=4)

    # Left card: T1 dual-nozzle offset (M218)
    draw_card(d, 66, 44, 278, 188)
    draw_accent_title(d, 74, 52, "T1 双头偏移 (M218)", bar_col=BLUE, font=F13, fill=LABEL, bar_h=14)
    for lbl, ry in [("X", 74), ("Y", 110), ("Z", 146)]:
        text_vcenter_left(d, 76, ry, ry + 28, lbl, F14, fill=LABEL)
        draw_btn(d, 96,  ry, 48, 28, "-0.05", fill=KEY, outline=BORDER, text_fill=WHITE, font=F12)
        d.rounded_rectangle([147, ry + 2, 221, ry + 26], radius=4, fill=SLOT, outline=SLOT_BORDER, width=1)
        draw_btn(d, 224, ry, 46, 28, "+0.05", fill=KEY, outline=BORDER, text_fill=WHITE, font=F12)

    # Right card: Z Babystep M290 + M666
    draw_card(d, 284, 44, 472, 188)
    draw_accent_title(d, 292, 52, "Z 微调 M290 (mm)", bar_col=ORANGE, font=F13, fill=LABEL, bar_h=14)
    for bx, lbl in [(292, "-.05"), (336, "-.02"), (380, "+.02"), (424, "+.05")]:
        draw_btn(d, bx, 100, 40, 30, lbl, fill=KEY, outline=BORDER, text_fill=WHITE, font=F11)
    text_vcenter_left(d, 291, 146, 176, "双Z M666", F10, fill=LABEL)
    draw_btn(d, 354, 146, 54, 30, "-0.05", fill=KEY, outline=BORDER, text_fill=WHITE, font=F12)
    draw_btn(d, 412, 146, 54, 30, "+0.05", fill=KEY, outline=BORDER, text_fill=WHITE, font=F12)

    # Bottom card: 5-point leveling
    draw_card(d, 66, 196, 472, 264)
    draw_accent_title(d, 74, 202, "5 点辅助调平", font=F12, fill=LABEL, bar_h=14)
    pts = [(74, "1 左前"), (152, "2 右前"), (230, "3 右后"), (308, "4 左后"), (386, "5 中心")]
    for idx, (bx, lbl) in enumerate(pts):
        if idx == 4:
            draw_btn(d, bx, 222, 74, 32, lbl, fill=BLUE, outline=BLUE_BRD, text_fill=WHITE, font=F13)
        else:
            draw_btn(d, bx, 222, 74, 32, lbl, fill=KEY,  outline=BORDER,   text_fill=WHITE, font=F13)
    return img

def render_retract(src_img: Path, sel: bool = False) -> Image.Image:
    img = keep_sidebar(src_img)
    d = ImageDraw.Draw(img)
    draw_header(d, "固件回抽与挤出控制")
    draw_btn(d, 354, 6, 56, 24, "返回", fill=KEY,  outline=BORDER,   text_fill=WHITE, font=F13, radius=4)
    draw_btn(d, 416, 6, 56, 24, "保存", fill=BLUE, outline=BLUE_BRD, text_fill=WHITE, font=F13, radius=4)

    # Left card: M207 Retract
    draw_card(d, 66, 44, 279, 190)
    draw_accent_title(d, 74, 52, "回抽参数 M207", bar_col=ORANGE, font=F13, fill=LABEL, bar_h=14)
    lrows = [
        ("长度", 76,  "-0.2", "+0.2", "mm"),
        ("速度", 112, "-5",   "+5",   "mm/s"),  # Fixed typo m/s -> mm/s!
        ("Z抬",  148, "-0.1", "+0.1", "mm"),
    ]
    for lbl, ry, m_txt, p_txt, unit in lrows:
        text_vcenter_left(d, 72, ry, ry + 28, lbl, F12, fill=LABEL)
        draw_btn(d, 102, ry, 36, 28, m_txt, fill=KEY, outline=BORDER, text_fill=WHITE, font=F11)
        d.rounded_rectangle([141, ry + 2, 202, ry + 26], radius=4, fill=SLOT, outline=SLOT_BORDER, width=1)
        draw_btn(d, 204, ry, 36, 28, p_txt, fill=KEY, outline=BORDER, text_fill=WHITE, font=F11)
        text_vcenter_left(d, 243, ry, ry + 28, unit, F10, fill=LABEL)

    # Right card: M208/209 Recover & Auto
    draw_card(d, 284, 44, 472, 190)
    draw_accent_title(d, 292, 52, "恢复与自动 M208/209", bar_col=BLUE, font=F13, fill=LABEL, bar_h=14)
    rrows = [
        ("加长", 76,  "-0.1", "+0.1"),
        ("恢复", 112, "-5",   "+5"),
    ]
    for lbl, ry, m_txt, p_txt in rrows:
        text_vcenter_left(d, 291, ry, ry + 28, lbl, F12, fill=LABEL)
        draw_btn(d, 322, ry, 34, 28, m_txt, fill=KEY, outline=BORDER, text_fill=WHITE, font=F11)
        d.rounded_rectangle([359, ry + 2, 423, ry + 26], radius=4, fill=SLOT, outline=SLOT_BORDER, width=1)
        draw_btn(d, 426, ry, 36, 28, p_txt, fill=KEY, outline=BORDER, text_fill=WHITE, font=F11)

    text_vcenter_left(d, 291, 150, 178, "自动:", F12, fill=LABEL)
    # Toggle buttons mAOn (368,150,46,28) and mAOff (418,150,46,28)
    if sel:
        draw_btn(d, 368, 150, 46, 28, "开", fill=GREEN, outline=GRN_BRD,  text_fill=WHITE, font=F13, width=2)
        draw_btn(d, 418, 150, 46, 28, "关", fill=BLUE,  outline=BLUE_BRD, text_fill=WHITE, font=F13, width=2)
    else:
        draw_btn(d, 368, 150, 46, 28, "开", fill=KEY,   outline=BORDER,   text_fill=WHITE, font=F13, width=1)
        draw_btn(d, 418, 150, 46, 28, "关", fill=KEY,   outline=BORDER,   text_fill=WHITE, font=F13, width=1)

    # Bottom card: Live test + NEW T0/T1 nozzle switcher
    draw_card(d, 66, 196, 472, 264)
    text_vcenter_left(d, 74, 202, 223, "实时测试 (≥150℃)", F12, fill=LABEL)
    text_vcenter_left(d, 286, 202, 223, "喷嘴:", F12, fill=LABEL)
    if sel:
        draw_btn(d, 328, 201, 64, 23, "T0 喷嘴", fill=ORANGE, outline=ORA_BRD,  text_fill=WHITE, font=F12, radius=4, width=2)
        draw_btn(d, 398, 201, 64, 23, "T1 喷嘴", fill=BLUE,   outline=BLUE_BRD, text_fill=WHITE, font=F12, radius=4, width=2)
    else:
        draw_btn(d, 328, 201, 64, 23, "T0 喷嘴", fill=KEY,    outline=BORDER,   text_fill=WHITE, font=F12, radius=4, width=1)
        draw_btn(d, 398, 201, 64, 23, "T1 喷嘴", fill=KEY,    outline=BORDER,   text_fill=WHITE, font=F12, radius=4, width=1)

    draw_btn(d, 74,  228, 92, 29, "G10 回抽",  fill=KEY,  outline=BORDER,   text_fill=WHITE, font=F13)
    draw_btn(d, 174, 228, 92, 29, "G11 恢复",  fill=KEY,  outline=BORDER,   text_fill=WHITE, font=F13)
    draw_btn(d, 274, 228, 92, 29, "退料 10mm", fill=KEY,  outline=BORDER,   text_fill=WHITE, font=F13)
    draw_btn(d, 374, 228, 90, 29, "挤出 10mm", fill=BLUE, outline=BLUE_BRD, text_fill=WHITE, font=F13)
    return img

def render_wifi(src_img: Path) -> Image.Image:
    img = keep_sidebar(src_img)
    d = ImageDraw.Draw(img)
    draw_header(d, "WiFi 网络配置")
    d.rounded_rectangle([208, 6, 408, 30], radius=4, fill=SLOT, outline=SLOT_BORDER, width=1)
    draw_btn(d, 416, 6, 56, 24, "返回", fill=KEY, outline=BORDER, text_fill=WHITE, font=F13, radius=4)

    draw_card(d, 66, 44, 472, 148)
    d.rectangle([76, 58, 79, 82], fill=BLUE)
    text_vcenter_left(d, 86, 58, 84, "WiFi 名称", F13, fill=LABEL)
    d.rounded_rectangle([160, 56, 458, 86], radius=4, fill=SLOT, outline=SLOT_BORDER, width=1)
    d.line([(76, 95), (460, 95)], fill=DIVIDER, width=1)
    d.rectangle([76, 106, 79, 130], fill=ORANGE)
    text_vcenter_left(d, 86, 106, 132, "WiFi 密码", F13, fill=LABEL)
    d.rounded_rectangle([160, 104, 458, 134], radius=4, fill=SLOT, outline=SLOT_BORDER, width=1)

    draw_card(d, 66, 156, 472, 196)

    draw_btn(d, 66,  204, 130, 56, "连接 WiFi",  fill=BLUE,   outline=BLUE_BRD, text_fill=WHITE, font=F15)
    draw_btn(d, 204, 204, 130, 56, "开启配网 AP", fill=ORANGE, outline=ORA_BRD,  text_fill=WHITE, font=F14)
    draw_btn(d, 342, 204, 130, 56, "重启 WiFi",  fill=KEY,    outline=BORDER,   text_fill=WHITE, font=F15)
    return img

def render_keybd() -> Image.Image:
    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)
    draw_btn(d, 404, 4, 68, 26, "取消", fill=KEY, outline=RED, text_fill=RED_BRD, font=F13, radius=4)
    d.rounded_rectangle([10, 38, 470, 68], radius=5, fill=CARD, outline=BLUE, width=1)

    row0 = [("1",6),("2",53),("3",100),("4",147),("5",194),("6",241),("7",288),("8",335),("9",382),("0",429)]
    for lbl, x in row0:
        draw_btn(d, x, 76, 44, 35, lbl, fill=KEY, outline=BORDER, text_fill=WHITE, font=F16, radius=4)
    row1 = [("Q",6),("W",53),("E",100),("R",147),("T",194),("Y",241),("U",288),("I",335),("O",382),("P",429)]
    for lbl, x in row1:
        draw_btn(d, x, 115, 44, 35, lbl, fill=KEY, outline=BORDER, text_fill=WHITE, font=F16, radius=4)
    row2 = [("A",12),("S",63),("D",114),("F",165),("G",216),("H",267),("J",318),("K",369),("L",420)]
    for lbl, x in row2:
        draw_btn(d, x, 154, 47, 35, lbl, fill=KEY, outline=BORDER, text_fill=WHITE, font=F16, radius=4)
    draw_btn(d, 6, 193, 62, 35, "Shift", fill=KEY, outline=BORDER, text_fill=WHITE, font=F13, radius=4)
    for lbl, x in [("Z",72),("X",118),("C",164),("V",210),("B",256),("N",302),("M",348)]:
        draw_btn(d, x, 193, 43, 35, lbl, fill=KEY, outline=BORDER, text_fill=WHITE, font=F16, radius=4)
    draw_btn(d, 394, 193, 80, 35, "退格", fill=ORANGE, outline=ORA_BRD, text_fill=WHITE, font=F14, radius=4)
    for lbl, x in [("-",6),("_",51),(".",96),("@",141),("!",186),("#",231)]:
        draw_btn(d, x, 232, 42, 35, lbl, fill=KEY, outline=BORDER, text_fill=WHITE, font=F16, radius=4)
    draw_btn(d, 276, 232, 80, 35, "清空", fill=KEY, outline=BORDER, text_fill=WHITE, font=F14, radius=4)
    draw_btn(d, 360, 232, 114, 35, "确定", fill=BLUE, outline=BLUE_BRD, text_fill=WHITE, font=F15, radius=4)
    return img

def render_numpad() -> Image.Image:
    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)
    draw_btn(d, 404, 4, 68, 26, "取消", fill=KEY, outline=RED, text_fill=RED_BRD, font=F13, radius=4)
    d.rounded_rectangle([10, 38, 356, 72], radius=5, fill=CARD, outline=BLUE, width=1)
    d.rounded_rectangle([362, 38, 470, 72], radius=5, fill=CARD, outline=CARD_BORDER, width=1)

    xs = [10, 126, 242, 358]
    ys = [80, 127, 174, 221]
    kw, kh = 110, 42
    draw_btn(d, xs[0], ys[0], kw, kh, "1", fill=KEY, outline=BORDER, text_fill=WHITE, font=F22)
    draw_btn(d, xs[1], ys[0], kw, kh, "2", fill=KEY, outline=BORDER, text_fill=WHITE, font=F22)
    draw_btn(d, xs[2], ys[0], kw, kh, "3", fill=KEY, outline=BORDER, text_fill=WHITE, font=F22)
    draw_btn(d, xs[3], ys[0], kw, kh, "退格", fill=ORANGE, outline=ORA_BRD, text_fill=WHITE, font=F15)

    draw_btn(d, xs[0], ys[1], kw, kh, "4", fill=KEY, outline=BORDER, text_fill=WHITE, font=F22)
    draw_btn(d, xs[1], ys[1], kw, kh, "5", fill=KEY, outline=BORDER, text_fill=WHITE, font=F22)
    draw_btn(d, xs[2], ys[1], kw, kh, "6", fill=KEY, outline=BORDER, text_fill=WHITE, font=F22)
    draw_btn(d, xs[3], ys[1], kw, kh, "清空", fill=KEY, outline=BORDER, text_fill=WHITE, font=F15)

    draw_btn(d, xs[0], ys[2], kw, kh, "7", fill=KEY, outline=BORDER, text_fill=WHITE, font=F22)
    draw_btn(d, xs[1], ys[2], kw, kh, "8", fill=KEY, outline=BORDER, text_fill=WHITE, font=F22)
    draw_btn(d, xs[2], ys[2], kw, kh, "9", fill=KEY, outline=BORDER, text_fill=WHITE, font=F22)
    draw_btn(d, xs[3], ys[2], kw, kh, "置 0", fill=KEY, outline=GRN_BRD, text_fill=(167, 243, 208), font=F15)

    draw_btn(d, xs[0], ys[3], kw, kh, ".", fill=KEY, outline=BORDER, text_fill=WHITE, font=F22)
    draw_btn(d, xs[1], ys[3], kw, kh, "0", fill=KEY, outline=BORDER, text_fill=WHITE, font=F22)
    draw_btn(d, xs[2], ys[3], 226, kh, "确定", fill=BLUE, outline=BLUE_BRD, text_fill=WHITE, font=F16)
    return img

def write_s(path: Path, text: str):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(text.replace("\r\n", "\n").replace("\n", "\r\n").encode("utf-8"))

def dump_page_toml(path: Path, data: dict):
    out = [
        'schema = "hmi.page/1"',
        f'name = "{data["name"]}"',
        "",
        "[properties]",
        f'sta = {data["properties"]["sta"]}',
        f'pic = {{ ref = "{data["properties"]["pic"]["ref"]}" }}',
        "",
        "[events]",
    ]
    for k, v in data.get("events", {}).items():
        out.append(f'{k} = "{v}"')
    for obj in data.get("objects", []):
        props = obj.get("properties", {})
        evs = obj.get("events", {})
        def fv(v):
            if isinstance(v, dict): return f'{{ ref = "{v["ref"]}" }}'
            if isinstance(v, str):  return '"' + v.replace("\\", "\\\\").replace('"', '\\"') + '"'
            return str(v)
        keys = []
        for pref in ["x", "y", "w", "h", "font", "txt", "txt_maxl", "val", "vvs1", "sta", "picc", "picc2", "bco", "pco", "xcen", "tim", "en", "vscope"]:
            if pref in props: keys.append(pref)
        for k in props:
            if k not in keys: keys.append(k)
        pstr = ", ".join(f"{k} = {fv(props[k])}" for k in keys)
        out += ["", "[[objects]]", f'name = "{obj["name"]}"', f'type = "{obj["type"]}"', f"properties = {{ {pstr} }}"]
        if evs:
            estr = ", ".join(f'{k} = "{v}"' for k, v in evs.items())
            out.append(f"events = {{ {estr} }}")
    path.write_text("\n".join(out) + "\n", encoding="utf-8")

DANGER_BTNS = {
    ("main", "mEstop"), ("main", "mCool"),
    ("temp", "mCool"), ("temp", "mOffE0"), ("temp", "mOffE1"), ("temp", "mOffBed"),
    ("printing", "mStop"),
    ("keybd", "mCancel"),
    ("numpad", "mCancel"),
}
PRIMARY_BTNS = {
    ("main", "mStart"), ("files", "mP0"), ("files", "mP1"), ("files", "mP2"), ("files", "mP3"), ("files", "mP4"),
    ("move", "mHomeAll"), ("settings", "mSave"), ("settings", "mWifi"),
    ("printing", "mResume"), ("calib", "mSave"), ("calib", "mLevel5"),
    ("retract", "mSave"), ("retract", "mExtP"),
    ("wifi", "mConnect"), ("keybd", "mOK"), ("numpad", "mOk"),
}
TOGGLE_OVERRIDES = {
    "move": {"mS1", "mS10", "mS50", "mT0", "mT1"},
    "retract": {"mAOn", "mAOff", "mRT0", "mRT1"},
}

def main():
    if DST.exists():
        shutil.rmtree(DST)
    shutil.copytree(SRC, DST)

    # Read exact asset IDs from hmi.toml
    hmi_cfg = tomllib.loads((DST / "hmi.toml").read_text(encoding="utf-8"))
    img_ids = {}
    idx = 0
    for item in hmi_cfg["assets"]["items"]:
        desc = tomllib.loads((DST / item["source"]).read_text(encoding="utf-8"))
        if desc["kind"] == "image":
            img_ids[item["key"]] = idx
            idx += 1
    id_ret_norm = img_ids["img_retract"]
    id_ret_sel  = img_ids["img_retract_p"]
    print(f"Image IDs: retract={id_ret_norm}, retract_p={id_ret_sel}, move={img_ids['img_move']}, move_p={img_ids['img_move_p']}")

    # 1. Update retract/page.toml + scripts FIRST so pressed-sheet generator reads final coordinates
    ret_dir = DST / "pages" / "retract"
    ret_ev = ret_dir / "events"
    ret_toml = ret_dir / "page.toml"
    rd = tomllib.loads(ret_toml.read_text(encoding="utf-8"))
    rd.setdefault("events", {})["loadend"] = "events/page.loadend.s"

    # Insert global vAuto variable if missing
    if not any(o["name"] == "vAuto" for o in rd["objects"]):
        rd["objects"].insert(0, {
            "name": "vAuto",
            "type": "variable",
            "properties": {"val": 0, "sta": 0, "vscope": 1},
        })

    for o in rd["objects"]:
        nm = o["name"]
        if nm == "mAOn":
            o["properties"]["picc"] = {"ref": "img_retract"}
            o["properties"]["picc2"] = {"ref": "img_retract_p"}
        elif nm == "mAOff":
            o["properties"]["picc"] = {"ref": "img_retract_p"}
            o["properties"]["picc2"] = {"ref": "img_retract_p"}
        elif nm in ("mG10", "mG11", "mExtM", "mExtP"):
            o["properties"]["y"] = 228
            o["properties"]["h"] = 29

    # Add mRT0 / mRT1 before mG10 if missing
    if not any(o["name"] == "mRT0" for o in rd["objects"]):
        ins_idx = next((i for i, o in enumerate(rd["objects"]) if o["name"] == "mG10"), len(rd["objects"]))
        rd["objects"].insert(ins_idx, {
            "name": "mRT0",
            "type": "button",
            "properties": {
                "x": 328, "y": 201, "w": 64, "h": 23,
                "font": {"ref": "font16"}, "txt": "", "sta": 0,
                "picc": {"ref": "img_retract_p"}, "picc2": {"ref": "img_retract_p"},
            },
            "events": {"up": "events/mRT0.up.s", "down": "events/click.down.s"},
        })
        rd["objects"].insert(ins_idx + 1, {
            "name": "mRT1",
            "type": "button",
            "properties": {
                "x": 398, "y": 201, "w": 64, "h": 23,
                "font": {"ref": "font16"}, "txt": "", "sta": 0,
                "picc": {"ref": "img_retract"}, "picc2": {"ref": "img_retract_p"},
            },
            "events": {"up": "events/mRT1.up.s", "down": "events/click.down.s"},
        })

    dump_page_toml(ret_toml, rd)

    write_s(ret_ev / "mAOn.up.s",
            f"retract.vAuto.val=1\nmAOn.picc={id_ret_sel}\nmAOff.picc={id_ret_norm}\nprints \"TL_RET A 1\",0\nprinth 0D\n")
    write_s(ret_ev / "mAOff.up.s",
            f"retract.vAuto.val=0\nmAOn.picc={id_ret_norm}\nmAOff.picc={id_ret_sel}\nprints \"TL_RET A 0\",0\nprinth 0D\n")
    write_s(ret_ev / "mRT0.up.s",
            f"move.vTool.val=0\nmRT0.picc={id_ret_sel}\nmRT1.picc={id_ret_norm}\nprints \"T0 S1\",0\nprinth 0D\n")
    write_s(ret_ev / "mRT1.up.s",
            f"move.vTool.val=1\nmRT0.picc={id_ret_norm}\nmRT1.picc={id_ret_sel}\nprints \"T1 S1\",0\nprinth 0D\n")
    write_s(ret_ev / "page.loadend.s",
            f"if(retract.vAuto.val==1)\n{{\n  mAOn.picc={id_ret_sel}\n  mAOff.picc={id_ret_norm}\n}}else\n{{\n  mAOn.picc={id_ret_norm}\n  mAOff.picc={id_ret_sel}\n}}\n"
            f"if(move.vTool.val==0)\n{{\n  mRT0.picc={id_ret_sel}\n  mRT1.picc={id_ret_norm}\n}}else\n{{\n  mRT0.picc={id_ret_norm}\n  mRT1.picc={id_ret_sel}\n}}\n")

    # 2. Update dynamic text/number font sizes & high-contrast colors + V11 badge
    FONT24_UPGRADE = {
        ("temp", "tE0"), ("temp", "tE1"), ("temp", "tBed"), ("temp", "tFan"),
        ("calib", "tBaby"),
        ("keybd", "tInput"),
        ("printing", "tProg"),
    }
    WHITE_PCO = {
        ("main", "tE0"), ("main", "tE1"), ("main", "tBed"),
        ("main", "tX"), ("main", "tY"), ("main", "tZ"), ("main", "tE0s"), ("main", "tE1s"),
        ("temp", "tE0"), ("temp", "tE1"), ("temp", "tBed"), ("temp", "tFan"),
        ("retract", "xRetLen"), ("retract", "nRetSpd"), ("retract", "xRetZ"),
        ("retract", "xRecAdd"), ("retract", "nRecSpd"),
        ("calib", "tX2"), ("calib", "tY2"), ("calib", "tZ2"), ("calib", "tBaby"),
        ("settings", "xEs"), ("settings", "xE1s"), ("settings", "tX2"), ("settings", "tY2"),
        ("files", "tF0"), ("files", "tF1"), ("files", "tF2"), ("files", "tF3"), ("files", "tF4"), ("files", "tPage"),
        ("printing", "tFile"), ("printing", "tE0"), ("printing", "tE1"), ("printing", "tBed"), ("printing", "tTime"),
        ("wifi", "tSSID"), ("wifi", "tPwd"), ("wifi", "tMsg"),
        ("keybd", "tTitle"), ("keybd", "tInput"),
        ("numpad", "tTitle"), ("numpad", "tInput"),
    }

    click_total = 0
    for pg_dir in sorted((DST / "pages").iterdir()):
        if not pg_dir.is_dir() or pg_dir.name == "boot":
            continue
        pt = pg_dir / "page.toml"
        data = tomllib.loads(pt.read_text(encoding="utf-8"))
        pg = pg_dir.name
        changed = False
        for o in data.get("objects", []):
            nm = o["name"]
            p = o["properties"]
            evs = o.get("events", {})
            if (pg, nm) in FONT24_UPGRADE:
                p["font"] = {"ref": "font24"}
                if pg == "calib" and nm == "tBaby":
                    p["y"] = 71; p["h"] = 26
                elif pg == "printing" and nm == "tProg":
                    p["y"] = 69; p["h"] = 26; p["pco"] = 32415
                changed = True
            if (pg, nm) in WHITE_PCO:
                p["pco"] = 65535
                changed = True
            if pg == "retract" and nm == "tAuto":
                p["pco"] = 32415
                changed = True
            if pg == "main" and nm == "tLink":
                p["txt"] = "V11 未连接"
                changed = True
            if "up" in evs:
                if "down" not in evs:
                    evs["down"] = "events/click.down.s"
                    changed = True
                click_total += 1
        if changed:
            if not (pg_dir / "events" / "click.down.s").exists():
                write_s(pg_dir / "events" / "click.down.s", "printh 07\n")
            dump_page_toml(pt, data)

    write_s(
        DST / "pages" / "main" / "events" / "tmLink.timer.s",
        'if(vHb.val<6)\n{\n  vHb.val=vHb.val+1\n  tLink.txt="V11 已连接"\n  tLink.pco=14030\n}else\n{\n  tLink.txt="V11 未连接"\n  tLink.pco=55881\n}\n'
    )

    # 3. Render ALL 11 bold high-contrast normal PNGs + 11 pressed sheets
    img_dir = DST / "assets" / "images"
    page_specs = [
        ("main",     "01_main.png",     "01_main_p.png",     lambda p: render_main(p)),
        ("files",    "02_files.png",    "02_files_p.png",    lambda p: render_files(p)),
        ("temp",     "03_temp.png",     "03_temp_p.png",     lambda p: render_temp(p)),
        ("move",     "04_move.png",     "04_move_p.png",     lambda p: render_move(p, sel=False)),
        ("settings", "05_settings.png", "05_settings_p.png", lambda p: render_settings(p)),
        ("printing", "06_printing.png", "06_printing_p.png", lambda p: render_printing(p)),
        ("calib",    "07_calib.png",    "07_calib_p.png",    lambda p: render_calib(p)),
        ("retract",  "08_retract.png",  "08_retract_p.png",  lambda p: render_retract(p, sel=False)),
        ("wifi",     "09_wifi.png",     "09_wifi_p.png",     lambda p: render_wifi(p)),
        ("keybd",    "10_keybd.png",    "10_keybd_p.png",    lambda _: render_keybd()),
        ("numpad",   "11_numpad.png",   "11_numpad_p.png",   lambda _: render_numpad()),
    ]

    for pg, n_fn, p_fn, renderer in page_specs:
        norm_img = renderer(img_dir / n_fn)
        norm_img.save(img_dir / n_fn, format="PNG")

        if pg == "move":
            press_img = render_move(img_dir / n_fn, sel=True)
        elif pg == "retract":
            press_img = render_retract(img_dir / n_fn, sel=True)
        else:
            press_img = norm_img.copy()

        pd = ImageDraw.Draw(press_img)
        pdata = tomllib.loads((DST / "pages" / pg / "page.toml").read_text(encoding="utf-8"))
        togs = TOGGLE_OVERRIDES.get(pg, set())
        for o in pdata["objects"]:
            if o["type"] != "button":
                continue
            nm = o["name"]
            if nm in togs:
                continue  # Already explicitly styled in selected state!
            pr = o["properties"]
            if nm.startswith("mNav"):
                kind = "sidebar"
                rad = 4
            elif (pg, nm) in DANGER_BTNS:
                kind = "danger"
                rad = 4 if pr["h"] <= 26 else 5
            elif (pg, nm) in PRIMARY_BTNS:
                kind = "primary"
                rad = 4 if pr["h"] <= 26 else 5
            else:
                kind = "normal"
                rad = 4 if pr["h"] <= 26 or pg == "keybd" else 5
            tint_press_rect(press_img, pd, pr["x"], pr["y"], pr["w"], pr["h"], kind=kind, radius=rad)

        press_img.save(img_dir / p_fn, format="PNG")
        print(f"Rendered {n_fn} & {p_fn}")

    # 4. Update hmi.toml to V11
    ht = (DST / "hmi.toml").read_text(encoding="utf-8")
    ht = ht.replace("KaliOS_TJC4827X243_011R_V10", "KaliOS_TJC4827X243_011R_V11")
    (DST / "hmi.toml").write_text(ht, encoding="utf-8")

    print(f"V11 PROJECT BUILT OK: click_down_total={click_total}")

if __name__ == "__main__":
    main()
