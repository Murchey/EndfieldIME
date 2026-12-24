#include "stdafx.h"
#include "ZipArchive.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <set>

namespace weasel::deployer {
namespace {

namespace fs = std::filesystem;

// A schema package is a few megabytes of YAML and dictionaries. The limits are
// deliberately generous but finite: they stop a hostile archive from turning a
// small download into an unbounded memory or disk consumption.
constexpr std::uint64_t kMaxArchiveBytes = 256ull * 1024 * 1024;
constexpr std::uint64_t kMaxEntryBytes = 128ull * 1024 * 1024;
constexpr std::uint64_t kMaxTotalBytes = 512ull * 1024 * 1024;
constexpr std::size_t kMaxEntries = 4096;

constexpr std::uint32_t kLocalSignature = 0x04034b50;
constexpr std::uint32_t kCentralSignature = 0x02014b50;
constexpr std::uint32_t kEndSignature = 0x06054b50;
constexpr std::uint32_t kZip64EndSignature = 0x06064b50;
constexpr std::uint32_t kZip64LocatorSignature = 0x07064b50;

std::uint16_t U16(const unsigned char* p) {
  return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}

std::uint32_t U32(const unsigned char* p) {
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) |
         (static_cast<std::uint32_t>(p[3]) << 24);
}

std::uint64_t U64(const unsigned char* p) {
  return static_cast<std::uint64_t>(U32(p)) |
         (static_cast<std::uint64_t>(U32(p + 4)) << 32);
}

// ZIP entry names are either flagged as UTF-8 or stored in the packer's
// local code page. Packages packed on a Chinese Windows frequently hold GBK
// bytes without the UTF-8 flag, and a system whose ANSI code page is already
// UTF-8 has no CP_ACP to translate them, so the Chinese code page is tried
// explicitly before falling back to the classic IBM one.
bool DecodeName(const unsigned char* raw,
                std::size_t size,
                bool utf8,
                std::wstring* result) {
  const auto convert = [&](UINT code_page) {
    const int length = static_cast<int>(size);
    const DWORD flags =
        (code_page == CP_UTF8 || code_page == 54936 /* GB18030 */)
            ? MB_ERR_INVALID_CHARS
            : 0;
    const int needed = MultiByteToWideChar(
        code_page, flags, reinterpret_cast<const char*>(raw), length, nullptr, 0);
    if (needed <= 0)
      return false;
    std::wstring text(static_cast<std::size_t>(needed), L'\0');
    if (MultiByteToWideChar(code_page, flags,
                            reinterpret_cast<const char*>(raw), length,
                            text.data(), needed) != needed)
      return false;
    *result = std::move(text);
    return true;
  };
  if (utf8)
    return convert(CP_UTF8);
  if (convert(CP_UTF8))
    return true;
  // GB18030 supersedes GBK and also covers the four-byte range, so it is the
  // safest single guess for an unflagged East Asian member name.
  if (convert(54936))
    return true;
  if (convert(CP_ACP))
    return true;
  return convert(437);
}

// Structural validation of an archive member path. The caller additionally
// enforces the file name policy; this only guarantees that a member always
// resolves inside the extraction root.
bool NormalizeEntryName(const std::wstring& raw, std::wstring* normalized) {
  std::wstring text = raw;
  std::replace(text.begin(), text.end(), L'\\', L'/');
  while (!text.empty() && text.back() == L'/')
    text.pop_back();
  if (text.empty())
    return false;
  if (text.size() > 1024)
    return false;
  if (text.front() == L'/' || text.find(L':') != std::wstring::npos)
    return false;
  std::wstring result;
  std::size_t begin = 0;
  for (;;) {
    const std::size_t end = text.find(L'/', begin);
    const std::size_t stop = end == std::wstring::npos ? text.size() : end;
    const std::wstring part = text.substr(begin, stop - begin);
    if (part.empty() || part == L"." || part == L"..")
      return false;
    if (std::any_of(part.begin(), part.end(),
                    [](wchar_t ch) {
                      return ch < 32 || ch == L'<' || ch == L'>' ||
                             ch == L'"' || ch == L'|' || ch == L'?' ||
                             ch == L'*';
                    }))
      return false;
    if (!result.empty())
      result += L'/';
    result += part;
    if (end == std::wstring::npos)
      break;
    begin = end + 1;
  }
  *normalized = result;
  return true;
}

// Case-insensitive identity, matching how Windows resolves the target files.
struct OrdinalCaseInsensitive {
  bool operator()(const std::wstring& a, const std::wstring& b) const {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) ==
           CSTR_LESS_THAN;
  }
};

