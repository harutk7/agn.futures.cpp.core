/**
 * @file wal_writer.cpp
 * @brief Implementation of the WAL writer.
 */

#include "wal/wal_writer.hpp"
#include "utils/crc32.hpp"
#include "utils/byte_order.hpp"

#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <cerrno>
#include <cstring>
#include <vector>
#include <chrono>
#include <filesystem>

#ifdef __linux__
#include <linux/falloc.h>
#endif

namespace agn::wal {

namespace {

/**
 * @brief Convert errno to WalError.
 */
[[nodiscard]] WalError errno_to_wal_error(int err) noexcept {
    switch (err) {
        case ENOENT:
        case ENOTDIR:
            return WalError::InvalidPath;
        case EACCES:
        case EPERM:
            return WalError::PermissionDenied;
        case ENOSPC:
            return WalError::DiskFull;
        case EFBIG:
            return WalError::InvalidPayloadSize;
        case EIO:
            return WalError::IoError;
        default:
            return WalError::Unknown;
    }
}

}  // namespace

/**
 * @brief Private implementation of WalWriter.
 */
class WalWriter::Impl {
public:
    explicit Impl(WalWriterConfig config)
        : config_(std::move(config))
        , fd_(-1)
        , file_position_(0)
        , sequence_number_(0)
        , entries_since_checkpoint_(0)
        , is_open_(false)
        , stop_async_thread_(false)
    {
        // Allocate write buffer
        buffer_.reserve(config_.batch_size);
    }

    ~Impl() {
        close();
    }

    VoidResult open() {
        if (is_open_) {
            return std::unexpected(WalError::AlreadyInitialized);
        }

        // Validate config
        auto validate_result = config_.validate();
        if (!validate_result) {
            return validate_result;
        }

        // Create parent directories if needed
        if (config_.create_directories) {
            std::error_code ec;
            std::filesystem::create_directories(config_.path.parent_path(), ec);
            if (ec) {
                return std::unexpected(WalError::InvalidPath);
            }
        }

        // Open file with appropriate flags
        int flags = O_RDWR | O_CREAT;
        if (config_.use_direct_io) {
#ifdef O_DIRECT
            flags |= O_DIRECT;
#endif
        }

        fd_ = ::open(config_.path.c_str(), flags, config_.file_mode);
        if (fd_ < 0) {
            return std::unexpected(errno_to_wal_error(errno));
        }

        // Get file size
        struct stat st;
        if (::fstat(fd_, &st) < 0) {
            ::close(fd_);
            fd_ = -1;
            return std::unexpected(WalError::FileReadFailed);
        }

        if (st.st_size == 0) {
            // New file - write header
            auto result = write_header();
            if (!result) {
                ::close(fd_);
                fd_ = -1;
                return result;
            }

            // Pre-allocate space if configured
            if (config_.preallocate && config_.preallocate_size > 0) {
                preallocate_space(config_.preallocate_size);
            }
        } else {
            // Existing file - validate header and seek to end
            auto result = validate_header();
            if (!result) {
                ::close(fd_);
                fd_ = -1;
                return result;
            }

            // Seek to end of file
            off_t end = ::lseek(fd_, 0, SEEK_END);
            if (end < 0) {
                ::close(fd_);
                fd_ = -1;
                return std::unexpected(WalError::FileReadFailed);
            }
            file_position_ = static_cast<uint64_t>(end);
        }

        is_open_ = true;

        // Start async flush thread if needed
        if (config_.mode == WriteMode::Async) {
            start_async_thread();
        }

        return {};
    }

    bool is_open() const noexcept {
        return is_open_;
    }

    VoidResult close() {
        if (!is_open_) {
            return {};
        }

        // Stop async thread
        stop_async_thread();

        // Flush remaining buffer
        auto result = flush_buffer(true);

        // Close file
        if (fd_ >= 0) {
            if (::close(fd_) < 0 && result.has_value()) {
                result = std::unexpected(WalError::FileCloseFailed);
            }
            fd_ = -1;
        }

        is_open_ = false;
        return result;
    }

