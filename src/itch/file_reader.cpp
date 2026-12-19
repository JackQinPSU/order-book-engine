#include "itch/file_reader.h"

#include <algorithm>
#include <cstring>

#include "itch/byte_reader.h"

namespace itch {

FileReader::FileReader(const std::string& path, size_t buffer_size)
    : buf_(std::max(buffer_size, kMinBuffer)) {
    file_ = std::fopen(path.c_str(), "rb");
}

FileReader::~FileReader() {
    if (file_) std::fclose(file_);
}

bool FileReader::fill(size_t need) {
    if (end_ - pos_ >= need) return true;

    // Move the unread tail (a partial frame) to the front of the buffer.
    const size_t unread = end_ - pos_;
    if (pos_ > 0) {
        std::memmove(buf_.data(), buf_.data() + pos_, unread);
        pos_ = 0;
        end_ = unread;
    }

    // Read until we have enough or the file runs out. fread can return short counts.
    while (end_ < need && !eof_) {
        const size_t got = std::fread(buf_.data() + end_, 1, buf_.size() - end_, file_);
        if (got == 0) eof_ = true;
        end_ += got;
    }
    return end_ - pos_ >= need;
}

bool FileReader::next(RawMessage& out) {
    if (!file_) return false;

    if (!fill(2)) {
        truncated_ = (end_ > pos_);   // a stray byte where a length should be
        return false;
    }
    const uint16_t len = readBE16(buf_.data() + pos_);

    if (!fill(2 + static_cast<size_t>(len))) {
        truncated_ = true;            // length said more bytes were coming
        return false;
    }

    out.data = buf_.data() + pos_ + 2;
    out.len = len;
    pos_ += 2 + static_cast<size_t>(len);
    bytes_consumed_ += 2 + static_cast<uint64_t>(len);
    return true;
}

} // namespace itch
