#include "uart_snapshot_age.h"
#include <cassert>
#include "angle_guard.h"
#include <array>
#include <cmath>
#include "pid.h"
#include "steering_observer.h"
#include "steering_diagnostics.h"

#include "pid_stub.h"

uint8_t crc(const uint8_t* data) {
  uint8_t result = 0;
  for (int i = 0; i < 11; ++i) {
    result ^= data[i];
    for (int bit = 0; bit < 8; ++bit)
      result = (result & 128) ? (result << 1) ^ 49 : result << 1;
  }
  return result;
}

std::array<uint8_t, 12> exchange(uint8_t op, uint8_t id, uint32_t now,
                                  uint8_t a = 0, uint8_t b = 0, uint8_t c = 0, uint8_t seq = 0, uint8_t mode = 0, uint8_t code = 0,
                                  uint8_t ki = 0, uint8_t tag = 0) {
  uint8_t raw[12]{static_cast<uint8_t>(0x10 | op), id, 0, a, b, c, ki, seq, tag, mode, code};
  raw[11] = crc(raw);
  uint8_t wire[25]{0xF1};
  for (unsigned i = 0; i < sizeof(raw); ++i) {
    wire[1 + i * 2] = 0x60 | (raw[i] >> 4);
    wire[2 + i * 2] = 0x60 | (raw[i] & 15);
  }
  steeringDiagnosticRequest(wire, now);
  assert(steeringDiagnosticResponse(wire, now));
  assert(wire[0] == 0xF2);
  std::array<uint8_t, 12> reply{};
  for (unsigned i = 0; i < reply.size(); ++i)
    reply[i] = ((wire[1 + i * 2] & 15) << 4) | (wire[2 + i * 2] & 15);
  assert(reply[0] == raw[0] && reply[1] == id && reply[11] == crc(reply.data()));
  return reply;
}

