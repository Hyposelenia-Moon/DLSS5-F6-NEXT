# SPDX-License-Identifier: GPL-3.0-or-later
"""Assemble a new F6 Launcher overlay from a clean DLL/ASI pair and generated HDR defaults."""
import argparse
import configparser
from hashlib import sha256
import json
import io
import subprocess
from pathlib import Path
import re
import struct
import zipfile

NAME = "F6-HDR-20261219"
BUILD = f"OptiScaler/F6/{NAME}"
PRESET = f"OptiScaler/presets/{NAME}"
PRIVATE = {
    "renodx-genshin.addon64": ("reference.bin", "ed918803051ea246cca8c693eeb6bf427b72dda974475f54504e4bee2f9f1c23"),
    "NOTICE-RenoDX-genshin.txt": ("licenses/NOTICE-RenoDX-genshin.txt", "d04437700d8ed1540f2cd8e6bb4f749241e48e33057ff8638f2816335dd4a745"),
    "NOTICE-RenoDX-genshin-permission.png": ("licenses/NOTICE-RenoDX-genshin-permission.png", "9dfbd2d0837cc305637fdb4c2c79a013f480686332f334e7dfd926f4adcdf672"),
    "PROVENANCE.md": ("licenses/PROVENANCE.md", "c21e71b86ccc9af7b5a4ac12c347a7c6e1bd8de4bd84bc36048515d577addf92"),
}
# DLSSG requests three generated frames. The existing sm86 host owns the actual
# Engine=XeSS and MaxGeneratedFrames=3 settings. No machine paths or profiles.
OPTI = b"""[Upscalers]
Dx11Upscaler=dlss_12

[FrameGen]
Enabled=true
External=false
FGInput=Upscaler
FGOutput=DLSSG

[DLSSG]
InterpolationCount=3

[DlssNr]
Enabled=false
FinishedPicture=true
GenshinPresentPipeline=false
RunBeforeSR=false
DeferredDLSS=false
NativeMotion=false
ColourEncoding=auto
""".replace(b"\n", b"\r\n")


def check(condition, reason):
    if not condition:
        raise ValueError(reason)


def encode(obj):
    return (json.dumps(obj, indent=2, ensure_ascii=False) + "\n").encode("utf-8")


def read_reference(source):
    """Read exactly the four unmodified archive entries, never unpack by archive pathname."""
    if source.suffix.lower() == ".addon64":
        return {name: (source if name.endswith(".addon64") else source.with_name(name)).read_bytes()
                for name in PRIVATE}
    check(source.suffix.lower() == ".zip", "Expected the original reference ZIP or .addon64 with notices")
    result = {}
    with zipfile.ZipFile(source) as archive:
        for entry in archive.infolist():
            name = entry.filename.replace("\\", "/").rsplit("/", 1)[-1]
            if name not in PRIVATE:
                continue
            check(name not in result and entry.file_size <= 812032, f"Duplicate or oversized {name}")
            result[name] = archive.read(entry)
    check(result.keys() == PRIVATE.keys(), "Reference archive requires the original addon and all three attribution files")
    return result


# Only scalar rendering parameters from the approved v1 reference can
# supplement the factory profile. No existing profile or local path is copied.
TUNING = {
    "DLSSG": "AdaMfgUnlock AmpereMfgUnlock PausePresentGap SoftPause OverrideInterpolationCount ForceDwmComposition ModelPreset",
    "OptiFG": "ResourceFlip DepthTextureFlipY MotionTextureFlipY MotionYInverted",
    "Framerate": "LowLatencyInput",
    "DLSS": "NativeScreenSpaceGuides RenderPresetOverride RenderPresetForAll",
    "Sharpness": "Shader OverrideSharpness Sharpness",
    "CAS": "Enabled MotionSharpnessEnabled Contrast",
    "Menu": "FpsOverlayType FpsOverlayAlpha FpsScale FpsOverlayCpuLatency Language",
    "Log": "LogToFile LogLevel",
    "HoYoShade": "Dx11ReShadeOnly RocketMode Enabled Stage",
    "Dx11FsrBridge": (
        "Enabled Ffx12DepthInverted Fsr2MotionVectorsJittered Fsr2MotionVectorScaleMode "
        "Ffx12DepthFlipY Ffx12MotionFlipY Ffx12JitterDelay Ffx12ForceReset Fsr2FamilySkip "
        "Fsr2FamilyExpireMs CaptureOnlyObservation Ffx12JitterMode Ffx12AutoExposure "
        "Ffx12MotionScale Ffx12FovScale Ffx12CameraNear Ffx12CameraFar Fsr2SharpnessPercent HookCpuTiming"),
    "SR_input": "MotionYInverted DepthTextureFlipY MotionTextureFlipY OriginalMotionYInverted OriginalDepthTextureFlipY OriginalMotionTextureFlipY",
}


