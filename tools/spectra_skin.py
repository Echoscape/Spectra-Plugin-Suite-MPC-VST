#!/usr/bin/env python3
"""ECHOSCAPE Spectra pack - MPC touchscreen skins (redesign, Dec 2026).

Writes, for each of the four Spectra plugins, a hand-made skins/ folder:
  bg.png (1280x628 panel art), knob / button film strips, TUI.json, Q-Links.json,
  browser_images/soundsmode.png (270x110 tile)  and  art/catalog.png (1280x628)
Layout: header with the plugin's logo, a left and right control panel, a central display with live read-outs, and a
bottom control panel. Each panel is one Q-Link group of four (Bank Direction: Column).

usage: spectra_skin.py [plugin name ...]
"""
import json
import math
import os
import shutil
import sys

import cairocffi as cairo
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

SDK = "/home/claude/sdk/plugins"
FONTS = "/home/claude/fonts"
UP = "/mnt/user-data/uploads"
W, H = 1280, 628          # MPC tab content area
KNOB = 104                # knob film strip frame size
FRAMES = 127

# ------------------------------------------------------------------ plugin specs
LOGO = {   # the user's logo images: (file, emblem rows, wordmark rows)
    "Spectra Shape": ("9dff6fcc-image.jpg", (293, 941, 792, 1783), (1024, 1109, 697, 1879)),
    "Spectra Resynth": ("c9b22677-image.jpg", (268, 963, 782, 1793), (1031, 1116, 638, 1936)),
    "Spectra Phase": ("ce4d9660-image.jpg", (245, 1003, 867, 1708), (1076, 1154, 711, 1864)),
    "Spectra Verb": ("ccf4bcd7-image.jpg", (232, 1001, 905, 1670), (1069, 1156, 754, 1821)),
}

SPECS = {
    "Spectra Phase": dict(
        accent=(0x8f, 0xd2, 0x1f), subtitle="STEREO SPECTRAL PHASER", screen="PHASE SCOPE", art="phase",
        left=("MODULATION", [("Rate", "menu"), ("Depth", "uni"), ("Smear", "uni"), ("Motion", "seg")]),
        bottom=("PHASE ENGINE", [("Notches", "uni"), ("Resonance", "uni"), ("Width", "uni"), ("Spread", "uni")]),
        right=("FILTER / OUTPUT", [("Low", "uni"), ("High", "uni"), ("Mix", "uni"), ("Output", "uni")]),
        readouts=["Rate", "Motion", "Notches", "Depth"]),
    "Spectra Resynth": dict(
        accent=(0x9b, 0x63, 0xff), subtitle="SPECTRAL RESYNTHESIS", screen="PARTIALS", art="resynth", wide=True,
        left=("MORPH & PITCH", [("Morph X", "bi"), ("Morph Y", "bi"), ("Pitch", "bi"), ("Formant", "bi")]),
        bottom=("SPECTRAL ENGINE", [("Partials", "menu"), ("Detail", "uni"), ("Mix", "uni"), ("Output", "uni"), ("Freeze", "toggle")]),
        right=None,
        readouts=["Partials", "Detail", "Pitch", "Formant"]),
    "Spectra Shape": dict(
        accent=(0x19, 0xc6, 0xe0), subtitle="SPECTRAL SHAPING & TILT", screen="SPECTRUM", art="shape",
        left=("SPECTRAL TONE", [("Tilt", "bi"), ("Contrast", "bi"), ("Blur", "uni"), ("Gate", "uni")]),
        bottom=("SPECTRAL SHAPING", [("Tame", "uni"), ("Warp", "bi"), ("Shift", "bi")]),
        right=("FILTER / OUTPUT", [("Low Cut", "uni"), ("High Cut", "uni"), ("Mix", "uni"), ("Output", "uni")]),
        readouts=["Tilt", "Contrast", "Warp", "Shift"]),
    "Spectra Verb": dict(
        accent=(0xff, 0xa2, 0x1a), subtitle="SPECTRAL REVERB & SHIMMER", screen="SPECTRAL DECAY", art="verb",
        left=("TONE & DYNAMICS", [("Low Cut", "uni"), ("Tone", "bi"), ("Duck", "uni"), ("Freeze", "toggle")]),
        bottom=("SPACE", [("Decay", "uni"), ("Bloom", "uni"), ("Width", "uni"), ("Damp", "uni")]),
        right=("SHIMMER / OUTPUT", [("Shimmer", "uni"), ("Interval", "menu"), ("Mix", "uni"), ("Output", "uni")]),
        readouts=["Decay", "Bloom", "Shimmer", "Interval"]),
}

# panel rectangles (x, y, w, h) in tab coordinates
HEADER_H = 62
LEFT = (14, 72, 290, 542)
RIGHT = (976, 72, 290, 542)
DISPLAY = (318, 72, 644, 282)
BOTTOM = (318, 366, 644, 248)
DISPLAY_WIDE = (318, 72, 948, 282)
BOTTOM_WIDE = (318, 366, 948, 248)
CELL_W, CELL_H = 140, 196
RO_W, RO_NAME = 152, 70


VIS_BANDS = 24
SEG = 20          # segments per spectrum bar
OUT_SEG = 30      # segments per output meter
SWEEP_FRAMES = 72


def screen_rect(spec):
    x, y, w, h = DISPLAY_WIDE if spec.get("wide") else DISPLAY
    return x + 10, y + 10, w - 20, h - 64


