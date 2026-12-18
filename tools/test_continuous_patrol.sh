#!/bin/bash
# Exercise Python leases against the firmware, without opening a serial port.
set -eu
robot=$(realpath "${1:?salus_robot checkout}")
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
host=test/steering_diagnostics/host
sed '/    steeringDiagnosticRequest/i\    if (frame[0] == 0) {\n      if (steeringObserve(false,234,2,0,now,16,2)) return 5;\n      continue;\n    }' "$host/observer_pipe.cpp" > "$tmp/pipe.cpp"
g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover \
  -DSALUS_STEERING_REVISION=0x37700eb8u -I"$host" -Iinclude \
  src/steering_diagnostics.cpp "$tmp/pipe.cpp" -o "$tmp/pipe"
sed '/^with subprocess.Popen/,$d' "$host/observer_pipe.py" > "$tmp/test.py"
cat >> "$tmp/test.py" <<'PY'
from salus_control.continuous_patrol import ContinuousPatrol
from salus_control.steering_recovery import PatrolRecovery, SensorPause
from types import SimpleNamespace as M

class Route(PipeClient):
    def __init__(self, fw):
        super().__init__(fw)
        self.continuous = ContinuousPatrol("A")
        self.recovery, self.sensor_pause = PatrolRecovery(), SensorPause()
        self.initial_revision = self.request(11)
        self.plan = M(code=lambda t: 128)
        self.tokens = []
        self.event = 1
        self.stop_until = 0
        self.updates = 0

    def patrol_identity(self):
        return "A"

    def wait(self, seconds):
        end = self.now + seconds
        while self.now < end:
            self.now = min(end, self.now+.05)
            t = self.now
            g = self.continuous
            g.link(t,dict(pi_fresh=True,estop_active=False,failsafe_active=False))
            active = t >= getattr(self, "stop_until", 0)
            g.navigation(t, M(goal_active=active, nav_result_event_id=getattr(self,'event',1),
                nav_result_status=0 if active else 4, active_action="NavigateThroughPoses",
                auto_mode="navigation" if active else "safety_arbitration", failure_code="",
                manual_enabled=False, collision_stop_active=False, cmd_vel_safe_fresh=True))
            g.drive(t, M(ready=True, fresh=True, speed_valid=True, steer_valid=True, estop=False,
                reverse_requested=False, drive_enabled=True, control_source="PI",
                speed_mps_measured=1.4 if active else 0, brake_applied_pct=0 if active else 25))
            g.command(t, M(source=1,brake_pct=0,twist=M(linear=M(x=1.5 if active else 0),
                angular=M(z=0.))))
            g.plan("accepted",t)
            if t > 35: raise AssertionError("stuck waiting")

    def request(self, op, data=b""):
        reply = super().request(op, data)
        if op == 14:
            token, seq, mode, code = struct.unpack("<IHBB",data)
            if seq == 1:
                assert code == 253
                self.tokens.append(token)
            if seq == 5:
                if self.event == 4:
                    self.continuous.failed = True
                else:
                    self.event += 1
                    self.stop_until = self.now + 1
                    self.firmware.stdin.write(struct.pack("<I",int(self.now*1000)+248)+bytes(25))
                    self.firmware.stdin.flush()
                    self.wait(.25)
        return reply

with subprocess.Popen([sys.argv[1]],stdin=subprocess.PIPE,stdout=subprocess.PIPE) as fw:
    c = Route(fw)
    try:
        observer.observe(c,"patrulla",None,lambda:c.now)
    except RuntimeError as exc:
        assert str(exc) == 'continuous patrol safety veto',str(exc)
    else:
        raise AssertionError("missing safety veto")
    assert c.tokens == [1,2,3,4], c.tokens
    assert observer.state(c.request)['mode'] == 0
    fw.stdin.close()
    assert fw.wait() == 0
    print("3 normal stops, 4 fresh tokens, terminal safety veto OK")
PY
PYTHONPATH="$robot/src/salus_control" python3 "$tmp/test.py" "$tmp/pipe"
