#pragma once
#ifndef D2D_H
#define D2D_H

#include <atltypes.h>
#include <WeaselIPCData.h>
#include <cstdint>
#include <d2d1.h>
#include <d2d1_2.h>
#include <d2d1_2helper.h>
#include <d3d11_2.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dwrite_2.h>
#include <dxgi1_3.h>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <WeaselUtility.h>

namespace weasel {

bool IsLoaderLockHeld();

typedef ComPtr<IDWriteTextFormat1> PtTextFormat;

template <typename T>
void SafeRelease(ComPtr<T>& t) {
  if (t) {
    t.Reset();
    t = nullptr;
  }
}

template <typename... Ts>
void SafeReleaseAll(Ts&&... args) {
  (SafeRelease(std::forward<Ts>(args)), ...);
}

template <typename T>
T MAX(T a) {
  return a;
}
template <typename T, typename... Args>
T MAX(T a, Args... args) {
  T max_rest = MAX(args...);
  return a > max_rest ? a : max_rest;
}
template <typename T>
T MIN(T a) {
  return a;
}
template <typename T, typename... Args>
T MIN(T a, Args... args) {
  T min_rest = MIN(args...);
  return a < min_rest ? a : min_rest;
}

// Shared device resources for Direct2D/Direct3D/DComposition/DWrite
class DeviceResources {
 public:
  static DeviceResources& Get();

  HRESULT EnsureInitialized();
  // release and reinitialize device resources (used on device lost)
  void Reset();

  ComPtr<ID3D11Device> direct3dDevice;
  ComPtr<IDXGIDevice> dxgiDevice;
  ComPtr<IDXGIFactory2> dxFactory;
  ComPtr<ID2D1Factory2> d2Factory;
  ComPtr<ID2D1Device1> d2Device;
  ComPtr<IDCompositionDevice> dcompDevice;
  ComPtr<IDWriteFactory2> m_pWriteFactory;
  ComPtr<IWICImagingFactory> wicFactory;

 private:
  DeviceResources();
  bool initialized;
};

// Imported candidate font resolved from a private user-data file. The
// collection owns the font file reference; it never touches the system font
// collection or installs a font.
struct CandidateFontFace {
  ComPtr<IDWriteFontCollection> collection;
  std::wstring family_name;
  DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL;
  DWRITE_FONT_STYLE style = DWRITE_FONT_STYLE_NORMAL;
  DWRITE_FONT_STRETCH stretch = DWRITE_FONT_STRETCH_NORMAL;
};

struct IsToRoundStruct {
  bool IsTopLeftNeedToRound;
  bool IsBottomLeftNeedToRound;
  bool IsTopRightNeedToRound;
  bool IsBottomRightNeedToRound;
  bool Hemispherical;
  IsToRoundStruct()
      : IsTopLeftNeedToRound(true),
        IsTopRightNeedToRound(true),
        IsBottomLeftNeedToRound(true),
        IsBottomRightNeedToRound(true),
        Hemispherical(false) {}
};

struct D2D {
  // Construct without window; call AttachWindow when HWND is ready.
  D2D(UIStyle& style);
  // No allocation or cross-thread locking while parking under the loader lock.
  static void DeferRelease(std::shared_ptr<D2D> d2d);
  static void ReleaseDeferred();
  // Allow constructing before window exists; attach window later to finish
  // init.
  void AttachWindow(HWND hwnd);
  bool IsReady() const {
    return dc && swapChain && visual && target && dcompDevice && bitmap &&
           m_pBrush;
  }
  ~D2D();
  void InitDirect2D();
  void InitDirectWriteResources();
  void InitDpiInfo();
  void InitFontFormats();
  PtTextFormat GetOrCreateTextFormat(const std::wstring& face,
                                     int point,
                                     DWRITE_WORD_WRAPPING wrap);
  void InitFontFormats(const wstring& label_font_face,
                       const int label_font_point,
                       const wstring& font_face,
                       const int font_point,
                       const wstring& comment_font_face,
                       const int comment_font_point);
  bool OnResize(UINT width, UINT height);
  void SetBrushColor(uint32_t color);
  void GetTextSize(const wstring& text,
                   size_t nCount,
                   PtTextFormat& pTextFormat,
                   LPSIZE lpSize);
  void SetFontFallback(PtTextFormat textFormat,
                       const std::vector<std::wstring>& fontVector);
  // Resolve a reserved font_face alias to a private font collection built from
  // the imported file. Returns false (never throws) when the token, file or
  // DWrite capability is unavailable; callers then use the system fallback.
  bool ResolveCandidateFontFace(const std::wstring& token,
                                CandidateFontFace& face);
  // Attach the system fallback so glyphs outside the imported face (for
  // example CJK text in a Latin-only font) still render.
  void SetSystemFontFallback(PtTextFormat textFormat);
  void ParseFontFace(const std::wstring& fontFaceStr,
                     DWRITE_FONT_WEIGHT& fontWeight,
                     DWRITE_FONT_STYLE& fontStyle,
                     DWRITE_FONT_STRETCH& fontStretch);
  HRESULT GetBmpFromIcon(HICON hIcon, ComPtr<ID2D1Bitmap1>& pBitmap);
  HRESULT GetCachedBmpFromIcon(HICON hIcon, ComPtr<ID2D1Bitmap1>& pBitmap);

