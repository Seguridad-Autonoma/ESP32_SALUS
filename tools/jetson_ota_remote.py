"""Mantenimiento de ESP32_SALUS por el AP de rescate y SSH."""
import base64
import hashlib
import json
from pathlib import Path
import re
import secrets
import socket
import subprocess
import sys
import tempfile
import time

AP = "192.168.4.1"
DEV = "wlP1p1s0"
ETH = "enP8p1s0"


def probe(ip):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
        udp.bind((ip, 0))
        udp.connect((AP, 3232))
        udp.settimeout(3)
        # No TCP listener, no payload. Updater also rejects size zero.
        udp.send(b"0 0 0 " + b"0" * 32 + b"\n")
        try:
            reply = udp.recv(128)
        finally:
            # Invalid command resets WAITAUTH and is ignored in IDLE.
            udp.send(b"999\n")
        if not re.fullmatch(rb"AUTH [a-fA-F0-9]{32}", reply):
            raise RuntimeError("Respuesta OTA inesperada, se cancela la prueba")
        print("ArduinoOTA UDP 3232 respondió AUTH. Desafío cancelado.")


def authenticate(ip, password):
    # One credential check. No image, no TCP listener. Arduino Update rejects
    # size 0 at begin(), before selecting a slot. Expect OTA_BEGIN_ERROR.
    if not password:
        raise ValueError("Falta contraseña OTA")
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
        udp.bind((ip, 0))
        udp.connect((AP, 3232))
        udp.settimeout(3)
        udp.send(b"0 0 0 " + b"0" * 32 + b"\n")
        try:
            m = re.fullmatch(rb"AUTH ([a-fA-F0-9]{32})", udp.recv(128))
            if not m:
                raise RuntimeError("Desafío OTA ausente")
            nonce = secrets.token_hex(16).encode()
            key = hashlib.md5(password.encode()).hexdigest().encode()
            answer = hashlib.md5(b":".join([key, m[1], nonce])).hexdigest().encode()
            udp.send(b"200 " + nonce + b" " + answer + b"\n")
            reply = udp.recv(128)
        except Exception:
            udp.send(b"999\n")
            raise
        if reply != b"OK":
            raise RuntimeError("La ESP32 no confirmó la credencial OTA")
        print("Autenticación OTA OK. Tamaño y puerto TCP cero.")
    time.sleep(1)
    probe(ip)


def route(target):
    return json.loads(subprocess.check_output(["ip", "-j", "route", "get", target]))[0]


def verify_disconnect():
    # NetworkManager can acknowledge deletion before the kernel drops the AP route.
    # Only retry the route lookup, never the OTA transaction.
    for _ in range(20):
        if route(AP)["dev"] == ETH:
            break
        time.sleep(.25)
    if check_network()["dev"] != ETH:
        raise RuntimeError("Verificar la ruta tras desconectar")


def check_network():
    if route("1.1.1.1")["dev"] != ETH:
        raise RuntimeError("Internet no sale por Ethernet")
    subprocess.run(["curl", "-fsS", "--max-time", "6", "-o", "/dev/null",
                    "https://example.com"], check=True)
    print("HTTPS y ruta Ethernet OK")
    return route(AP)


def upload(data, ip):
    image = base64.b64decode(data["image"], validate=True)
    if hashlib.sha256(image).hexdigest() != data["sha256"]:
        raise RuntimeError("SHA-256 incorrecto")
    with tempfile.TemporaryDirectory() as tmp:
        firmware = Path(tmp, "firmware.bin")
        firmware.write_bytes(image)
        tool = Path(tmp, "espota.py")
        tool.write_text(data["tool"])
        import runpy
        ota = runpy.run_path(str(tool), init_globals={"TIMEOUT": 3})
        if ota["serve"](AP, ip, 3232, 3233, data["auth"], str(firmware)):
            raise RuntimeError("Falló espota. Revisar el estado de la placa antes de reintentar")
    print("espota informó éxito. Verificar reinicio, versión y telemetría antes de operar.")


def controller(data, action="check"):
    args = [] if action == "check" else [action, data["target"]]
    if action in ("prepare", "ready", "cleanup"):
        args = [action, data["current"]]
        if action == "prepare":
            args.append(data["target"])
    subprocess.run(["docker", "exec", "-i", "salus-robot-real-runtime", "bash", "-ec",
                    'source /opt/ros/humble/setup.bash; source /ros2_ws/install/setup.bash; '
                    'python3 -Bu - "$@"', "ota", *args], text=True, input=data["preflight"],
                   timeout=16, check=True)


