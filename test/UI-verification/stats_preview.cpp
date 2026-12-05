#include <windows.h>
#include <commctrl.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "InputStatsWindow.h"

namespace {

std::wstring DayOffset(int days_ago) {
  SYSTEMTIME now{};
  GetLocalTime(&now);
  FILETIME file_time{};
  if (!SystemTimeToFileTime(&now, &file_time))
    return L"1970-01-01";
  ULARGE_INTEGER ticks{};
  ticks.LowPart = file_time.dwLowDateTime;
  ticks.HighPart = file_time.dwHighDateTime;
  const unsigned long long per_day = 864000000000ull;
  if (ticks.QuadPart <= per_day * static_cast<unsigned long long>(days_ago))
    return L"1970-01-01";
  ticks.QuadPart -= per_day * static_cast<unsigned long long>(days_ago);
  FILETIME earlier{};
  earlier.dwLowDateTime = ticks.LowPart;
  earlier.dwHighDateTime = ticks.HighPart;
  SYSTEMTIME day{};
  if (!FileTimeToSystemTime(&earlier, &day))
    return L"1970-01-01";
  wchar_t buffer[16] = {};
  swprintf_s(buffer, L"%04u-%02u-%02u", day.wYear, day.wMonth, day.wDay);
  return buffer;
}

std::string NarrowAscii(const std::wstring& text) {
  std::string narrowed;
  narrowed.reserve(text.size());
  for (const wchar_t character : text)
    narrowed.push_back(static_cast<char>(character));
  return narrowed;
}

void WriteMalformed(const std::filesystem::path& directory) {
  std::filesystem::create_directories(directory);
  std::ofstream file(directory / L"endfield.input-stats.tsv",
                     std::ios::binary | std::ios::trunc);
  file << "# deliberately malformed fixture\nversion\t1\nlifetime\t1\t2\t0\t4\t5\n"
          "day\t2026-13-40\t1\t2\t0\t4\t5\n";
}

void Seed(const std::filesystem::path& directory) {
  std::filesystem::create_directories(directory);
  const unsigned long long characters[14] = {
      1420, 980, 132, 2670, 310, 1840, 540, 2210,
      760, 1150, 80, 420, 1480, 930};
  const unsigned long long keys[14] = {
      286, 221, 48, 512, 92, 378, 141, 460, 176, 251, 33, 108, 302, 214};
  const unsigned long long deletes[14] = {
      18, 15, 4, 39, 8, 27, 11, 33, 13, 19, 3, 9, 22, 16};
  const unsigned long long active[14] = {
      78000, 54000, 12000, 132000, 21000, 98000, 31000, 116000,
      44000, 64000, 7000, 28000, 82000, 51000};
  const unsigned long long peaks[14] = {
      268, 221, 96, 342, 120, 287, 168, 305,
      194, 236, 72, 145, 259, 211};

  unsigned long long lifetime_chars = 20480;
  unsigned long long lifetime_keys = 4120;
  unsigned long long lifetime_deletes = 265;
  unsigned long long lifetime_active = 507000;
  unsigned long long lifetime_peak = 412;
  for (int index = 0; index < 14; ++index) {
    lifetime_chars += characters[index];
    lifetime_keys += keys[index];
    lifetime_deletes += deletes[index];
    lifetime_active += active[index];
    if (peaks[index] > lifetime_peak)
      lifetime_peak = peaks[index];
  }

  std::ofstream file(directory / L"endfield.input-stats.tsv",
                     std::ios::binary | std::ios::trunc);
  file << "# EndfieldIME aggregate input statistics (counts and durations "
          "only)\n";
  file << "version\t1\n";
  file << "lifetime\t" << lifetime_chars << '\t' << lifetime_keys << '\t'
       << lifetime_deletes << '\t' << lifetime_active << '\t' << lifetime_peak
       << '\n';
  for (int index = 13; index >= 0; --index) {
    const std::string day = NarrowAscii(DayOffset(index));
    file << "day\t" << day << '\t' << characters[index] << '\t' << keys[index]
         << '\t' << deletes[index] << '\t' << active[index] << '\t'
         << peaks[index] << '\n';
  }
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  if (argc < 2) {
    std::fwprintf(stderr, L"usage: stats_preview <data-dir> [--seed|--empty|--malformed|--missing]\n");
    return 2;
  }
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  INITCOMMONCONTROLSEX controls{sizeof(INITCOMMONCONTROLSEX),
                               ICC_STANDARD_CLASSES};
  InitCommonControlsEx(&controls);

  std::error_code error;
  const std::filesystem::path directory =
      std::filesystem::absolute(argv[1], error);
  if (error)
    return 3;
  std::wstring mode = argc > 2 ? argv[2] : L"--seed";
  if (mode == L"--seed")
    Seed(directory);
  else if (mode == L"--malformed")
    WriteMalformed(directory);
  else if (mode == L"--empty")
    std::filesystem::create_directories(directory);

  return weasel::deployer::ShowInputStatsWindow(directory);
}