std::array<std::uint32_t, 256> MakeCrcTable() {
  std::array<std::uint32_t, 256> table{};
  for (std::uint32_t n = 0; n < 256; ++n) {
    std::uint32_t c = n;
    for (int k = 0; k < 8; ++k)
      c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : (c >> 1);
    table[n] = c;
  }
  return table;
}

std::uint32_t Crc32(const unsigned char* data, std::size_t size) {
  static const std::array<std::uint32_t, 256> table = MakeCrcTable();
  std::uint32_t crc = 0xFFFFFFFFu;
  for (std::size_t i = 0; i < size; ++i)
    crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
  return crc ^ 0xFFFFFFFFu;
}

class BitReader {
 public:
  BitReader(const unsigned char* data, std::size_t size)
      : data_(data), size_(size) {}

  bool Bits(int count, std::uint32_t* value) {
    std::uint32_t result = 0;
    for (int i = 0; i < count; ++i) {
      if (bit_count_ == 0) {
        if (pos_ >= size_)
          return false;
        bit_buffer_ = data_[pos_++];
        bit_count_ = 8;
      }
      result |= static_cast<std::uint32_t>(bit_buffer_ & 1) << i;
      bit_buffer_ >>= 1;
      --bit_count_;
    }
    *value = result;
    return true;
  }

  void Align() {
    bit_buffer_ = 0;
    bit_count_ = 0;
  }

  std::size_t position() const { return pos_; }

  bool Skip(std::size_t count) {
    if (pos_ + count > size_)
      return false;
    pos_ += count;
    return true;
  }

  bool Copy(std::size_t count, std::vector<char>* out, std::size_t limit) {
    if (out->size() + count > limit)
      return false;
    if (pos_ + count > size_)
      return false;
    out->insert(out->end(), reinterpret_cast<const char*>(data_ + pos_),
                reinterpret_cast<const char*>(data_ + pos_ + count));
    pos_ += count;
    return true;
  }

 private:
  const unsigned char* data_;
  std::size_t size_;
  std::size_t pos_ = 0;
  std::uint32_t bit_buffer_ = 0;
  int bit_count_ = 0;
};

struct Huffman {
  std::array<short, 16> count{};
  std::array<short, 288> symbol{};
};

// Canonical Huffman table construction (the same shape zlib uses): incomplete
// codes are accepted so damaged archives are reported by CRC instead of leaking
// an out-of-range read.
bool BuildHuffman(const short* lengths,
                  int symbols,
                  Huffman* table,
                  std::wstring* error) {
  table->count.fill(0);
  for (int i = 0; i < symbols; ++i) {
    const int length = lengths[i];
    if (length < 0 || length > 15) {
      *error = L"压缩包内含无效的压缩数据。";
      return false;
    }
    ++table->count[static_cast<std::size_t>(length)];
  }
  if (table->count[0] == symbols)
    return true;  // no codes at all
  int left = 1;
  for (int length = 1; length <= 15; ++length) {
    left <<= 1;
    left -= table->count[static_cast<std::size_t>(length)];
    if (left < 0) {
      *error = L"压缩包内含无效的压缩数据。";
      return false;
    }
  }
  std::array<short, 16> offsets{};
  offsets[1] = 0;
  for (int length = 1; length < 15; ++length)
    offsets[static_cast<std::size_t>(length + 1)] =
        static_cast<short>(offsets[static_cast<std::size_t>(length)] +
                           table->count[static_cast<std::size_t>(length)]);
  for (int i = 0; i < symbols; ++i) {
    const int length = lengths[i];
    if (length != 0)
      table->symbol[static_cast<std::size_t>(
          offsets[static_cast<std::size_t>(length)]++)] = static_cast<short>(i);
  }
  return true;
}

bool DecodeSymbol(BitReader* reader, const Huffman& table, int* symbol) {
  int code = 0;
  int first = 0;
  int index = 0;
  for (int length = 1; length <= 15; ++length) {
    std::uint32_t bit = 0;
    if (!reader->Bits(1, &bit))
      return false;
    code |= static_cast<int>(bit);
    const int count = table.count[static_cast<std::size_t>(length)];
    if (code - count < first) {
      const int value = table.symbol[static_cast<std::size_t>(index + (code - first))];
      *symbol = value;
      return true;
    }
    index += count;
    first += count;
    first <<= 1;
    code <<= 1;
  }
  return false;
}

