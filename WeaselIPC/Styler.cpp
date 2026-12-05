#include "stdafx.h"
#include <EndfieldAppearance.h>
#include "Deserializer.h"
#include "Styler.h"

using namespace weasel;

Styler::Styler(weasel::ResponseParser* pTarget) : Deserializer(pTarget) {}

Styler::~Styler() {}

void Styler::Store(weasel::Deserializer::KeyType const& key,
                   std::wstring const& value) {
  if (!m_pTarget->p_style)
    return;

  UIStyle& sty = *m_pTarget->p_style;
  if (key[0] == L"appearance") {
    // v1 carries the legacy skin/contours bits; motion is an additive key.
    if (key.size() == 2)
      ApplyEndfieldAppearanceIPCEntry(sty, key[1], value);
    return;
  }
  // A plain style archive clears the optional appearance overlay. The server
  // always sends style first and re-sends appearance in the same response
  // when the Endfield look is active.
  sty.endfield_theme = 0;
  sty.endfield_contours = false;
  sty.endfield_motion = kEndfieldMotionDefault;
  sty.endfield_text_only_highlight = false;
  sty.endfield_highlight_color = 0;
  std::wstringstream ss(value);
  boost::archive::text_wiarchive ia(ss);

  TryDeserialize(ia, sty);
}

weasel::Deserializer::Ptr Styler::Create(weasel::ResponseParser* pTarget) {
  return Deserializer::Ptr(new Styler(pTarget));
}