  HRESULT CreateRoundedRectanglePath(const RECT& rc,
                                     float radius,
                                     const IsToRoundStruct& roundInfo,
                                     ComPtr<ID2D1PathGeometry>& pPathGeometry);
  HRESULT FillCutCornerRect(const CRect& rect, uint32_t color, int cut);
  HRESULT FillGeometry(const CRect& rect,
                       uint32_t color,
                       uint32_t radius,
                       IsToRoundStruct roundInfo,
                       bool to_blur = false);
  HRESULT DrawTextLayout(ComPtr<IDWriteTextLayout> pTextLayout,
                         float x,
                         float y,
                         uint32_t color);
  ComPtr<ID3D11Device> direct3dDevice;
  ComPtr<IDXGIDevice> dxgiDevice;
  ComPtr<IDXGIFactory2> dxFactory;
  ComPtr<IDXGISwapChain1> swapChain;
  ComPtr<ID2D1Factory2> d2Factory;
  ComPtr<ID2D1Device1> d2Device;
  ComPtr<ID2D1DeviceContext> dc;
  ComPtr<IDXGISurface2> surface;
  ComPtr<ID2D1Bitmap1> bitmap;
  ComPtr<IDCompositionDevice> dcompDevice;
  ComPtr<IDCompositionTarget> target;
  ComPtr<IDCompositionVisual> visual;
  PtTextFormat pPreeditFormat;
  PtTextFormat pTextFormat;
  PtTextFormat pLabelFormat;
  PtTextFormat pCommentFormat;
  ComPtr<IDWriteFactory2> m_pWriteFactory;
  ComPtr<ID2D1SolidColorBrush> m_pBrush;
  ComPtr<ID2D1PathGeometry> contourPaths[2];
  ComPtr<ID2D1PathGeometry> cutCornerPath;
  UINT cutCornerWidth = 0;
  UINT cutCornerHeight = 0;
  int cutCornerSize = 0;
  HICON cachedIcon = nullptr;
  ComPtr<ID2D1Bitmap1> cachedIconBitmap;
  struct CachedTextFormat {
    PtTextFormat format;
    uint64_t last_used;
  };

  static constexpr size_t kMaxTextFormatCacheEntries = 32;
  std::map<std::wstring, CachedTextFormat> textFormatCache;
  // Keyed by the content token carried in the reserved font_face alias.
  std::map<std::wstring, CandidateFontFace> candidateFontFaces;
  uint64_t textFormatCacheClock = 0;
  std::mutex cacheMutex;
  // clear caches that depend on device/context
  void ClearDeviceDependentCaches();
  // release per-window resources (swapchain/visual/bitmap/dc) without touching
  // shared devices if keepResourcesOnHide is true, ReleaseWindowResources will
  // be a no-op
  void ReleaseWindowResources();
  UIStyle& m_style;
  HWND m_hWnd;
  float m_dpiX;
  float m_dpiY;
  float m_dpiScaleFontPoint;
  float m_dpiScaleLayout;

 private:
  D2D* m_nextDeferred = nullptr;
  std::shared_ptr<D2D> m_deferredOwner;
};
}  // namespace weasel
#endif
