#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace itch {

// One message inside the reader's buffer. Valid until the next call to next().
struct RawMessage {
    const uint8_t* data = nullptr;   // data[0] is the ITCH type byte
    uint16_t len = 0;
};

// Reads Nasdaq's "BinaryFILE" format, which the sample ITCH files use:
//
//   [2-byte big-endian length][message of that length][length][message]...
//
// The file is read in large chunks into one buffer. A message can straddle the end of a
// chunk; when that happens the unread tail is moved to the front and the rest is read
// in behind it, so every message handed out is contiguous in memory.
class FileReader {
public:
    // Smallest buffer that can hold any frame: 2-byte length + up to 65535 bytes.
    static constexpr size_t kMinBuffer = 2 + 65535;

    explicit FileReader(const std::string& path, size_t buffer_size = 1 << 20);
    ~FileReader();
    FileReader(const FileReader&) = delete;
    FileReader& operator=(const FileReader&) = delete;

    bool ok() const { return file_ != nullptr; }

    // Next message, or false at end of file. If the file ends in the middle of a frame,
    // returns false and truncated() becomes true.
    bool next(RawMessage& out);

    bool truncated() const { return truncated_; }
    uint64_t bytesConsumed() const { return bytes_consumed_; }

private:
    // Make sure at least `need` unread bytes are buffered. False if the file ran out first.
    bool fill(size_t need);

    std::FILE* file_ = nullptr;
    std::vector<uint8_t> buf_;
    size_t pos_ = 0;   // first unread byte
    size_t end_ = 0;   // one past the last buffered byte
    bool eof_ = false;
    bool truncated_ = false;
    uint64_t bytes_consumed_ = 0;
};

} // namespace itch
