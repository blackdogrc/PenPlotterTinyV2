/******
**.  TINYPenPlotter V2
*/
#pragma once
#include <Arduino.h>
#include "Motion.h"
#include <vector>


  struct GcodePoint {
  float x;
  float y;
};

class Gcode {
public:
void resetStrokeBuffer();
 void startJob(); 
  float xStepsPerMm() const {
    return motion_.xStepsPerMm();
  }
  float yStepsPerMm() const {
    return motion_.yStepsPerMm();
  }
  enum Source : uint8_t { NONE,
                          USB,
                          WEB };

  explicit Gcode(Motion& motion)
    : motion_(motion) {}

  bool enqueue(const String& line, Source source, uint16_t lineNumber = 0);
  void service();

  bool claimWeb();
  bool pause();
  void resume();
  void stop();

  bool busy() const;
  bool paused() const {
    return paused_;
  }
  Source owner() const {
    return owner_;
  }
  uint16_t currentLine() const {
    return currentLine_;
  }
   bool isActionableUsbCommand(const String& line);
  bool ownershipLockEnabled() const {
    return ownershipLockEnabled_;
  }
  void setOwnershipLockEnabled(bool enabled);
  String status();
  String webStatus();
  String settings() const;
  float xMaxRate() const {
    return motion_.xMaxRate();
  }
  float yMaxRate() const {
    return motion_.yMaxRate();
  }
  float homingSeekRate() const {
    return motion_.homingSeekRate();
  }
  void resetCheckpoint();
  String checkpointJson() const;


  bool xEndstopActiveLow() const {
    return motion_.xEndstopActiveLow();
  }

  bool yEndstopActiveLow() const {
    return motion_.yEndstopActiveLow();
  }

  bool setEndstopPolarity(bool xActiveLow, bool yActiveLow) {
    return motion_.setEndstopPolarity(xActiveLow, yActiveLow);
  }

private:
  bool ownershipLockEnabled_ = true;
  unsigned long lastActivityMs_ = 0;
  uint16_t completedLine_ = 0;
  uint16_t pendingMotionLine_ = 0;
  bool pendingMotionLineValid_ = false;
  bool checkpointReady_ = false;

  float plannedX_ = 0.0f;
  float plannedY_ = 0.0f;
  bool plannedPositionValid_ = false;
bool textQueueEmpty() const;
const String& peekTextQueue() const;
bool isMotionLine(const String& line) const;
void processNextLine();

  
  std::vector<GcodePoint> strokePoints_;
  std::vector<GcodePoint> strokeFlushPoints_;
  size_t strokeFlushIndex_ = 0;

  bool flushStroke();
  bool shouldFlushStrokeBefore(const String& line) const;

float strokeFeedMmMin_ = 0.0f;
bool strokeActive_ = false;

  struct Entry {
    String text;
    uint16_t lineNumber = 0;
    bool endsJob = false;
  };

  Motion& motion_;
  Entry queue_[QUEUE_SIZE];
  uint8_t head_ = 0;
  uint8_t tail_ = 0;
  uint8_t count_ = 0;

  Source owner_ = NONE;
  bool paused_ = false;
  bool endPending_ = false;
  uint16_t currentLine_ = 0;

  float feed_ = 600.0f;
  bool absolute_ = true;
  bool inches_ = false;

  bool executeLine(const String& line);
  void clearQueue();
};
