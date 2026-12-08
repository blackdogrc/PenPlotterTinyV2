/******
**.  TINYPenPlotter V2
*/
#include "Motion.h"
#include "Config.h"
#include <Preferences.h>
#include <AccelStepper.h>
#include <ESP32Servo.h>
#include <math.h>
#include "Debugger.h"

#if MOTOR_TYPE == MOTOR_TYPE_28BYJ48
static AccelStepper xMotor(
  AccelStepper::FULL4WIRE,
  X_IN1_PIN, X_IN3_PIN, X_IN2_PIN, X_IN4_PIN);

static AccelStepper yMotor(AccelStepper::FULL4WIRE,
                           Y_IN1_PIN, Y_IN3_PIN, Y_IN2_PIN, Y_IN4_PIN);
#else
static AccelStepper xMotor(
  AccelStepper::DRIVER, X_STEP_PIN, X_DIR_PIN);

static AccelStepper yMotor(
  AccelStepper::DRIVER, Y_STEP_PIN, Y_DIR_PIN);
#endif
static Servo penServo;
uint32_t moveStartedMs;


void Motion::begin() {
  pinMode(X_MIN_PIN, INPUT_PULLUP);
  pinMode(Y_MIN_PIN, INPUT_PULLUP);
  Preferences preferences;
  if (preferences.begin("fergoplotter", true)) {
    const float savedXRate =
      preferences.getFloat("x_rate", MAX_FEED_MM_MIN);
    const float savedYRate =
      preferences.getFloat("y_rate", MAX_FEED_MM_MIN);
    const float savedHomeRate =
      preferences.getFloat("home_rate", homingSeekRateMmMin_);

    const float savedX = preferences.getFloat("x_steps", X_STEPS_PER_MM);
    const float savedY = preferences.getFloat("y_steps", Y_STEPS_PER_MM);
    const bool savedXEndstop = preferences.getBool("x_endstop_low", X_ENDSTOP_ACTIVE_LOW_DEFAULT);
    const bool savedYEndstop = preferences.getBool("y_endstop_low", Y_ENDSTOP_ACTIVE_LOW_DEFAULT);

    preferences.end();
    xEndstopActiveLow_ = savedXEndstop;
    yEndstopActiveLow_ = savedYEndstop;

    if (isfinite(savedX) && savedX >= 1.0f && savedX <= 2000.0f) {
      xStepsPerMm_ = savedX;
    }
    if (isfinite(savedY) && savedY >= 1.0f && savedY <= 2000.0f) {
      yStepsPerMm_ = savedY;
    }
    xMotor.setCurrentPosition(0);
    yMotor.setCurrentPosition(0);
    lastPlannedXmm_ = xMm_;
    lastPlannedYmm_ = yMm_;
  }


  //xMotor.setMaxSpeed(3000);
  setMaxSpeed(xMotor, "X", MAX_FEED_MM_MIN);
  setMaxSpeed(yMotor, "Y", MAX_FEED_MM_MIN);


  penServo.setPeriodHertz(50);
  penServo.attach(SERVO_PIN, 500, 2500);
  pen(true);  // Pen up
}

void Motion::setMaxSpeed(AccelStepper& motor, String axis, int max) {
  Debugger::log(String("Setting maxSpeed for motor ") + axis + " to " + String(max));
  motor.setMaxSpeed(max);
}
static bool canBlendStraightThrough(
    const Motion::PlannedMove& current,
    const Motion::PlannedMove& next)
{
  const double ax = current.xMm - current.startXmm;
  const double ay = current.yMm - current.startYmm;
  const double bx = next.xMm - next.startXmm;
  const double by = next.yMm - next.startYmm;

  const double aLength = hypot(ax, ay);
  const double bLength = hypot(bx, by);

  if (aLength < 1e-6 || bLength < 1e-6) return false;

  // Require the queued segment to start at the current endpoint.
  if (hypot(next.startXmm - current.xMm,
            next.startYmm - current.yMm) > 0.01) {
    return false;
  }

  // Require same feed, same direction, and collinearity.
  if (fabsf(current.feedMmMin - next.feedMmMin) > 0.01f) {
    return false;
  }

  const double dot = ax * bx + ay * by;
  const double cross = ax * by - ay * bx;

  return dot > 0.0 &&
         fabs(cross) <= 1e-4 * aLength * bLength;
}


