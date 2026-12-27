"""ROS preflight and guarded post-install UART handshake. Do not open the serial device."""
from pathlib import Path
import os
import re
import tempfile
import time
import sys


def require_idle(drive, nav, now):
    if len(drive) < 10 or len(nav) < 3 or any(now - rows[-1][0] > .4 for rows in (drive, nav)):
        raise RuntimeError("Telemetría insuficiente u obsoleta")
    if not all(m.ready and m.fresh and m.speed_valid and abs(m.speed_mps_measured) < .01
               and m.estop and m.brake_applied_pct == 100 and not m.drive_enabled
               and not m.reverse_requested and m.control_source == "NONE" for _, m in drive):
        raise RuntimeError("No se confirmó la parada mantenida en la ESP32")
    if any(m.goal_active or m.manual_enabled for _, m in nav):
        raise RuntimeError("Objetivo o control manual activo")


def authorize_pair(path, current, target):
    if not all(re.fullmatch(rb"[0-9a-f]{8}", v) for v in (current, target)) or current == target:
        raise RuntimeError("Par de revisiones OTA inválido")
    allowed = path.read_bytes()
    if not re.fullmatch(rb"[0-9a-f]{8}(?: [0-9a-f]{8})?\n", allowed) or current not in allowed.split():
        raise RuntimeError("La revisión actual no está habilitada en la Jetson")
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as tmp:
        tmp.write(current + b" " + target + b"\n")
        tmp.flush()
        os.fsync(tmp.fileno())
    os.replace(tmp.name, path)
    directory = os.open(path.parent, os.O_DIRECTORY)
    try:
        os.fsync(directory)
    finally:
        os.close(directory)


def validate_radio(request, action, expected, target=None):
    from salus_control.ota_window import exchange

    def guarded(op, payload=b""):
        result = request(op, payload)
        if op == 11 and result != expected:
            raise RuntimeError("Revisión UART inesperada")
        return result

    status = exchange(guarded, "status")
    print("UART", expected.decode(), action, list(status[:4]))
    if action in ("prepare", "ready", "cleanup"):
        if status[3] or status[1] not in (0, 2):
            raise RuntimeError("La imagen de origen no está validada o la radio está ocupada")
        if action == "prepare":
            if status[1] or os.getenv("SALUS_OTA_FIRMWARE_REVISION") != "managed":
                raise RuntimeError("Se requiere controlador gestionado con AP apagado")
            authorize_pair(Path("/ros2_ws/state/control/ota-revisions"), expected, target)
            status = exchange(guarded, "open")
        if action == "cleanup":
            if status[1] == 2:
                exchange(guarded, "close")
            return
        if status[1] != 2 or status[3]:
            raise RuntimeError("AP de partida no disponible")
        return
    if action == "verified":
        if status[1] or status[3]:
            raise RuntimeError("Sin confirmación o AP abierto")
        return
    if status[3] != 1:
        raise RuntimeError("Sin validación pendiente")
    if action == "open" and status[1] == 0:
        reply = exchange(guarded, "open")
        if reply[1] == 2 and reply[3] == 1:
            print("UART_AP_READY pending")
            return
    if action == "close" and status[1] == 2 and any(status[4:]):
        # Explicit close after Jetson auth starts the local five-second check.
        reply = guarded(34, status[4:])
        if len(reply) == 8 and reply[:2] == bytes((0, 3)) and reply[3] == 1:
            print("UART_CLOSE_OK pending")
            return
    raise RuntimeError("Estado de mantenimiento inesperado")


def main():
    import rclpy
    from rclpy.qos import qos_profile_sensor_data
    from salus_control.steering_maintenance_cli import Observer
    from salus_interfaces.msg import DriveTelemetry, NavTelemetry
    from salus_interfaces.srv import GetRouteMissionState, GetPatrolMissionState

    rclpy.init()
    node = rclpy.create_node("ota_trial_preflight")
    drive, nav = [], []
    try:
        for cls, topic, rows in ((DriveTelemetry, "/controller/drive_telemetry", drive),
                                 (NavTelemetry, "/nav_command_server/telemetry", nav)):
            node.create_subscription(cls, topic, lambda m, dst=rows: dst.append(
                (time.monotonic(), m)), qos_profile_sensor_data)
        observer = Observer(node)
        if not observer.client.wait_for_service(timeout_sec=3):
            raise RuntimeError("Falta servicio de mantenimiento")
        observer.wait(2)
        for kind, cls in (("route", GetRouteMissionState), ("patrol", GetPatrolMissionState)):
            client = node.create_client(cls, f"/route_executor/get_{kind}_mission_state")
            if not client.wait_for_service(timeout_sec=2):
                raise RuntimeError("Sin servicio de misión")
            future = client.call_async(cls.Request())
            rclpy.spin_until_future_complete(node, future, timeout_sec=2)
            state = future.result() if future.done() else None
            if (not state or not state.ok or state.active or getattr(state, "paused", False)
                    or state.return_home_requested or state.return_home_active):
                raise RuntimeError("Misión sin verificar o en curso")
        action, expected = sys.argv[1:3] if len(sys.argv) > 1 else ("check", "bdb10b82")
        if observer.request(11) != expected.encode():
            raise RuntimeError("Firmware de partida inesperado")
        require_idle(drive, nav, time.monotonic())
        if Path("/ros2_ws/state/control/remote-stop.state").read_bytes() != b"stopped\n":
            raise RuntimeError("Sin parada remota persistente")
        print("PREFLIGHT_OK", expected, "sin misión, parada mantenida, freno 100 %")
        if action != "check":
            validate_radio(observer.request, action, expected.encode(),
                           sys.argv[3].encode() if len(sys.argv) == 4 else None)
    finally:
        node.destroy_node()
        rclpy.shutdown()


if __name__ == "__main__":
    main()