    VoidResult append_raw(WalEntryType type, const void* data, size_t size) {
        if (!is_open_) {
            return std::unexpected(WalError::NotInitialized);
        }

        if (!is_valid_entry_type(type)) {
            return std::unexpected(WalError::InvalidEntryType);
        }

        if (size > MAX_PAYLOAD_SIZE) {
            return std::unexpected(WalError::InvalidPayloadSize);
        }

        // Build entry header
        WalEntryHeader header(type, static_cast<uint16_t>(size));

        // Calculate checksum over header (excluding checksum field) + payload
        utils::Crc32Incremental crc;
        crc.update(&header, offsetof(WalEntryHeader, checksum));
        crc.update(data, size);
        header.checksum = crc.finalize();

        // Total entry size
        size_t entry_size = WAL_ENTRY_HEADER_SIZE + size;

        std::lock_guard<std::mutex> lock(mutex_);

        // Check if we need to rotate
        if (config_.max_file_size > 0 &&
            file_position_ + buffer_.size() + entry_size > config_.max_file_size) {
            auto result = rotate_internal();
            if (!result) {
                return result;
            }
        }

        // Check buffer capacity
        if (buffer_.size() + entry_size > config_.batch_size) {
            auto result = flush_buffer(config_.mode == WriteMode::Sync);
            if (!result) {
                return result;
            }
        }

        // Append to buffer
        const auto* header_bytes = reinterpret_cast<const char*>(&header);
        buffer_.insert(buffer_.end(), header_bytes, header_bytes + WAL_ENTRY_HEADER_SIZE);
        const auto* data_bytes = static_cast<const char*>(data);
        buffer_.insert(buffer_.end(), data_bytes, data_bytes + size);

        ++stats_.entries_written;
        ++entries_since_checkpoint_;

        // Sync mode: flush immediately
        if (config_.mode == WriteMode::Sync) {
            return flush_buffer(true);
        }

        return {};
    }

    VoidResult flush(bool sync) {
        std::lock_guard<std::mutex> lock(mutex_);
        return flush_buffer(sync);
    }

    void flush_async(FlushCallback callback) {
        std::lock_guard<std::mutex> lock(async_mutex_);
        async_callbacks_.push(std::move(callback));
        async_cv_.notify_one();
    }

    VoidResult checkpoint() {
        CheckpointPayload payload;
        payload.checkpoint_id = ++checkpoint_id_;
        payload.timestamp_ns = now_ns();
        payload.entry_count = entries_since_checkpoint_;

        auto result = append_raw(WalEntryType::Checkpoint, &payload, sizeof(payload));
        if (!result) {
            return result;
        }

        // Force sync on checkpoint
        result = flush(true);
        if (!result) {
            return result;
        }

        // Update header with checkpoint position
        std::lock_guard<std::mutex> lock(mutex_);
        checkpoint_position_ = file_position_;
        entries_since_checkpoint_ = 0;
        ++stats_.checkpoints;

        return update_header_checkpoint();
    }

    VoidResult rotate() {
        std::lock_guard<std::mutex> lock(mutex_);
        return rotate_internal();
    }

    WalStats get_stats() const noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        WalStats stats = stats_;
        stats.current_sequence = sequence_number_;
        stats.current_file_size = file_position_ + buffer_.size();
        return stats;
    }

    uint64_t get_sequence_number() const noexcept {
        return sequence_number_.load(std::memory_order_acquire);
    }

    uint64_t get_file_position() const noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        return file_position_ + buffer_.size();
    }

    const WalWriterConfig& get_config() const noexcept {
        return config_;
    }

