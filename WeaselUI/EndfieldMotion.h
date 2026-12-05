#pragma once

#include <EndfieldAppearance.h>
#include <algorithm>

namespace weasel {
inline int EndfieldRevealDurationMs(const UIStyle& style) {
  if (!style.endfield_theme || EndfieldHighContrast())
    return 0;
  const int motion = EffectiveEndfieldMotion(style.endfield_motion);
  return motion == kEndfieldMotionFull ? 240
         : motion == kEndfieldMotionLight ? 140
                                          : 0;
}

// Invert the x component before evaluating the skill's mechanical cubic curve.
inline float EndfieldMechanicalProgress(float progress) {
  const float x = (std::max)(0.0f, (std::min)(1.0f, progress));
  float lo = 0.0f, hi = 1.0f;
  for (int i = 0; i < 12; ++i) {
    const float t = (lo + hi) * 0.5f;
    const float u = 1.0f - t;
    const float at = 3.0f * u * u * t * 0.7f +
                     3.0f * u * t * t * 0.2f + t * t * t;
    if (at < x)
      lo = t;
    else
      hi = t;
  }
  const float t = (lo + hi) * 0.5f;
  return 3.0f * (1.0f - t) * t * t + t * t * t;
}
}  // namespace weasel
