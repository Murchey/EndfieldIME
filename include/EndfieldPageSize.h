#pragma once

// Planning for the Rime menu/page_size patch written by the appearance save
// transaction, plus a bounded reader for the literal patch-key form. Kept free
// of Rime and Win32 so the ownership rules and the file form can be tested
// without a deployment.

#include <charconv>
#include <string_view>

namespace weasel {

inline constexpr int kEndfieldPageSizeInherit = 0;
inline constexpr int kEndfieldPageSizeMin = 1;
inline constexpr int kEndfieldPageSizeMax = 9;
inline constexpr int kEndfieldPageSizeUnset = -1;

inline constexpr std::string_view kEndfieldPageSizePatchKey = "menu/page_size";

inline bool ValidEndfieldPageSize(int value) {
  return value >= kEndfieldPageSizeMin && value <= kEndfieldPageSizeMax;
}

// Bookkeeping persisted in endfield.appearance.yaml. |previous| is the
// user-authored patch value this product replaced (-1 when there was none);
// |applied| is the value this product last wrote (-1 when it never wrote).
struct EndfieldPageSizeState {
  bool owned = false;
  int previous = kEndfieldPageSizeUnset;
  int applied = kEndfieldPageSizeUnset;
};

enum class EndfieldPageSizeAction { kNone, kWrite, kRemove };

struct EndfieldPageSizePlan {
  EndfieldPageSizeAction action = EndfieldPageSizeAction::kNone;
  int value = 0;
  EndfieldPageSizeState state;
};

// Plans one appearance save.
//
//   desired          0 follows the deployed configuration; 1..9 patches it.
//   patch_present    whether default.custom.yaml currently has menu/page_size.
//   patch_value      that value when present.
//
// Rules:
//  - A patch whose value differs from the one this product last wrote belongs
//    to the user. It is never removed; when the preference is switched off it
//    is left exactly as authored.
//  - The first write captures the user's pre-existing value. Switching back to
//    0 restores that value, or removes only our own key when none existed.
//  - If the user edits the patch after this product wrote it, their new value
//    becomes the restore baseline.
inline EndfieldPageSizePlan PlanEndfieldPageSize(
    const EndfieldPageSizeState& current,
    int desired,
    bool patch_present,
    int patch_value) {
  EndfieldPageSizePlan plan;
  plan.state = current;
  if (!ValidEndfieldPageSize(desired)) {
    if (!current.owned)
      return plan;
    const bool still_ours = patch_present && current.applied >= 0 &&
                            patch_value == current.applied;
    if (still_ours) {
      if (current.previous >= 1) {
        plan.action = EndfieldPageSizeAction::kWrite;
        plan.value = current.previous;
      } else {
        plan.action = EndfieldPageSizeAction::kRemove;
      }
    }
    // Forgetting ownership is correct in both branches: after a restore we own
    // nothing, and a patch the user replaced is theirs from now on.
    plan.state = EndfieldPageSizeState{};
    return plan;
  }

  if (!current.owned) {
    if (patch_present && patch_value == desired) {
      // An independent patch already asks for this page size. Do not claim it.
      return plan;
    }
    plan.state.owned = true;
    plan.state.previous = patch_present ? patch_value : kEndfieldPageSizeUnset;
    plan.state.applied = desired;
    plan.action = EndfieldPageSizeAction::kWrite;
    plan.value = desired;
    return plan;
  }

  if (patch_present && current.applied >= 0 && patch_value != current.applied)
    plan.state.previous = patch_value;  // the user edited it after our write
  plan.state.applied = desired;
  if (!patch_present || patch_value != desired) {
    plan.action = EndfieldPageSizeAction::kWrite;
    plan.value = desired;
  }
  return plan;
}

// Result of reading the flat patch map of a Rime custom-settings file.
// |present| is true when the literal menu/page_size key exists; |value| is -1
// when the scalar cannot be read as an integer (the key is still present and
// must not be claimed as ours).
struct EndfieldPageSizePatch {
  bool present = false;
  int value = kEndfieldPageSizeUnset;
};

namespace endfield_page_size_detail {

inline std::string_view TrimPageSize(std::string_view text) {
  const auto first = text.find_first_not_of(" \t\r");
  if (first == std::string_view::npos)
    return {};
  const auto last = text.find_last_not_of(" \t\r");
  return text.substr(first, last - first + 1);
}

inline bool EndfieldPageSizeKeyIsPatch(std::string_view line) {
  if (line.substr(0, 6) != "patch:")
    return false;
  if (line.size() == 6)
    return true;
  const char next = line[6];
  return next == ' ' || next == '\t' || next == '#' || next == '{' ||
         next == '[';
}

// Parses one scalar from a flat patch value. Quoted integers and a trailing
// comment are accepted; anything else is treated as unreadable (-1).
inline int PageSizeScalar(std::string_view text) {
  size_t hash = std::string_view::npos;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '#') {
      hash = i;
      break;
    }
  }
  if (hash != std::string_view::npos &&
      (hash == 0 || text[hash - 1] == ' ' || text[hash - 1] == '\t'))
    text = TrimPageSize(text.substr(0, hash));
  if (text.size() >= 2 &&
      ((text.front() == '"' && text.back() == '"') ||
       (text.front() == '\'' && text.back() == '\'')))
    text = text.substr(1, text.size() - 2);
  if (text.empty())
    return kEndfieldPageSizeUnset;
  int value = 0;
  const auto parsed =
      std::from_chars(text.data(), text.data() + text.size(), value);
  if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size())
    return kEndfieldPageSizeUnset;
  return value;
}

