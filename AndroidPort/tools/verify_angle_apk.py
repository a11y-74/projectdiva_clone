"""Verify an assembled APK with llvm-nm and llvm-strip from the Android NDK on PATH."""
import hashlib
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
JNI = ("MainActivity_openAngle", "MainActivity_swapAngle", "MainActivity_closeAngle",
       "StageVideoTexture_uploadFrame", "StageVideoTexture_freeFrame",
       "StageVideoTexture_isBundled", "GraphicsCheck_nativeRun",
       "GraphicsCheck_nativePrecompileShaders")


def symbols(path, flag):
    lines = subprocess.check_output(["llvm-nm", "-D", flag, path], text=True).splitlines()
    return {line.split()[-1].split("@")[0] for line in lines if line.strip()}


def verify(apk):
    manifest = (ROOT / "angle.sha256").read_text().splitlines()
    egl_source = (ROOT / "app/src/main/cpp/AngleEgl.cpp").read_text()
    egl = {"EGL_" + name for name in re.findall(r"DRIVER\(([A-Z]\w+)\)", egl_source)}
    egl.add("EGL_GetPlatformDisplayEXT")
    with tempfile.TemporaryDirectory() as tmp, zipfile.ZipFile(apk) as z:
        z.read("assets/ANGLE-LICENSE.txt")
        for line in manifest:
            digest, relative = line.split()
            original = ROOT / "prebuilt/angle" / relative
            if hashlib.sha256(original.read_bytes()).hexdigest() != digest:
                raise ValueError(f"Invalid cached library: {relative}")
            packaged = z.read("lib/" + relative)
            if packaged != original.read_bytes():
                stripped = Path(tmp) / "stripped.so"
                subprocess.check_call(["llvm-strip", "--strip-unneeded", "-o", stripped, original])
                if packaged != stripped.read_bytes():
                    raise ValueError(f"Unexpected ANGLE binary: {relative}")
        for abi in ("arm64-v8a", "armeabi-v7a", "x86", "x86_64"):
            game = z.extract(f"lib/{abi}/libcomfy_android.so", tmp)
            angle = z.extract(f"lib/{abi}/libGLESv2_angle.so", tmp)
            needed = {name for name in symbols(game, "--undefined-only") if re.match("gl[A-Z]", name)}
            missing = (needed | egl) - symbols(angle, "--defined-only")
            missing.update({"Java_org_comfy_port_" + name for name in JNI}
                           - symbols(game, "--defined-only"))
            if missing:
                raise ValueError(f"{abi} missing exports: {sorted(missing)}")
            print(f"{abi}: ANGLE and game JNI exports verified")


if __name__ == "__main__":
    verify(sys.argv[1] if len(sys.argv) > 1 else ROOT / "app/build/outputs/apk/release/app-release.apk")
