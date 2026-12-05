#pragma once

#include <windows.h>
#include <cstdint>
#include <limits>
#include <string_view>

namespace weasel::endfield {

// Each iterator is local to one call. Only the system DLL/function pointers
// are shared, and no submitted text leaves this function.
inline std::uint64_t CountCommittedCharacters(std::wstring_view text) {
  struct BreakApi {
    using Open = void*(__cdecl*)(int, const char*, const wchar_t*, int, int*);
    using Next = int(__cdecl*)(void*);
    using Close = void(__cdecl*)(void*);
    HMODULE module = LoadLibraryExW(L"icu.dll", nullptr,
                                    LOAD_LIBRARY_SEARCH_SYSTEM32);
    Open open = module ? reinterpret_cast<Open>(GetProcAddress(module, "ubrk_open")) : nullptr;
    Next next = module ? reinterpret_cast<Next>(GetProcAddress(module, "ubrk_next")) : nullptr;
    Close close = module ? reinterpret_cast<Close>(GetProcAddress(module, "ubrk_close")) : nullptr;
    ~BreakApi() { if (module) FreeLibrary(module); }
  };
  static const BreakApi api;
  if (text.empty())
    return 0;
  if (api.open && api.next && api.close &&
      text.size() <= static_cast<size_t>((std::numeric_limits<int>::max)())) {
    int error = 0;
    void* iterator = api.open(0, "", text.data(), static_cast<int>(text.size()), &error);
    if (iterator) {
      std::uint64_t count = 0;
      if (error <= 0) {
        while (api.next(iterator) != -1)
          ++count;
      }
      api.close(iterator);
      if (error <= 0)
        return count;
    }
  }
  // Windows 8.1 has no system ICU. Preserve supplementary characters as one
  // instead of counting UTF-16 storage units on that supported platform.
  std::uint64_t count = 0;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] >= 0xd800 && text[i] <= 0xdbff && i + 1 < text.size() &&
        text[i + 1] >= 0xdc00 && text[i + 1] <= 0xdfff)
      ++i;
    ++count;
  }
  return count;
}

}  // namespace weasel::endfield
