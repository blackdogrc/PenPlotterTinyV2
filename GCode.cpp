/******
**.  TINYPenPlotter V2
*/
#include "Gcode.h"
#include "Config.h"
#include <math.h>
#include "Debugger.h"
#include <vector>
#include <utility>
#include <algorithm>

#include <ctype.h>
#include <stdlib.h>

void Gcode::startJob() {
  motion_.clearPlanner();
  resetStrokeBuffer();  

  plannedX_ = motion_.x();
  plannedY_ = motion_.y();
  plannedPositionValid_ = true;
}


static bool wordValue(const String& line, char wantedLetter, float& value) {
  wantedLetter = toupper(wantedLetter);
  bool inParenComment = false;

  for (int i = 0; i < line.length();) {
    const char c = line[i];

    // Semicolon comments continue to the end of the line.
    if (c == ';' && !inParenComment) break;

    // Ignore parenthesized comments.
    if (c == '(') {
      inParenComment = true;
      ++i;
      continue;
    }
    if (c == ')') {
      inParenComment = false;
      ++i;
      continue;
    }
    if (inParenComment) {
      ++i;
      continue;
    }

    // A G-code word begins with a letter, followed immediately by a number.
    if (!isalpha(static_cast<unsigned char>(c))) {
      ++i;
      continue;
    }

    const char letter = toupper(c);
    const int numberStart = i + 1;

    char* end = nullptr;
    const float parsed = strtof(line.c_str() + numberStart, &end);

    if (end == line.c_str() + numberStart) {
      // This letter has no numeric value; continue scanning.
      ++i;
      continue;
    }

    if (letter == wantedLetter) {
      value = parsed;
      return true;
    }

    // Move past this word's numeric value, then continue. This also
    // supports compact input such as G1X10Y20.
    i = static_cast<int>(end - line.c_str());
  }

  return false;
}


static bool hasCode(const String& line, const char* code) {
  if (!code || !code[0] || !code[1]) return false;

  const char wantedLetter = toupper(code[0]);
  if (wantedLetter != 'G' && wantedLetter != 'M') return false;

  const float wantedNumber = atof(code + 1);

  // A command letter starts a G/M word. Don't match letters inside comments.
  bool inParenComment = false;

  for (int i = 0; i < line.length(); ++i) {
    const char c = line[i];

    if (c == ';' && !inParenComment) break;
    if (c == '(') {
      inParenComment = true;
      continue;
    }
    if (c == ')') {
      inParenComment = false;
      continue;
    }
    if (inParenComment) continue;

    if (toupper(c) != wantedLetter) continue;

    int j = i + 1;

    // Allow optional whitespace between the command letter and number.
    while (j < line.length() && isspace(line[j])) ++j;

    // Parse the numeric part of the command, including decimals like G38.2.
    const int numberStart = j;
    bool hasDigit = false;
    while (j < line.length() && isdigit(line[j])) {
      hasDigit = true;
      ++j;
    }

    if (j < line.length() && line[j] == '.') {
      ++j;
      while (j < line.length() && isdigit(line[j])) {
        hasDigit = true;
        ++j;
      }
    }

    if (!hasDigit) continue;

    const float foundNumber = line.substring(numberStart, j).toFloat();
    if (fabsf(foundNumber - wantedNumber) < 0.0001f) return true;

    // Skip the rest of this word so letters in its value aren't treated
    // as separate command letters.
    while (j < line.length() && !isspace(line[j]) && line[j] != ';' && line[j] != '(') {
      ++j;
    }
    i = j - 1;
  }

  return false;
}