def reference_preset(source):
    if not source or source.suffix.lower() != ".zip":
        return OPTI
    with zipfile.ZipFile(source) as archive:
        entries = [i for i in archive.infolist() if i.filename.endswith("/machine-config/optiscaler/OptiScaler.ini")]
        check(len(entries) == 1 and entries[0].file_size < 1000000, "Expected one stable v1 tuning reference")
        raw = archive.read(entries[0])
    check(sha256(raw).hexdigest() == "eb472e390e88830b1eb9fd72b0b2f11565bb02a0de02b0a5d7c452c2ff18db77",
          "Unexpected reference settings")
    ref = configparser.ConfigParser(interpolation=None, strict=False)
    profile = configparser.ConfigParser(interpolation=None)
    ref.optionxform = profile.optionxform = str
    ref.read_string(raw.decode("utf-8-sig"))
    profile.read_string(OPTI.decode("ascii"))
    for section, keys in TUNING.items():
        if not profile.has_section(section):
            profile.add_section(section)
        for key in keys.split():
            value = ref[section][key]
            check(re.fullmatch(r"[a-zA-Z0-9._+-]+", value), f"Not a scalar setting: {key}")
            profile[section][key] = value
    # Match explicitly tuned NR parameters only. Ownership, output location,
    # native motion and transfer selection remain controlled by this build.
    for key, value in ref["DlssNr"].items():
        if key in profile["DlssNr"] or not value or value == "auto":
            continue
        if key in {"LutFile", "ScanAnchors", "GameExposureTrimAnchors", "AutoExposureTrimAnchors"}:
            continue
        check(re.fullmatch(r"[a-zA-Z0-9_]+", key) and re.fullmatch(r"[a-zA-Z0-9._+-]+", value),
              "Unexpected NR field")
        profile["DlssNr"][key] = value
    stream = io.StringIO()
    profile.write(stream, space_around_delimiters=False)
    # The Launcher appends one blank line before [Libraries] itself.
    return (stream.getvalue().rstrip("\n") + "\n").replace("\n", "\r\n").encode("ascii")


def defaults(data):
    ini = configparser.ConfigParser(interpolation=None)
    ini.optionxform = str
    ini.read_string(data.decode("utf-8-sig"))
    base = "genshin-native-lut-hdr-v4"
    groups = [f"{base}-preset{i}" for i in (1, 2, 3)]
    check(not ini.defaults() and set(ini.sections()) == {"F6HDR", base, *groups}, "Unexpected HDR sections")
    check(dict(ini["F6HDR"]) == {"Enabled": "1", "Preset": "1"}, "Invalid factory HDR owner or preset")
    check(dict(ini[base]) == {"SettingsMode": "2", "uiLanguage": "zh-CN", "DumpLUTShaders": "0"}, "Invalid global keys")
    first = dict(ini[groups[0]])
    check(len(first) == 43 and first.get("ToneMapUINits") == "400" and
          sum(k.startswith("SDRFilmic") for k in first) == 17 and
          all(re.fullmatch(r"-?\d+(?:\.\d+)?", value) for value in first.values()), "Invalid preset defaults")
    check(all(dict(ini[group]) == first for group in groups), "Factory presets must agree")


def validate_payload(files, internal):
    ini = files[f"{BUILD}/OptiScaler.ini"]
    check(ini == OPTI or (internal and sha256(ini).hexdigest() ==
          "847da2981d2ec1f055ecf2a333f50c0bc1773567715b97d74a99d840926e2ce1"), "Unknown generated tuning")
    fixed = {
        f"{BUILD}/OptiScaler.ini": ini,
        f"{PRESET}.ini": ini,
        f"{PRESET}.meta.json": encode({"sources": ["F6"]}),
        f"{BUILD}/build.json": encode({"sourceId": "F6", "version": NAME}),
    }
    allowed = set(fixed) | {f"{BUILD}/{name}" for name in ("OptiScaler.dll", "F6Mod.asi", "F6-HDR.ini")}
    if internal:
        allowed.update(f"{BUILD}/F6-HDR/{rel}" for rel, _ in PRIVATE.values())
    check(set(files) == allowed, "Unexpected or missing payload files")
    for path, expected in fixed.items():
        check(files[path] == expected, f"Invalid {path}")
    defaults(files[f"{BUILD}/F6-HDR.ini"])
    for leaf in ("OptiScaler.dll", "F6Mod.asi"):
        data = files[f"{BUILD}/{leaf}"]
        check(len(data) >= 64 and data[:2] == b"MZ", f"Invalid {leaf}")
        pe, = struct.unpack_from("<I", data, 60)
        check(data[pe:pe + 6] == b"PE\0\0\x64\x86", f"Expected x64 PE: {leaf}")
    if internal:
        for rel, digest in PRIVATE.values():
            data = files[f"{BUILD}/F6-HDR/{rel}"]
            check(rel != "reference.bin" or len(data) == 812032, "Expected the 812032-byte reference")
            check(sha256(data).hexdigest() == digest, f"Incorrect original bytes: {rel}")