void Motion::service() {
    if (arcActive_) {
    if (!movePaused_) serviceArc();
    return;
  }
  if (movePaused_) return;
  if (!busy_) {
    PlannedMove move;
    if (popPlannedMove(move)) {
       moveStartedMs_ = millis();  // start timing this planner run
      if (moveTo(move.xMm, move.yMm, move.feedMmMin)) {
        activeMove_ = move;
        activeMoveValid_ = true;
      }
    }
    return;
  }

  xMotor.run();
  yMotor.run();

  // Extend the active target through any same-direction, same-feed,
  // collinear queued moves. The motors remain on the same straight line.
  while (activeMoveValid_) {
    PlannedMove next;
    if (!peekPlannedMove(next) ||
        !canBlendStraightThrough(activeMove_, next)) {
      break;
    }

    // moveTo() retargets the motors while they are moving.
    if (!moveTo(next.xMm, next.yMm, next.feedMmMin)) {
      break;
    }

    PlannedMove discarded;
    if (!popPlannedMove(discarded)) {
      break;
    }

    activeMove_ = next;
  }

  if (xMotor.distanceToGo() == 0 &&
      yMotor.distanceToGo() == 0) {
    busy_ = false;
    activeMoveValid_ = false;

    xMm_ = X_MOTOR_DIRECTION *
           xMotor.currentPosition() / xStepsPerMm_;
    yMm_ = Y_MOTOR_DIRECTION *
           yMotor.currentPosition() / yStepsPerMm_;

    const uint32_t elapsedMs = millis() - moveStartedMs_;
    Debugger::log(
      String("[") + String(millis()) +
      " ms] Motion complete: elapsed=" + String(elapsedMs) +
      " ms X steps=" + String(xMotor.currentPosition()) +
      " Y steps=" + String(yMotor.currentPosition()));
  }
}


bool Motion::moveTo(float xMm, float yMm, float feedMmMin) {

  if (!isfinite(xMm) || !isfinite(yMm)) {
    Debugger::log("moveTo rejected: X or Y position is not finite");
    return false;
  }

  if (!isfinite(feedMmMin) || feedMmMin <= 0.0f) {
    Debugger::log(String("moveTo rejected: invalid feed ") + String(feedMmMin));
    return false;
  }

  if (!isfinite(xStepsPerMm_) || xStepsPerMm_ <= 0.0f || !isfinite(yStepsPerMm_) || yStepsPerMm_ <= 0.0f) {
    Debugger::log("moveTo rejected: invalid steps/mm configuration");
    return false;
  }

  if (!isfinite(MAX_ACCELERATION_MM_S2) || MAX_ACCELERATION_MM_S2 <= 0.0f) {
    Debugger::log("moveTo rejected: invalid path acceleration configuration");
    return false;
  }

  if (feedMmMin > MAX_FEED_MM_MIN) {
    Debugger::log(
      "Feed WAS " + String(feedMmMin) + " but capped at MAX_FEED_MM_MIN=" + String(MAX_FEED_MM_MIN));
    feedMmMin = MAX_FEED_MM_MIN;
  }

  const long xt = X_MOTOR_DIRECTION * lroundf(xMm * xStepsPerMm_);
  const long yt = Y_MOTOR_DIRECTION * lroundf(yMm * yStepsPerMm_);

  const double dx =  (static_cast<double>(xt) - xMotor.currentPosition()) / xStepsPerMm_;
  const double dy =  (static_cast<double>(yt) - yMotor.currentPosition()) / yStepsPerMm_;
  const double distance = hypot(dx, dy);

  if (!isfinite(distance)) {
    Debugger::log("moveTo rejected: calculated distance is not finite");
    return false;
  }

  if (distance < 0.001) {
    Debugger::log("moveTo accepted as no-op: target is already reached");
    xMm_ = xMm;
    yMm_ = yMm;
    return true;
  }

  const float ux = static_cast<float>(fabs(dx / distance));
  const float uy = static_cast<float>(fabs(dy / distance));

  float limitedFeed = min(feedMmMin, MAX_FEED_MM_MIN);

  if (ux > 0.0f) {
    limitedFeed = min(limitedFeed, xMaxRateMmMin_ / ux);
  }
  if (uy > 0.0f) {
    limitedFeed = min(limitedFeed, yMaxRateMmMin_ / uy);
  }

  if (!isfinite(limitedFeed) || limitedFeed <= 0.0f) {
    Debugger::log("moveTo rejected: effective feed is invalid");
    return false;
  }

  const float feed = limitedFeed / 60.0f;  // mm/s

  const float xSpeed = ux * feed * xStepsPerMm_;  // steps/s
  const float ySpeed = uy * feed * yStepsPerMm_;  // steps/s

  const float pathAcceleration = MAX_ACCELERATION_MM_S2;  // mm/s^2
  const float xAcceleration =
    ux * pathAcceleration * xStepsPerMm_;  // steps/s^2
  const float yAcceleration =
    uy * pathAcceleration * yStepsPerMm_;  // steps/s^2

  Debugger::log(
    String("[") + String(moveStartedMs) + " ms] moveTo start: target X=" + String(xMm, 3) + " Y=" + String(yMm, 3) + " distance=" + String(static_cast<float>(distance), 3) + " mm requested F=" + String(feedMmMin, 1) + " effective F=" + String(limitedFeed, 1) + " mm/min Xspeed=" + String(xSpeed, 1) + " Yspeed=" + String(ySpeed, 1) + " steps/s");

  if (ux > 0.0f) {
    setMaxSpeed(xMotor, "X", xSpeed);
    xMotor.setAcceleration(xAcceleration);
  }

  if (uy > 0.0f) {
    setMaxSpeed(yMotor, "Y", ySpeed);
    yMotor.setAcceleration(yAcceleration);
  }

  xMotor.moveTo(xt);
  yMotor.moveTo(yt);
  busy_ = true;

  Debugger::log("moveTo accepted: motor targets set; busy=true");
  return true;
}
bool Motion::plannerEmpty() const {
  return plannerCount_ == 0;
}