const std::array<int, 29> kLengthBase = {
    3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
    31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
const std::array<int, 29> kLengthExtra = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
    2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const std::array<int, 30> kDistanceBase = {
    1,    2,    3,    4,    5,    7,     9,     13,    17,   25,
    33,   49,   65,   97,   129,  193,   257,   385,   513,  769,
    1025, 1537, 2049, 3073, 4097, 6145,  8193,  12289, 16385, 24577};
const std::array<int, 30> kDistanceExtra = {
    0, 0, 0, 0, 1, 1, 2, 2, 3,  3,  4,  4,  5,  5,  6,
    6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

bool InflateBlock(BitReader* reader,
                  const Huffman& literals,
                  const Huffman& distances,
                  std::size_t limit,
                  std::vector<char>* out,
                  std::wstring* error) {
  for (;;) {
    int symbol = 0;
    if (!DecodeSymbol(reader, literals, &symbol)) {
      *error = L"压缩数据已损坏，无法解压方案包。";
      return false;
    }
    if (symbol < 256) {
      if (out->size() >= limit) {
        *error = L"方案包解压后超过大小上限。";
        return false;
      }
      out->push_back(static_cast<char>(symbol));
      continue;
    }
    if (symbol == 256)
      return true;
    symbol -= 257;
    if (symbol >= static_cast<int>(kLengthBase.size())) {
      *error = L"压缩数据已损坏，无法解压方案包。";
      return false;
    }
    std::uint32_t extra = 0;
    const int length_bits = kLengthExtra[static_cast<std::size_t>(symbol)];
    if (length_bits && !reader->Bits(length_bits, &extra)) {
      *error = L"压缩数据已损坏，无法解压方案包。";
      return false;
    }
    const std::size_t length = static_cast<std::size_t>(
        kLengthBase[static_cast<std::size_t>(symbol)] + static_cast<int>(extra));
    int distance_symbol = 0;
    if (!DecodeSymbol(reader, distances, &distance_symbol) ||
        distance_symbol >= static_cast<int>(kDistanceBase.size())) {
      *error = L"压缩数据已损坏，无法解压方案包。";
      return false;
    }
    extra = 0;
    const int distance_bits =
        kDistanceExtra[static_cast<std::size_t>(distance_symbol)];
    if (distance_bits && !reader->Bits(distance_bits, &extra)) {
      *error = L"压缩数据已损坏，无法解压方案包。";
      return false;
    }
    const std::size_t distance = static_cast<std::size_t>(
        kDistanceBase[static_cast<std::size_t>(distance_symbol)] +
        static_cast<int>(extra));
    if (distance > out->size() || out->size() + length > limit) {
      *error = L"压缩数据已损坏，无法解压方案包。";
      return false;
    }
    const std::size_t begin = out->size() - distance;
    for (std::size_t i = 0; i < length; ++i)
      out->push_back((*out)[begin + i]);
  }
}

bool InflateRaw(const unsigned char* data,
                std::size_t size,
                std::size_t limit,
                std::vector<char>* out,
                std::wstring* error) {
  BitReader reader(data, size);
  for (;;) {
    std::uint32_t last = 0, type = 0;
    if (!reader.Bits(1, &last) || !reader.Bits(2, &type)) {
      *error = L"压缩数据不完整，无法解压方案包。";
      return false;
    }
    if (type == 0) {
      reader.Align();
      const std::size_t pos = reader.position();
      if (pos + 4 > size) {
        *error = L"压缩数据不完整，无法解压方案包。";
        return false;
      }
      const std::size_t length =
          static_cast<std::size_t>(data[pos] | (data[pos + 1] << 8));
      const std::size_t complement =
          static_cast<std::size_t>(data[pos + 2] | (data[pos + 3] << 8));
      if ((length ^ 0xFFFFu) != complement) {
        *error = L"压缩数据已损坏，无法解压方案包。";
        return false;
      }
      // The LEN/NLEN pair is aligned on a byte boundary; step over it and
      // copy the stored payload verbatim.
      if (!reader.Skip(4) || !reader.Copy(length, out, limit)) {
        *error = L"压缩数据已损坏，无法解压方案包。";
        return false;
      }
      if (last)
        return true;
      continue;
    }
    Huffman literals;
    Huffman distances;
    if (type == 1) {
      std::array<short, 288> literal_lengths{};
      for (int i = 0; i < 144; ++i) literal_lengths[static_cast<std::size_t>(i)] = 8;
      for (int i = 144; i < 256; ++i) literal_lengths[static_cast<std::size_t>(i)] = 9;
      for (int i = 256; i < 280; ++i) literal_lengths[static_cast<std::size_t>(i)] = 7;
      for (int i = 280; i < 288; ++i) literal_lengths[static_cast<std::size_t>(i)] = 8;
      std::array<short, 30> distance_lengths{};
      distance_lengths.fill(5);
      if (!BuildHuffman(literal_lengths.data(), 288, &literals, error) ||
          !BuildHuffman(distance_lengths.data(), 30, &distances, error))
        return false;
    } else if (type == 2) {
      std::uint32_t hlit = 0, hdist = 0, hclen = 0;
      if (!reader.Bits(5, &hlit) || !reader.Bits(5, &hdist) ||
          !reader.Bits(4, &hclen)) {
        *error = L"压缩数据不完整，无法解压方案包。";
        return false;
      }
      const int literal_count = static_cast<int>(hlit) + 257;
      const int distance_count = static_cast<int>(hdist) + 1;
      const int code_count = static_cast<int>(hclen) + 4;
      static const int kOrder[19] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                     11, 4,  12, 3, 13, 2, 14, 1, 15};
      std::array<short, 288> literal_lengths{};
      std::array<short, 30> distance_lengths{};
      std::array<short, 19> code_lengths{};
      for (int i = 0; i < code_count; ++i) {
        std::uint32_t value = 0;
        if (!reader.Bits(3, &value)) {
          *error = L"压缩数据不完整，无法解压方案包。";
          return false;
        }
        code_lengths[static_cast<std::size_t>(kOrder[i])] =
            static_cast<short>(value);
      }
      Huffman codes;
      if (!BuildHuffman(code_lengths.data(), 19, &codes, error))
        return false;
      std::vector<short> lengths;
      lengths.reserve(static_cast<std::size_t>(literal_count + distance_count));
      while (lengths.size() <
             static_cast<std::size_t>(literal_count + distance_count)) {
        int symbol = 0;
        if (!DecodeSymbol(&reader, codes, &symbol)) {
          *error = L"压缩数据已损坏，无法解压方案包。";
          return false;
        }
        if (symbol < 16) {
          lengths.push_back(static_cast<short>(symbol));
          continue;
        }
        std::uint32_t extra = 0;
        int repeat = 0;
        short value = 0;
        if (symbol == 16) {
          if (lengths.empty() || !reader.Bits(2, &extra)) {
            *error = L"压缩数据已损坏，无法解压方案包。";
            return false;
          }
          repeat = 3 + static_cast<int>(extra);
          value = lengths.back();
        } else if (symbol == 17) {
          if (!reader.Bits(3, &extra)) {
            *error = L"压缩数据已损坏，无法解压方案包。";
            return false;
          }
          repeat = 3 + static_cast<int>(extra);
        } else {
          if (!reader.Bits(7, &extra)) {
            *error = L"压缩数据已损坏，无法解压方案包。";
            return false;
          }
          repeat = 11 + static_cast<int>(extra);
        }
        if (lengths.size() + static_cast<std::size_t>(repeat) >
            static_cast<std::size_t>(literal_count + distance_count)) {
          *error = L"压缩数据已损坏，无法解压方案包。";
          return false;
        }
        lengths.insert(lengths.end(), static_cast<std::size_t>(repeat), value);
      }
      for (int i = 0; i < literal_count; ++i)
        literal_lengths[static_cast<std::size_t>(i)] =
            lengths[static_cast<std::size_t>(i)];
      for (int i = 0; i < distance_count; ++i)
        distance_lengths[static_cast<std::size_t>(i)] =
            lengths[static_cast<std::size_t>(literal_count + i)];
      if (!BuildHuffman(literal_lengths.data(), literal_count, &literals,
                        error) ||
          !BuildHuffman(distance_lengths.data(), distance_count, &distances,
                        error))
        return false;
    } else {
      *error = L"压缩包使用了不受支持的压缩方式。";
      return false;
    }
    if (!InflateBlock(&reader, literals, distances, limit, out, error))
      return false;
    if (last)
      return true;
  }
}

}  // namespace