static bool usbCommandClaimsOwnership(String line) {
  line.trim();
  line.toUpperCase();

  const int comment = line.indexOf(';');
  if (comment >= 0) line = line.substring(0, comment);
  line.trim();

  return hasCode(line, "G0") || hasCode(line, "G1") || hasCode(line, "G28") || line == "M3" || line.startsWith("M3 ") || line == "M4" || line.startsWith("M4 ") || line == "M5" || line.startsWith("M5 ") || line == "M9" || line.startsWith("M9 ") || line.indexOf('Z') >= 0;
}
bool Gcode::enqueue(const String& input, Source source, uint16_t lineNumber) {
  checkpointReady_ = false;
  String line = input;
  line.trim();
  if (!line.length() || line == "?") return true;

  if (ownershipLockEnabled_ && owner_ != NONE && owner_ != source) return false;
  if (count_ >= QUEUE_SIZE) return false;

  if (ownershipLockEnabled_ && owner_ == NONE) {
    // Web explicitly claims control for its job. USB setup/modal commands
    // alone should not lock out web jogging.
    if (source == WEB || usbCommandClaimsOwnership(line)) owner_ = source;
  }

  lastActivityMs_ = millis();

  Entry& e = queue_[tail_];
  e.text = line;
  e.lineNumber = lineNumber;
  e.endsJob = hasCode(line, "M2") || hasCode(line, "M30");
  tail_ = (tail_ + 1) % QUEUE_SIZE;
  ++count_;
  return true;
}


bool Gcode::claimWeb() {
  if (!CONTROL_SOURCE_LOCKING_ENABLED) return true;

  if (owner_ != NONE && owner_ != WEB) return false;
  owner_ = WEB;
  lastActivityMs_ = millis();
  return true;
}
void Gcode::setOwnershipLockEnabled(bool enabled) {
  ownershipLockEnabled_ = enabled;
  if (!enabled) {
    owner_ = NONE;
  } else if (owner_ != NONE) {
    lastActivityMs_ = millis();
  }
  Debugger::log(String("USB/web ownership lock ") + (enabled ? "enabled" : "disabled"));
}


bool Gcode::busy() const {
 return count_ > 0 || motion_.busy() ||
       endPending_ || strokeActive_;
}

bool Gcode::pause() {
  if (owner_ == NONE) return false;
  paused_ = true;
  motion_.pause();
  return true;
}

void Gcode::resume() {
  motion_.resume();
  paused_ = false;
}

void Gcode::clearQueue() {
  while (count_) {
    queue_[head_].text = "";
    head_ = (head_ + 1) % QUEUE_SIZE;
    --count_;
  }
  tail_ = head_;
}
void Gcode::stop() {
  const bool moveWasBusy = motion_.busy();

  clearQueue();

  if (pendingMotionLineValid_) {
    if (!moveWasBusy) {
      completedLine_ = pendingMotionLine_;
    }

    pendingMotionLine_ = 0;
    pendingMotionLineValid_ = false;
  }

  motion_.stop();
  paused_ = false;
  endPending_ = false;
  owner_ = NONE;
  checkpointReady_ = true;
}
bool Gcode::textQueueEmpty() const {
  return count_ == 0;
}

const String& Gcode::peekTextQueue() const {
  return queue_[head_].text;
}

bool Gcode::isMotionLine(const String& line) const {
  // Skip whitespace and an optional line number, e.g. "N12 G1 X10".
  int i = 0;
  while (i < line.length() && isspace(line[i])) ++i;

  if (i < line.length() && (line[i] == 'N' || line[i] == 'n')) {
    ++i;
    while (i < line.length() && isdigit(line[i])) ++i;
    while (i < line.length() && isspace(line[i])) ++i;
  }

  if (i >= line.length() || (line[i] != 'G' && line[i] != 'g')) return false;
  ++i;

  while (i < line.length() && isspace(line[i])) ++i;
  if (i >= line.length() || !isdigit(line[i])) return false;

  int code = 0;
  while (i < line.length() && isdigit(line[i])) {
    code = code * 10 + (line[i] - '0');
    ++i;
  }

 // G0/G00, G1/G01, G2/G02, and G3/G03 are motion commands.
  if (code != 0 && code != 1 && code != 2 && code != 3) return false;

  // Reject codes such as G10 or G1.1.
  if (i < line.length() &&
      (isdigit(line[i]) || line[i] == '.')) return false;

  return true;
}