void Motion::clearPlanner() {
  plannerHead_ = 0;
  plannerTail_ = 0;
  plannerCount_ = 0;

  lastPlannedXmm_ = xMm_;
  lastPlannedYmm_ = yMm_;
}


bool Motion::plannerFull() const {
  return plannerCount_ >= PLANNER_CAPACITY;
}
static bool canMergeCollinear(
    float ax, float ay,
    float bx, float by,
    float cx, float cy,
    float maxDeviationMm)
{
  const double abx = bx - ax;
  const double aby = by - ay;
  const double bcx = cx - bx;
  const double bcy = cy - by;

  const double abLen = hypot(abx, aby);
  const double bcLen = hypot(bcx, bcy);

  if (abLen < 1e-6 || bcLen < 1e-6) return false;

  // Reject reversal or a near-180-degree turn.
  if (abx * bcx + aby * bcy <= 0.0) return false;

  // Perpendicular distance from B to the infinite line A-C.
  const double acx = cx - ax;
  const double acy = cy - ay;
  const double acLen = hypot(acx, acy);

  if (acLen < 1e-6) return false;

  const double deviation =
      fabs(acx * (ay - by) - (ax - bx) * acy) / acLen;

  return deviation <= maxDeviationMm;
}

bool Motion::enqueuePlannedMove(
    float xMm, float yMm, float feedMmMin)
{
  if (!isfinite(xMm) || !isfinite(yMm) ||
      !isfinite(feedMmMin) || feedMmMin <= 0.0f) {
    Debugger::log("Planner rejected move: invalid position or feed");
    return false;
  }

  const float startX = lastPlannedXmm_;
  const float startY = lastPlannedYmm_;

  // Only merge with a move that is still pending in the planner.
  if (plannerCount_ > 0) {
    const int tailIndex =
        (plannerHead_ + PLANNER_CAPACITY - 1) % PLANNER_CAPACITY;
    PlannedMove& tail = planner_[tailIndex];

    // const bool sameFeed =
    //     fabsf(tail.feedMmMin - feedMmMin) < 0.01f;

    // if (sameFeed &&
    //     canMergeCollinear(
    //         tail.startXmm, tail.startYmm,
    //         tail.xMm, tail.yMm,
    //         xMm, yMm,
    //         collinearToleranceMm_)) {
    //   tail.xMm = xMm;
    //   tail.yMm = yMm;
    //   lastPlannedXmm_ = xMm;
    //   lastPlannedYmm_ = yMm;
    //   return true;
    // }
  }

  if (plannerFull()) {
    return false;
  }

  planner_[plannerHead_] = {
    startX, startY, xMm, yMm, feedMmMin
  };

  plannerHead_ = (plannerHead_ + 1) % PLANNER_CAPACITY;
  ++plannerCount_;

  lastPlannedXmm_ = xMm;
  lastPlannedYmm_ = yMm;
  return true;
}