bool ZipArchive::Open(const fs::path& archive, std::wstring* error) {
  bytes_.clear();
  entries_.clear();
  layouts_.clear();
  std::error_code probe;
  const auto size = fs::file_size(archive, probe);
  if (probe || size == 0) {
    *error = L"压缩包不存在或为空：\n" + archive.wstring();
    return false;
  }
  if (size > kMaxArchiveBytes) {
    *error = L"压缩包超过 256 MiB，请拆分后再导入。";
    return false;
  }
  std::ifstream stream(archive, std::ios::binary);
  if (!stream) {
    *error = L"无法打开压缩包：\n" + archive.wstring();
    return false;
  }
  bytes_.resize(static_cast<std::size_t>(size));
  if (!stream.read(reinterpret_cast<char*>(bytes_.data()),
                   static_cast<std::streamsize>(bytes_.size()))) {
    *error = L"无法读取压缩包：\n" + archive.wstring();
    return false;
  }

  const auto* base = bytes_.data();
  if (bytes_.size() < 22) {
    *error = L"这不是有效的 ZIP 压缩包。";
    return false;
  }
  std::size_t end = bytes_.size() - 22;
  bool found = false;
  const std::size_t lowest =
      bytes_.size() > 22 + 0xFFFF ? bytes_.size() - 22 - 0xFFFF : 0;
  for (;;) {
    if (U32(base + end) == kEndSignature) {
      found = true;
      break;
    }
    if (end == lowest)
      break;
    --end;
  }
  if (!found) {
    *error = L"这不是有效的 ZIP 压缩包。";
    return false;
  }
  const std::uint16_t disk = U16(base + end + 4);
  const std::uint16_t central_disk = U16(base + end + 6);
  const std::uint16_t entries_on_disk = U16(base + end + 8);
  std::uint64_t entry_count = U16(base + end + 10);
  std::uint64_t central_size = U32(base + end + 12);
  std::uint64_t central_offset = U32(base + end + 16);
  if (disk != 0 || central_disk != 0 || entries_on_disk != entry_count) {
    *error = L"不支持分卷 ZIP 压缩包，请重新打包为单个文件。";
    return false;
  }
  if (entry_count == 0xFFFF || central_size == 0xFFFFFFFF ||
      central_offset == 0xFFFFFFFF) {
    if (end >= 20 && U32(base + end - 20) == kZip64LocatorSignature) {
      const std::uint64_t record_offset = U64(base + end - 20 + 8);
      if (record_offset + 56 > bytes_.size() ||
          U32(base + record_offset) != kZip64EndSignature) {
        *error = L"压缩包的 ZIP64 目录已损坏。";
        return false;
      }
      const unsigned char* record = base + record_offset;
      // The 64-bit record holds the real counts; a hostile value is kept as
      // is so the entry limit below reports it instead of wrapping around.
      entry_count = U64(record + 32);
      central_size = U64(record + 40);
      central_offset = U64(record + 48);
    }
  }
  if (central_offset > bytes_.size() ||
      central_size > bytes_.size() - central_offset) {
    *error = L"压缩包的中央目录超出文件范围。";
    return false;
  }
  if (entry_count > kMaxEntries) {
    *error = L"压缩包条目过多，超过 4096 个。";
    return false;
  }

  std::size_t pos = static_cast<std::size_t>(central_offset);
  const std::size_t central_end = pos + static_cast<std::size_t>(central_size);
  std::set<std::wstring, OrdinalCaseInsensitive> seen_names;
  std::uint64_t declared_total = 0;
  for (std::uint64_t i = 0; i < entry_count; ++i) {
    if (pos + 46 > central_end || U32(base + pos) != kCentralSignature) {
      *error = L"压缩包的条目信息已损坏。";
      return false;
    }
    const unsigned char* record = base + pos;
    const std::uint16_t flags = U16(record + 8);
    const std::uint16_t method = U16(record + 10);
    const std::uint32_t crc = U32(record + 16);
    std::uint64_t packed = U32(record + 20);
    std::uint64_t unpacked = U32(record + 24);
    const std::uint16_t name_length = U16(record + 28);
    const std::uint16_t extra_length = U16(record + 30);
    const std::uint16_t comment_length = U16(record + 32);
    std::uint64_t local_offset = U32(record + 42);
    const std::size_t entry_size =
        46ull + name_length + extra_length + comment_length;
    if (pos + entry_size > central_end) {
      *error = L"压缩包的条目信息已损坏。";
      return false;
    }
    // ZIP64 extended information carries the real 64-bit sizes.
    std::size_t extra = pos + 46 + name_length;
    const std::size_t extra_end = extra + extra_length;
    while (extra + 4 <= extra_end) {
      const std::uint16_t type = U16(base + extra);
      const std::uint16_t length = U16(base + extra + 2);
      if (extra + 4 + length > extra_end) break;
      if (type == 0x0001) {
        const unsigned char* field = base + extra + 4;
        std::size_t consumed = 0;
        if (unpacked == 0xFFFFFFFF && consumed + 8 <= length) {
          unpacked = U64(field + consumed);
          consumed += 8;
        }
        if (packed == 0xFFFFFFFF && consumed + 8 <= length) {
          packed = U64(field + consumed);
          consumed += 8;
        }
        if (local_offset == 0xFFFFFFFF && consumed + 8 <= length)
          local_offset = U64(field + consumed);
      }
      extra += 4 + length;
    }
    std::wstring name;
    if (!DecodeName(base + pos + 46, name_length, (flags & 0x0800) != 0, &name)) {
      *error = L"压缩包内含无法识别的文件名。";
      return false;
    }
    const bool directory = !name.empty() && name.back() == L'/';
    std::wstring normalized;
    if (directory) {
      // Directory records only carry structure; the extraction recreates every
      // parent from the file paths themselves.
      pos += entry_size;
      continue;
    }
    if (!NormalizeEntryName(name, &normalized)) {
      *error = L"压缩包内含不安全的路径：\n" + name;
      return false;
    }
    if (flags & 0x0001) {
      *error = L"不支持加密的 ZIP 压缩包。";
      return false;
    }
    if (method != 0 && method != 8) {
      *error = L"压缩包使用了不受支持的压缩方式（仅支持存储与 Deflate）。";
      return false;
    }
    if (unpacked > kMaxEntryBytes) {
      *error = L"压缩包内单个文件超过 128 MiB：\n" + normalized;
      return false;
    }
    if (local_offset + 30 > bytes_.size() ||
        U32(base + static_cast<std::size_t>(local_offset)) != kLocalSignature) {
      *error = L"压缩包的本地文件头已损坏。";
      return false;
    }
    const std::size_t local = static_cast<std::size_t>(local_offset);
    const std::size_t data_offset = local + 30 + U16(base + local + 26) +
                                   U16(base + local + 28);
    if (data_offset > bytes_.size() ||
        packed > bytes_.size() - data_offset) {
      *error = L"压缩包的本地文件超出范围。";
      return false;
    }
    // A duplicate or case-colliding member would silently overwrite another
    // while the archive is unpacked, so the whole archive is refused instead.
    if (!seen_names.insert(normalized).second) {
      *error = L"压缩包内含重复或大小写冲突的路径：\n" + normalized;
      return false;
    }
    declared_total += unpacked;
    if (declared_total > kMaxTotalBytes) {
      *error = L"压缩包解压后总计超过 512 MiB，请拆分后再导入。";
      return false;
    }
    entries_.push_back({normalized, false, unpacked, packed, method, crc});
    layouts_.push_back({static_cast<std::uint64_t>(data_offset), packed});
    pos += entry_size;
  }
  if (entries_.empty()) {
    *error = L"压缩包里没有任何文件。";
    return false;
  }
  return true;
}

