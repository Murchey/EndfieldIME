#include "stdafx.h"
#include "WeaselTSF.h"
#include "CandidateList.h"
#include "ResponseParser.h"
#include <InputScope.h>

namespace {
bool IsSensitiveInput(ITfContext* context, TfEditCookie cookie) {
  GUITHREADINFO gui{sizeof(gui)};
  if (GetGUIThreadInfo(GetCurrentThreadId(), &gui) && gui.hwndFocus) {
    wchar_t name[32]{};
    if (GetClassNameW(gui.hwndFocus, name, _countof(name)) &&
        (_wcsicmp(name, L"Edit") == 0 || _wcsnicmp(name, L"RichEdit", 8) == 0) &&
        (GetWindowLongPtrW(gui.hwndFocus, GWL_STYLE) & ES_PASSWORD))
      return true;
  }
  if (!context) return false;
  ITfReadOnlyProperty* property = nullptr;
  // InputScope.h declares this GUID, but older SDK import libraries omit it.
  constexpr GUID kInputScope{0x1713dd5a, 0x68e7, 0x4a5b,
                             {0x9a, 0xf6, 0x59, 0x2a, 0x59, 0x5c, 0x77, 0x8d}};
  if (FAILED(context->GetAppProperty(kInputScope, &property)) || !property)
    return false;
  TF_SELECTION selection{};
  ULONG fetched = 0;
  VARIANT value{};
  if (SUCCEEDED(context->GetSelection(cookie, TF_DEFAULT_SELECTION, 1,
                                      &selection, &fetched)) && fetched && selection.range) {
    property->GetValue(cookie, selection.range, &value);
    selection.range->Release();
  }
  property->Release();
  bool sensitive = false;
  if (V_VT(&value) == VT_UNKNOWN && V_UNKNOWN(&value)) {
    ITfInputScope* scopes = nullptr;
    if (SUCCEEDED(V_UNKNOWN(&value)->QueryInterface(IID_PPV_ARGS(&scopes)))) {
      InputScope* types = nullptr;
      UINT count = 0;
      if (SUCCEEDED(scopes->GetInputScopes(&types, &count))) {
        for (UINT i = 0; types && i < count; ++i) {
          switch (types[i]) {
            case IS_PASSWORD:
            case IS_NUMERIC_PASSWORD:
            case IS_NUMERIC_PIN:
            case IS_ALPHANUMERIC_PIN:
            case IS_ALPHANUMERIC_PIN_SET:
              sensitive = true;
              break;
            default:
              break;
          }
        }
      }
      CoTaskMemFree(types);
      scopes->Release();
    }
  }
  VariantClear(&value);
  return sensitive;
}
}  // namespace

STDMETHODIMP WeaselTSF::DoEditSession(TfEditCookie ec) {
  // get commit string from server
  std::wstring commit;
  weasel::Config config;
  auto context = std::make_shared<weasel::Context>();
  weasel::ResponseParser parser(&commit, context.get(), &_status, &config,
                                &_cand->style());

  bool ok = m_client.GetResponseData(std::ref(parser));

  // The config is sent with each response; the style archive is not. Restore
  // the local inline flag from the config before applying a per-field guard.
  if (ok) {
    if (config.inline_preedit && IsSensitiveInput(_pEditSessionContext, ec))
      config.inline_preedit = false;
    _cand->style().inline_preedit = config.inline_preedit;
  }
  _UpdateLanguageBar(_status);

  bool compositionEnded = false;
  if (ok && _status.composing) {
    _pendingUIContext = context;
    _pendingUIStatus = _status;
    _hasPendingUI = true;
  }
  if (ok) {
    compositionEnded = false;
    if (!commit.empty()) {
      // For auto-selecting, commit and preedit can both exist.
      // Commit the old TSF composition. If Rime immediately has a new
      // preedit (top-word input), _EndComposition() drops the local pointer
      // synchronously, so the following state check starts a new TSF
      // composition instead of observing the old one.
      if (!_IsComposing()) {
        _StartComposition(_pEditSessionContext,
                          _fCUASWorkaroundEnabled && !config.inline_preedit);
      }
      _InsertText(_pEditSessionContext, commit);
      // Keep the candidate UI alive while the replacement composition is
      // being created; otherwise the key-down path destroys the old window
      // and the new one cannot be positioned until key-up.
      _EndComposition(_pEditSessionContext, false, !_status.composing);
      compositionEnded = true;
      _committed = TRUE;
    } else {
      _committed = FALSE;
    }
    if (_status.composing && (compositionEnded || !_IsComposing())) {
      _StartComposition(_pEditSessionContext,
                        _fCUASWorkaroundEnabled && !config.inline_preedit);
    } else if (!_status.composing && _IsComposing()) {
      _EndComposition(_pEditSessionContext, true);
    }
    if (_IsComposing() && config.inline_preedit) {
      _ShowInlinePreedit(_pEditSessionContext, context);
    }
  }

  // For a normal update, position the panel before publishing new candidates.
  // After a commit, the replacement composition's extent session flushes the
  // pending UI from _SetCompositionPosition().
  if (ok && _IsComposing() && !compositionEnded)
    _UpdateCompositionWindow(_pEditSessionContext);

  // Wait for the current composition's real text extent before painting new
  // candidates. This avoids one frame at the previous caret position.
  if (!(_status.composing && _IsComposing())) {
    _UpdateUI(*context, _status);
  }

  return TRUE;
}
