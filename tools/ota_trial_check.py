"""Read-only ROS preflight on the Jetson. Do not open the serial device."""
from pathlib import Path
import time


def require_idle(drive, nav, now):
    if len(drive) < 10 or len(nav) < 3 or any(now - rows[-1][0] > .4 for rows in (drive, nav)):
        raise RuntimeError("Telemetría insuficiente u obsoleta")
    if not all(m.ready and m.fresh and m.speed_valid and abs(m.speed_mps_measured) < .01
               and m.estop and m.brake_applied_pct == 100 and not m.drive_enabled
               and not m.reverse_requested and m.control_source == "NONE" for _, m in drive):
        raise RuntimeError("No se confirmó la parada mantenida en la ESP32")
    if any(m.goal_active or m.manual_enabled for _, m in nav):
        raise RuntimeError("Objetivo o control manual activo")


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
        if observer.request(11) != b"bdb10b82":
            raise RuntimeError("Firmware de partida inesperado")
        require_idle(drive, nav, time.monotonic())
        if Path("/ros2_ws/state/control/remote-stop.state").read_bytes() != b"stopped\n":
            raise RuntimeError("Sin parada remota persistente")
        print("PREFLIGHT_OK bdb10b82, sin misión, parada mantenida, freno 100 %")
    finally:
        node.destroy_node()
        rclpy.shutdown()


if __name__ == "__main__":
    main()
