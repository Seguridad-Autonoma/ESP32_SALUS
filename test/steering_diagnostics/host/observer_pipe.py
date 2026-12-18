"""Exchange actual maintenance frames without opening a serial port."""
import struct
import subprocess
import sys

from salus_control import steering_observer as observer
from salus_control.rpy_esp32_comms.transport import CommsClient


class PipeClient:
    def __init__(self, firmware):
        self.firmware = firmware
        self.now = 1.0
        self.uart = CommsClient()
        self.uart.steering_maintenance_enabled = self.uart._running = True
        self.uart.steering_firmware_revision = b"37700eb8"  # synthetic fixture

    def wait(self, seconds):
        self.now += seconds

    def check_autonomous(self, *, start=False):
        pass  # No ROS graph in this wire-only test.

    def active_code(self):
        return 128

    def request(self, operation, data=b""):
        self.wait(0.26)
        ticket, _ = self.uart.steering_transaction(0, operation, data)
        tx = self.uart._steering_transaction
        tx.sent = True
        self.firmware.stdin.write(struct.pack("<I", int(self.now * 1000)) + tx.frame[1:])
        self.firmware.stdin.flush()
        frame = self.firmware.stdout.read(25)
        assert len(frame) == 25
        self.uart._read_steering_response(frame)
        _, result = self.uart.steering_transaction(ticket, operation, data)
        assert result is not None
        return result


with subprocess.Popen([sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as fw:
    client = PipeClient(fw)
    client.request(11)
    for mode in [*observer.MODES, "adaptativa"]:
        result = observer.observe(client, mode, 3, lambda: client.now)
        print(result)
        assert result["samples"] > 0 and result["final"]["mode"] == 0
    client.recover_plan = True
    codes = iter([128, 255, 255, 128])
    client.active_code = lambda: next(codes)
    result = observer.observe(client, "adaptativa", 1, lambda: client.now)
    assert result["pauses"] == result["resumes"] == 1
    # Two bursts of 8 ticks, then 4 ticks after status until the 400 ms timeout.
    assert result["samples"] == 20, result
    print(result)
    token = observer.state(client.request)["token"]
    client.request(14, struct.pack("<IHBB", token, 1, 1, 0))
    client.wait(2.05)
    assert observer.state(client.request)["reason"] == 3
    # The real firmware handles these frames on the host. No rearm at 60 s.
    start = client.now
    client.active_code = lambda: 255 if 61 <= client.now - start < 62 else 128

    def supervised(*, start=False):
        if client.now - began >= 130:
            raise RuntimeError("simulated end of patrol")

    began = client.now
    client.check_autonomous = supervised
    try:
        observer.observe(client, "patrulla", None, lambda: client.now)
    except RuntimeError as exc:
        assert str(exc) == "simulated end of patrol"
    else:
        raise AssertionError("premature exit")
    final = observer.state(client.request)
    assert final["mode"] == 0 and final["reason"] == 2
    print("130 s patrol, pause beyond 60 s and UART stop OK", final)
    client.request(14, struct.pack("<IHBB", final["token"], 1, 5, 128))
    client.wait(.15)  # plus 260 ms simulated wire interval
    expired = observer.state(client.request)
    assert expired["mode"] == 0 and expired["reason"] == 3
    print("patrol expiry confirmed after 410 ms without renewal")
    fw.stdin.close()
    assert fw.wait() == 0


def motion_pair_replay(fw):
    """Exercise the actual Jetson write, separating both frames before C++ diagnostics."""
    import os
    from types import SimpleNamespace
    from salus_control.rpy_esp32_comms.protocol import encode_pi_frame

    client = PipeClient(fw)
    client.request(11)
    token = observer.state(client.request)["token"]
    uart = client.uart
    reader, writer = os.pipe()
    uart._serial = SimpleNamespace(is_open=True, out_waiting=0, fileno=lambda: writer)
    uart.apply_drive_command(drive_enabled=True, estop=False, speed_mps=1.6,
                             steer_pct=5, brake_pct=0)
    motion = encode_pi_frame(uart._state_snapshot())
    assert 0xaa not in motion[1:]
    now = int(client.now * 1000)
    try:
        for seq in range(1, 3002):
            now += 200
            data = struct.pack("<IHBB", token, seq, 5, 254 if seq == 1 else 128)
            ticket, _ = uart.steering_transaction(0, 14, data)
            uart._write_current_frame()
            packet = os.read(reader, 64)
            assert len(packet) == 33 and packet.startswith(motion + bytes([0xaa, 0xf1]))
            fw.stdin.write(struct.pack("<I", now) + packet[8:])
            fw.stdin.flush()
            uart._read_steering_response(fw.stdout.read(25))
            _, reply = uart.steering_transaction(ticket, 14, data)
            state = observer.decode_state(reply)
            assert state["mode"] == 5 and state["token"] == token
        client.now = (now + 140.1) / 1000
        end = observer.state(client.request)
        assert end["mode"] == 0 and end["reason"] == 3
        print("600 s paired patrol, 3001 confirmed packets, expiry at 400 ms")
    finally:
        os.close(reader)
        os.close(writer)


with subprocess.Popen([sys.argv[1], "paired"], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as fw:
    motion_pair_replay(fw)
    fw.stdin.close()
    assert fw.wait() == 0


# One actual Jetson frame changes both coefficients on one simulated firmware tick.
from salus_control.rpy_esp32_comms.steering_wire import pair_trial
with subprocess.Popen([sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as fw:
    client = PipeClient(fw)
    client.request(11)
    original = client.request(5)
    assert struct.unpack("<BHHHB", original) == (0, 600, 600, 0, 0)
    assert client.request(6, pair_trial(10, -5, 20))[0] == 0
    assert struct.unpack("<BHHHB", client.request(5)) == (0, 660, 570, 0, 1)
    assert client.request(7)[0] == 0
    assert client.request(5) == original
    assert client.request(8)[0] == 3
    print("PI pair 6/6 -> 6.6/5.7 -> 6/6, persistent save denied")

from salus_control.rpy_esp32_comms.steering_wire import absolute_pi
with subprocess.Popen([sys.argv[1], "absolute", "detail"], stdin=subprocess.PIPE,
                      stdout=subprocess.PIPE) as fw:
    client = PipeClient(fw)
    client.request(11)
    before = client.request(5)
    assert client.request(6, absolute_pi(3, 888, 900, 10))[0] == 0
    assert struct.unpack("<BHHHB", client.request(5)) == (0, 888, 900, 0, 1)
    assert client.request(1)[0] == 0
    for _ in range(8):
        assert client.request(9)[0] == 0
    assert client.request(2)[0] == 0
    for _ in range(8):
        assert client.request(9)[0] == 0
    assert client.request(0)[1:4] == bytes([3, 128, 64])
    while client.request(9)[0] == 0:
        assert client.now < 15
    assert client.request(5) == before
    for i in range(128):
        sample = client.request(3, bytes([i]))
        detail = client.request(3, bytes([128+i]) + b"DT")
        cycle, tick, output = struct.unpack("<HIh", detail)
        assert detail[:2] == sample[:2] and output == -1725 and tick == 30000 * cycle
    assert client.request(6, absolute_pi(4, 888, 900))[0] == 0
    assert struct.unpack("<BHHHB", client.request(5, b"NV")) == (0, 888, 900, 0, 78)
    assert client.request(6, absolute_pi(5, 600, 600))[0] == 0
    assert client.request(5) == before
    print("128 detailed frames and absolute PI trial, save and restore OK")