void Gcode::processNextLine() {
  Entry e = queue_[head_];
  queue_[head_].text = "";
  head_ = (head_ + 1) % QUEUE_SIZE;
  --count_;

  currentLine_ = e.lineNumber;
  const bool executed = executeLine(e.text);

  if (executed && e.lineNumber != 0) {
    if (motion_.busy()) {
      pendingMotionLine_ = e.lineNumber;
      pendingMotionLineValid_ = true;
    } else {
      completedLine_ = e.lineNumber;
    }
  }

  if (e.endsJob) endPending_ = true;
}

void Gcode::service() {
  if (!plannedPositionValid_) {
    plannedX_ = motion_.x();
    plannedY_ = motion_.y();
    plannedPositionValid_ = true;
  }

  if (ownershipLockEnabled_ && owner_ != NONE && count_ == 0 && !motion_.busy() && !endPending_ && millis() - lastActivityMs_ >= 2000) {
    owner_ = NONE;
  }
#if GCODE_ENABLE_RDP_SIMPLIFICATION
  if (strokeActive_ &&
      (count_ == 0 || shouldFlushStrokeBefore(peekTextQueue()))) {
    if (!flushStroke()) return;
  }
#endif

  if (motion_.busy()) {
    if (textQueueEmpty()) return;

    const String& nextLine = peekTextQueue();
    // Arcs start only when the preceding planner moves have completed.
    if (hasCode(nextLine, "G2") || hasCode(nextLine, "G3")) return;

#if GCODE_ENABLE_RDP_SIMPLIFICATION
    // Let the current stroke finish before executing a boundary command
    // that may change the pen state or motion settings.
    if (shouldFlushStrokeBefore(nextLine)) return;
#endif

    if (!isMotionLine(nextLine)) return;
    if (motion_.plannerFull()) return;

    processNextLine();
    return;
  }

  // Motion::service() has finished the pending move.
  if (pendingMotionLineValid_) {
    completedLine_ = pendingMotionLine_;
    pendingMotionLine_ = 0;
    pendingMotionLineValid_ = false;
  }
  // Do not execute later G-code (such as M5 or M30) until all
  // previously queued planner moves have run.
  if (!motion_.plannerEmpty()) return;
  if (endPending_) {
    endPending_ = false;
    if (count_ == 0) owner_ = NONE;
  }

  if (paused_ || count_ == 0) return;

  Entry e = queue_[head_];
  queue_[head_].text = "";
  head_ = (head_ + 1) % QUEUE_SIZE;
  --count_;

  currentLine_ = e.lineNumber;

  const bool executed = executeLine(e.text);

  if (executed && e.lineNumber != 0) {
    if (motion_.busy()) {
      // The command started a move; commit its line after motion completes.
      pendingMotionLine_ = e.lineNumber;
      pendingMotionLineValid_ = true;
    } else {
      // Non-motion command, home, or no-op completed synchronously.
      completedLine_ = e.lineNumber;
    }
  }

  if (e.endsJob) endPending_ = true;

  if (!motion_.busy() && motion_.plannerEmpty() && endPending_ && count_ == 0) {
    endPending_ = false;
    owner_ = NONE;
  }
}

