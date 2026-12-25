#!/usr/bin/env python3
"""Build Windows VST3, Windows CLAP and Linux CLAP versions of the ECHOSCAPE MPC plugins with the shared wrappers
(ports-common/mpc_vst3.h, mpc_clap.h, mpc_rate.h). Output: /home/claude/ports-out/<Name>/{vst3-win,clap-win,clap-linux}/

usage: build_ports.py [Name ...]   (default: every plugin in tools/plugins.txt except those with their own desktop build)
"""
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys

SDK = "/home/claude/sdk"
COMMON = "/home/claude/ports-common"
CLAP_INC = "/home/claude/ext-clap/include"
VST3_INC = "/home/claude/ext-vst3"
OUT = "/home/claude/ports-out"
ZIG = [SDK + "/.sdk-tools/zigenv/bin/python", "-m", "ziglang"]
SKIP = {"Constellation"}   # ships its own desktop build (clap-wrapper), used as-is

# IDs already published: keep them so hosts treat new builds as the same plugin
KNOWN_CID = {
    "Lift Off": "0xF37E5DD3, 0x06DE4F0B, 0x829F6130, 0x6795DD91",
    "Sugar Rush": "0xE3A55A6C, 0x67414D77, 0x9494EB5F, 0x9426BAAE",
}

FEATURE = {   # CLAP effect category / VST3 subcategory, by plugin
    "Ghost Echoes": ("DELAY", "Fx|Delay"), "Fatal Error": ("DISTORTION", "Fx|Distortion"),
    "Mall Verb": ("REVERB", "Fx|Reverb"), "Spectra Verb": ("REVERB", "Fx|Reverb"),
    "Spectra Phase": ("PHASER", "Fx|Modulation"), "Vox 2000": ("MULTI_EFFECTS", "Fx|Vocals"),
    "Mixtape 95": ("MIXING", "Fx|Tools"), "Glaze": ("MULTI_EFFECTS", "Fx"),
    "Lift Off": ("FILTER", "Fx|Filter"), "Sugar Rush": ("MULTI_EFFECTS", "Fx"),
}

COMMON_FLAGS = ["-std=c++17", "-shared", "-O2", "-fvisibility=hidden", "-fvisibility-inlines-hidden",
                "-ffunction-sections", "-fdata-sections", "-w"]