bool Motion::peekPlannedMove(PlannedMove& move) const {
  if (plannerEmpty()) {
    return false;
  }

  move = planner_[plannerTail_];
  return true;
}

bool Motion::popPlannedMove(PlannedMove& move) {
  if (plannerEmpty()) {
    return false;
  }

  move = planner_[plannerTail_];
  plannerTail_ = (plannerTail_ + 1) % PLANNER_CAPACITY;
  --plannerCount_;
  return true;
}



bool Motion::switchPressed(int pin) {
  const int value = digitalRead(pin);
  const bool activeLow = (pin == X_MIN_PIN)
                           ? xEndstopActiveLow_
                           : yEndstopActiveLow_;

  return activeLow ? value == LOW : value == HIGH;
}

bool Motion::home() {
  if (busy_) return false;

const float xHomeSpeed = homingSeekRateMmMin_ / 60.0f * xStepsPerMm_;
const float yHomeSpeed = homingSeekRateMmMin_ / 60.0f * yStepsPerMm_;

xMotor.setMaxSpeed(xHomeSpeed);
xMotor.setAcceleration(MAX_ACCELERATION_MM_S2 * xStepsPerMm_);

yMotor.setMaxSpeed(yHomeSpeed);
yMotor.setAcceleration(MAX_ACCELERATION_MM_S2 * yStepsPerMm_);
  //run the motor in the negative until we hit the switch or run out of space.
  /*
   * X AXIS.
  */
  long traveled = 0;
  while (traveled < HOMING_MAX_SEEK_STEPS_X && !switchPressed(X_MIN_PIN)) {
    long start = xMotor.currentPosition();
    xMotor.move(-X_MOTOR_DIRECTION * HOMING_CHUNK_SIZE);

    //run the motor a small chunk.
    while (xMotor.distanceToGo() != 0 && !switchPressed(X_MIN_PIN)) {
      xMotor.run();
      yield();
    }

    if (switchPressed(X_MIN_PIN)) break;

    traveled += labs(xMotor.currentPosition() - start);
  }

  //move away from the stop
  xMotor.setCurrentPosition(0);
  xMotor.moveTo(X_MOTOR_DIRECTION * lroundf(HOME_BACKOFF_MM * xStepsPerMm_));

  while (xMotor.distanceToGo() != 0) {
    xMotor.run();
    yield();
  }

  xMotor.setCurrentPosition(0);



  /*
   * Y motor home
  */
  traveled = 0;
  while (traveled < HOMING_MAX_SEEK_STEPS_Y && !switchPressed(Y_MIN_PIN)) {
    long start = yMotor.currentPosition();
    yMotor.move(-Y_MOTOR_DIRECTION * HOMING_CHUNK_SIZE);
    //run the motor a small chunk.
    while (yMotor.distanceToGo() != 0 && !switchPressed(Y_MIN_PIN)) {
      yMotor.run();
      yield();
    }

    if (switchPressed(Y_MIN_PIN)) break;

    traveled += labs(yMotor.currentPosition() - start);
  }

  //move away from the stop
  yMotor.setCurrentPosition(0);
  yMotor.moveTo(lroundf(HOME_BACKOFF_MM * yStepsPerMm_));

  while (yMotor.distanceToGo() != 0) {
    yMotor.run();
    yield();
  }

  yMotor.setCurrentPosition(0);

  xMm_ = yMm_ = 0;
  return true;
}

void Motion::setPosition(float xMm, float yMm) {
  if (busy_) {
    Debugger::log("setPosition rejected: motion is busy");
    return;
  }
  long pos = X_MOTOR_DIRECTION * lroundf(xMm * xStepsPerMm_);

  Debugger::log(String("setCurrentPosition X=") + String(pos));
  xMotor.setCurrentPosition(pos);

  pos = Y_MOTOR_DIRECTION * lroundf(yMm * yStepsPerMm_);
  Debugger::log(String("setCurrentPosition Y=") + String(pos));
  yMotor.setCurrentPosition(pos);

  xMm_ = xMm;
  yMm_ = yMm;
}

