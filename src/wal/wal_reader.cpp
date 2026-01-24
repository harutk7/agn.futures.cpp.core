/**
 * @file wal_reader.cpp
 * @brief Implementation of the WAL reader.
 */

#include "wal/wal_reader.hpp"
#include "utils/crc32.hpp"

#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <cerrno>
#include <cstring>

namespace agn::wal {

/**
 * @brief Private implementation of WalReader.
 */
class WalReader::Impl {
public:
    explicit Impl(WalReaderConfig config)
        : config_(std::move(config))
        , fd_(-1)
        , mmap_ptr_(nullptr)
        , mmap_size_(0)
        , file_size_(0)
        , position_(0)
        , is_open_(false)
    {}

    ~Impl() {
        close();
    }

    VoidResult open() {
        if (is_open_) {
            return std::unexpected(WalError::AlreadyInitialized);
        }

        auto validate_result = config_.validate();
        if (!validate_result) {
            return validate_result;
        }

        // Open file for reading
        fd_ = ::open(config_.path.c_str(), O_RDONLY);
        if (fd_ < 0) {
            if (errno == ENOENT) {
                return std::unexpected(WalError::InvalidPath);
            }
            return std::unexpected(WalError::FileOpenFailed);
        }

        // Get file size
        struct stat st;
        if (::fstat(fd_, &st) < 0) {
            ::close(fd_);
            fd_ = -1;
            return std::unexpected(WalError::FileReadFailed);
        }

        file_size_ = static_cast<uint64_t>(st.st_size);

        if (file_size_ < WAL_FILE_HEADER_SIZE) {
            ::close(fd_);
            fd_ = -1;
            return std::unexpected(WalError::CorruptedHeader);
        }

        // Memory map the file if configured
        if (config_.use_mmap && file_size_ > 0) {
            mmap_ptr_ = ::mmap(nullptr, file_size_, PROT_READ, MAP_PRIVATE, fd_, 0);
            if (mmap_ptr_ == MAP_FAILED) {
                mmap_ptr_ = nullptr;
                // Continue without mmap
            } else {
                mmap_size_ = file_size_;
                // Advise sequential access
                ::madvise(mmap_ptr_, mmap_size_, MADV_SEQUENTIAL);
            }
        }

        // Read and validate header
        auto result = read_header();
        if (!result) {
            close();
            return result;
        }

        // Position after header
        position_ = WAL_FILE_HEADER_SIZE;

        is_open_ = true;
        return {};
    }

    bool is_open() const noexcept {
        return is_open_;
    }

    VoidResult close() {
        if (!is_open_ && fd_ < 0) {
            return {};
        }

        // Unmap file
        if (mmap_ptr_ != nullptr && mmap_ptr_ != MAP_FAILED) {
            ::munmap(mmap_ptr_, mmap_size_);
            mmap_ptr_ = nullptr;
            mmap_size_ = 0;
        }

        // Close file
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }

        is_open_ = false;
        return {};
    }

    Result<ReadResult> read_next() {
        if (!is_open_) {
            return std::unexpected(WalError::NotInitialized);
        }

        if (position_ >= file_size_) {
            return std::unexpected(WalError::EndOfFile);
        }

        return read_entry_at(position_);
    }

    Result<ReadResult> read_at(uint64_t position) {
        if (!is_open_) {
            return std::unexpected(WalError::NotInitialized);
        }

        if (position < WAL_FILE_HEADER_SIZE || position >= file_size_) {
            return std::unexpected(WalError::EndOfFile);
        }

        // Save current position
        uint64_t saved_pos = position_;

        auto result = read_entry_at(position);

        // Restore position on error
        if (!result) {
            position_ = saved_pos;
        }

        return result;
    }

    uint64_t for_each(EntryCallback callback) {
        return for_each_from(WAL_FILE_HEADER_SIZE, std::move(callback));
    }

    uint64_t for_each_from(uint64_t start_position, EntryCallback callback) {
        if (!is_open_) {
            return 0;
        }

        position_ = start_position;
        uint64_t count = 0;

        while (position_ < file_size_) {
            auto result = read_next();
            if (!result) {
                if (result.error() == WalError::EndOfFile) {
                    break;
                }
                if (config_.stop_on_corruption) {
                    break;
                }
                // Try to continue by skipping ahead
                ++position_;
                continue;
            }

            ++count;
            if (!callback(result.value())) {
                break;
            }
        }

        return count;
    }