bool ZipArchive::Extract(std::size_t index,
                         std::vector<char>* data,
                         std::wstring* error) const {
  if (index >= entries_.size()) {
    *error = L"压缩包条目索引无效。";
    return false;
  }
  const auto& entry = entries_[index];
  const auto& layout = layouts_[index];
  const auto* source = bytes_.data() + static_cast<std::size_t>(layout.local_offset);
  data->clear();
  data->reserve(static_cast<std::size_t>((std::min)(entry.size, kMaxEntryBytes)));
  if (entry.method == 0) {
    if (entry.packed_size != entry.size) {
      *error = L"压缩包的存储条目大小不一致：\n" + entry.name;
      return false;
    }
    data->assign(reinterpret_cast<const char*>(source),
                 reinterpret_cast<const char*>(source + entry.packed_size));
  } else if (!InflateRaw(source, static_cast<std::size_t>(entry.packed_size),
                         static_cast<std::size_t>(kMaxEntryBytes), data, error)) {
    return false;
  }
  if (data->size() != entry.size) {
    *error = L"压缩包条目解压后大小不符：\n" + entry.name;
    return false;
  }
  if (Crc32(reinterpret_cast<const unsigned char*>(data->data()), data->size()) !=
      entry.crc) {
    *error = L"压缩包条目校验失败，文件可能已损坏：\n" + entry.name;
    return false;
  }
  return true;
}

std::uint64_t ZipArchive::total_size() const {
  std::uint64_t total = 0;
  for (const auto& entry : entries_)
    total += entry.size;
  return total;
}

}  // namespace weasel::deployer