void Motion::pen(bool up) {
  const int pulse = up ? PEN_UP_US : PEN_DOWN_US;
  penServo.writeMicroseconds(pulse);
  penUp_ = up;
}

void Motion::stop() {
  clearPlanner();
  penUpBeforeStop_ = penUp_;  // capture the state before raising the pen

  xMotor.setCurrentPosition(xMotor.currentPosition());
  yMotor.setCurrentPosition(yMotor.currentPosition());
  xMm_ = X_MOTOR_DIRECTION * xMotor.currentPosition() / xStepsPerMm_;
  yMm_ = Y_MOTOR_DIRECTION * yMotor.currentPosition() / yStepsPerMm_;
  busy_ = false;
  movePaused_ = false;
  arcActive_ = false;
  pen(true);  // stop still safely raises the physical pen
}

void Motion::pause() {
  if (movePaused_) return;

  if (arcActive_) {
    // service() will stop advancing the arc while this is true.
    movePaused_ = true;
    return;
  }

  pausedMoveValid_ = busy_;

  if (pausedMoveValid_) {
    pausedXTarget_ = xMotor.targetPosition();
    pausedYTarget_ = yMotor.targetPosition();

    // Stop at the current step positions, retaining the original targets.
    xMotor.setCurrentPosition(xMotor.currentPosition());
    yMotor.setCurrentPosition(yMotor.currentPosition());

    xMm_ = X_MOTOR_DIRECTION *
           xMotor.currentPosition() / xStepsPerMm_;
    yMm_ = Y_MOTOR_DIRECTION *
           yMotor.currentPosition() / yStepsPerMm_;

    busy_ = false;
  }

  // Also pause if there is no active move, so queued moves cannot start.
  movePaused_ = true;
}

void Motion::resume() {
  if (!movePaused_) return;

  if (arcActive_) {
    // Exclude time spent paused from the next arc-profile update.
    arcLastUpdateUs_ = micros();
    movePaused_ = false;
    return;
  }

  if (pausedMoveValid_) {
    moveStartedMs_ = millis();

    // Use the targets saved by pause(); do not reread targetPosition().
    xMotor.moveTo(pausedXTarget_);
    yMotor.moveTo(pausedYTarget_);
    busy_ = true;
  }

  pausedMoveValid_ = false;
  movePaused_ = false;
}



bool Motion::setStepsPerMm(float x, float y) {
  if (busy_) return false;
  if (!isfinite(x) || !isfinite(y)) return false;
  if (x < 1.0f || x > 2000.0f || y < 1.0f || y > 2000.0f) return false;

  Preferences preferences;
  if (!preferences.begin("fergoplotter", false)) {
    return false;
  }

  const size_t savedX = preferences.putFloat("x_steps", x);
  const size_t savedY = preferences.putFloat("y_steps", y);
  preferences.end();

  if (savedX != sizeof(float) || savedY != sizeof(float)) {
    return false;
  }

  xStepsPerMm_ = x;
  yStepsPerMm_ = y;

  // Keep the reported coordinates consistent with the current motor steps.
  xMm_ = X_MOTOR_DIRECTION * xMotor.currentPosition() / xStepsPerMm_;
  yMm_ = Y_MOTOR_DIRECTION * yMotor.currentPosition() / yStepsPerMm_;
  return true;
}

bool Motion::setMaxRates(float x, float y) {
  if (busy_) return false;
  if (!isfinite(x) || !isfinite(y)) return false;
  if (x < 1.0f || x > 10000.0f || y < 1.0f || y > 10000.0f) return false;

  Preferences preferences;
  if (!preferences.begin("fergoplotter", false)) return false;

  const size_t savedX = preferences.putFloat("x_rate", x);
  const size_t savedY = preferences.putFloat("y_rate", y);
  preferences.end();

  if (savedX != sizeof(float) || savedY != sizeof(float)) return false;

  xMaxRateMmMin_ = x;
  yMaxRateMmMin_ = y;
  return true;
}

