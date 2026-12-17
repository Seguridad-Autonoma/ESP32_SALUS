#include "steering_observer.h"
#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>

// Replay muestras.csv on the host. Never sends commands.
int main() {
  SteeringObserver observers[3]{};
  for (unsigned i = 0; i < 3; ++i) {
    observers[i].token = 1;
    if (!observers[i].configure(1, 1, i+1, 0)) return 1;
  }
  std::string line;
  std::getline(std::cin, line);
  unsigned cycle = 0;
  while (std::getline(std::cin, line)) {
    double time, target, angle, error;
    int pwm;
    if (std::sscanf(line.c_str(), "%lf,%lf,%lf,%d,%lf", &time, &target, &angle, &pwm, &error) != 5)
      return 2;
    for (unsigned i = 0; i < 3; ++i) {
      auto& o = observers[i];
      if (cycle && cycle % 30 == 0 &&
          !o.configure(1, cycle/30+1, i+1, cycle*30)) return 3;
      o.observe(std::lround((angle-180)*100), std::lround(error*100), pwm, cycle*30);
    }
    ++cycle;
  }
  if (!cycle) return 4;
  for (auto& o : observers)
    std::cout << unsigned(o.mode) << "," << o.samples << "," << o.proposals << "\n";
}