    VoidResult seek(uint64_t position) {
        if (!is_open_) {
            return std::unexpected(WalError::NotInitialized);
        }

        if (position < WAL_FILE_HEADER_SIZE) {
            position_ = WAL_FILE_HEADER_SIZE;
        } else if (position > file_size_) {
            position_ = file_size_;
        } else {
            position_ = position;
        }

        return {};
    }

    VoidResult seek_to_start() {
        return seek(WAL_FILE_HEADER_SIZE);
    }

    VoidResult seek_to_checkpoint() {
        if (header_.checkpoint_pos == 0 || header_.checkpoint_pos < WAL_FILE_HEADER_SIZE) {
            return seek_to_start();
        }
        return seek(header_.checkpoint_pos);
    }

    std::optional<WalFileHeader> get_header() const noexcept {
        if (!is_open_) {
            return std::nullopt;
        }
        return header_;
    }

    uint64_t get_position() const noexcept {
        return position_;
    }

    uint64_t get_file_size() const noexcept {
        return file_size_;
    }

    uint64_t get_checkpoint_position() const noexcept {
        return header_.checkpoint_pos;
    }

    bool is_eof() const noexcept {
        return position_ >= file_size_;
    }

    WalStats get_stats() const noexcept {
        return stats_;
    }

    const WalReaderConfig& get_config() const noexcept {
        return config_;
    }

private:
    VoidResult read_header() {
        if (mmap_ptr_) {
            std::memcpy(&header_, mmap_ptr_, sizeof(header_));
        } else {
            if (::lseek(fd_, 0, SEEK_SET) < 0) {
                return std::unexpected(WalError::FileReadFailed);
            }

            ssize_t read_bytes = ::read(fd_, &header_, sizeof(header_));
            if (read_bytes != sizeof(header_)) {
                return std::unexpected(WalError::CorruptedHeader);
            }
        }

        if (header_.magic != WAL_MAGIC) {
            return std::unexpected(WalError::InvalidMagic);
        }

        if (header_.version > WAL_VERSION) {
            return std::unexpected(WalError::InvalidVersion);
        }

        return {};
    }

    Result<ReadResult> read_entry_at(uint64_t pos) {
        if (pos + WAL_ENTRY_HEADER_SIZE > file_size_) {
            return std::unexpected(WalError::EndOfFile);
        }

        ReadResult result;
        result.file_position = pos;

        // Read entry header
        if (mmap_ptr_) {
            std::memcpy(&result.header,
                        static_cast<const char*>(mmap_ptr_) + pos,
                        WAL_ENTRY_HEADER_SIZE);
        } else {
            if (::lseek(fd_, static_cast<off_t>(pos), SEEK_SET) < 0) {
                return std::unexpected(WalError::FileReadFailed);
            }

            ssize_t read_bytes = ::read(fd_, &result.header, WAL_ENTRY_HEADER_SIZE);
            if (read_bytes != WAL_ENTRY_HEADER_SIZE) {
                return std::unexpected(WalError::CorruptedEntry);
            }
        }

        // Validate entry type
        if (!is_valid_entry_type(static_cast<WalEntryType>(result.header.entry_type))) {
            ++stats_.corrupted_entries;
            return std::unexpected(WalError::InvalidEntryType);
        }

        // Validate payload size
        if (result.header.payload_size > MAX_PAYLOAD_SIZE) {
            ++stats_.corrupted_entries;
            return std::unexpected(WalError::InvalidPayloadSize);
        }

        // Check if we have enough data for the payload
        if (pos + WAL_ENTRY_HEADER_SIZE + result.header.payload_size > file_size_) {
            ++stats_.corrupted_entries;
            return std::unexpected(WalError::CorruptedEntry);
        }

        // Read payload
        result.payload.resize(result.header.payload_size);
        if (result.header.payload_size > 0) {
            if (mmap_ptr_) {
                std::memcpy(result.payload.data(),
                            static_cast<const char*>(mmap_ptr_) + pos + WAL_ENTRY_HEADER_SIZE,
                            result.header.payload_size);
            } else {
                ssize_t read_bytes = ::read(fd_, result.payload.data(), result.header.payload_size);
                if (read_bytes != static_cast<ssize_t>(result.header.payload_size)) {
                    ++stats_.corrupted_entries;
                    return std::unexpected(WalError::CorruptedEntry);
                }
            }
        }

        // Verify checksum if enabled
        result.checksum_valid = true;
        if (config_.verify_checksums) {
            utils::Crc32Incremental crc;
            crc.update(&result.header, offsetof(WalEntryHeader, checksum));
            crc.update(result.payload.data(), result.payload.size());
            uint32_t calculated = crc.finalize();

            if (calculated != result.header.checksum) {
                result.checksum_valid = false;
                ++stats_.checksum_errors;

                if (config_.stop_on_corruption) {
                    return std::unexpected(WalError::InvalidChecksum);
                }
            }
        }

        // Update position
        position_ = pos + WAL_ENTRY_HEADER_SIZE + result.header.payload_size;

        // Update stats
        stats_.bytes_read += WAL_ENTRY_HEADER_SIZE + result.header.payload_size;
        ++stats_.entries_read;

        return result;
    }

