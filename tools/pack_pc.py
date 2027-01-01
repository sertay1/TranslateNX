"""PyInstaller klasörünü tek dosyaya çevirir: TranslateNX_PC.exe

  python tools/pack_pc.py <PyInstaller çıktısı: .../TranslateNX> <hedef exe>

Program zip olarak küçük bir başlatıcının (companion_pc/launcher) içine gömülür. Derleyici Windows'ta hazır gelir.
"""
import hashlib
import os
import re
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

PC = Path(__file__).resolve().parent.parent / "companion_pc"
CSC = Path(os.environ["WINDIR"]) / "Microsoft.NET/Framework64/v4.0.30319/csc.exe"


def pack(dist: Path, out: Path, version: str = "") -> None:
    version = version or re.search(r'APP_VERSION = "([\d.]+)"', (PC / "app_gui.py").read_text(encoding="utf-8")).group(1)
    files = sorted(p for p in dist.rglob("*") if p.is_file())
    if not (dist / "TranslateNX.exe").is_file():
        sys.exit(f"{dist}: TranslateNX.exe yok")
    digest = hashlib.sha256()
    with tempfile.TemporaryDirectory() as tmp:
        zip_path, info = Path(tmp) / "app.zip", Path(tmp) / "Build.cs"
        with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as z:
            for p in files:
                name = p.relative_to(dist).as_posix()
                z.write(p, name)
                digest.update(f"{name}|{z.getinfo(name).CRC}|{p.stat().st_size}\n".encode())
            build = digest.hexdigest()[:16]
            z.writestr("build.txt", f"{version} {build} {len(files) + 1}")
        info.write_text(f'''using System.Reflection;
[assembly: AssemblyTitle("TranslateNX")]
[assembly: AssemblyProduct("TranslateNX")]
[assembly: AssemblyCompany("SertAy")]
[assembly: AssemblyVersion("{version}")]
[assembly: AssemblyFileVersion("{version}")]
static class Build {{ public const string Version = "{version}", Id = "{build}"; }}
''', encoding="utf-8")
        out.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run([str(CSC), "/nologo", "/target:winexe", "/platform:x64", "/optimize+", "/codepage:65001", f"/out:{out}",
                        f"/win32icon:{PC / 'icon.ico'}", f"/win32manifest:{PC / 'launcher/app.manifest'}",
                        f"/resource:{zip_path},app.zip", f"/resource:{PC / 'logo.png'},logo.png",
                        "/r:System.IO.Compression.dll", "/r:System.Windows.Forms.dll", "/r:System.Drawing.dll",
                        str(PC / "launcher/Launcher.cs"), str(info)], check=True)
    print(f"{out} · V{version} {build} · {out.stat().st_size >> 20} MB")


if __name__ == "__main__":
    pack(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), *sys.argv[3:4])
