/******
**.  TINYPenPlotter V2
*/
#pragma once
#include <Arduino.h>
#include "Config.h"
#include <AccelStepper.h>

class Motion {
public:
  void begin();
  void service();
  float xMaxRate() const {
    return xMaxRateMmMin_;
  }
  float yMaxRate() const {
    return yMaxRateMmMin_;
  }
  float homingSeekRate() const {
    return homingSeekRateMmMin_;
  }

  bool setMaxRates(float x, float y);
  bool setHomingSeekRate(float rate);


  float xStepsPerMm() const {
    return xStepsPerMm_;
  }  // for steps calculator
  float yStepsPerMm() const {
    return yStepsPerMm_;
  }  // for steps calculator
  bool setStepsPerMm(float x, float y);

  bool moveTo(float xMm, float yMm, float feedMmMin);
  bool home();
  void setPosition(float xMm, float yMm);
  void pen(bool up);
  void stop();

  void pause();
  void resume();
  void setMaxSpeed(AccelStepper& motor, String axis, int max);
  void clearPlanner();

  float x() const {
    return xMm_;
  }
  float y() const {
    return yMm_;
  }
  bool busy() const {
    return busy_ || arcActive_;
  }

  const char* state() const {
    return busy_ ? "Run" : "Idle";
  }
  float xMaxRateMmMin_ = MAX_FEED_MM_MIN;
  float yMaxRateMmMin_ = MAX_FEED_MM_MIN;
  float homingSeekRateMmMin_ = HOMING_FEED_MM_MIN;
  bool penUp() const {
    return penUp_;
  }
  bool penUpBeforeStop() const {
    return penUpBeforeStop_;
  }

  //Planning buffer
  struct PlannedMove {
    float startXmm;
    float startYmm;
    float xMm;       // endpoint
    float yMm;       // endpoint
    float feedMmMin;
  };

float lastPlannedXmm_ = 0.0f;
float lastPlannedYmm_ = 0.0f;
float collinearToleranceMm_ = 0.005f;

  PlannedMove planner_[PLANNER_CAPACITY];
  uint8_t plannerHead_ = 0;
  uint8_t plannerTail_ = 0;
  uint8_t plannerCount_ = 0;

  bool enqueuePlannedMove(float xMm, float yMm, float feedMmMin);
  bool peekPlannedMove(PlannedMove& move) const;
  bool popPlannedMove(PlannedMove& move);
  bool plannerEmpty() const;
  bool plannerFull() const;
  bool xEndstopActiveLow() const {
    return xEndstopActiveLow_;
  }
  bool yEndstopActiveLow() const {
    return yEndstopActiveLow_;
  }
  bool setEndstopPolarity(bool xActiveLow, bool yActiveLow);
  bool startArc(float centerXmm, float centerYmm,
                float endXmm, float endYmm,
                bool clockwise, float feedMmMin);

private:
  bool xEndstopActiveLow_ = X_ENDSTOP_ACTIVE_LOW_DEFAULT;
  bool yEndstopActiveLow_ = Y_ENDSTOP_ACTIVE_LOW_DEFAULT;
  bool penUpBeforeStop_ = true;
  boolean penUp_;
  bool switchPressed(int pin);
  float xStepsPerMm_ = X_STEPS_PER_MM;  // for steps calculator
  float yStepsPerMm_ = Y_STEPS_PER_MM;  // for steps calculator
  float xMm_ = 0;
  float yMm_ = 0;
  bool busy_ = false;

  long pausedXTarget_ = 0;
  long pausedYTarget_ = 0;
  bool movePaused_ = false;
    PlannedMove activeMove_{};
  bool activeMoveValid_ = false;
  bool pausedMoveValid_ = false;
  uint32_t moveStartedMs_ = 0;

  //arc support

  void serviceArc();

  bool arcActive_ = false;
  bool arcClockwise_ = false;
  float arcCenterXmm_ = 0.0f;
  float arcCenterYmm_ = 0.0f;
  float arcRadiusMm_ = 0.0f;
  float arcStartAngle_ = 0.0f;
  float arcSweepRad_ = 0.0f;
  float arcLengthMm_ = 0.0f;
  float arcDistanceMm_ = 0.0f;
  float arcSpeedMmSec_ = 0.0f;
  float arcMaxSpeedMmSec_ = 0.0f;
  float arcEndXmm_ = 0.0f;
  float arcEndYmm_ = 0.0f;
  uint32_t arcLastUpdateUs_ = 0;

  bool arcSegmentMoving_ = false;
  uint32_t arcSegmentIndex_ = 0;  // completed chords
  uint32_t arcSegmentCount_ = 0;
  float arcFeedMmMin_ = 0.0f;


};