// Splits one block-map entry at its first unquoted colon.
inline bool SplitPageSizeEntry(std::string_view entry,
                               std::string_view* key,
                               std::string_view* value) {
  if (entry.empty() || entry.front() == '#' || entry.front() == '-')
    return false;
  if (entry.front() == '"' || entry.front() == '\'') {
    const char quote = entry.front();
    size_t close = 1;
    for (; close < entry.size(); ++close) {
      if (entry[close] == quote) {
        if (quote == '\'' && close + 1 < entry.size() &&
            entry[close + 1] == '\'') {
          ++close;  // YAML '' escape
          continue;
        }
        if (quote == '"' && close > 0 && entry[close - 1] == '\\')
          continue;
        break;
      }
    }
    if (close >= entry.size())
      return false;
    *key = entry.substr(1, close - 1);
    auto rest = TrimPageSize(entry.substr(close + 1));
    if (rest.empty() || rest.front() != ':')
      return false;
    *value = TrimPageSize(rest.substr(1));
    return true;
  }
  const auto colon = entry.find(':');
  if (colon == std::string_view::npos)
    return false;
  *key = TrimPageSize(entry.substr(0, colon));
  *value = TrimPageSize(entry.substr(colon + 1));
  return true;
}

// Parses an inline patch map such as {"menu/page_size": 3}; bounded to one
// flat level because patch keys are scalars.
inline EndfieldPageSizePatch ReadInlinePatch(std::string_view flow) {
  EndfieldPageSizePatch patch;
  const auto open = flow.find('{');
  const auto close = flow.find('}', open == std::string_view::npos ? 0 : open);
  if (open == std::string_view::npos || close == std::string_view::npos)
    return patch;
  flow = flow.substr(open + 1, close - open - 1);
  size_t start = 0;
  while (start <= flow.size()) {
    auto comma = flow.find(',', start);
    if (comma == std::string_view::npos)
      comma = flow.size();
    std::string_view item = TrimPageSize(flow.substr(start, comma - start));
    start = comma + 1;
    if (item.empty())
      continue;
    std::string_view key, value;
    if (!SplitPageSizeEntry(item, &key, &value))
      continue;
    if (key != kEndfieldPageSizePatchKey)
      continue;
    patch.present = true;
    patch.value = PageSizeScalar(value);
    return patch;
  }
  return patch;
}

}  // namespace endfield_page_size_detail

// Reads the literal flat patch key from a Rime custom-settings file.
//
// Rime's path syntax splits every '/', but its custom-settings writer stores
// patch keys literally to preserve patch semantics: the file has "patch:"
// followed by "menu/page_size": 3 (or the unquoted user form). A
// config_get_int("patch/menu/page_size") lookup cannot address that key, so
// read the bounded flat form here instead. Only the top-level patch map is
// inspected; unrelated patches are ignored and never matched by prefix.
inline EndfieldPageSizePatch ReadEndfieldPageSizePatch(std::string_view yaml) {
  using namespace endfield_page_size_detail;
  EndfieldPageSizePatch patch;
  if (yaml.size() >= 3 && static_cast<unsigned char>(yaml[0]) == 0xEF &&
      static_cast<unsigned char>(yaml[1]) == 0xBB &&
      static_cast<unsigned char>(yaml[2]) == 0xBF)
    yaml.remove_prefix(3);

  bool in_patch = false;
  bool indent_known = false;
  size_t entry_indent = 0;
  for (size_t pos = 0; pos < yaml.size();) {
    auto end = yaml.find('\n', pos);
    if (end == std::string_view::npos)
      end = yaml.size();
    std::string_view line = yaml.substr(pos, end - pos);
    pos = end + 1;
    if (!line.empty() && line.back() == '\r')
      line.remove_suffix(1);
    if (line.empty())
      continue;

    size_t indent = 0;
    while (indent < line.size() &&
           (line[indent] == ' ' || line[indent] == '\t'))
      ++indent;
    const std::string_view trimmed = TrimPageSize(line.substr(indent));
    if (trimmed.empty() || trimmed.front() == '#')
      continue;

    if (!in_patch) {
      if (indent != 0 || !EndfieldPageSizeKeyIsPatch(trimmed))
        continue;
      in_patch = true;
      auto rest = TrimPageSize(trimmed.substr(6));
      if (!rest.empty() && rest.front() == '{')
        return ReadInlinePatch(rest);  // inline patch map ends the scan
      if (!rest.empty() && rest.front() == '[')
        return patch;  // a list is not the page-size form
      continue;
    }

    if (indent == 0)
      return patch;  // dedented to the next top-level key
    if (!indent_known) {
      entry_indent = indent;
      indent_known = true;
    }
    if (indent != entry_indent)
      continue;  // nested value content, or a deeper map
    std::string_view key, value;
    if (!SplitPageSizeEntry(trimmed, &key, &value))
      continue;
    if (key != kEndfieldPageSizePatchKey)
      continue;
    patch.present = true;
    patch.value = PageSizeScalar(value);
    return patch;
  }
  return patch;
}

}  // namespace weasel