def vis_geometry(spec):
    """bars / meters / scope placement inside the display screen (tab coordinates)"""
    sx, sy, sw, sh = screen_rect(spec)
    g = {}
    top, bottom = sy + 30, sy + sh - 24
    x0 = sx + 16
    if spec["art"] == "phase":
        r = int((bottom - top) / 2) + 6
        g["scope"] = (sx + 14, top + (bottom - top) // 2 - r, 2 * r, 2 * r)
        x0 = sx + 14 + 2 * r + 24
    x1 = sx + sw - 16 - 34          # room for the two output meters
    pitch = (x1 - x0) / VIS_BANDS
    bw = int(pitch - 4)
    g["bars"] = [(int(x0 + pitch * i + (pitch - bw) / 2), top, bw, bottom - top) for i in range(VIS_BANDS)]
    g["meters"] = [(sx + sw - 16 - 26, top, 10, bottom - top), (sx + sw - 16 - 12, top, 10, bottom - top)]
    g["axis_y"] = bottom + 4
    return g


def seg_strip(accent, w, h, nseg, path, warm_top=0, frames=None):
    """vertical segmented LED bar: frame k lights k segments from the bottom"""
    frames = frames or nseg + 1
    gap = 2
    sh = (h - gap * (nseg - 1)) / nseg
    strip = Image.new("RGBA", (w, h * frames))
    for f in range(frames):
        lit = round(f * nseg / (frames - 1))
        s = cairo.ImageSurface(cairo.FORMAT_ARGB32, w, h)
        cr = cairo.Context(s)
        for k in range(lit):
            y = h - (k + 1) * sh - k * gap
            t = k / max(1, nseg - 1)
            if warm_top and k >= nseg - warm_top:
                c = (255, 70, 60) if k >= nseg - 1 else (255, 190, 40)
            else:
                c = tuple(int(v * (0.55 + 0.45 * t) + 255 * 0.25 * t) for v in accent)
                c = tuple(min(255, v) for v in c)
            cr.rectangle(0, y, w, sh)
            cr.set_source_rgba(*rgba(c, 0.95))
            cr.fill()
            cr.rectangle(0, y, w, 1)
            cr.set_source_rgba(1, 1, 1, 0.18)
            cr.fill()
        if lit:   # bright cap on the top segment
            y = h - lit * sh - (lit - 1) * gap
            cr.rectangle(0, y, w, sh)
            cr.set_source_rgba(1, 1, 1, 0.30)
            cr.fill()
        strip.paste(surface_to_pil(s), (0, f * h))
    strip.save(path)


def sweep_strip(accent, size, path):
    """Phase: the comb's position as a needle sweeping round the scope"""
    strip = Image.new("RGBA", (size, size * SWEEP_FRAMES))
    c = size / 2
    r = size / 2 - 6
    for f in range(SWEEP_FRAMES):
        a = -math.pi / 2 + 2 * math.pi * f / SWEEP_FRAMES
        s = cairo.ImageSurface(cairo.FORMAT_ARGB32, size, size)
        cr = cairo.Context(s)
        for i in range(24):   # fading trail
            t0 = a - (i + 1) * 0.045
            cr.move_to(c, c)
            cr.arc(c, c, r, t0, t0 + 0.05)
            cr.close_path()
            cr.set_source_rgba(*rgba(accent, 0.22 * (1 - i / 24)))
            cr.fill()
        def needle(a=a):
            cr.new_path()
            cr.move_to(c, c)
            cr.line_to(c + r * math.cos(a), c + r * math.sin(a))
        cr.set_line_cap(cairo.LINE_CAP_ROUND)
        glow_stroke(cr, needle, accent, 2.6, 0.8)
        cr.arc(c + r * math.cos(a), c + r * math.sin(a), 4.5, 0, 2 * math.pi)
        cr.set_source_rgba(*rgba(tuple(min(255, v + 90) for v in accent), 1))
        cr.fill()
        strip.paste(surface_to_pil(s), (0, f * size))
    strip.save(path)


def font(style, size):
    return ImageFont.truetype(os.path.join(FONTS, "TitilliumWeb-%s.ttf" % style), size)


def rgba(c, a=1.0):
    return (c[0] / 255, c[1] / 255, c[2] / 255, a)


def hexc(c, a=255):
    return "%02x%02x%02x%02x" % (a, c[0], c[1], c[2])


def surface_to_pil(s):
    w, h = s.get_width(), s.get_height()
    buf = np.frombuffer(s.get_data(), np.uint8).reshape(h, s.get_stride() // 4, 4)[:, :w]
    b, g, r, a = buf[..., 0].astype(float), buf[..., 1].astype(float), buf[..., 2].astype(float), buf[..., 3].astype(float)
    with np.errstate(divide="ignore", invalid="ignore"):
        f = np.where(a > 0, 255.0 / a, 0)
    out = np.dstack([np.clip(r * f, 0, 255), np.clip(g * f, 0, 255), np.clip(b * f, 0, 255), a]).astype(np.uint8)
    return Image.fromarray(out, "RGBA")


def rrect(cr, x, y, w, h, r):
    cr.new_path()
    cr.arc(x + w - r, y + r, r, -math.pi / 2, 0)
    cr.arc(x + w - r, y + h - r, r, 0, math.pi / 2)
    cr.arc(x + r, y + h - r, r, math.pi / 2, math.pi)
    cr.arc(x + r, y + r, r, math.pi, 1.5 * math.pi)
    cr.close_path()


def glow_stroke(cr, path_fn, col, width, glow=1.0):
    """stroke a path with a soft neon glow"""
    for w, a in ((width * 7, 0.05), (width * 4.5, 0.08), (width * 2.6, 0.16), (width * 1.6, 0.35)):
        path_fn()
        cr.set_source_rgba(*rgba(col, a * glow))
        cr.set_line_width(w)
        cr.stroke()
    path_fn()
    cr.set_source_rgba(*rgba(tuple(min(255, int(v * 0.55 + 255 * 0.45)) for v in col), 1))
    cr.set_line_width(width * 0.55)
    cr.stroke()
    path_fn()
    cr.set_source_rgba(*rgba(col, 0.9))
    cr.set_line_width(width)
    cr.stroke()


# ------------------------------------------------------------------ logo crops (alpha from the dark background)
def logo_crop(name, which):
    fn, emb, word = LOGO[name]
    y0, y1, x0, x1 = emb if which == "emblem" else word
    im = np.asarray(Image.open(os.path.join(UP, fn)).convert("RGB")).astype(float)
    pad = 14
    crop = im[max(0, y0 - pad):y1 + pad, max(0, x0 - pad):x1 + pad]
    border = np.concatenate([crop[:6].reshape(-1, 3), crop[-6:].reshape(-1, 3), crop[:, :6].reshape(-1, 3), crop[:, -6:].reshape(-1, 3)])
    bgc = np.percentile(border, 90, axis=0)
    diff = np.clip(crop - bgc, 0, 255)
    a = np.clip((diff.max(axis=2) - 12) / 150.0, 0, 1) ** 0.9
    with np.errstate(divide="ignore", invalid="ignore"):
        rgb = np.where(a[..., None] > 0.004, bgc + diff / np.maximum(a[..., None], 1e-3), 0)
    out = np.dstack([np.clip(rgb, 0, 255), a * 255]).astype(np.uint8)
    return Image.fromarray(out, "RGBA")


# ------------------------------------------------------------------ knobs
def knob_strip(accent, bipolar, path):
    S = KNOB
    strip = Image.new("RGBA", (S, S * FRAMES))
    a0, a1 = math.radians(135), math.radians(405)   # from bottom-left, clockwise, to bottom-right
    for f in range(FRAMES):
        v = f / (FRAMES - 1)
        s = cairo.ImageSurface(cairo.FORMAT_ARGB32, S, S)
        cr = cairo.Context(s)
        cx = cy = S / 2
        # tick ring
        for i in range(31):
            t = a0 + (a1 - a0) * i / 30
            r0, r1 = 47.5, 50.5 if i % 5 else 51.5
            cr.move_to(cx + r0 * math.cos(t), cy + r0 * math.sin(t))
            cr.line_to(cx + r1 * math.cos(t), cy + r1 * math.sin(t))
        cr.set_source_rgba(1, 1, 1, 0.22)
        cr.set_line_width(1.2)
        cr.stroke()
        # arc track
        cr.set_line_cap(cairo.LINE_CAP_ROUND)
        cr.arc(cx, cy, 42, a0, a1)
        cr.set_source_rgba(0.16, 0.17, 0.19, 1)
        cr.set_line_width(5)
        cr.stroke()
        # lit arc
        if bipolar:
            mid = (a0 + a1) / 2
            t = a0 + (a1 - a0) * v
            lo, hi = min(mid, t), max(mid, t)
        else:
            lo, hi = a0, a0 + (a1 - a0) * v
        if hi - lo > 0.01:
            def p(lo=lo, hi=hi):
                cr.new_path()
                cr.arc(cx, cy, 42, lo, hi)
            glow_stroke(cr, p, accent, 4.2, 0.55)
        cr.set_line_cap(cairo.LINE_CAP_BUTT)
        # body shadow
        g = cairo.RadialGradient(cx, cy + 3, 30, cx, cy + 3, 40)
        g.add_color_stop_rgba(0, 0, 0, 0, 0.6)
        g.add_color_stop_rgba(1, 0, 0, 0, 0)
        cr.arc(cx, cy + 3, 40, 0, 2 * math.pi)
        cr.set_source(g)
        cr.fill()
        # knurled skirt
        cr.arc(cx, cy, 34, 0, 2 * math.pi)
        g = cairo.LinearGradient(0, cy - 34, 0, cy + 34)
        g.add_color_stop_rgb(0, 0.30, 0.31, 0.34)
        g.add_color_stop_rgb(1, 0.09, 0.09, 0.10)
        cr.set_source(g)
        cr.fill()
        rot = a0 + (a1 - a0) * v
        for i in range(48):
            t = rot + i * 2 * math.pi / 48
            cr.move_to(cx + 30.5 * math.cos(t), cy + 30.5 * math.sin(t))
            cr.line_to(cx + 34 * math.cos(t), cy + 34 * math.sin(t))
        cr.set_source_rgba(0, 0, 0, 0.45)
        cr.set_line_width(1.3)
        cr.stroke()
        # cap
        cr.arc(cx, cy, 28, 0, 2 * math.pi)
        g = cairo.LinearGradient(cx - 20, cy - 28, cx + 20, cy + 28)
        g.add_color_stop_rgb(0, 0.27, 0.28, 0.30)
        g.add_color_stop_rgb(0.5, 0.15, 0.155, 0.17)
        g.add_color_stop_rgb(1, 0.10, 0.10, 0.11)
        cr.set_source(g)
        cr.fill()
        for rr in range(6, 28, 3):   # brushed rings
            cr.arc(cx, cy, rr, 0, 2 * math.pi)
            cr.set_source_rgba(1, 1, 1, 0.025)
            cr.set_line_width(1)
            cr.stroke()
        cr.arc(cx, cy, 28, math.pi * 1.1, math.pi * 1.9)
        cr.set_source_rgba(1, 1, 1, 0.16)
        cr.set_line_width(1)
        cr.stroke()
        # pointer
        def ptr(rot=rot):
            cr.new_path()
            cr.move_to(cx + 11 * math.cos(rot), cy + 11 * math.sin(rot))
            cr.line_to(cx + 24 * math.cos(rot), cy + 24 * math.sin(rot))
        cr.set_line_cap(cairo.LINE_CAP_ROUND)
        glow_stroke(cr, ptr, accent, 3.0, 0.5)
        strip.paste(surface_to_pil(s), (0, f * S))
    strip.save(path, optimize=False)


# ------------------------------------------------------------------ buttons
def button_img(text, accent, on, w, h, path, led=True):
    s = cairo.ImageSurface(cairo.FORMAT_ARGB32, w, h)
    cr = cairo.Context(s)
    rrect(cr, 1, 1, w - 2, h - 2, 7)
    g = cairo.LinearGradient(0, 0, 0, h)
    if on:
        g.add_color_stop_rgba(0, *rgba(tuple(int(c * 0.55) for c in accent), 1))
        g.add_color_stop_rgba(1, *rgba(tuple(int(c * 0.32) for c in accent), 1))
    else:
        g.add_color_stop_rgb(0, 0.17, 0.18, 0.20)
        g.add_color_stop_rgb(1, 0.10, 0.105, 0.115)
    cr.set_source(g)
    cr.fill_preserve()
    cr.set_source_rgba(*(rgba(accent, 0.95) if on else (0.30, 0.32, 0.35, 1)))
    cr.set_line_width(1.5)
    cr.stroke()
    if led:
        cx, cy = 18, h / 2
        if on:
            for r, a in ((9, 0.12), (6, 0.3)):
                cr.arc(cx, cy, r, 0, 2 * math.pi)
                cr.set_source_rgba(*rgba(accent, a))
                cr.fill()
        cr.arc(cx, cy, 4, 0, 2 * math.pi)
        cr.set_source_rgba(*(rgba(tuple(min(255, c + 90) for c in accent), 1) if on else (0.22, 0.23, 0.25, 1)))
        cr.fill()
    im = surface_to_pil(s)
    d = ImageDraw.Draw(im)
    f = font("SemiBold", int(h * 0.42))
    bb = d.textbbox((0, 0), text, font=f)
    tx = (w - (bb[2] - bb[0])) / 2 + (8 if led else 0) - bb[0]
    ty = (h - (bb[3] - bb[1])) / 2 - bb[1]
    d.text((tx, ty), text, font=f, fill=(255, 255, 255, 255) if on else (165, 170, 178, 255))
    im.save(path)


# ------------------------------------------------------------------ display art
def draw_grid(cr, x, y, w, h, accent):
    for i in range(1, 12):
        cr.move_to(x + w * i / 12, y)
        cr.line_to(x + w * i / 12, y + h)
    for i in range(1, 6):
        cr.move_to(x, y + h * i / 6)
        cr.line_to(x + w, y + h * i / 6)
    cr.set_source_rgba(*rgba(accent, 0.09))
    cr.set_line_width(1)
    cr.stroke()


def art_shape(cr, x, y, w, h, accent, rng):
    n = 420
    xs = np.linspace(0, 1, n)
    base = 0.62 - 0.45 * xs + 0.06 * np.sin(xs * 9)
    spec = base + 0.035 * rng.standard_normal(n) * (1.1 - 0.6 * xs) + 0.18 * np.exp(-((xs - 0.18) / 0.05) ** 2) + 0.1 * np.exp(-((xs - 0.33) / 0.03) ** 2)
    spec = np.clip(spec, 0.02, 0.95)
    def sp():
        cr.new_path()
        cr.move_to(x, y + h)
        for i in range(n):
            cr.line_to(x + w * xs[i], y + h * (1 - spec[i]))
        cr.line_to(x + w, y + h)
        cr.close_path()
    sp()
    g = cairo.LinearGradient(0, y, 0, y + h)
    g.add_color_stop_rgba(0, *rgba(accent, 0.30))
    g.add_color_stop_rgba(1, *rgba(accent, 0.02))
    cr.set_source(g)
    cr.fill()
    cr.new_path()
    for i in range(n):
        (cr.move_to if i == 0 else cr.line_to)(x + w * xs[i], y + h * (1 - spec[i]))
    cr.set_source_rgba(*rgba(accent, 0.45))
    cr.set_line_width(1)
    cr.stroke()
    # shaping curve (spline through handles)
    pts = [(0.0, 0.12), (0.22, 0.42), (0.36, 0.30), (0.52, 0.55), (0.68, 0.74), (0.82, 0.62), (1.0, 0.90)]
    def curve():
        cr.new_path()
        P = [(x + w * px, y + h * (1 - py)) for px, py in pts]
        cr.move_to(*P[0])
        for i in range(1, len(P)):
            x0, y0 = P[i - 1]
            x1, y1 = P[i]
            dx = (x1 - x0) * 0.5
            cr.curve_to(x0 + dx, y0, x1 - dx, y1, x1, y1)
    glow_stroke(cr, curve, accent, 3.2, 0.9)
    for px, py in pts[1:-1]:
        cx, cy = x + w * px, y + h * (1 - py)
        cr.arc(cx, cy, 9, 0, 2 * math.pi)
        cr.set_source_rgba(*rgba(accent, 0.25))
        cr.fill()
        cr.arc(cx, cy, 5, 0, 2 * math.pi)
        cr.set_source_rgba(*rgba(tuple(min(255, c + 80) for c in accent), 1))
        cr.fill()


def art_waterfall(cr, x, y, w, h, accent, rng, decay=False):
    layers = 9
    for L in range(layers - 1, -1, -1):
        depth = L / (layers - 1)
        ox, oy = x + 26 + depth * w * 0.16, y + h * (0.88 - depth * 0.55)
        lw = w * (0.86 - depth * 0.22)
        amp = h * (0.62 - depth * 0.18) * ((1 - depth * 0.75) if decay else 1)
        n = 300
        xs = np.linspace(0, 1, n)
        env = np.exp(-xs * (2.2 + (3 * depth if decay else 0)))
        peaks = np.zeros(n)
        for k in range(1, 16):
            c = 0.045 * k * (1 + 0.04 * L) if not decay else 0.05 * k
            peaks += (1 / k ** 0.55) * np.exp(-((xs - c) / (0.006 + 0.002 * k)) ** 2)
        body = 0.35 * np.exp(-((xs - 0.12) / 0.09) ** 2)
        ys = (peaks * 0.9 + body) * env + 0.02 * rng.random(n) * (1 - depth)
        def p(ys=ys, ox=ox, oy=oy, lw=lw, amp=amp):
            cr.new_path()
            for i in range(n):
                (cr.move_to if i == 0 else cr.line_to)(ox + lw * xs[i], oy - amp * min(ys[i], 1.2))
        alpha = 0.25 + 0.75 * (1 - depth)
        if L == 0:
            # filled front layer
            p()
            cr.line_to(ox + lw, oy)
            cr.line_to(ox, oy)
            cr.close_path()
            g = cairo.LinearGradient(0, oy - amp, 0, oy)
            g.add_color_stop_rgba(0, *rgba(accent, 0.35))
            g.add_color_stop_rgba(1, *rgba(accent, 0.03))
            cr.set_source(g)
            cr.fill()
            glow_stroke(cr, p, accent, 2.2, 0.8)
        else:
            p()
            cr.set_source_rgba(*rgba(accent, alpha * 0.55))
            cr.set_line_width(1.2)
            cr.stroke()
    if decay:   # spray of particles
        for _ in range(260):
            px = x + w * (0.08 + 0.7 * rng.random() ** 1.6)
            py = y + h * (0.15 + 0.6 * rng.random())
            cr.arc(px, py, rng.random() * 1.3 + 0.3, 0, 2 * math.pi)
            cr.set_source_rgba(*rgba(accent, 0.2 + 0.5 * rng.random()))
            cr.fill()


def art_phase(cr, x, y, w, h, accent, rng):
    # goniometer at left
    r = h * 0.40
    cx, cy = x + r + 26, y + h / 2
    cr.arc(cx, cy, r, 0, 2 * math.pi)
    g = cairo.RadialGradient(cx, cy, 0, cx, cy, r)
    g.add_color_stop_rgba(0, *rgba(accent, 0.18))
    g.add_color_stop_rgba(1, *rgba(accent, 0.03))
    cr.set_source(g)
    cr.fill()
    for rr in (r, r * 0.66, r * 0.33):
        cr.arc(cx, cy, rr, 0, 2 * math.pi)
        cr.set_source_rgba(*rgba(accent, 0.25))
        cr.set_line_width(1)
        cr.stroke()
    for t in range(4):
        a = t * math.pi / 4
        cr.move_to(cx - r * math.cos(a), cy - r * math.sin(a))
        cr.line_to(cx + r * math.cos(a), cy + r * math.sin(a))
    cr.set_source_rgba(*rgba(accent, 0.18))
    cr.stroke()
    for k in range(5):
        ph = k * 0.5
        def lis(ph=ph):
            cr.new_path()
            for i in range(361):
                t = i / 360 * 2 * math.pi
                px = cx + r * 0.85 * math.sin(2 * t + ph) * math.cos(0.3 * k)
                py = cy + r * 0.85 * math.sin(3 * t) * (0.6 + 0.08 * k)
                (cr.move_to if i == 0 else cr.line_to)(px, py)
        glow_stroke(cr, lis, accent, 1.2, 0.35 if k else 0.7)
    # comb response + waves at right
    x2 = cx + r + 34
    w2 = x + w - 16 - x2
    n = 500
    xs = np.linspace(0, 1, n)
    for row, (yc, amp, notches) in enumerate(((y + h * 0.30, h * 0.16, 7), (y + h * 0.70, h * 0.16, 11))):
        resp = 0.5 + 0.5 * np.cos(np.pi * notches * xs ** 1.25) ** 2 * 1.0
        wave = np.sin(xs * 2 * np.pi * (3 + row)) * (0.55 + 0.45 * resp)
        def wv(wave=wave, yc=yc, amp=amp):
            cr.new_path()
            for i in range(n):
                (cr.move_to if i == 0 else cr.line_to)(x2 + w2 * xs[i], yc - amp * wave[i])
        glow_stroke(cr, wv, accent, 2.4, 0.8)
        cr.new_path()
        for i in range(n):
            (cr.move_to if i == 0 else cr.line_to)(x2 + w2 * xs[i], yc + amp * 1.05 - amp * 1.1 * resp[i] + 0.03 * amp * rng.standard_normal())
        cr.set_source_rgba(*rgba(accent, 0.35))
        cr.set_line_width(1)
        cr.stroke()


# ------------------------------------------------------------------ background
def panel(cr, rect, title, accent, im_texts):
    x, y, w, h = rect
    rrect(cr, x + 2, y + 4, w, h, 12)
    cr.set_source_rgba(0, 0, 0, 0.35)
    cr.fill()
    rrect(cr, x, y, w, h, 12)
    g = cairo.LinearGradient(0, y, 0, y + h)
    g.add_color_stop_rgb(0, 0.135, 0.142, 0.158)
    g.add_color_stop_rgb(1, 0.098, 0.103, 0.115)
    cr.set_source(g)
    cr.fill_preserve()
    cr.set_source_rgba(0, 0, 0, 0.8)
    cr.set_line_width(1.5)
    cr.stroke()
    rrect(cr, x + 1.5, y + 1.5, w - 3, h - 3, 11)
    cr.set_source_rgba(1, 1, 1, 0.05)
    cr.set_line_width(1)
    cr.stroke()
    # screws
    for sx, sy in ((x + 12, y + 12), (x + w - 12, y + 12), (x + 12, y + h - 12), (x + w - 12, y + h - 12)):
        cr.arc(sx, sy, 3.6, 0, 2 * math.pi)
        cr.set_source_rgb(0.07, 0.07, 0.08)
        cr.fill()
        cr.arc(sx, sy, 3.6, math.pi, 2 * math.pi)
        cr.set_source_rgba(1, 1, 1, 0.12)
        cr.set_line_width(1)
        cr.stroke()
    if title:
        im_texts.append(("title", x, y + 10, w, title))


def pill(cr, x, y, w, h):
    rrect(cr, x, y, w, h, 6)
    cr.set_source_rgb(0.047, 0.05, 0.058)
    cr.fill_preserve()
    cr.set_source_rgba(1, 1, 1, 0.07)
    cr.set_line_width(1)
    cr.stroke()


def cells_for(rect, n, two_by_two):
    x, y, w, h = rect
    if two_by_two:
        cx = [x + w / 4 - CELL_W / 2, x + 3 * w / 4 - CELL_W / 2]
        cy = [y + 50, y + 50 + CELL_H + 50]
        return [(int(cx[i % 2]), int(cy[i // 2])) for i in range(n)]
    step = w / n
    return [(int(x + step * (i + 0.5) - CELL_W / 2), int(y + 42)) for i in range(n)]


def make_background(name, spec, out, rng):
    accent = spec["accent"]
    wide = spec.get("wide")
    disp = DISPLAY_WIDE if wide else DISPLAY
    bottom = BOTTOM_WIDE if wide else BOTTOM
    s = cairo.ImageSurface(cairo.FORMAT_ARGB32, W, H)
    cr = cairo.Context(s)
    # base
    g = cairo.LinearGradient(0, 0, 0, H)
    g.add_color_stop_rgb(0, 0.085, 0.09, 0.10)
    g.add_color_stop_rgb(1, 0.06, 0.063, 0.07)
    cr.rectangle(0, 0, W, H)
    cr.set_source(g)
    cr.fill()
    # header strip with carbon weave
    cr.rectangle(0, 0, W, HEADER_H)
    g = cairo.LinearGradient(0, 0, 0, HEADER_H)
    g.add_color_stop_rgb(0, 0.14, 0.145, 0.16)
    g.add_color_stop_rgb(1, 0.10, 0.104, 0.115)
    cr.set_source(g)
    cr.fill()
    for i in range(-HEADER_H, W, 6):
        cr.move_to(i, HEADER_H)
        cr.line_to(i + HEADER_H, 0)
    cr.set_source_rgba(1, 1, 1, 0.018)
    cr.set_line_width(2)
    cr.stroke()
    cr.move_to(0, HEADER_H - 0.5)
    cr.line_to(W, HEADER_H - 0.5)
    cr.set_source_rgba(*rgba(accent, 0.55))
    cr.set_line_width(1)
    cr.stroke()
    texts = []
    # panels
    if spec.get("left"):
        panel(cr, LEFT, spec["left"][0], accent, texts)
    if spec.get("right"):
        panel(cr, RIGHT, spec["right"][0], accent, texts)
    panel(cr, bottom, spec["bottom"][0], accent, texts)
    # display screen
    x, y, w, h = disp
    rrect(cr, x, y, w, h, 12)
    cr.set_source_rgb(0.035, 0.038, 0.045)
    cr.fill_preserve()
    cr.set_source_rgba(0, 0, 0, 0.9)
    cr.set_line_width(2)
    cr.stroke()
    sx, sy, sw, sh = x + 10, y + 10, w - 20, h - 64
    rrect(cr, sx, sy, sw, sh, 7)
    g = cairo.LinearGradient(0, sy, 0, sy + sh)
    g.add_color_stop_rgba(0, *rgba(tuple(int(c * 0.10) for c in accent), 1))
    g.add_color_stop_rgba(1, *rgba(tuple(int(c * 0.03) for c in accent), 1))
    cr.set_source(g)
    cr.fill_preserve()
    cr.set_source_rgba(*rgba(accent, 0.35))
    cr.set_line_width(1)
    cr.stroke()
    cr.save()
    rrect(cr, sx, sy, sw, sh, 7)
    cr.clip()
    draw_grid(cr, sx, sy, sw, sh, accent)
    vg = vis_geometry(spec)
    if "scope" in vg:   # Phase: scope backdrop, the needle is live
        qx, qy, qw, qh = vg["scope"]
        cx, cy, r = qx + qw / 2, qy + qh / 2, qw / 2 - 6
        cr.arc(cx, cy, r, 0, 2 * math.pi)
        g = cairo.RadialGradient(cx, cy, 0, cx, cy, r)
        g.add_color_stop_rgba(0, *rgba(accent, 0.16))
        g.add_color_stop_rgba(1, *rgba(accent, 0.03))
        cr.set_source(g)
        cr.fill()
        for rr in (r, r * 0.66, r * 0.33):
            cr.arc(cx, cy, rr, 0, 2 * math.pi)
            cr.set_source_rgba(*rgba(accent, 0.28))
            cr.set_line_width(1)
            cr.stroke()
        for t in range(12):
            a = t * math.pi / 6
            cr.move_to(cx + r * 0.92 * math.cos(a), cy + r * 0.92 * math.sin(a))
            cr.line_to(cx + r * math.cos(a), cy + r * math.sin(a))
        cr.set_source_rgba(*rgba(accent, 0.5))
        cr.stroke()
        def lis():
            cr.new_path()
            for i in range(361):
                t = i / 360 * 2 * math.pi
                (cr.move_to if i == 0 else cr.line_to)(cx + r * 0.8 * math.sin(2 * t), cy + r * 0.8 * math.sin(3 * t) * 0.62)
        glow_stroke(cr, lis, accent, 1.0, 0.25)
    # unlit LED slots behind every bar and meter
    for (bx, by, bw, bh), nseg in [(b, SEG) for b in vg["bars"]] + [(m, OUT_SEG) for m in vg["meters"]]:
        gap = 2
        shh = (bh - gap * (nseg - 1)) / nseg
        for k in range(nseg):
            cr.rectangle(bx, by + bh - (k + 1) * shh - k * gap, bw, shh)
        cr.set_source_rgba(*rgba(accent, 0.07))
        cr.fill()
    # glass sheen
    g = cairo.LinearGradient(sx, sy, sx + sw * 0.6, sy + sh)
    g.add_color_stop_rgba(0, 1, 1, 1, 0.05)
    g.add_color_stop_rgba(0.45, 1, 1, 1, 0.0)
    cr.rectangle(sx, sy, sw, sh)
    cr.set_source(g)
    cr.fill()
    cr.restore()
    # read-out bar under the screen
    rrect(cr, sx, y + h - 48, sw, 38, 6)
    cr.set_source_rgb(0.06, 0.064, 0.072)
    cr.fill()
    texts.append(("display", sx + 14, sy + 8, sw, spec["screen"]))
    # value pills behind every knob cell
    layout = control_layout(spec)
    for c in layout:
        if c["kind"] in ("uni", "bi", "menu"):
            pill(cr, c["x"] + 15, c["y"] + 156, 110, 36)
    im = surface_to_pil(s).convert("RGBA")
    d = ImageDraw.Draw(im)
    # header: emblem + wordmark + subtitle, ECHOSCAPE on the right
    emb = logo_crop(name, "emblem")
    emb = emb.resize((int(emb.width * 50 / emb.height), 50), Image.LANCZOS)
    im.alpha_composite(emb, (18, 6))
    word = logo_crop(name, "wordmark")
    word = word.resize((int(word.width * 28 / word.height), 28), Image.LANCZOS)
    wx = 18 + emb.width + 14
    im.alpha_composite(word, (wx, 17))
    f = font("Light", 22)
    d.text((wx + word.width + 16, 16), "//  " + spec["subtitle"], font=f, fill=(150, 156, 166, 255))
    fe = font("Bold", 24)
    fr = font("SemiBold", 13)
    t = "ECHOSCAPE"
    tb = d.textbbox((0, 0), t, font=fe)
    ex = W - 22 - (tb[2] - tb[0])
    d.text((ex, 6), t, font=fe, fill=(222, 226, 232, 255))
    d.text((ex + 2, 36), "R E C O R D S", font=fr, fill=(140, 146, 156, 255))
    # little waveform glyph left of the brand
    gx = ex - 58
    for i in range(22):
        hh = (math.sin(i * 0.9) * 0.5 + 0.5) * 22 * math.exp(-((i - 11) / 7) ** 2) + 3
        d.line((gx + i * 2.3, 31 - hh / 2, gx + i * 2.3, 31 + hh / 2), fill=(150, 156, 166, 200), width=1)
    vg = vis_geometry(spec)
    fa = font("SemiBold", 12)
    bars = vg["bars"]
    f0, f1 = 40.0, 16000.0
    for hz, lab in ((50, "50"), (100, "100"), (200, "200"), (500, "500"), (1000, "1k"), (2000, "2k"), (5000, "5k"), (10000, "10k")):
        pos = math.log(hz / f0) / math.log(f1 / f0) * VIS_BANDS
        i = min(VIS_BANDS - 1, int(pos))
        bx = bars[i][0] + (pos - i) * (bars[1][0] - bars[0][0])
        tb = d.textbbox((0, 0), lab, font=fa)
        d.text((bx - (tb[2] - tb[0]) / 2, vg["axis_y"]), lab, font=fa, fill=(120, 126, 136, 255))
    mx = vg["meters"][0][0]
    d.text((mx - 1, vg["axis_y"]), "L  R", font=fa, fill=(120, 126, 136, 255))
    for kind, x, y, w, text in texts:
        if kind == "title":
            ft = font("Bold", 19)
            tb = d.textbbox((0, 0), text, font=ft)
            tw = tb[2] - tb[0]
            tx = x + (w - tw) / 2
            d.text((tx, y - tb[1] + 2), text, font=ft, fill=(206, 211, 219, 255))
            ly = y + 14
            d.line((x + 20, ly, tx - 12, ly), fill=(70, 74, 82, 255), width=1)
            d.line((tx + tw + 12, ly, x + w - 20, ly), fill=(70, 74, 82, 255), width=1)
        elif kind == "display":
            ft = font("SemiBold", 15)
            d.text((x, y), text, font=ft, fill=accent + (235,))
    im.save(out)


# ------------------------------------------------------------------ layout & TUI
def control_layout(spec):
    wide = spec.get("wide")
    out = []
    groups = []
    for key, rect in (("left", LEFT), ("bottom", BOTTOM_WIDE if wide else BOTTOM), ("right", RIGHT)):
        g = spec.get(key)
        if not g:
            continue
        ctr = g[1]
        pos = cells_for(rect, len(ctr), key != "bottom")
        idxs = []
        for (pname, kind), (x, y) in zip(ctr, pos):
            out.append(dict(param=pname, kind=kind, x=x, y=y, w=CELL_W, h=CELL_H, group=len(groups)))
            idxs.append(len(out) - 1)
        for k in range(0, len(idxs), 4):   # a Q-Link group holds four controls
            groups.append((rect, idxs[k:k + 4]))
    if spec.get("display_toggle"):
        x, y, w, h = DISPLAY_WIDE
        out.append(dict(param=spec["display_toggle"], kind="toggle_small", x=x + w - 10 - 150, y=y + 18, w=150, h=56, group=len(groups)))
        groups.append(((x + w - 172, y + 10, 166, 72), [len(out) - 1]))
    spec["_groups"] = groups
    return out


def entry(name, typ, data, bounds, remap=None, visible="Always", hw="Yes", invalid="Hide"):
    return {"version": 2,
            "componentData": {"version": 1, "name": name, "type": typ, "data": data},
            "handle remapping": {"version": 1, "map": [{"key": "Data", "value": remap}] if remap else []},
            "bounds": {"version": 1, "acceptsHWFocus": hw, "showWhenDataModelInvalid": invalid,
                       "whenVisible": visible, "boundsType": "Absolute", "bounds": bounds}}


def text_style(size, colour, style="SemiBold", just="horizontallyCentred verticallyCentred", case="Original"):
    return {"version": 1, "font": {"version": 1, "name": "Titillium Web", "style": style, "height": float(size)},
            "colour": colour, "justification": just, "case": case}


def label(kind, size, colour, style="SemiBold", just="horizontallyCentred verticallyCentred", case="Original"):
    return {"version": 1, "textStyle": text_style(size, colour, style, just, case), "type": kind, "handleName": "Data"}


def comp(actions, children):
    return {"version": 2, "actions": actions,
            "backgroundData": {"version": 1, "focussed": {"version": 1, "colour": "00000000", "image": ""},
                               "unfocussed": {"version": 1, "colour": "00000000", "image": ""}},
            "ignoreMousePresses": False, "disableCoarseDataWheel": False, "componentsData": children}


def act(on, handler, extra=""):
    return {"version": 1, "onAction": on, "handler": handler, "handleName": "Data", "additionalData": extra}


def overlay_def(kind, polarity=None):
    if kind == "menu":
        data = {"version": 1, "actions": [{"version": 1, "onAction": "Focus Lost", "handler": "Focus Lost", "handleName": "Focus Lost", "additionalData": ""}],
                "withNumbers": False, "handleName": "Data"}
        typ = "MenuOverlay"
    else:
        data = {"version": 1, "actions": [{"version": 1, "onAction": "Focus Lost", "handler": "Focus Lost", "handleName": "Focus Lost", "additionalData": ""}],
                "overlayType": "Knob With Header", "scaleType": "Linear", "polarityType": polarity, "showMinusSign": True, "handleName": "Data"}
        typ = "KnobOverlay"
    return {"version": 2, "actions": [],
            "backgroundData": {"version": 1, "focussed": {"version": 1, "colour": "ff1e1d1e", "image": ""},
                               "unfocussed": {"version": 1, "colour": "ff1e1d1e", "image": ""}},
            "ignoreMousePresses": True, "disableCoarseDataWheel": False,
            "componentsData": [entry("overlay", typ, data, "0 0 1280 800", hw="No", invalid="Show")]}


def build_tui(name, spec, params):
    accent = spec["accent"]
    A = hexc(accent)
    pidx = {p["name"]: p["index"] for p in params}
    layout = control_layout(spec)
    focus = {"version": 1, "backgroundColour": "14ffffff", "outlineColour": A, "backgroundInset": 2.0, "outlineThickness": 1.5}
    defs = []
    def knob_def(key, strip, overlay):
        return {"key": key, "value": comp(
            [act("Mouse Down", "Q-Link"), act("Double Click", "Show Overlay", overlay), act("Enter Pressed", "Show Overlay", overlay)],
            [entry("focus", "Focus", focus, "0 0 %d %d" % (CELL_W, CELL_H), visible="WhenFocussed", hw="No", invalid="Show"),
             entry("name", "Label", label("Name", 20, "ffc3c8d0", "SemiBold", case="Upper Case"), "0 2 %d 30" % CELL_W, hw="No", invalid="Show"),
             entry("knob", "Knob", {"version": 3, "knobType": "FilmStrip", "filmStrip": strip, "numFrames": FRAMES, "invert": False,
                                    "dragOrientation": "Vertical", "handleName": "Data"},
                   "%d 40 %d %d" % ((CELL_W - KNOB) // 2, KNOB, KNOB), hw="No", invalid="Show"),
             entry("value", "Label", label("Value", 21, A, "SemiBold"), "15 156 110 36", hw="No", invalid="Show")])}
    defs.append(knob_def("eKnob", "knob_uni.png", "knob overlay"))
    defs.append(knob_def("eKnobBi", "knob_bi.png", "knob overlay bipolar"))
    defs.append(knob_def("eKnobMenu", "knob_uni.png", "menu overlay"))
    # toggle in a cell (name above, big button)
    defs.append({"key": "eToggle", "value": comp(
        [act("Mouse Down", "Q-Link")],
        [entry("focus", "Focus", focus, "0 0 %d %d" % (CELL_W, CELL_H), visible="WhenFocussed", hw="No", invalid="Show"),
         entry("name", "Label", label("Name", 20, "ffc3c8d0", case="Upper Case"), "0 2 %d 30" % CELL_W, hw="No", invalid="Show"),
         entry("button", "Button", {"version": 2, "onImage": "tog_on.png", "offImage": "tog_off.png", "buttonId": 1, "numButtonsInGroup": 1,
                                    "handleName": "Data", "gestureBehaviour": "Instant"}, "10 64 120 56", hw="No", invalid="Show")])})
    defs.append({"key": "eToggleSmall", "value": comp(
        [act("Mouse Down", "Q-Link")],
        [entry("focus", "Focus", focus, "0 0 150 56", visible="WhenFocussed", hw="No", invalid="Show"),
         entry("button", "Button", {"version": 2, "onImage": "tog_wide_on.png", "offImage": "tog_wide_off.png", "buttonId": 1, "numButtonsInGroup": 1,
                                    "handleName": "Data", "gestureBehaviour": "Instant"}, "0 0 150 56", hw="No", invalid="Show")])})
    # three-way radio stack
    seg_children = [entry("focus", "Focus", focus, "0 0 %d %d" % (CELL_W, CELL_H), visible="WhenFocussed", hw="No", invalid="Show"),
                    entry("name", "Label", label("Name", 20, "ffc3c8d0", case="Upper Case"), "0 2 %d 30" % CELL_W, hw="No", invalid="Show")]
    for i in range(3):
        seg_children.append(entry("seg %d" % i, "Button", {"version": 2, "onImage": "seg%d_on.png" % i, "offImage": "seg%d_off.png" % i, "buttonId": i,
                                                           "numButtonsInGroup": 3, "handleName": "Data", "gestureBehaviour": "Instant"},
                                  "10 %d 120 44" % (44 + i * 54), hw="No", invalid="Show"))
    defs.append({"key": "eSeg3", "value": comp([act("Mouse Down", "Q-Link")], seg_children)})
    # read-out (display strip)
    defs.append({"key": "eReadout", "value": comp(
        [act("Mouse Down", "Q-Link")],
        [entry("name", "Label", label("Name", 15, "ff8d939c", "SemiBold", "right verticallyCentred", "Upper Case"), "0 0 %d 38" % RO_NAME, hw="No", invalid="Show"),
         entry("value", "Label", label("Value", 18, A, "SemiBold", "left verticallyCentred"), "%d 0 %d 38" % (RO_NAME + 6, RO_W - RO_NAME - 6), hw="No", invalid="Show")])})
    defs.append({"key": "knob overlay", "value": overlay_def("knob", "Unipolar")})
    defs.append({"key": "knob overlay bipolar", "value": overlay_def("knob", "Bipolar")})
    defs.append({"key": "menu overlay", "value": overlay_def("menu")})

    kind_def = {"uni": "eKnob", "bi": "eKnobBi", "menu": "eKnobMenu", "toggle": "eToggle", "seg": "eSeg3", "toggle_small": "eToggleSmall"}
    children = [entry("background", "Image", {"version": 2, "imageType": "Regular", "colour": "0", "image": "bg.png"},
                      "0 0 %d %d" % (W, H), hw="No", invalid="Show")]
    for c in layout:
        children.append(entry(c["param"], kind_def[c["kind"]], {"version": 1, "handleName": "Data"},
                              "%d %d %d %d" % (c["x"], c["y"], c["w"], c["h"]), remap="Parameter %d" % pidx[c["param"]]))
    # live display: film strips bound to the read-only display parameters (Vis 01-24, Out L, Out R, Sweep)
    vg = vis_geometry(spec)
    vis = {p["name"]: p["index"] for p in params}
    for i, (bx, by, bw, bh) in enumerate(vg["bars"]):
        children.append(entry("vis %02d" % (i + 1), "Image", {"version": 2, "imageType": "FilmStrip", "colour": "0", "image": "bar.png",
                                                              "numFrames": SEG + 1, "handleName": "Parameter %d" % vis["Vis %02d" % (i + 1)]},
                              "%d %d %d %d" % (bx, by, bw, bh), hw="No", invalid="Show"))
    for side, (mx, my, mw, mh) in zip(("Out L", "Out R"), vg["meters"]):
        children.append(entry("meter " + side, "Image", {"version": 2, "imageType": "FilmStrip", "colour": "0", "image": "meter.png",
                                                         "numFrames": OUT_SEG + 1, "handleName": "Parameter %d" % vis[side]},
                              "%d %d %d %d" % (mx, my, mw, mh), hw="No", invalid="Show"))
    if "scope" in vg:
        qx, qy, qw, qh = vg["scope"]
        children.append(entry("sweep", "Image", {"version": 2, "imageType": "FilmStrip", "colour": "0", "image": "sweep.png",
                                                 "numFrames": SWEEP_FRAMES, "handleName": "Parameter %d" % vis["Sweep"]},
                              "%d %d %d %d" % (qx, qy, qw, qh), hw="No", invalid="Show"))
    # read-outs along the bottom of the display
    disp = DISPLAY_WIDE if spec.get("wide") else DISPLAY
    x, y, w, h = disp
    n = len(spec["readouts"])
    for i, pn in enumerate(spec["readouts"]):
        rx = int(x + 10 + (w - 20) * i / n + ((w - 20) / n - RO_W) / 2)
        children.append(entry("ro " + pn, "eReadout", {"version": 1, "handleName": "Data"}, "%d %d %d 38" % (rx, y + h - 48, RO_W),
                              remap="Parameter %d" % pidx[pn], hw="No"))
    used = {c["componentData"]["type"] for c in children}
    for d in list(defs):
        if d["key"] in used:
            for a2 in d["value"]["actions"]:
                if a2["handler"] == "Show Overlay":
                    used.add(a2["additionalData"])
    defs[:] = [d for d in defs if d["key"] in used]
    repl = []
    for p in params:
        if p["kind"] in ("choice", "bool") and p["choices"]:
            repl.append({"key": "Parameter %d" % p["index"], "value": p["choices"]})
    groups = spec["_groups"]
    qb = []
    for rect, idxs in groups:
        x0 = min(layout[i]["x"] for i in idxs) - 10
        y0 = min(layout[i]["y"] for i in idxs) - 10
        x1 = max(layout[i]["x"] + layout[i]["w"] for i in idxs) + 10
        y1 = max(layout[i]["y"] + layout[i]["h"] for i in idxs) + 10
        qb.append("%d %d %d %d" % (x0, y0, x1 - x0, y1 - y0))
    tab = {"version": 1, "tabName": spec["tab"], "fnKeyIndex": 0, "fnKeySubIndex": 0,
           "componentDefinition": {"version": 2, "actions": [],
                                   "backgroundData": {"version": 1, "focussed": {"version": 1, "colour": "ff0f1012", "image": ""},
                                                      "unfocussed": {"version": 1, "colour": "ff0f1012", "image": ""}},
                                   "ignoreMousePresses": False, "disableCoarseDataWheel": False, "componentsData": children},
           "qlinkBoundsData": qb}
    tui = {"pageData": {"version": 1,
                        "componentDefinitions": {"version": 2, "importFiles": [], "localComponentDefinitions": defs},
                        "replacementStrings": repl,
                        "info": {"version": 1, "type": "CompleteDescription"},
                        "tabs": [tab]}}
    # Q-Links: group g -> physical column g, its controls top to bottom
    ql = {"Q-Link %d" % i: -1 for i in range(1, 17)}
    for g, (_, idxs) in enumerate(groups):
        for k, ci in enumerate(idxs):
            ql["Q-Link %d" % (13 + g - 4 * k)] = pidx[layout[ci]["param"]]
    nreal = len([p for p in params if not (p["name"].startswith("Vis ") or p["name"] in ("Out L", "Out R", "Sweep"))])
    prog = {"Q-Link %d" % i: (i - 1 if i - 1 < nreal else -1) for i in range(1, 17)}
    qlinks = {"version": 4, "info": {"version": 1, "type": "CompleteDescription"},
              "Screen Mode Q-Links": {"version": 4, "map": [{"Tab": 1, "SubTab": 1, "Bank Direction": "Column", "Q-Links": ql}]},
              "Program Mode Q-Links": prog}
    return tui, qlinks


# ------------------------------------------------------------------ browser tile & catalog image
def tile_and_catalog(name, accent, skins, art_dir):
    fn = LOGO[name][0]
    src = Image.open(os.path.join(UP, fn)).convert("RGB")
    # catalog: the logo art, 1280x628 (crop the 16:9 image to 2.04:1 around the centre)
    w, h = src.size
    ch = int(w * 628 / 1280)
    top = max(0, min(h - ch, (h - ch) // 2 + 40))
    cat = src.crop((0, top, w, top + ch)).resize((1280, 628), Image.LANCZOS)
    os.makedirs(art_dir, exist_ok=True)
    cat.save(os.path.join(art_dir, "catalog.png"))
    # tile 270x110: emblem left, wordmark right, on the logo's own background colour
    bgc = tuple(int(v) for v in np.median(np.asarray(src)[:40, :40].reshape(-1, 3), axis=0))
    tile = Image.new("RGBA", (270, 110), bgc + (255,))
    emb = logo_crop(name, "emblem")
    emb = emb.resize((int(emb.width * 92 / emb.height), 92), Image.LANCZOS)
    tile.alpha_composite(emb, (6, 9))
    word = logo_crop(name, "wordmark")
    tw = 270 - emb.width - 18
    word = word.resize((tw, max(1, int(word.height * tw / word.width))), Image.LANCZOS)
    tile.alpha_composite(word, (emb.width + 12, (110 - word.height) // 2))
    os.makedirs(os.path.join(skins, "browser_images"), exist_ok=True)
    tile.convert("RGB").save(os.path.join(skins, "browser_images", "soundsmode.png"))


def build(name):
    spec = SPECS[name]
    spec["tab"] = name.split()[-1].upper()
    proj = os.path.join(SDK, name)
    params = json.load(open(os.path.join(proj, "build", "params.json")))["params"]
    skins = os.path.join(proj, "skins")
    shutil.rmtree(skins, ignore_errors=True)
    os.makedirs(skins)
    rng = np.random.default_rng(7)
    a = spec["accent"]
    make_background(name, spec, os.path.join(skins, "bg.png"), rng)
    knob_strip(a, False, os.path.join(skins, "knob_uni.png"))
    vg = vis_geometry(spec)
    seg_strip(a, vg["bars"][0][2], vg["bars"][0][3], SEG, os.path.join(skins, "bar.png"))
    seg_strip(a, vg["meters"][0][2], vg["meters"][0][3], OUT_SEG, os.path.join(skins, "meter.png"), warm_top=4)
    if "scope" in vg:
        sweep_strip(a, vg["scope"][2], os.path.join(skins, "sweep.png"))
    knob_strip(a, True, os.path.join(skins, "knob_bi.png"))
    layout = control_layout(spec)
    kinds = {c["kind"] for c in layout}
    if "toggle" in kinds:
        tname = next(c["param"] for c in layout if c["kind"] == "toggle").upper()
        button_img("ON", a, True, 120, 56, os.path.join(skins, "tog_on.png"))
        button_img("OFF", a, False, 120, 56, os.path.join(skins, "tog_off.png"))
    if "toggle_small" in kinds:
        tname = next(c["param"] for c in layout if c["kind"] == "toggle_small").upper()
        button_img(tname, a, True, 150, 56, os.path.join(skins, "tog_wide_on.png"))
        button_img(tname, a, False, 150, 56, os.path.join(skins, "tog_wide_off.png"))
    if "seg" in kinds:
        pn = next(c["param"] for c in layout if c["kind"] == "seg")
        ch = next(p for p in params if p["name"] == pn)["choices"]
        for i in range(3):
            button_img(ch[i].upper(), a, True, 120, 44, os.path.join(skins, "seg%d_on.png" % i), led=False)
            button_img(ch[i].upper(), a, False, 120, 44, os.path.join(skins, "seg%d_off.png" % i), led=False)
    tui, ql = build_tui(name, spec, params)
    json.dump(tui, open(os.path.join(skins, "TUI.json"), "w"), indent=1)
    json.dump(ql, open(os.path.join(skins, "Q-Links.json"), "w"), indent=4)
    tile_and_catalog(name, a, skins, os.path.join(proj, "art"))
    print("skins written:", name)


if __name__ == "__main__":
    for n in (sys.argv[1:] or list(SPECS)):
        build(n)