bool Motion::setHomingSeekRate(float rate) {
  if (busy_) return false;
  if (!isfinite(rate) || rate < 1.0f || rate > 10000.0f) return false;

  Preferences preferences;
  if (!preferences.begin("fergoplotter", false)) return false;

  const size_t saved = preferences.putFloat("home_rate", rate);
  preferences.end();

  if (saved != sizeof(float)) return false;

  homingSeekRateMmMin_ = rate;
  return true;
}

bool Motion::setEndstopPolarity(bool xActiveLow, bool yActiveLow) {
  xEndstopActiveLow_ = xActiveLow;
  yEndstopActiveLow_ = yActiveLow;
  return true;
}
bool Motion::startArc(float centerXmm, float centerYmm,
                      float endXmm, float endYmm,
                      bool clockwise, float feedMmMin) {
  if (busy_ || arcActive_ || movePaused_ || !plannerEmpty()) return false;

  if (!isfinite(centerXmm) || !isfinite(centerYmm) ||
      !isfinite(endXmm) || !isfinite(endYmm) ||
      !isfinite(feedMmMin) || feedMmMin <= 0.0f ||
      !isfinite(xStepsPerMm_) || xStepsPerMm_ <= 0.0f ||
      !isfinite(yStepsPerMm_) || yStepsPerMm_ <= 0.0f) {
    return false;
  }

  if (!isfinite(ARC_MAX_CHORD_ERROR_MM) ||
      ARC_MAX_CHORD_ERROR_MM <= 0.0f ||
      !isfinite(ARC_MAX_CHORD_LENGTH_MM) ||
      ARC_MAX_CHORD_LENGTH_MM <= 0.0f) {
    return false;
  }

  const double sx = static_cast<double>(xMm_) - centerXmm;
  const double sy = static_cast<double>(yMm_) - centerYmm;
  const double ex = static_cast<double>(endXmm) - centerXmm;
  const double ey = static_cast<double>(endYmm) - centerYmm;

  const double startRadius = hypot(sx, sy);
  const double endRadius = hypot(ex, ey);

  if (!isfinite(startRadius) || !isfinite(endRadius)) {
    return false;
  }

  // Approximate the diagonal distance represented by one X/Y step.
  // Half of this is used as the coordinate-quantization tolerance.
  const double stepDiagonalMm =
      hypot(1.0 / static_cast<double>(xStepsPerMm_),
            1.0 / static_cast<double>(yStepsPerMm_));
  const double resolutionToleranceMm = 0.5 * stepDiagonalMm;

  // A radius below this threshold is too small to represent reliably.
  if (startRadius <= resolutionToleranceMm) {
    return false;
  }

  // Reject arcs whose requested endpoint is not on the start-radius circle.
  if (fabs(startRadius - endRadius) > resolutionToleranceMm) {
    return false;
  }

  const double endpointDistance =
      hypot(static_cast<double>(endXmm) - xMm_,
            static_cast<double>(endYmm) - yMm_);

  const double startAngle = atan2(sy, sx);
  const double endAngle = atan2(ey, ex);
  double sweep = endAngle - startAngle;

  if (clockwise) {
    while (sweep >= 0.0) sweep -= 2.0 * M_PI;
  } else {
    while (sweep <= 0.0) sweep += 2.0 * M_PI;
  }

  // Treat an endpoint near the start as a full circle.
  if (endpointDistance <= resolutionToleranceMm) {
    sweep = clockwise ? -2.0 * M_PI : 2.0 * M_PI;
  }

  const float requestedSpeed =
      min(feedMmMin, MAX_FEED_MM_MIN) / 60.0f;
  const float limitedFeed =
      min(feedMmMin, MAX_FEED_MM_MIN);
  const float arcLength =
      static_cast<float>(startRadius * fabs(sweep));

  if (!isfinite(requestedSpeed) || requestedSpeed <= 0.0f ||
      !isfinite(arcLength) || arcLength <= 0.0f) {
    return false;
  }

  // Select a maximum angular step that meets both configured limits:
  // 1. the chord's sagitta error is at most ARC_MAX_CHORD_ERROR_MM;
  // 2. the chord length is at most ARC_MAX_CHORD_LENGTH_MM.
  const double errorRatio =
      static_cast<double>(ARC_MAX_CHORD_ERROR_MM) / startRadius;
  const double errorCosArg =
      fmax(-1.0, fmin(1.0, 1.0 - errorRatio));
  const double maxAngleByError =
      2.0 * acos(errorCosArg);

  const double lengthRatio =
      static_cast<double>(ARC_MAX_CHORD_LENGTH_MM) /
      (2.0 * startRadius);
  const double lengthAsinArg =
      fmax(0.0, fmin(1.0, lengthRatio));
  const double maxAngleByLength =
      2.0 * asin(lengthAsinArg);

  // A half-circle is the largest useful single chord.
  const double maxSegmentAngle =
      fmin(M_PI, fmin(maxAngleByError, maxAngleByLength));

  if (!isfinite(maxSegmentAngle) || maxSegmentAngle <= 0.0) {
    return false;
  }

  const double requiredSegments =
      ceil(fabs(sweep) / maxSegmentAngle);

  if (!isfinite(requiredSegments) || requiredSegments < 1.0 ||
      requiredSegments > static_cast<double>(UINT32_MAX)) {
    return false;
  }

  arcCenterXmm_ = centerXmm;
  arcCenterYmm_ = centerYmm;
  arcRadiusMm_ = static_cast<float>(startRadius);
  arcStartAngle_ = static_cast<float>(startAngle);
  arcSweepRad_ = static_cast<float>(sweep);
  arcLengthMm_ = arcLength;
  arcDistanceMm_ = 0.0f;
  arcSpeedMmSec_ = 0.0f;
  arcClockwise_ = clockwise;
  arcEndXmm_ = endXmm;
  arcEndYmm_ = endYmm;

  arcMaxSpeedMmSec_ = requestedSpeed;
  arcFeedMmMin_ = limitedFeed;
  arcSegmentCount_ = static_cast<uint32_t>(requiredSegments);
  if (arcSegmentCount_ == 0) arcSegmentCount_ = 1;

  arcSegmentIndex_ = 0;
  arcSegmentMoving_ = false;
  arcLastUpdateUs_ = micros();

  arcActive_ = true;
  busy_ = true;
  activeMoveValid_ = false;

  // The planner is empty here; subsequent planned moves begin at the arc
  // endpoint rather than at the arc's starting point.
  lastPlannedXmm_ = endXmm;
  lastPlannedYmm_ = endYmm;

  return true;
}


