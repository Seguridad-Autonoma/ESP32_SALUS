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


# Only the pair exercised together on both QEMU slots. Never rebuild the trial
# under a different Git revision and never send the backup to the updater.
TRIAL_REVISION = "74f5e235a8e018854654c51958b16fa3b2188c07"
TRIAL_SHA256 = "ed4bc7f520472ca98d862db8fcbab34056159fcef9309e010644ea86f5ad4333"
RELEASE_REVISION = "f1cad3130108443fb3b3cae9f0f4527b5e6a77ce"
RELEASE_SHA256 = "9200996905986b9e75e679defb78129820e695a18df4d4d3d612f5d69307ebab"
BACKUP_SHA256 = "8952abb21e8dc2af48f1450ec5f9fea65581fe62008eb2ce109f11ec9fe16240"


def trial_image(project, backup, release=False):
    if not backup or hashlib.sha256(backup.read_bytes()).hexdigest() != BACKUP_SHA256:
        raise RuntimeError("Se requiere el respaldo verificado de bdb10b82")
    profile = "esp32dev-ota-uart" if release else "esp32dev-ota-ap-uart"
    image = (project / ".pio/build" / profile / "firmware.bin").read_bytes()
    if hashlib.sha256(image).hexdigest() != (RELEASE_SHA256 if release else TRIAL_SHA256):
        raise RuntimeError("La imagen no coincide con el binario de QEMU")
    return image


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
    parser.add_argument("mode", choices=["probe", "auth", "connect", "build", "flash", "trial-60", "install-uart", "build-uart", "update"], nargs="?", default="probe",
                        help="update, flash, trial-60 e install-uart escriben y reinician la placa")
    parser.add_argument("--backup", type=Path, help="respaldo local obligatorio para trial-60 e install-uart")
    parser.add_argument("--current", help="revisión UART instalada antes de update")
    parser.add_argument("--project", type=Path, help="worktree limpio para build-uart o update")
    parser.add_argument("--sha256", help="exigir el binario UART ya ensayado")
    args = parser.parse_args()
    managed = args.mode in ("build-uart", "update")
    if not managed and (args.project or args.sha256):
        parser.error("--project y --sha256 requieren build-uart o update")
    if args.mode == "update":
        if not re.fullmatch("[0-9a-f]{8}", args.current or ""):
            parser.error("update requiere --current con ocho dígitos hexadecimales")
    elif args.current:
        parser.error("--current solo se aplica a update")
    if (args.mode in ("trial-60", "install-uart")) != bool(args.backup):
        parser.error("--backup se requiere con trial-60 e install-uart")
    project = Path(__file__).resolve().parents[1]
    if args.project:
        project = args.project.resolve()
    ini = (project / "platformio.ini").read_text()

    def setting(key):
        return re.search(r'-D' + key + r'=\\"([^"\\]+)\\"', ini)[1]

    data = dict(mode=args.mode, wifi=setting("WIFI_AP_PASS"))
    if args.mode == "auth":
        data["auth"] = setting("OTA_PASSWORD")
    if managed or args.mode in ("flash", "build", "trial-60", "install-uart"):
        try:
            commit = revision(project)
        except RuntimeError as exc:
            parser.error(str(exc))
        if args.mode in ("trial-60", "install-uart"):
            release = args.mode == "install-uart"
            target = RELEASE_REVISION if release else TRIAL_REVISION
            subprocess.run(["git", "merge-base", "--is-ancestor", target, commit],
                           cwd=project, check=True)
            image = trial_image(project, args.backup, release)
            data["target"] = target[:8]
            data["preflight"] = Path(__file__).with_name("ota_trial_check.py").read_text()
            print(args.mode, "firmware", target, flush=True)
        else:
            pio = shutil.which("pio") or str(Path.home() / ".platformio/penv/bin/pio")
            profile = "esp32dev-ota-uart" if managed else "esp32dev-ota-ap"
            if managed:
                subprocess.run(["git", "merge-base", "--is-ancestor", RELEASE_REVISION, commit],
                               cwd=project, check=True)
            subprocess.run([pio, "run", "-e", profile], cwd=project, check=True)
            output = project / ".pio/build" / profile
            if managed:
                subprocess.run([sys.executable, str(Path(__file__).with_name("check_ota_layout.py")),
                                str(output / "bootloader.bin"), str(output / "partitions.bin")],
                               check=True)
            image = (output / "firmware.bin").read_bytes()
        if revision(project) != commit or len(image) > 0x140000 or not image.startswith(b"\xe9"):
            parser.error("Imagen ESP32 inválida")
        core = Path(os.getenv("PLATFORMIO_CORE_DIR", "~/.platformio")).expanduser()
        tool = core / "packages/framework-arduinoespressif32/tools/espota.py"
        digest = hashlib.sha256(image).hexdigest()
        print("Commit", commit, "bytes", len(image), "SHA-256", digest)
        if args.sha256 is not None and digest != args.sha256:
            parser.error("El binario no coincide con el SHA-256 ensayado")
        if args.mode == "update":
            if commit[:8] == args.current:
                parser.error("La revisión de destino ya está instalada")
            data.update(current=args.current, target=commit[:8],
                        preflight=Path(__file__).with_name("ota_trial_check.py").read_text())
        if args.mode in ("build", "build-uart"):
            return 0
        data.update(image=base64.b64encode(image).decode(), sha256=digest,
                    tool=tool.read_text(), auth=setting("OTA_PASSWORD"))
    data["sudo"] = getpass.getpass("sudo en jetson: ")
    source = Path(__file__).with_name("jetson_ota_remote.py").read_text()
    command = "python3 -u -c " + shlex.quote(source)
    return subprocess.run(["ssh", "-T", "-o", "BatchMode=yes", "-o", "ConnectTimeout=8",
                           "jetson", command], input=json.dumps(data), text=True).returncode


if __name__ == "__main__":
    sys.exit(main())