private:
    VoidResult write_header() {
        WalFileHeader header;
        header.sequence_number = ++sequence_number_;

        ssize_t written = ::write(fd_, &header, sizeof(header));
        if (written != sizeof(header)) {
            return std::unexpected(WalError::FileWriteFailed);
        }

        file_position_ = sizeof(header);
        stats_.bytes_written += sizeof(header);
        return {};
    }

    VoidResult validate_header() {
        WalFileHeader header;

        if (::lseek(fd_, 0, SEEK_SET) < 0) {
            return std::unexpected(WalError::FileReadFailed);
        }

        ssize_t read_bytes = ::read(fd_, &header, sizeof(header));
        if (read_bytes != sizeof(header)) {
            return std::unexpected(WalError::CorruptedHeader);
        }

        if (header.magic != WAL_MAGIC) {
            return std::unexpected(WalError::InvalidMagic);
        }

        if (header.version > WAL_VERSION) {
            return std::unexpected(WalError::InvalidVersion);
        }

        sequence_number_ = header.sequence_number;
        checkpoint_position_ = header.checkpoint_pos;

        return {};
    }

    VoidResult update_header_checkpoint() {
        if (fd_ < 0) {
            return std::unexpected(WalError::NotInitialized);
        }

        // Seek to checkpoint position field in header
        constexpr off_t checkpoint_offset = offsetof(WalFileHeader, checkpoint_pos);
        if (::lseek(fd_, checkpoint_offset, SEEK_SET) < 0) {
            return std::unexpected(WalError::FileWriteFailed);
        }

        ssize_t written = ::write(fd_, &checkpoint_position_, sizeof(checkpoint_position_));
        if (written != sizeof(checkpoint_position_)) {
            return std::unexpected(WalError::FileWriteFailed);
        }

        // Seek back to end
        if (::lseek(fd_, static_cast<off_t>(file_position_), SEEK_SET) < 0) {
            return std::unexpected(WalError::FileWriteFailed);
        }

        return {};
    }

    VoidResult flush_buffer(bool sync) {
        if (buffer_.empty()) {
            return {};
        }

        ssize_t written = ::write(fd_, buffer_.data(), buffer_.size());
        if (written < 0 || static_cast<size_t>(written) != buffer_.size()) {
            return std::unexpected(WalError::FileWriteFailed);
        }

        stats_.bytes_written += buffer_.size();
        file_position_ += buffer_.size();
        ++stats_.flush_count;

        buffer_.clear();

        if (sync) {
            if (::fsync(fd_) < 0) {
                return std::unexpected(WalError::FileSyncFailed);
            }
            ++stats_.sync_count;
        }

        return {};
    }

    void preallocate_space(uint64_t size) {
#ifdef __linux__
        // Use fallocate on Linux
        if (::fallocate(fd_, FALLOC_FL_KEEP_SIZE, 0, static_cast<off_t>(size)) < 0) {
            // Fallback: ignore error, pre-allocation is optional
        }
#else
        // On other systems, we could use ftruncate but it's not the same
        (void)size;
#endif
    }

    VoidResult rotate_internal() {
        // Flush current buffer
        auto result = flush_buffer(true);
        if (!result) {
            return result;
        }

        // Close current file
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }

        // Generate new filename
        auto new_path = generate_rotated_path();

        // Rename current file
        std::error_code ec;
        std::filesystem::rename(config_.path, new_path, ec);
        if (ec) {
            return std::unexpected(WalError::RotationFailed);
        }

        // Open new file
        fd_ = ::open(config_.path.c_str(), O_RDWR | O_CREAT, config_.file_mode);
        if (fd_ < 0) {
            return std::unexpected(WalError::FileOpenFailed);
        }

        // Write new header
        result = write_header();
        if (!result) {
            return result;
        }

        // Pre-allocate if configured
        if (config_.preallocate && config_.preallocate_size > 0) {
            preallocate_space(config_.preallocate_size);
        }

        ++stats_.file_rotations;
        return {};
    }

    std::filesystem::path generate_rotated_path() const {
        auto timestamp = std::chrono::system_clock::now();
        auto ts = std::chrono::duration_cast<std::chrono::milliseconds>(
            timestamp.time_since_epoch()).count();

        std::string filename = config_.path.stem().string() + "_" +
                               std::to_string(sequence_number_) + "_" +
                               std::to_string(ts) +
                               config_.path.extension().string();

        return config_.path.parent_path() / filename;
    }

    void start_async_thread() {
        stop_async_thread_.store(false, std::memory_order_release);
        async_thread_ = std::thread([this]() {
            async_thread_func();
        });
    }

    void stop_async_thread() {
        if (async_thread_.joinable()) {
            stop_async_thread_.store(true, std::memory_order_release);
            async_cv_.notify_all();
            async_thread_.join();
        }
    }

    void async_thread_func() {
        using namespace std::chrono;

        while (!stop_async_thread_.load(std::memory_order_acquire)) {
            std::unique_lock<std::mutex> lock(async_mutex_);

            // Wait for flush request or timeout
            auto timeout = milliseconds(config_.flush_interval_ms);
            async_cv_.wait_for(lock, timeout);

            if (stop_async_thread_.load(std::memory_order_acquire)) {
                break;
            }

            // Process callbacks
            std::queue<FlushCallback> callbacks;
            std::swap(callbacks, async_callbacks_);
            lock.unlock();

            // Perform flush
            auto result = flush(false);

            // Notify callbacks
            while (!callbacks.empty()) {
                auto& cb = callbacks.front();
                if (cb) {
                    cb(result);
                }
                callbacks.pop();
            }
        }
    }

    WalWriterConfig config_;
    int fd_;
    uint64_t file_position_;
    std::atomic<uint64_t> sequence_number_;
    uint64_t checkpoint_position_ = 0;
    uint64_t checkpoint_id_ = 0;
    uint64_t entries_since_checkpoint_;
    bool is_open_;

    std::vector<char> buffer_;
    mutable std::mutex mutex_;

    WalStats stats_;

    // Async flush support
    std::thread async_thread_;
    std::mutex async_mutex_;
    std::condition_variable async_cv_;
    std::atomic<bool> stop_async_thread_;
    std::queue<FlushCallback> async_callbacks_;
};

