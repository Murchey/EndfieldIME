#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace weasel::deployer {

// One central-directory entry of a user supplied schema package. Names are
// normalized to "/"-separated paths relative to the archive root and are
// already checked against traversal, absolute paths and invalid characters.
struct ZipPackageEntry {
  std::wstring name;
  bool directory = false;
  std::uint64_t size = 0;         // declared uncompressed size
  std::uint64_t packed_size = 0;  // declared compressed size
  std::uint32_t method = 0;       // 0 = stored, 8 = deflate
  std::uint32_t crc = 0;
};

// Minimal, dependency free ZIP reader used by the schema package import.
//
// The reader intentionally supports only what Rime schema packages need:
// stored and deflated entries, no encryption, no multi-volume archives. It
// keeps the whole archive in memory (bounded) so the decompressor never has to
// trust offsets twice, and it never writes to disk: the caller decides which
// entries become files.
class ZipArchive {
 public:
  // Reads and validates the archive. Fails with a user facing message in
  // |error| for anything that is not a plain, trusted ZIP file.
  bool Open(const std::filesystem::path& archive, std::wstring* error);

  const std::vector<ZipPackageEntry>& entries() const { return entries_; }

  // Extracts entry |index| of entries() into |data| and verifies both the
  // declared size and the CRC-32 checksum.
  bool Extract(std::size_t index, std::vector<char>* data, 
               std::wstring* error) const;

  // Declared uncompressed size of every entry, used before extraction so a
  // hostile archive cannot expand without bound.
  std::uint64_t total_size() const;

 private:
  struct Layout {
    std::uint64_t local_offset = 0;
    std::uint64_t packed_size = 0;
  };

  std::vector<unsigned char> bytes_;
  std::vector<ZipPackageEntry> entries_;
  std::vector<Layout> layouts_;
};

}  // namespace weasel::deployer
