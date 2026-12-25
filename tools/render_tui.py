#!/usr/bin/env python3
"""Render one tab of an MPC Plugin Skins TUI.json to a PNG, using the skin's own images, the plugin's parameters
(build/params.json from host_sim) and the Titillium Web fonts the MPC uses. Shows the 1280x628 tab content area,
optionally with a plain stand-in for the MPC's own header and function-key bar (--frame).

usage: render_tui.py <plugin project dir> <out.png> [--skins DIR] [--frame] [--values name=v,...] [--focus Param]
"""
import argparse
import json
import os

from PIL import Image, ImageDraw, ImageFont

FONTS = "/home/claude/fonts"


def col(argb):
    if len(argb) < 8:
        return (0, 0, 0, 0)
    a, r, g, b = (int(argb[i:i + 2], 16) for i in (0, 2, 4, 6))
    return (r, g, b, a)


def bounds(s):
    x, y, w, h = (int(float(v)) for v in s.split())
    return x, y, w, h


def fnt(style, size):
    st = {"Bold": "Bold", "SemiBold": "SemiBold", "Light": "Light", "Black": "Bold"}.get(style, "Regular")
    return ImageFont.truetype(os.path.join(FONTS, "TitilliumWeb-%s.ttf" % st), max(6, int(size * 0.80)))


def display_of(p, v):
    """approximate display string for a normalised value (exact for the defaults)"""
    if abs(v - p["default"]) < 1e-6:
        s = p["display"]
    elif p["choices"]:
        s = p["choices"][min(len(p["choices"]) - 1, int(round(v * (len(p["choices"]) - 1))))]
    else:
        s = "%d" % round(v * 100)
    if p["label"] and not p["choices"]:
        s += " " + p["label"]
    return s


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("proj")
    ap.add_argument("out")
    ap.add_argument("--skins")
    ap.add_argument("--frame", action="store_true")
    ap.add_argument("--values", default="")
    ap.add_argument("--focus", default="")
    a = ap.parse_args()
    name = os.path.basename(a.proj.rstrip("/"))
    skins = a.skins or os.path.join(a.proj, "build", "ECHOSCAPE - VST - " + name, "Plugin Skins")
    pd = json.load(open(os.path.join(skins, "TUI.json")))["pageData"]
    params = json.load(open(os.path.join(a.proj, "build", "params.json")))["params"]
    vals = {p["index"]: p["default"] for p in params}
    for kv in filter(None, a.values.split(",")):
        k, v = kv.split("=")
        vals[next(p["index"] for p in params if p["name"] == k)] = float(v)
    repl = {r["key"]: r["value"] for r in pd.get("replacementStrings", [])}
    defs = {c["key"]: c["value"] for c in pd["componentDefinitions"]["localComponentDefinitions"]}
    page = pd["tabs"][0]["componentDefinition"]
    img = Image.new("RGBA", (1280, 628), col(page["backgroundData"]["unfocussed"]["colour"]))
    dr = ImageDraw.Draw(img)
    cache = {}

    def load(fn):
        if fn not in cache:
            cache[fn] = Image.open(os.path.join(skins, fn)).convert("RGBA")
        return cache[fn]

    def text(x, y, w, h, s, st):
        f = fnt(st["font"]["style"], st["font"]["height"])
        if st.get("case") == "Upper Case":
            s = s.upper()
        bb = dr.textbbox((0, 0), s, font=f)
        tw, th = bb[2] - bb[0], bb[3] - bb[1]
        j = st.get("justification", "left")
        tx = x - bb[0] if "left" in j else (x + w - tw - bb[0] if "right" in j else x + (w - tw) // 2 - bb[0])
        ty = y + (h - th) // 2 - bb[1]
        dr.text((tx, ty), s, font=f, fill=col(st["colour"]))

    def draw(e, ox, oy, pidx, focused):
        cd = e["componentData"]
        b = e["bounds"]
        if b.get("whenVisible") == "WhenFocussed" and not focused:
            return
        x, y, w, h = bounds(b["bounds"])
        x += ox; y += oy
        typ, data = cd["type"], cd.get("data", {})
        p = params[pidx] if pidx is not None else None
        v = vals.get(pidx, 0.0) if pidx is not None else 0.0
        if typ in defs:
            m = e["handle remapping"]["map"]
            idx = int(m[0]["value"].split()[-1]) if m else pidx
            foc = bool(p is None and a.focus and params[idx]["name"] == a.focus) if idx is not None else False
            for sub in defs[typ]["componentsData"]:
                draw(sub, x, y, idx, foc)
        elif typ == "Image":
            im = load(data["image"])
            if data.get("imageType") == "FilmStrip":
                hn = data["handleName"]
                n = data["numFrames"]
                vv = vals.get(int(hn.split()[-1]), 0.0) if hn.startswith("Parameter") else v
                fh = im.height // n
                i = min(n - 1, max(0, int(round(vv * (n - 1)))))
                im = im.crop((0, i * fh, im.width, (i + 1) * fh))
            img.alpha_composite(im.resize((w, h)), (x, y))
        elif typ == "Focus":
            ins = int(data.get("backgroundInset", 0))
            ov = Image.new("RGBA", img.size)
            ImageDraw.Draw(ov).rectangle((x + ins, y + ins, x + w - ins, y + h - ins), fill=col(data["backgroundColour"]))
            img.alpha_composite(ov)
            dr.rectangle((x, y, x + w - 1, y + h - 1), outline=col(data["outlineColour"]), width=max(1, int(data.get("outlineThickness", 1))))
        elif typ == "Knob" and p:
            im = load(data["filmStrip"])
            n = data["numFrames"]
            fh = im.height // n
            i = min(n - 1, max(0, int(round(v * (n - 1)))))
            img.alpha_composite(im.crop((0, i * fh, im.width, (i + 1) * fh)).resize((w, h)), (x, y))
        elif typ == "Button" and p:
            n = max(2, data["numButtonsInGroup"])
            step = min(n - 1, int(round(v * (n - 1))))
            fn = data["onImage"] if step == data["buttonId"] else data["offImage"]
            bi = load(fn)
            img.alpha_composite(bi, (x + (w - bi.width) // 2, y + (h - bi.height) // 2))
        elif typ == "Label":
            st = data["textStyle"]
            kind = data.get("type")
            if kind == "Name" and p:
                s = p["name"]
            elif kind == "Value" and p:
                key = "Parameter %d" % pidx
                s = repl[key][min(len(repl[key]) - 1, int(round(v * (len(repl[key]) - 1))))] if key in repl else display_of(p, v)
            else:
                s = data.get("text", "")
            text(x, y, w, h, s, st)

    for e in page["componentsData"]:
        draw(e, 0, 0, None, False)
    out = img
    if a.frame:   # stand-in for the MPC's own header and function-key bar
        out = Image.new("RGBA", (1280, 800), (24, 24, 26, 255))
        d = ImageDraw.Draw(out)
        d.rectangle((0, 0, 1280, 109), fill=(32, 32, 35, 255))
        d.text((24, 36), name, font=fnt("SemiBold", 40), fill=(220, 220, 220, 255))
        out.alpha_composite(img, (0, 110))
        tabs = [t["tabName"] for t in pd["tabs"]]
        for i, t in enumerate(tabs):
            d.rectangle((i * 213 + 2, 742, i * 213 + 211, 798), fill=(48, 48, 52, 255))
            d.text((i * 213 + 20, 752), t, font=fnt("SemiBold", 30), fill=(230, 230, 230, 255))
    out.convert("RGB").save(a.out)


if __name__ == "__main__":
    main()