def cstr(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def plugin_list():
    out = []
    for line in open("/home/claude/tools/plugins.txt"):
        line = line.strip()
        if line:
            out.append(line.split("|")[0])
    return out


def build(name):
    proj = os.path.join(SDK, "plugins", name)
    pj = json.load(open(os.path.join(proj, "plugin.json")))
    src = os.path.join(proj, "src")
    main = None
    for f in sorted(os.listdir(src)):
        if f.endswith(".cpp") and re.search(r"^\s*MPC_PLUGIN_ENTRY\s*\(", open(os.path.join(src, f), errors="replace").read(), re.M):
            main = f
    if not main:
        raise SystemExit(name + ": no MPC_PLUGIN_ENTRY")
    slug = os.path.basename(pj["file64"]).replace("-arm64.so", "")
    version = pj.get("version", "1.0.0")
    desc = pj.get("description", name)[:240]
    instrument = pj.get("kind") == "instrument"
    feat, sub = FEATURE.get(name, ("MULTI_EFFECTS", "Fx"))
    if instrument:
        sub = "Instrument|Synth"
    if name in KNOWN_CID:
        cid = KNOWN_CID[name]
    else:
        h = hashlib.md5(("ECHOSCAPE VST3 " + pj["uid"] + " " + name).encode()).hexdigest().upper()
        cid = ", ".join("0x" + h[i:i + 8] for i in range(0, 32, 8))

    work = os.path.join(OUT, name, "_src")
    os.makedirs(work, exist_ok=True)
    head = '#include "mpc_plugin.h"\n#undef MPC_PLUGIN_ENTRY\n'
    open(os.path.join(work, "clap.cpp"), "w").write(
        head + "#define MPC_PLUGIN_ENTRY(C) using MpcClapPluginClass = C;\n#include %s\n" % cstr(main)
        + "#define MPC_CLAP_ID %s\n#define MPC_CLAP_NAME %s\n#define MPC_CLAP_VENDOR \"ECHOSCAPE\"\n" % (cstr("com.echoscape." + slug), cstr(name))
        + "#define MPC_CLAP_URL %s\n#define MPC_CLAP_VERSION %s\n#define MPC_CLAP_DESCRIPTION %s\n" % (cstr(pj.get("url", "https://www.thumpermusic.us")), cstr(version), cstr(desc))
        + "#define MPC_CLAP_EFFECT_FEATURE CLAP_PLUGIN_FEATURE_%s\n#include \"mpc_clap.h\"\n" % feat)
    open(os.path.join(work, "vst3.cpp"), "w").write(
        head + "#define MPC_PLUGIN_ENTRY(C) using MpcVst3PluginClass = C;\n#include %s\n" % cstr(main)
        + "#define MPC_VST3_NAME %s\n#define MPC_VST3_VENDOR \"ECHOSCAPE\"\n#define MPC_VST3_URL \"https://www.thumpermusic.us\"\n" % cstr(name)
        + "#define MPC_VST3_VERSION %s\n#define MPC_VST3_SUBCATEGORIES %s\n#define MPC_VST3_CID (%s)\n#include \"mpc_vst3.h\"\n" % (cstr(version), cstr(sub), cid))
    inc = ["-I" + SDK + "/framework", "-I" + src, "-I" + COMMON]

    # resources the plugin loads at run time travel with it (mpc_resources.h looks for plugin.json above the binary)
    content = os.path.join(proj, "Content")
    def add_res(dst):
        shutil.copy(os.path.join(proj, "plugin.json"), dst)
        if os.path.isdir(content):
            shutil.copytree(content, os.path.join(dst, "Content"), dirs_exist_ok=True)

    res = {}
    # Windows VST3 bundle
    b = os.path.join(OUT, name, "vst3-win", name + ".vst3")
    os.makedirs(os.path.join(b, "Contents", "x86_64-win"), exist_ok=True)
    cmd = ZIG + ["c++", "-target", "x86_64-windows-gnu", "-include", COMMON + "/win_compat.h"] + COMMON_FLAGS + inc + ["-I" + VST3_INC, os.path.join(work, "vst3.cpp"),
          "-Wl,--gc-sections", "-s", "-o", os.path.join(b, "Contents", "x86_64-win", name + ".vst3")]
    res["vst3-win"] = subprocess.run(cmd, capture_output=True, text=True)
    for f in os.listdir(os.path.join(b, "Contents", "x86_64-win")):
        if f.endswith((".lib", ".pdb")):
            os.remove(os.path.join(b, "Contents", "x86_64-win", f))
    if os.path.isdir(content):
        add_res(b)
    # Windows CLAP (in a folder of its own when it carries files)
    d = os.path.join(OUT, name, "clap-win", name) if os.path.isdir(content) else os.path.join(OUT, name, "clap-win")
    os.makedirs(d, exist_ok=True)
    cmd = ZIG + ["c++", "-target", "x86_64-windows-gnu", "-include", COMMON + "/win_compat.h"] + COMMON_FLAGS + inc + ["-I" + CLAP_INC, os.path.join(work, "clap.cpp"),
          "-Wl,--gc-sections", "-s", "-o", os.path.join(d, name + ".clap")]
    res["clap-win"] = subprocess.run(cmd, capture_output=True, text=True)
    for f in os.listdir(d):
        if f.endswith((".lib", ".pdb")):
            os.remove(os.path.join(d, f))
    if os.path.isdir(content):
        add_res(d)
    # Linux CLAP
    d = os.path.join(OUT, name, "clap-linux", name) if os.path.isdir(content) else os.path.join(OUT, name, "clap-linux")
    os.makedirs(d, exist_ok=True)
    cmd = ZIG + ["c++", "-target", "x86_64-linux-gnu.2.28", "-fPIC"] + COMMON_FLAGS + inc + ["-I" + CLAP_INC, os.path.join(work, "clap.cpp"),
          "-Wl,--gc-sections", "-Wl,--version-script=" + os.path.join(COMMON, "exports.map"), "-s", "-o", os.path.join(d, name + ".clap")]
    res["clap-linux"] = subprocess.run(cmd, capture_output=True, text=True)
    if os.path.isdir(content):
        add_res(d)

    status = " ".join("%s=%s" % (k, "OK" if r.returncode == 0 else "FAIL") for k, r in res.items())
    print("%-16s %s" % (name, status), flush=True)
    for k, r in res.items():
        if r.returncode != 0:
            print("  --- %s ---\n%s" % (k, (r.stderr or r.stdout)[-1500:]))


if __name__ == "__main__":
    names = sys.argv[1:] or [n for n in plugin_list() if n not in SKIP]
    for n in names:
        build(n)