// WalWriter implementation
WalWriter::WalWriter(WalWriterConfig config)
    : impl_(std::make_unique<Impl>(std::move(config)))
{}

WalWriter::~WalWriter() = default;

WalWriter::WalWriter(WalWriter&&) noexcept = default;
WalWriter& WalWriter::operator=(WalWriter&&) noexcept = default;

VoidResult WalWriter::open() {
    return impl_->open();
}

bool WalWriter::is_open() const noexcept {
    return impl_->is_open();
}

VoidResult WalWriter::close() {
    return impl_->close();
}

VoidResult WalWriter::append(const WalEntry& entry) {
    return std::visit([this, &entry](const auto& payload) {
        return append_raw(
            static_cast<WalEntryType>(entry.header.entry_type),
            &payload,
            sizeof(payload)
        );
    }, entry.payload);
}

VoidResult WalWriter::append_raw(WalEntryType type, const void* data, size_t size) {
    return impl_->append_raw(type, data, size);
}

VoidResult WalWriter::flush(bool sync) {
    return impl_->flush(sync);
}

void WalWriter::flush_async(FlushCallback callback) {
    impl_->flush_async(std::move(callback));
}

VoidResult WalWriter::checkpoint() {
    return impl_->checkpoint();
}

VoidResult WalWriter::rotate() {
    return impl_->rotate();
}

WalStats WalWriter::get_stats() const noexcept {
    return impl_->get_stats();
}

uint64_t WalWriter::get_sequence_number() const noexcept {
    return impl_->get_sequence_number();
}

uint64_t WalWriter::get_file_position() const noexcept {
    return impl_->get_file_position();
}

const WalWriterConfig& WalWriter::get_config() const noexcept {
    return impl_->get_config();
}

}  // namespace agn::wal