bool Gcode::executeLine(const String& input) {
  String line = input;
  line.trim();
  line.toUpperCase();

  const int comment = line.indexOf(';');
  if (comment >= 0) {
    line = line.substring(0, comment);
    line.trim();
  }

  if (!line.length()) return true;

  // Runtime steps-per-mm settings.
  if (line.startsWith("$100=")) {
    const float x = line.substring(5).toFloat();
    return motion_.setStepsPerMm(x, motion_.yStepsPerMm());
  }

  if (line.startsWith("$101=")) {
    const float y = line.substring(5).toFloat();
    return motion_.setStepsPerMm(motion_.xStepsPerMm(), y);
  }

  if (line.startsWith("$110=")) {
    const float x = line.substring(5).toFloat();
    return motion_.setMaxRates(x, motion_.yMaxRate());
  }

  if (line.startsWith("$111=")) {
    const float y = line.substring(5).toFloat();
    return motion_.setMaxRates(motion_.xMaxRate(), y);
  }

  if (line.startsWith("$25=")) {
    const float rate = line.substring(4).toFloat();
    return motion_.setHomingSeekRate(rate);
  }

  // Units and distance mode.
  if (hasCode(line, "G20")) inches_ = true;
  if (hasCode(line, "G21")) inches_ = false;
  if (hasCode(line, "G90")) absolute_ = true;
  if (hasCode(line, "G91")) absolute_ = false;

  // Pen commands: M3/M4 down; M5/M9 up.
  if (hasCode(line, "M5") || hasCode(line, "M9")) motion_.pen(true);

  if (hasCode(line, "M3 ") || line == "M3" || hasCode(line, "M4 ") || line == "M4") {
    motion_.pen(false);
  }

  float value;

  // F remains modal for G1 moves.
  if (wordValue(line, 'F', value) && value > 0) {
    feed_ = value;
  }
  /*
  HOME
  */
if (hasCode(line, "G28")) {
  if (!motion_.home()) return false;

  plannedX_ = motion_.x();
  plannedY_ = motion_.y();
  plannedPositionValid_ = true;
  return true;
}


  if (wordValue(line, 'Z', value)) {
    motion_.pen(value > 0);
  }
    const bool clockwiseArc = hasCode(line, "G2");
  const bool counterclockwiseArc = hasCode(line, "G3");

  if (clockwiseArc || counterclockwiseArc) {
    float endX = plannedX_;
    float endY = plannedY_;
    float iOffset = 0.0f;
    float jOffset = 0.0f;
    bool hasI = false;
    bool hasJ = false;

    const float scale = inches_ ? 25.4f : 1.0f;

    if (wordValue(line, 'X', value)) {
      endX = absolute_ ? value * scale : plannedX_ + value * scale;
    }
    if (wordValue(line, 'Y', value)) {
      endY = absolute_ ? value * scale : plannedY_ + value * scale;
    }
    hasI = wordValue(line, 'I', iOffset);
    hasJ = wordValue(line, 'J', jOffset);

    if (!hasI && !hasJ) return false;

    const float centerX = plannedX_ + (hasI ? iOffset * scale : 0.0f);
    const float centerY = plannedY_ + (hasJ ? jOffset * scale : 0.0f);
    const float arcFeed = feed_ * scale;

    if (!motion_.startArc(centerX, centerY, endX, endY,
                          clockwiseArc, arcFeed)) {
      return false;
    }

    plannedX_ = endX;
    plannedY_ = endY;
    plannedPositionValid_ = true;
    return true;
  }


  // G92 sets the current coordinate without moving.
  if (hasCode(line, "G92")) {
    float x = motion_.x();
    float y = motion_.y();
    const float scale = inches_ ? 25.4f : 1.0f;

    if (wordValue(line, 'X', value)) x = value * scale;
    if (wordValue(line, 'Y', value)) y = value * scale;

    motion_.setPosition(x, y);
    plannedX_ = motion_.x();
    plannedY_ = motion_.y();
    plannedPositionValid_ = true;

    return true;
  }

  const bool rapidMove = hasCode(line, "G0");
  const bool linearMove = hasCode(line, "G1");

  if (!rapidMove && !linearMove) return true;

 float x = plannedX_;
float y = plannedY_;
  const float scale = inches_ ? 25.4f : 1.0f;

  if (wordValue(line, 'X', value)) {
    x = absolute_ ? value * scale : x + value * scale;
  }

  if (wordValue(line, 'Y', value)) {
    y = absolute_ ? value * scale : y + value * scale;
  }

  // G0 requests the configured rapid maximum.
  // Motion::moveTo() caps that request to the X/Y max rates.
  // G1 uses the explicit or modal F value.
  const float requestedFeed =
    rapidMove ? MAX_FEED_MM_MIN : feed_ * scale;
#if GCODE_ENABLE_RDP_SIMPLIFICATION
  if (linearMove && !motion_.penUp()) {
    if (!strokeActive_) {
      strokePoints_.clear();
      strokeFlushPoints_.clear();
      strokeFlushIndex_ = 0;

      // Preserve the stroke's starting point, then capture each G1 endpoint.
      strokePoints_.push_back({plannedX_, plannedY_});
      strokeFeedMmMin_ = requestedFeed;
      strokeActive_ = true;
    }

    strokePoints_.push_back({x, y});
    plannedX_ = x;
    plannedY_ = y;
    return true;
  }
#endif
  if (!motion_.enqueuePlannedMove(x, y, requestedFeed)) {
    return false;
  }

  plannedX_ = x;
  plannedY_ = y;
  
  return true;
}