    WalReaderConfig config_;
    int fd_;
    void* mmap_ptr_;
    size_t mmap_size_;
    uint64_t file_size_;
    uint64_t position_;
    bool is_open_;

    WalFileHeader header_;
    WalStats stats_;
};

// WalReader implementation
WalReader::WalReader(WalReaderConfig config)
    : impl_(std::make_unique<Impl>(std::move(config)))
{}

WalReader::~WalReader() = default;

WalReader::WalReader(WalReader&&) noexcept = default;
WalReader& WalReader::operator=(WalReader&&) noexcept = default;

VoidResult WalReader::open() {
    return impl_->open();
}

bool WalReader::is_open() const noexcept {
    return impl_->is_open();
}

VoidResult WalReader::close() {
    return impl_->close();
}

Result<ReadResult> WalReader::read_next() {
    return impl_->read_next();
}

Result<ReadResult> WalReader::read_at(uint64_t position) {
    return impl_->read_at(position);
}

uint64_t WalReader::for_each(EntryCallback callback) {
    return impl_->for_each(std::move(callback));
}

uint64_t WalReader::for_each_from(uint64_t start_position, EntryCallback callback) {
    return impl_->for_each_from(start_position, std::move(callback));
}

VoidResult WalReader::seek(uint64_t position) {
    return impl_->seek(position);
}

VoidResult WalReader::seek_to_start() {
    return impl_->seek_to_start();
}

VoidResult WalReader::seek_to_checkpoint() {
    return impl_->seek_to_checkpoint();
}

std::optional<WalFileHeader> WalReader::get_header() const noexcept {
    return impl_->get_header();
}

uint64_t WalReader::get_position() const noexcept {
    return impl_->get_position();
}

uint64_t WalReader::get_file_size() const noexcept {
    return impl_->get_file_size();
}

uint64_t WalReader::get_checkpoint_position() const noexcept {
    return impl_->get_checkpoint_position();
}

bool WalReader::is_eof() const noexcept {
    return impl_->is_eof();
}

WalStats WalReader::get_stats() const noexcept {
    return impl_->get_stats();
}

const WalReaderConfig& WalReader::get_config() const noexcept {
    return impl_->get_config();
}

// WalIterator implementation
WalIterator::WalIterator(WalReader* reader)
    : reader_(reader)
    , at_end_(false)
{
    if (reader_) {
        advance();
    }
}

void WalIterator::advance() {
    if (!reader_ || at_end_) {
        return;
    }

    auto result = reader_->read_next();
    if (result) {
        current_ = std::move(result.value());
    } else {
        at_end_ = true;
    }
}

WalIterator& WalIterator::operator++() {
    advance();
    return *this;
}

WalIterator WalIterator::operator++(int) {
    WalIterator tmp = *this;
    ++(*this);
    return tmp;
}

bool WalIterator::operator==(const WalIterator& other) const noexcept {
    if (at_end_ && other.at_end_) {
        return true;
    }
    if (at_end_ != other.at_end_) {
        return false;
    }
    return reader_ == other.reader_ &&
           current_.file_position == other.current_.file_position;
}

bool WalIterator::operator!=(const WalIterator& other) const noexcept {
    return !(*this == other);
}

}  // namespace agn::wal