def transfer(data, ip):
    if data["mode"] in ("trial-60", "install-uart", "update"):
        authenticate(ip, data["auth"])
        controller(data, "ready" if data["mode"] == "update" else "check")
    else:
        probe(ip)
        time.sleep(1)
    upload(data, ip)


def session(data):
    mode = data["mode"]
    name = "salus-test-" + secrets.token_hex(6)

    def root(*args, extra=""):
        subprocess.run(["sudo", "-k", "-S", "-p", "", *args],
                       input=data["sudo"] + "\n" + extra, text=True, check=True)

    state = subprocess.check_output(["nmcli", "-g", "GENERAL.STATE", "dev", "show", DEV])
    if state.split()[0] != b"30" or check_network()["dev"] != ETH:
        raise RuntimeError("Wi-Fi ocupado o ruta previa a la ESP32 inesperada")
    root("nmcli", "con", "add", "save", "no", "type", "wifi", "ifname", DEV,
         "con-name", name, "ssid", "esp32-salus", "connection.autoconnect", "no",
         "wifi-sec.key-mgmt", "wpa-psk", "ipv4.method", "auto",
         "ipv4.never-default", "yes", "ipv4.ignore-auto-dns", "yes",
         "ipv4.ignore-auto-routes", "yes", "ipv6.method", "disabled")
    try:
        seconds = 600 if mode in ("flash", "trial-60", "install-uart", "update") else 60
        root("systemd-run", "--unit=" + name, f"--on-active={seconds}s",
             "--timer-property=AccuracySec=1s", "/usr/bin/nmcli", "con", "delete", name)
        subprocess.run(["systemctl", "is-active", name + ".timer"], check=True)
        root("nmcli", "-w", "18", "con", "up", name, "passwd-file", "/dev/stdin",
             extra="802-11-wireless-security.psk:" + data["wifi"] + "\n")
        route = check_network()
        if route["dev"] != DEV or "gateway" in route:
            raise RuntimeError("Falta ruta directa por Wi-Fi")
        ip = route["prefsrc"]
        print(f"{ip} -> {AP} por {DEV}")
        if mode == "probe":
            probe(ip)
        elif mode == "auth":
            authenticate(ip, data["auth"])
        elif mode in ("flash", "trial-60", "install-uart", "update"):
            transfer(data, ip)
        elif mode == "connect":
            print("Conexión temporal disponible desde otra sesión SSH")
            while subprocess.call(["systemctl", "is-active", "--quiet", name + ".timer"]) == 0:
                time.sleep(1)
            time.sleep(2)
    finally:
        profiles = subprocess.check_output(["nmcli", "-g", "NAME", "con", "show"], text=True)
        if name in profiles.splitlines():
            root("nmcli", "con", "delete", name)
        subprocess.run(["sudo", "-k", "-S", "-p", "", "systemctl", "stop", name + ".timer"],
                       input=data["sudo"] + "\n", text=True, stderr=subprocess.DEVNULL)
        verify_disconnect()


def remote():
    data = json.load(sys.stdin)
    if data["mode"] == "update":
        import fcntl
        with (Path.home() / ".local/share/salus_robot/control/ota.lock").open("a") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            run_session(data)
    else:
        run_session(data)


def run_session(data):
    if data["mode"] == "update":
        controller(data, "prepare")
        try:
            session(data)
        except Exception:
            # Only close the original AP. Never confirm or retransmit on an ambiguous result.
            controller(data, "cleanup")
            raise
    else:
        session(data)
    if data["mode"] in ("install-uart", "update"):
        time.sleep(6 if data["mode"] == "update" else 2)
        controller(data, "open")
        # New WiFi session, without a firmware payload. On failure do not
        # issue the closing command. The independent supervisor rolls back.
        session({key: data[key] for key in ("wifi", "sudo", "auth")} | {"mode": "auth"})
        controller(data, "close")
        time.sleep(6)
        controller(data, "verified")
        print("UART_OTA_VALIDATED", data["target"])


if __name__ == "__main__":
    remote()
