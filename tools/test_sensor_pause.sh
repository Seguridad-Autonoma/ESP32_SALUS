#!/usr/bin/env bash
# Optional host-only cross-repository replay. No serial device is opened.
set -eu
robot=$(realpath "${1:?pass the salus_robot checkout}")
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
host=test/steering_diagnostics/host
sed '/    for (unsigned i/,$d' "$host/observer_pipe.cpp" >"$tmp/test.cpp"
cat >>"$tmp/test.cpp" <<'EOF'

    for (unsigned i=1; i<=8; ++i) {
      unsigned t=now+30*i;
      if ((!faults && t>=8000) || (faults==1 && t>=69402)) {
        ++faults; settle=2; last=t;
        if(steeringObserve(false,0,0,0,t,2048,6,65535)) return 4;
      } else if (settle) {
        --settle; if (steeringObserve(false,0,0,0,t,4096,6)) return 5;
      } else {
        auto pwm=steeringObserve(true,234,2,11,t);
        if(pwm && last && t-last<1000) return 6;
        if(pwm && last && !resumed) {
          fprintf(stderr,"Resume %d after %u ms\n",faults,t-last);
          resumed=true;
        }
      }
      if(last==t) resumed=false;
    }
  }
  return faults==2 && resumed ? 0 : 7;
}
EOF
sed -i '/int main(.*) {/a\  int faults=0,settle=0; unsigned last=0; bool resumed=false;' "$tmp/test.cpp"
g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover -DSALUS_STEERING_REVISION=0xabc12345u -I"$host" -Iinclude src/steering_diagnostics.cpp "$tmp/test.cpp" -o "$tmp/pipe"
sed '/^with subprocess.Popen/,$d;s/37700eb8/abc12345/g' "$host/observer_pipe.py" > "$tmp/case.py"
cat >>"$tmp/case.py" <<'PY'
from salus_control.steering_recovery import SensorPause
from types import SimpleNamespace as M
class Test(PipeClient):
 def wait(self, duration):
  self.now+=duration
  while self.tick<=self.now:
   t=self.tick
   self.tick+=0.1
   for at,brakes in [(8,[0,1,4,9,8,1]),(69.402,[0,2,5,9,9,4])]:
    if at<=t<at+2:
     n=int((t-at)*10)
     self.sensor_pause.drive(t,M(ready=True,fresh=True,drive_enabled=True,estop=False,
        reverse_requested=False,control_source="PI",speed_valid=True,speed_mps_measured=1.3,
        steer_valid=n>0,brake_applied_pct=brakes[n] if n<len(brakes) else 0,
        steer_deg_measured=2,stamp=M(sec=0,nanosec=int(t*1e9))))
 def check_autonomous(self,*,start=False):
  if self.now>75:raise RuntimeError('end')
with subprocess.Popen([sys.argv[1]],stdin=subprocess.PIPE,stdout=subprocess.PIPE) as fw:
 c=Test(fw);c.sensor_pause=SensorPause();c.tick=1.;c.request(11)
 try: observer.observe(c,'patrulla',None,lambda:c.now)
 except RuntimeError as e: assert str(e)=='end',str(e)
 else:raise AssertionError()
 print(observer.state(c.request))
 fw.stdin.close()
 assert fw.wait()==0
PY
PYTHONPATH="$robot/src/salus_control" python3 "$tmp/case.py" "$tmp/pipe"
