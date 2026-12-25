#!/usr/bin/env python3
"""Package every plugin as four zips for GitHub releases:
   <Name>-<ver>-MPC-Gen1.zip  (32-bit MPCs)   <Name>-<ver>-MPC-Gen2.zip  (64-bit MPCs)
   <Name>-<ver>-Windows-VST3.zip               <Name>-<ver>-CLAP.zip (Windows + Linux)
Output: /home/claude/release/<Name>/ ; also a list in /home/claude/release/manifest.json"""
import json
import os
import shutil
import zipfile

SDK = "/home/claude/sdk/plugins"
PORTS = "/home/claude/ports-out"
OUT = "/home/claude/release"
STAGE = "/home/claude/stage"

GEN1 = "MPC X, MPC X SE, MPC Live, MPC Live II, MPC One, MPC One+, MPC Key 61, MPC Key 37, Force"
GEN2 = "MPC Live III, MPC XL (and the MPC Sample, effects only)"


def mpc_folder(name):
    """(folder path, plugin.json dict) of the built MPC plugin folder"""
    special = {
        "Chop Lab": "/home/claude/mpc-chop-lab/plugins/mpc/build/ECHOSCAPE - VST - Chop Lab",
        "Plugin Store": "/home/claude/inv/x16/ECHOSCAPE - VST - Plugin Store",
    }
    d = special.get(name, os.path.join(SDK, name, "build", "ECHOSCAPE - VST - " + name))
    return d, json.load(open(os.path.join(d, "plugin.json")))


def zipdir(src_root, zpath, extra=None):
    """zip the contents of src_root (paths inside the zip are relative to src_root)"""
    os.makedirs(os.path.dirname(zpath), exist_ok=True)
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for root, dirs, files in os.walk(src_root):
            dirs.sort()
            for f in sorted(files):
                full = os.path.join(root, f)
                z.write(full, os.path.relpath(full, src_root))
        for arc, text in (extra or {}).items():
            z.writestr(arc, text)


def readme_mpc(name, ver, gen, kind):
    models = GEN1 if gen == 1 else GEN2
    t = f"""{name} {ver} by ECHOSCAPE - MPC standalone, Gen {gen} ({'32-bit' if gen == 1 else '64-bit'})

For: {models}
"""
    t += f"""
Install
1. Copy the folder "ECHOSCAPE - VST - {name}" into a folder named exactly "VST2 Plugins" at the top
   level of a USB drive or SD card (create it if it isn't there), and put the drive in your MPC.
2. The MPC needs MPC OS 3.10.1 or later.
3. Turn on Preferences > Enhancements (Beta) > Enable Enhancements and External Plugin Support.
4. Restart the MPC. {name} is listed under ECHOSCAPE in the plugin browser.

Not sure which MPC you have? Gen 1 = 32-bit models above; Gen 2 = MPC Live III / MPC XL.
"""
    if gen == 2 and kind == "effect":
        t += f"""
MPC Sample: {name} also runs there as Knob FX (firmware 1.4.0 or later; MIDI Config > Dev Enhancements (Beta) >
Custom Plug-In Support). Copy the folder into "VST2 Plugins" on the MPC Sample's microSD card in SD Card Access mode.
"""
    if kind == "instrument":
        t += "\nThis is an instrument: it does not run on the MPC Sample (effects only).\n"
    t += "\nMore: https://www.thumpermusic.us  |  https://thumper1.bandcamp.com  |  https://ko-fi.com/jamiestarrmusic\n"
    return t


def readme_vst3(name, ver):
    return f"""{name} {ver} by ECHOSCAPE - Windows VST3 (64-bit)

Install: copy "{name}.vst3" (the whole folder) into  C:\\Program Files\\Common Files\\VST3\\
then rescan plugins in your DAW.

Same sound engine and presets as the MPC version. There is no custom window: your DAW shows its own controls
for the parameters. Runs at any project sample rate (the plugin works internally at 44.1 kHz like the MPC,
and reports the small resampling latency so your DAW compensates for it).
"""


def readme_clap(name, ver, folder):
    where = f'the folder "{name}"' if folder else f'"{name}.clap"'
    return f"""{name} {ver} by ECHOSCAPE - CLAP (64-bit)

Windows: copy {where} from Windows\\ into  C:\\Program Files\\Common Files\\CLAP\\
Linux:   copy {where} from Linux/ into  ~/.clap/   (glibc 2.28 or newer, x86_64)
Then rescan plugins in your DAW (Bitwig, Reaper, FL Studio, Studio One, ...).
""" + ("\nKeep the .clap together with plugin.json and Content/ in its folder: the plugin loads its files from there.\n" if folder else "") + """
Same sound engine and presets as the MPC version; your DAW shows its own controls for the parameters.
"""


