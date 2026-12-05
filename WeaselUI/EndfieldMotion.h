#pragma once

#include <EndfieldAppearance.h>
#include <WeaselUI.h>
#include <algorithm>

namespace weasel {
// A style hand-off to a live candidate panel must notice every input the
// renderer reads. UIStyle::operator!= deliberately leaves the appearance
// overlay out because a motion-only change must not rebuild DirectWrite
// resources, so the panel hand-off cannot rely on it alone.
inline bool PanelStyleDiffers(UIStyle& current, const UIStyle& incoming) {
  return current != incoming ||
         current.endfield_theme != incoming.endfield_theme ||
         current.endfield_contours != incoming.endfield_contours ||
         current.endfield_motion != incoming.endfield_motion ||
         current.endfield_text_only_highlight !=
             incoming.endfield_text_only_highlight ||
         current.endfield_highlight_color != incoming.endfield_highlight_color;
}

// Client capability bits are derived from inline_preedit and can lag by one
// response in the server archive. Normalize before comparing or a stale bit
// looks like a render change on every key.
inline void NormalizePanelStyleCaps(UIStyle& style) {
  style.client_caps =
      style.inline_preedit ? INLINE_PREEDIT_CAPABLE : 0;
}

// Hand a shadow style to a live panel. Returns true when the panel must be
// repainted even though content did not change.
inline bool ApplyPanelStyle(UIStyle& live, UIStyle& incoming) {
  NormalizePanelStyleCaps(incoming);
  if (!PanelStyleDiffers(live, incoming))
    return false;
  live = incoming;
  return true;
}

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