String Gcode::status() {
  return String("<") + motion_.state()
         + "|MPos:" + String(motion_.x(), 3)
         + "," + String(motion_.y(), 3)
         + "|FS:0," + String(feed_, 0) + ">";
}

String Gcode::webStatus() {
  String s = "{\"state\":\"";
  s += busy() ? (paused_ ? "Hold" : "Run") : "Idle";
  s += "\",\"busy\":";
  s += busy() ? "true" : "false";
  s += ",\"paused\":";
  s += paused_ ? "true" : "false";
  s += ",\"owner\":\"";
  s += owner_ == USB ? "USB" : owner_ == WEB ? "WEB"
                                             : "NONE";
  s += "\",\"line\":";
  s += String(currentLine_);
  s += ",\"x\":";
  s += String(motion_.x(), 3);
  s += ",\"y\":";
  s += String(motion_.y(), 3);
  s += "}";
  return s;
}
String Gcode::settings() const {
  String result;

  result += "$100=";
  result += String(xStepsPerMm(), 2);
  result += '\n';

  result += "$101=";
  result += String(yStepsPerMm(), 2);
  result += '\n';

  result += "$25=";
  result += String(homingSeekRate(), 2);
  result += '\n';

  result += "$110=";
  result += String(xMaxRate(), 2);
  result += '\n';

  result += "$111=";
  result += String(yMaxRate(), 2);

  return result;
}
bool Gcode::isActionableUsbCommand(const String& line) {
  return hasCode(line, "G0") || hasCode(line, "G1") ||
         hasCode(line, "G28") || hasCode(line, "M3") ||
         hasCode(line, "M4") || hasCode(line, "M5") ||
         hasCode(line, "M9") || line.indexOf('Z') >= 0;
}

void Gcode::resetCheckpoint() {
  completedLine_ = 0;
  pendingMotionLine_ = 0;
  pendingMotionLineValid_ = false;
  checkpointReady_ = false;
}

String Gcode::checkpointJson() const {
  String result = "{\"valid\":";
  result += checkpointReady_ ? "true" : "false";
  result += ",\"completedLine\":";
  result += String(completedLine_);
  result += ",\"x\":";
  result += String(motion_.x(), 3);
  result += ",\"y\":";
  result += String(motion_.y(), 3);
  result += ",\"penUp\":";
  result += motion_.penUpBeforeStop() ? "true" : "false";
  result += "}";

  return result;
}

// struct Point {
//   float x;
//   float y;
// };

static double pointSegmentDistanceSquared(
    const GcodePoint& p,
    const GcodePoint& a,
    const GcodePoint& b)
{
  const double dx = static_cast<double>(b.x) - a.x;
  const double dy = static_cast<double>(b.y) - a.y;
  const double lengthSquared = dx * dx + dy * dy;

  if (lengthSquared == 0.0) {
    const double px = static_cast<double>(p.x) - a.x;
    const double py = static_cast<double>(p.y) - a.y;
    return px * px + py * py;
  }

  double t =
      ((static_cast<double>(p.x) - a.x) * dx +
       (static_cast<double>(p.y) - a.y) * dy) / lengthSquared;

  t = std::max(0.0, std::min(1.0, t));

  const double ex = static_cast<double>(p.x) -
                    (static_cast<double>(a.x) + t * dx);
  const double ey = static_cast<double>(p.y) -
                    (static_cast<double>(a.y) + t * dy);

  return ex * ex + ey * ey;
}

