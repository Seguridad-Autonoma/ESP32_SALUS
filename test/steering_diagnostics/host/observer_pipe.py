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
