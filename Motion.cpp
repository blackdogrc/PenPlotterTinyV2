  const float requestedSpeed =
      min(feedMmMin, MAX_FEED_MM_MIN) / 60.0f;
  if (!isfinite(requestedSpeed) || requestedSpeed <= 0.0f ||
      !isfinite(arcLengthMm_) || arcLengthMm_ <= 0.0f) {
    return false;
  }

  arcMaxSpeedMmSec_ = requestedSpeed;
  const float requestedFeedMmMin = min(feedMmMin, MAX_FEED_MM_MIN);
  arcFeedMmMin_ = requestedFeedMmMin;

  // Approximate the arc with chords no more than 5 degrees apart.
  const float maxSegmentAngle = 5.0f * static_cast<float>(M_PI) / 180.0f;
  arcSegmentCount_ = static_cast<uint32_t>(
      ceilf(fabsf(arcSweepRad_) / maxSegmentAngle));
  if (arcSegmentCount_ == 0) arcSegmentCount_ = 1;
  arcSegmentIndex_ = 0;
  arcSegmentMoving_ = false;

  arcLastUpdateUs_ = micros();