int main() {
  PidController pid;
  steeringDiagnosticLoad(pid);
  assert(exchange(1, 1, 1000, 0)[3] == 0);
  PidRuntimeSnapshot sample{};
  sample.sensorValid = true;
  sample.targetDeg = 240;
  sample.measuredDeg = 241.5;
  sample.outputPercent = -12.34f;
  for (int i = 0; i < 67; ++i) steeringDiagnosticSample(sample, 7, 30000u * i);
  assert(exchange(2, 2, 1250)[3] == 0);
  for (int i = 0; i < 64; ++i) steeringDiagnosticSample(sample, -20, 30000u * (67+i));
  auto status = exchange(0, 3, 1500);
  assert(status[4] == 3 && status[5] == 128 && status[6] == 64);
  auto first = exchange(3, 4, 1750, 0);
  auto last = exchange(3, 5, 2000, 127);
  assert(first[3] == 4 && first[9] == 7 && last[3] == 131 && last[9] == 236);
  assert(exchange(6, 6, 2250, 0, 11, 10)[3] != 0);
  assert(exchange(6, 7, 2500, 0, 10, 10)[3] == 0);
  steeringDiagnosticTick(pid, true, false, 1, 2510);
  assert(std::fabs(pid.kp() - 6.6f) < 0.001f);
  // Duplicate transaction is acknowledged without reapplying or extending it.
  assert(exchange(6, 7, 2750, 0, 10, 10)[3] == 0);
  steeringDiagnosticTick(pid, true, false, 1, 4501);
  assert(pid.kp() == 6);
  assert(exchange(6, 8, 4750, 1, 10, 1)[3] == 0);
  steeringDiagnosticTick(pid, true, false, 1, 4760);
  assert(std::fabs(pid.ki() - 6.6f) < 0.001f);
  steeringDiagnosticTick(pid, true, false, 1, 5750);
  assert(pid.ki() == 6);
  assert(exchange(8, 9, 6000)[3] == 0);
  steeringDiagnosticPersist(false);
  assert(pid.ki() == 6);
  assert(exchange(8, 10, 6250)[3] == 0);
  steeringDiagnosticPersist(true);
  steeringDiagnosticTick(pid, false, true, 0, 6260);
  assert(std::fabs(pid.ki() - 6.6f) < 0.001f);
  assert(exchange(12, 11, 6500)[3] == 0);
  steeringDiagnosticTiming(199, false);
  steeringDiagnosticTiming(250, true);
  auto timing = exchange(12, 12, 6750, 1);
  assert(timing[4] == 2 && timing[6] == 1 && timing[8] == 250 && timing[10] == 2);

  // Observer is separate from both applied PWM and persisted gains.
  assert(!steeringObserverPending());
  auto state = exchange(13, 13, 7000);
  assert(state[4] == 0 && state[6] == 1 && state[10] == 4);
  assert(exchange(14, 14, 7250, 1, 0, 0, 1, 4)[3] == 1);
  assert(exchange(14, 15, 7500, 1, 0, 0, 1, 2)[3] == 0);
  assert(steeringObserverPending());
  for (int j = 0; j < 5; ++j) steeringObserve(true, 234, 2, 11, 7530 + 30*j);
  auto stats = exchange(13, 16, 7750, 1);
  assert(stats[6] == 5 && stats[8] == 2 && stats[10] == 41);
  assert(exchange(6, 17, 8000, 0, 10, 10)[3] == 2);
  assert(exchange(14, 18, 8250, 1, 0, 0, 1, 2)[3] == 1);
  assert(exchange(14, 19, 8500, 1, 0, 0, 2, 3)[4] == 3);
  assert(exchange(14, 19, 8750, 1, 0, 0, 2, 3)[3] == 0);
  steeringObserve(true, 234, 2, 11, 10500);
  assert(!steeringObserverPending());
  assert(exchange(14, 20, 10750, 1, 0, 0, 3, 2)[3] == 1);
  assert(exchange(14, 21, 11000, 2, 0, 0, 1, 1)[3] == 0);
  assert(exchange(15, 22, 11250)[4] == 0);
  assert(!steeringObserverPending());
  assert(exchange(14, 23, 11500, 2, 0, 0, 1, 1)[3] == 1);
  assert(exchange(14, 24, 11750, 3, 0, 0, 1, 1)[3] == 0);
  steeringObserve(false, 234, 2, 11, 11780, 1, 121);
  auto loss = steeringLastLoss();
  assert(loss.mode == 1 && loss.flags == 1 && loss.ageTicks == 121 && loss.timeMs == 11780);
  assert(!steeringObserverPending());
  assert(pid.kp() == 6 && std::fabs(pid.ki() - 6.6f) < 0.001f);

  assert(exchange(14, 25, 12000, 4, 0, 0, 1, 4, 220)[3] == 1);
  assert(exchange(14, 26, 12250, 4, 0, 0, 1, 4, 128)[4] == 4);
  for (int i = 0; i < 3; ++i)
    assert(steeringObserve(true, 234, 1.1, 11, 12260 + i * 30) == 0);
  assert(steeringObserve(true, 234, 1.1, 11, 12350) == 41);
  assert(steeringObserve(true, 234, 1.1, 11, 12380) == 41);
  assert(exchange(14, 26, 12500, 4, 0, 0, 1, 4, 128)[4] == 4);
  assert(steeringObserve(true, 234, 1.1, 11, 12650) == 0);
  assert(!steeringObserverPending());
  assert(exchange(14, 27, 12750, 4, 0, 0, 2, 4, 128)[3] == 1);
  assert(exchange(14, 28, 13000, 5, 0, 0, 1, 4, 219)[4] == 4);
  for (int i = 0; i < 5; ++i)
    assert(steeringObserve(true, 234, -1.2, -11, 13010 + i * 30) == 0);
  assert(steeringObserve(true, 234, -2, 11, 13160) == 0);
  assert(steeringObserve(true, 234, -2, -11, 13190) == -40);
  assert(exchange(15, 29, 13250)[4] == 0);
  assert(steeringObserve(true, 234, -2, -11, 13280) == 0);
  assert(!steeringObserverPending());
  assert(pid.kp() == 6 && std::fabs(pid.ki() - 6.6f) < 0.001f);

  SteeringObserver lease;
  lease.token = 41;
  assert(!lease.configure(41, 1, 4, 0, 255));
  assert(lease.configure(41, 1, 4, 10, 128));
  for (int i = 1; i <= 4; ++i) lease.observe(300, 200, 10, 10 + i*30);
  assert(lease.proposed == 41);
  assert(lease.configure(41, 2, 4, 290, 255));
  for (int i = 1; i <= 8; ++i) {
    lease.observe(300, 200, 10, 290 + i*30);
    assert(lease.proposed == 0);
  }
  assert(lease.configure(41, 3, 4, 570, 128));
  assert(lease.started == 10);
  for (int i = 1; i <= 4; ++i) lease.observe(300, 200, 10, 570 + i*30);
  assert(lease.proposed == 41);
  assert(lease.configure(41, 4, 4, 850, 255));
  assert(!lease.configure(41, 5, 4, 1250, 128));
  assert(!lease.mode);
  assert(lease.configure(42, 1, 4, 1300, 128));
  assert(lease.configure(42, 2, 4, 1580, 255));
  lease.stop(SteeringObserver::Stopped);
  assert(!lease.configure(42, 3, 4, 1860, 128));

  SteeringObserver o;
  o.token = 42;
  const uint32_t t = UINT32_MAX - 200;
  assert(o.configure(42, 1, 2, t));
  for (uint16_t j = 1; j < 60; ++j)
    assert(o.configure(42, j + 1, 2, t + j*1000u));
  o.expire(t + 60000u);
  assert(o.mode == 0 && o.reason == SteeringObserver::Timeout);
  assert(!o.configure(42, 1, 2, 0));

  // Force a frame published by RX one tick after the PID sampled its wake time.
  struct Snapshot { bool hasFrame; uint32_t lastFrameTick; } snapshot{};
  uint32_t age = 0, clock = 8488;
  const auto wake = clock;
  auto receive = [&](Snapshot& frame) {
    frame = {true, ++clock};
    return true;
  };
  assert(readFreshUart(snapshot, age, 120u, receive, [&]{ return clock; }));
  assert(age == 0 && wake - snapshot.lastFrameTick == UINT32_MAX);
  auto keep = [](Snapshot&){ return true; };
  snapshot.lastFrameTick = UINT32_MAX - 90;
  assert(readFreshUart(snapshot, age, 120u, keep, []{ return 29u; }) && age == 120);
  assert(!readFreshUart(snapshot, age, 120u, keep, []{ return 30u; }) && age == 121);
  snapshot.hasFrame = false;
  assert(!readFreshUart(snapshot, age, 120u, keep, []{ return 0u; }));

  SteeringObserver patrol;
  patrol.token = UINT32_MAX;
  assert(!patrol.configure(patrol.token, 1, 5, t, 255));
  assert(patrol.configure(patrol.token, 1, 5, t, 128));
  assert(!patrol.configure(patrol.token, 2, 4, t, 128));
  assert(!patrol.configure(patrol.token, 3, 5, t, 128));
  for (uint32_t i = 2; i <= 70000; ++i) {
    uint32_t ms = t + (i - 1) * 280u;
    assert(patrol.configure(patrol.token, patrol.sequence + 1, 5, ms, 128));
    patrol.observe(0, 200, 8, ms);
    if (i == UINT16_MAX) {
      assert(patrol.token == 1 && patrol.sequence == 0);
      assert(!patrol.configure(UINT32_MAX, 1, 5, ms, 128));
    }
  }
  assert(patrol.samples == UINT16_MAX && patrol.actuating());
  uint32_t lastRenewal = patrol.renewed;
  assert(!patrol.configure(1, patrol.sequence, 5, lastRenewal + 399, 128));
  patrol.expire(lastRenewal + 399);
  assert(patrol.mode == 5);
  patrol.expire(lastRenewal + 400);
  assert(!patrol.mode && !patrol.proposed && patrol.reason == SteeringObserver::Timeout);
  assert(!patrol.configure(1, 1, 5, lastRenewal + 401, 128));
  SteeringObserver test;
  test.token = 2;
  assert(test.configure(2, 1, 4, 0, 128));
  assert(!test.configure(2, 2, 5, 10, 128));
  for (uint16_t i = 2; i <= 200; ++i)
    assert(test.configure(2, i, 4, (i - 1)*300u, 128));
  test.expire(60000);
  assert(!test.mode);

  struct Bus {
    int count = 2, index = 0;
    void beginTransmission(int a) { assert(a == 0x36); }
    int write(int reg) { assert(reg == 0x0e); return 1; }
    int endTransmission(bool stop) { assert(!stop); return 0; }
    int requestFrom(int a, int n) { assert(a == 0x36 && n == 2); return count; }
    int read() { return index++ ? 0 : 8; }
  } bus;
  assert(readAngleWord(bus, 0x36, 14) == 2048 && bus.index == 2);
  bus.count = 1;
  AngleError error;
  assert(readAngleWord(bus, 0x36, 14, &error) == 0xffff && bus.index == 2);
  assert(error == AngleError::ShortRead);
  struct LostByte : Bus { int read() { return -1; } } lost;
  assert(readAngleWord(lost, 0x36, 14, &error) == 0xffff);
  assert(error == AngleError::MissingByte);
  struct BadWord : Bus { int read() { return 255; } } badWord;
  assert(readAngleWord(badWord, 0x36, 14, &error) == 0xffff);
  assert(error == AngleError::InvalidWord);
  for (unsigned n = 0; n <= 65535; ++n) {
    AngleGuard g;
    assert((g.sample(n) == AngleGuard::Good) == (n < 4096));
  }
  AngleGuard guard;
  assert(guard.sample(4095) == AngleGuard::Good);
  assert(guard.sample(0) == AngleGuard::Good);
  guard = {};
  assert(guard.sample(0x7ff) == AngleGuard::Good);
  assert(guard.sample(0x700) == AngleGuard::Fault);
  assert(guard.sample(0x800) == AngleGuard::Settling);
  assert(guard.sample(0x801) == AngleGuard::Settling);
  assert(guard.sample(0x800) == AngleGuard::Good);
  assert(guard.sample(0x1800) == AngleGuard::Fault);

  assert(exchange(14, 30, 13500, 6, 0, 0, 1, 5, 128)[4] == 5);
  for (int i = 0; i < 5; ++i) steeringObserve(true, 234, 2, 11, 13510 + i*30);
  assert(!steeringObserve(false, 0, 0, 0, 13660, 2048, 3, 0x1800));
  assert(steeringLastLoss().raw == 0x1800 && steeringObserverPending());
  for (int i = 0; i < 2; ++i)
    assert(!steeringObserve(false, 0, 0, 0, 13690+i*30, 4096, 3));
  for (int i = 0; i < 5; ++i)
    assert(!steeringObserve(true, 234, 2, 11, 13750+i*30));
  assert(exchange(14, 31, 13880, 6, 0, 0, 2, 5, 128)[4] == 5);
  for (int i = 0; i < 3; ++i)
    assert(!steeringObserve(true, 234, 2, 11, 13900+i*30));
  assert(steeringObserve(true, 234, 2, 11, 13990) == 41);
  assert(!steeringObserve(false, 0, 0, 0, 14020, 2048, 3, 0x1800));
  assert(!steeringObserverPending());
  uint8_t key = 7;
  for (int flag : {1, 2, 4, 8, 16, 32, 64, 1024, 8192, 0}) {
    uint32_t now = 14500 + key*500;
    assert(exchange(14, 32+key, now, key, 0, 0, 1, 5, 128)[4] == 5);
    assert(!steeringObserve(false, 0, 0, 0, now+30, 2048|flag, 3, flag ? 0x1800 : 0xffff));
    assert(!steeringObserverPending());
    ++key;
  }
  assert(exchange(14, 60, 26000, key, 0, 0, 1, 5, 254)[4] == 5);
  for (int i=1; i<=3; ++i) assert(!steeringObserve(true,234,2,11,26000+i*30));
  assert(exchange(14, 80, 26100, key, 0, 0, 2, 5, 255)[4] == 5);
  for (int i=4; i<=7; ++i) assert(!steeringObserve(true,234,2,11,26000+i*30));
  assert(exchange(14, 61, 26260, key, 0, 0, 3, 5, 128)[4] == 5);
  assert(!steeringObserve(false,0,0,0,26300,2048,3,0xffff));
  assert(steeringObserverPending());
  for (int i=1; i<=2; ++i) assert(!steeringObserve(false,0,0,0,26300+i*30,4096,3));
  for (int j=0; j<4; ++j) {
    for (int i=0; i<5; ++i)
      assert(!steeringObserve(true,234,2,11,26390+260*j+24*i));
    assert(exchange(14, 62+j, 26520+260*j, key, 0, 0, 4+j, 5, 128)[4] == 5);
  }
  for (int i=1;i<=3;++i) assert(!steeringObserve(true,234,2,11,27300+30*i));
  assert(steeringObserve(true,234,2,11,27420)==41);
  assert(!steeringObserve(false,0,0,0,27450,2048,3,0xffff));
  assert(!steeringObserverPending());
  ++key;
  for (int mask : {16, 17, 18, 20, 24, 48, 80, 1040, 2064, 4112, 16400}) {
    auto t = 30000u + unsigned(key)*600;
    assert(exchange(14, 100+key, t, key, 0, 0, 1, 5, 253)[4] == 5);
    assert(!steeringObserve(false,234,2,0,t+30,mask,3));
    auto stopped = exchange(13, 150+key, t+300);
    assert(!stopped[4] && stopped[5] == (mask == 16 ? 5 : 4));
    assert(stopped[6] == ++key);
  }
  SteeringObserver opt;
  opt.token = 51;
  assert(!opt.configure(51,1,4,0,254));
  assert(opt.configure(51,1,5,0,254));
  assert(!opt.configure(51,2,5,30,254));
  opt.sensorFault(50);
  opt.observe(100,200,10,150);
  assert(!opt.configure(51,2,5,400,128));
  assert(!opt.mode && !opt.recoverSensor);
  SteeringObserver held;
  held.token = 50;
  assert(held.configure(50, 1, 5, 0, 128));
  held.sensorFault(100);
  assert(held.configure(50, 2, 5, 110, 128) && held.sensorHold);
  held.observe(100, 200, 10, 200);
  assert(held.configure(50, 3, 5, 300, 255) && held.sensorHold);
  assert(!held.configure(50, 4, 5, 700, 128));
  assert(!held.mode && held.reason == SteeringObserver::Timeout);

  // Exercise trial selector 2 against a non-default baseline after legacy Save.
  auto pair = [](uint8_t id, uint32_t t, int kp, int ki, int seconds = 10) {
    return exchange(6, id, t, 2, kp, seconds, 'P', 0, 0, ki, 'I')[3];
  };
  assert(exchange(6, 201, 60000, 2, 5, 10)[3] == 1);
  assert(pair(202, 60300, 11, 5) == 1);
  assert(pair(203, 60600, 5, -11) == 1);
  assert(pair(204, 60900, 0, 0) == 1);
  assert(pair(205, 61200, 5, 5, 61) == 1);
  assert(pair(206, 61500, 10, -10) == 0);
  assert(pid.kp() == 6);
  steeringDiagnosticTick(pid, true, false, 1, 61530);
  assert(std::fabs(pid.kp()-6.6f)<.001f && std::fabs(pid.ki()-5.94f)<.001f);
  assert(pair(207, 61800, 10, 10) == 2);
  assert(exchange(9, 208, 62100)[3] == 0);
  steeringDiagnosticTick(pid, true, false, 1, 63999);
  assert(pid.kp()>6);
  steeringDiagnosticTick(pid, true, false, 1, 64100);
  assert(pid.kp()==6 && std::fabs(pid.ki()-6.6f)<.001f);
  assert(exchange(8, 209, 64500)[3] == 3);
  assert(pair(210, 64800, 10, 10) == 0);
  steeringDiagnosticTick(pid, true, false, 1, 64830);
  assert(exchange(7, 211, 65100)[3] == 0);
  steeringDiagnosticTick(pid, true, false, 1, 65130);
  assert(pid.kp()==6 && std::fabs(pid.ki()-6.6f)<.001f);
  assert(pair(212, 65400, 10, 10) == 0);
  steeringDiagnosticTick(pid, true, false, 1, 65430);
  steeringDiagnosticTick(pid, false, false, 1, 65460);
  assert(pid.kp()==6 && std::fabs(pid.ki()-6.6f)<.001f);
  assert(pair(213, 66000, -10, -10, 1) == 0);
  steeringDiagnosticTick(pid, true, false, 1, 66030);
  assert(pid.kp()<6);
  steeringDiagnosticTick(pid, true, false, 1, 67000);
  assert(pid.kp()==6 && std::fabs(pid.ki()-6.6f)<.001f);

  auto detail = exchange(3, 214, 67300, 128, 'D', 'T');
  assert(detail[3] == 4 && detail[4] == 0);
  assert(detail[5] == 0x90 && detail[6] == 0x5f && detail[7] == 1 && !detail[8]);
  assert(detail[9] == 0x2e && detail[10] == 0xfb);
  assert(exchange(3, 215, 67600, 128)[10] == 0x80);
  auto request = [](uint8_t id, uint32_t t, int selector, int kp, int ki, int seconds=0) {
    return exchange(6, id, t, selector, kp, kp>>8, ki>>8, 'P', 'A', ki, seconds)[3];
  };
  assert(request(216, 67900, 3, 539, 600, 10)==1);
  assert(request(217, 68200, 3, 600, 1001, 10)==1);
  assert(request(218, 68500, 3, 600, 600, 61)==1);
  assert(request(219, 68800, 3, 888, 900, 1)==0);
  steeringDiagnosticTick(pid, true, false, 0, 68830);
  assert(std::fabs(pid.kp()-8.88f)<.001f && pid.ki()==9);
  assert(request(220, 69100, 4, 888, 900)==2);
  steeringDiagnosticTick(pid, true, false, 0, 69800);
  assert(pid.kp()==6 && std::fabs(pid.ki()-6.6f)<.001f);
  assert(exchange(8, 221, 71100)[3]==3);
  assert(request(222, 71400, 4, 900, 900)==3);
  assert(request(223, 71700, 4, 888, 900)==0);
  steeringDiagnosticPersist(false);
  assert(!steeringDiagnosticPersistencePending() && pid.kp()==6);
  assert(request(224, 72000, 4, 888, 900)==0);
  steeringDiagnosticPersist(true);
  steeringDiagnosticTick(pid, false, true, 0, 72030);
  assert(std::fabs(pid.kp()-8.88f)<.001f && pid.ki()==9);
  PidController reboot;
  steeringDiagnosticLoad(reboot);
  assert(std::fabs(reboot.kp()-8.88f)<.001f && reboot.ki()==9);
  auto nv = exchange(5, 225, 72300, 'N', 'V');
  assert(nv[10]=='N' && nv[4]==0x78 && nv[5]==3);
  assert(request(226, 72600, 5, 888, 900)==1);
  assert(request(227, 72900, 5, 600, 600)==0);
  steeringDiagnosticPersist(true);
  steeringDiagnosticTick(reboot, false, true, 0, 72930);
  steeringDiagnosticLoad(reboot);
  assert(reboot.kp()==6 && reboot.ki()==6);
  assert(request(228, 73200, 3, 1000, 0, 20)==0);
  steeringDiagnosticTick(reboot, true, false, 0, 73230);
  assert(reboot.kp()==10 && reboot.ki()==0);
  steeringDiagnosticTick(reboot, false, false, 0, 73260);
  assert(reboot.kp()==6 && reboot.ki()==6);
  assert(exchange(6, 229, 73500, 3, 88, 2)[3]==1);
  assert(request(230, 73800, 4, 1000, 0)==3);
  assert(request(231, 74100, 3, 900, 900, 20)==0);
  steeringDiagnosticTick(reboot, true, false, 0, 74130);
  steeringDiagnosticTick(reboot, true, false, 0, 76100);
  assert(request(232, 76400, 4, 900, 900)==3);
  assert(reboot.kp()==6 && reboot.ki()==6);
}
