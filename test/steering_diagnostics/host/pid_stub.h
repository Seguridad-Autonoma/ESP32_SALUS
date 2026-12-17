#pragma once
#include "pid.h"
PidController::PidController() : kp_(6), ki_(6), kd_(0) {}
void PidController::setTunings(float kp, float ki, float kd) { kp_ = kp; ki_ = ki; kd_ = kd; }
void PidController::setTuningsContinuous(float kp, float ki, float kd, float) { setTunings(kp, ki, kd); }