def manifest(files, internal, commit, pr):
    check(isinstance(commit, str) and re.fullmatch("[a-f0-9]{40}", commit), "Supply the full lowercase Git commit")
    check(pr is None or (commit and isinstance(pr, int) and pr > 0), "A PR requires a commit and a positive PR number")
    return {
        "hysxOverlay": 1, "name": NAME, "version": "2026.12.19", "minLauncherVersion": "1.5.0",
        "note": ("内部测试。含授权原件，请勿公开分发。" if internal else "公开构建。未附原件，HDR 增强不会启用。") +
                f"请在原神 OptiScaler 页面选择 F6 的 {NAME} 版本和同名配置。",
        "targets": [{"from": "OptiScaler", "to": "optiscaler"}],
        "optiscaler": {"sourceId": "F6", "version": NAME, "select": False},
        "provenance": {"commit": commit, "pr": pr, "mode": "internal" if internal else "public"},
        "files": [{"path": path, "size": len(data), "sha256": sha256(data).hexdigest()}
                  for path, data in sorted(files.items())],
    }


def verify(path, internal):
    with zipfile.ZipFile(path) as archive:
        names = archive.namelist()
        check(len(names) == len(set(names)) and "filelist.json" in names, "Missing manifest or duplicate entry")
        data = archive.read("filelist.json")
        files = {name: archive.read(name) for name in names if name != "filelist.json"}
    validate_payload(files, internal)
    record = json.loads(data)["provenance"]
    expected = manifest(files, internal, record["commit"], record["pr"])
    check(data == encode(expected), "Manifest mismatch")
    digest = sha256(path.read_bytes()).hexdigest()
    return f"{digest}  {path.name}\n"


def build(args):
    # Read only named outputs. Never use a previous package, build slot or local INI.
    repo = Path(__file__).resolve().parents[3]
    def git(*arguments):
        return subprocess.check_output(["git", "-C", repo, *arguments], text=True, encoding="utf-8").strip()
    commit = git("rev-parse", "--verify", "HEAD")
    check(not git("status", "--porcelain"), "Packaging requires a clean source checkout")
    record = json.loads((args.bin / "build-manifest.json").read_text(encoding="utf-8-sig"))
    check(record["schema"] == "F6.HDR.build/1" and record["configuration"] == "Release x64"
          and commit == record["commit"], "Wrong build or revision")
    files = {}
    outputs = []
    for leaf in ("F6Mod.asi", "OptiScaler.dll", "F6-HDR.ini"):
        payload = (args.bin / leaf).read_bytes()
        outputs.append(dict(name=leaf, size=len(payload), sha256=sha256(payload).hexdigest()))
        files[f"{BUILD}/{leaf}"] = payload
    check(record["files"] == outputs, "Outputs differ from the clean build manifest")
    files[f"{BUILD}/OptiScaler.ini"] = files[f"{PRESET}.ini"] = reference_preset(args.reference)
    files[f"{PRESET}.meta.json"] = encode({"sources": ["F6"]})
    files[f"{BUILD}/build.json"] = encode({"sourceId": "F6", "version": NAME})
    if args.reference:
        for name, data in read_reference(args.reference).items():
            files[f"{BUILD}/F6-HDR/{PRIVATE[name][0]}"] = data
    internal = bool(args.reference)
    validate_payload(files, internal)
    files["filelist.json"] = encode(manifest(files, internal, commit, args.pr))
    args.out.parent.mkdir(parents=True, exist_ok=True)
    checksum = Path(f"{args.out}.sha256")
    check(not checksum.exists(), f"Already exists: {checksum}")
    with zipfile.ZipFile(args.out, "x") as archive:
        for name, data in sorted(files.items()):
            info = zipfile.ZipInfo(name, (2026, 12, 19, 0, 0, 0))
            info.create_system = 0
            archive.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=6)
    receipt = verify(args.out, internal)
    with checksum.open("x", encoding="utf-8", newline="\n") as stream:
        stream.write(receipt)
    print("INTERNAL, DO NOT REDISTRIBUTE" if internal else "PUBLIC, NO PRIVATE RESOURCES")
    print(receipt, end="")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    create = commands.add_parser("build")
    for field in ("bin", "out"):
        create.add_argument("--" + field, required=True, type=Path)
    create.add_argument("--reference", "-Reference", type=Path, help="Internal only, original ZIP or .addon64 with its three notices")
    create.add_argument("--pr", type=int)
    inspect = commands.add_parser("verify")
    inspect.add_argument("zip", type=Path)
    inspect.add_argument("--internal", action="store_true")
    args = parser.parse_args()
    try:
        if args.action == "build":
            build(args)
        else:
            receipt = verify(args.zip, args.internal)
            check(Path(f"{args.zip}.sha256").read_text(encoding="utf-8") == receipt, "ZIP checksum mismatch")
            print("PASS", receipt, end="")
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError, configparser.Error, zipfile.BadZipFile) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