static std::vector<GcodePoint> simplifyRdp(
    const std::vector<GcodePoint>& points, float toleranceMm)
{
  if (points.size() <= 2 || toleranceMm <= 0.0f) {
    return points;
  }

  std::vector<bool> keep(points.size(), false);
  keep[0] = true;
  keep[points.size() - 1] = true;

  std::vector<std::pair<size_t, size_t> > ranges;
  ranges.push_back(std::make_pair(0, points.size() - 1));

  const double toleranceSquared =
      static_cast<double>(toleranceMm) * toleranceMm;

  while (!ranges.empty()) {
    const std::pair<size_t, size_t> range = ranges.back();
    ranges.pop_back();

    const size_t first = range.first;
    const size_t last = range.second;

    double greatestDistanceSquared = -1.0;
    size_t greatestIndex = first;

    for (size_t i = first + 1; i < last; ++i) {
      const double distanceSquared = pointSegmentDistanceSquared(
          points[i], points[first], points[last]);

      if (distanceSquared > greatestDistanceSquared) {
        greatestDistanceSquared = distanceSquared;
        greatestIndex = i;
      }
    }

    if (greatestDistanceSquared > toleranceSquared) {
      keep[greatestIndex] = true;
      ranges.push_back(std::make_pair(first, greatestIndex));
      ranges.push_back(std::make_pair(greatestIndex, last));
    }
  }

  std::vector<GcodePoint> result;
  result.reserve(points.size());

  for (size_t i = 0; i < points.size(); ++i) {
    if (keep[i]) {
      result.push_back(points[i]);
    }
  }

  return result;
}

bool Gcode::shouldFlushStrokeBefore(const String& line) const {
  if (!isMotionLine(line) || hasCode(line, "G0")) return true;

  float value;
 if (hasCode(line, "G2") || hasCode(line, "G3") ||
      hasCode(line, "G28") || hasCode(line, "G92") ||
      hasCode(line, "M3")  || hasCode(line, "M4")  ||
      hasCode(line, "M5")  || hasCode(line, "M9")  ||
      hasCode(line, "G20") || hasCode(line, "G21") ||
      hasCode(line, "G90") || hasCode(line, "G91") ||
      wordValue(line, 'Z', value)) {
    return true;
  }

  // An explicit feed word ends the current stroke, even if unchanged.
  return wordValue(line, 'F', value);
}


bool Gcode::flushStroke() {
  if (!strokeActive_) return true;

  // An active stroke contains at least its start point. Prepare the output
  // only once, so a retry after planner-full resumes at the saved index.
  if (strokeFlushPoints_.empty()) {
    strokeFlushPoints_ =
        simplifyRdp(strokePoints_, GCODE_RDP_TOLERANCE_MM);

    // Skip the first point: it is the stroke's already-planned start.
    strokeFlushIndex_ = strokeFlushPoints_.size() > 1 ? 1 : 0;
  }

  while (strokeFlushIndex_ < strokeFlushPoints_.size()) {
    const GcodePoint& point = strokeFlushPoints_[strokeFlushIndex_];

    if (!motion_.enqueuePlannedMove(
            point.x, point.y, strokeFeedMmMin_)) {
      return false;  // Keep output and index for the next service call.
    }

    plannedX_ = point.x;
    plannedY_ = point.y;
    ++strokeFlushIndex_;
  }

  resetStrokeBuffer();
  return true;
}



void Gcode::resetStrokeBuffer() {
  strokePoints_.clear();
  strokeFlushPoints_.clear();
  strokeFlushIndex_ = 0;
  strokeFeedMmMin_ = 0.0f;
  strokeActive_ = false;
}