def split_mpc(name, src, pj, gen, zpath):
    st = os.path.join(STAGE, name, "gen%d" % gen)
    shutil.rmtree(st, ignore_errors=True)
    dst = os.path.join(st, "ECHOSCAPE - VST - " + name)
    keep = os.path.basename(pj["file32" if gen == 1 else "file64"])
    drop_key = "file64" if gen == 1 else "file32"

    def ignore(d, names):
        rel = os.path.relpath(d, src)
        out = []
        for n in names:
            if rel == "VST" and n != keep:
                out.append(n)   # the other architecture, and desktop-only binaries
        return out
    shutil.copytree(src, dst, ignore=ignore)
    j = dict(pj)
    for k in [drop_key, "macOS-arm64", "macOS-intel64", "windows-intel64"]:
        j.pop(k, None)
    with open(os.path.join(dst, "plugin.json"), "w") as f:
        json.dump(j, f, indent=2)
        f.write("\n")
    zipdir(st, zpath, {"README.txt": readme_mpc(name, pj.get("version", "1.0.0"), gen, pj.get("kind"))})


def main():
    names = [l.split("|")[0] for l in open("/home/claude/tools/plugins.txt") if l.strip()] + ["Chop Lab", "Plugin Store"]
    manifest = []
    shutil.rmtree(OUT, ignore_errors=True)
    for name in sorted(names):
        src, pj = mpc_folder(name)
        ver = pj.get("version", "1.0.0")
        slug = name.replace(" ", "-")
        d = os.path.join(OUT, name)
        files = []
        for gen in (1, 2):
            z = os.path.join(d, f"{slug}-{ver}-MPC-Gen{gen}.zip")
            split_mpc(name, src, pj, gen, z)
            files.append(z)
        if name == "Plugin Store":
            manifest.append({"name": name, "version": ver, "kind": pj.get("kind"), "files": files})
            continue
        st = os.path.join(STAGE, name)
        # Windows VST3
        v = os.path.join(st, "vst3")
        shutil.rmtree(v, ignore_errors=True)
        if name == "Constellation":
            shutil.copytree("/home/claude/inv/x5/Constellation 1.2.0 Windows/Constellation.vst3", os.path.join(v, "Constellation.vst3"))
        else:
            shutil.copytree(os.path.join(PORTS, name, "vst3-win"), v)
        z = os.path.join(d, f"{slug}-{ver}-Windows-VST3.zip")
        zipdir(v, z, {"README.txt": readme_vst3(name, ver)})
        files.append(z)
        # CLAP (Windows + Linux)
        c = os.path.join(st, "clap")
        shutil.rmtree(c, ignore_errors=True)
        if name == "Constellation":
            os.makedirs(os.path.join(c, "Windows")); os.makedirs(os.path.join(c, "Linux"))
            shutil.copy("/home/claude/inv/x5/Constellation 1.2.0 Windows/Constellation.clap", os.path.join(c, "Windows"))
            shutil.copy("/home/claude/inv/x3/Constellation 1.2.0 Linux/Constellation.clap", os.path.join(c, "Linux"))
            folder = False
        elif name == "Chop Lab":   # Chop Lab's own CLAP (sample folders, Flip note): see its README
            os.makedirs(os.path.join(c, "Windows")); os.makedirs(os.path.join(c, "Linux"))
            shutil.copy("/home/claude/mpc-chop-lab/plugins/clap/dist/Windows/Chop Lab.clap", os.path.join(c, "Windows"))
            shutil.copy("/home/claude/mpc-chop-lab/plugins/clap/dist/Linux/Chop Lab.clap", os.path.join(c, "Linux"))
            folder = False
        else:
            shutil.copytree(os.path.join(PORTS, name, "clap-win"), os.path.join(c, "Windows"))
            shutil.copytree(os.path.join(PORTS, name, "clap-linux"), os.path.join(c, "Linux"))
            folder = os.path.isdir(os.path.join(c, "Windows", name))
        z = os.path.join(d, f"{slug}-{ver}-CLAP.zip")
        zipdir(c, z, {"README.txt": readme_clap(name, ver, folder)})
        files.append(z)
        manifest.append({"name": name, "version": ver, "kind": pj.get("kind"), "files": files})
        print("%-16s %s" % (name, ver))
    json.dump(manifest, open(os.path.join(OUT, "manifest.json"), "w"), indent=1)


if __name__ == "__main__":
    main()