void Motion::serviceArc() {
  if (arcSegmentMoving_) {
    xMotor.run();
    yMotor.run();

    if (xMotor.distanceToGo() != 0 ||
        yMotor.distanceToGo() != 0) {
      return;
    }

    // Report the position reached by the motors, not the ideal arc point.
    xMm_ = X_MOTOR_DIRECTION *
           xMotor.currentPosition() / xStepsPerMm_;
    yMm_ = Y_MOTOR_DIRECTION *
           yMotor.currentPosition() / yStepsPerMm_;

    arcSegmentMoving_ = false;
    ++arcSegmentIndex_;

    if (arcSegmentIndex_ >= arcSegmentCount_) {
      // The final chord was commanded to the exact arc endpoint.
      arcActive_ = false;
      busy_ = false;
      activeMoveValid_ = false;
      return;
    }
  }

  const uint32_t nextSegment = arcSegmentIndex_ + 1;
  const bool finalSegment = nextSegment >= arcSegmentCount_;
  const double fraction =
      static_cast<double>(nextSegment) / arcSegmentCount_;
  const double angle =
      arcStartAngle_ + arcSweepRad_ * fraction;

  const float targetX = finalSegment
      ? arcEndXmm_
      : arcCenterXmm_ + arcRadiusMm_ * cos(angle);
  const float targetY = finalSegment
      ? arcEndYmm_
      : arcCenterYmm_ + arcRadiusMm_ * sin(angle);

  if (!moveTo(targetX, targetY, arcFeedMmMin_)) {
    Debugger::log("Arc chord rejected; aborting arc");

    xMm_ = X_MOTOR_DIRECTION *
           xMotor.currentPosition() / xStepsPerMm_;
    yMm_ = Y_MOTOR_DIRECTION *
           yMotor.currentPosition() / yStepsPerMm_;

    arcActive_ = false;
    arcSegmentMoving_ = false;
    busy_ = false;
    activeMoveValid_ = false;
    return;
  }

  arcSegmentMoving_ = true;
}



