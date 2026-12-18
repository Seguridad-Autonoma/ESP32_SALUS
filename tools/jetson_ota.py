"""Mantenimiento de ESP32_SALUS por el AP de rescate y SSH."""
import argparse
import base64
import getpass
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys

def revision(project):
    def git(*args):
        return subprocess.check_output(["git", *args], cwd=project, text=True).strip()

    if git("status", "--porcelain", "--untracked-files=all"):
        raise RuntimeError("El árbol debe estar limpio para compilar OTA")
    if git("merge-base", "origin/main", "HEAD") != git("rev-parse", "origin/main"):
        raise RuntimeError("Faltan cambios de origin/main")
    return git("rev-parse", "HEAD")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["probe", "auth", "connect", "build", "flash"], nargs="?", default="probe")
    args = parser.parse_args()
    project = Path(__file__).resolve().parents[1]
    ini = (project / "platformio.ini").read_text()

    def setting(key):
        return re.search(r'-D' + key + r'=\\"([^"\\]+)\\"', ini)[1]

    data = dict(mode=args.mode, wifi=setting("WIFI_AP_PASS"))
    if args.mode == "auth":
        data["auth"] = setting("OTA_PASSWORD")
    if args.mode in ("flash", "build"):
        if args.mode == "flash" and not sys.stdin.isatty():
            parser.error("flash requiere confirmación interactiva")
        try:
            commit = revision(project)
        except RuntimeError as exc:
            parser.error(str(exc))
        pio = shutil.which("pio") or str(Path.home() / ".platformio/penv/bin/pio")
        subprocess.run([pio, "run", "-e", "esp32dev-ota-ap"], cwd=project, check=True)
        image = (project / ".pio/build/esp32dev-ota-ap/firmware.bin").read_bytes()
        if revision(project) != commit or len(image) > 0x140000 or not image.startswith(b"\xe9"):
            parser.error("Imagen ESP32 inválida")
        core = Path(os.getenv("PLATFORMIO_CORE_DIR", "~/.platformio")).expanduser()
        tool = core / "packages/framework-arduinoespressif32/tools/espota.py"
        digest = hashlib.sha256(image).hexdigest()
        print("Commit", commit, "bytes", len(image), "SHA-256", digest)
        if args.mode == "build":
            return 0
        if input("Robot inmovilizado, tracción aislada y E-stop accesible. Escribí FLASHEAR " + commit[:8] + " para confirmar: ") != "FLASHEAR " + commit[:8]:
            parser.error("Cancelado")
        data.update(image=base64.b64encode(image).decode(), sha256=digest,
                    tool=tool.read_text(), auth=setting("OTA_PASSWORD"))
    data["sudo"] = getpass.getpass("sudo en jetson: ")
    source = Path(__file__).with_name("jetson_ota_remote.py").read_text()
    command = "python3 -u -c " + shlex.quote(source)
    return subprocess.run(["ssh", "-T", "-o", "BatchMode=yes", "-o", "ConnectTimeout=8",
                           "jetson", command], input=json.dumps(data), text=True).returncode


if __name__ == "__main__":
    sys.exit(main())
