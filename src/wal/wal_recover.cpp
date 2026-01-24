/**
 * @file wal_recover.cpp
 * @brief Implementation of the WAL recovery system.
 */

#include "wal/wal_recover.hpp"
#include "wal/wal_reader.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <regex>

namespace agn::wal {

/**
 * @brief Private implementation of WalRecover.
 */
class WalRecover::Impl {
public:
    explicit Impl(WalRecoverConfig config)
        : config_(std::move(config))
    {}

    Result<RecoveryProgress> recover(
        RecoveryHandler* handler,
        RecoveryProgressCallback progress_callback)
    {
        if (!handler) {
            return std::unexpected(WalError::InvalidPath);
        }

        // Find all WAL files
        auto files_result = find_wal_files();
        if (!files_result) {
            return std::unexpected(files_result.error());
        }

        const auto& files = files_result.value();
        if (files.empty()) {
            // No files to recover
            RecoveryProgress progress{};
            return progress;
        }

        RecoveryProgress total_progress{};
        auto start_time = std::chrono::steady_clock::now();

        handler->on_recovery_start();

        // Process each file
        for (const auto& file : files) {
            auto result = recover_file_internal(file, handler, false,
                                                total_progress, progress_callback);
            if (!result) {
                if (config_.skip_corrupted) {
                    // Continue to next file
                    continue;
                }
                return result;
            }

            auto file_progress = result.value();
            total_progress.entries_applied += file_progress.entries_applied;
            total_progress.entries_skipped += file_progress.entries_skipped;
            total_progress.bytes_processed += file_progress.bytes_processed;
            ++total_progress.files_processed;

            // Update elapsed time
            auto now = std::chrono::steady_clock::now();
            total_progress.elapsed_seconds = std::chrono::duration<double>(
                now - start_time).count();

            // Report progress
            if (progress_callback) {
                progress_callback(total_progress);
            }

            // Check max entries limit
            if (config_.max_entries > 0 &&
                total_progress.entries_applied >= config_.max_entries) {
                break;
            }
        }

        total_progress.total_entries = total_progress.entries_applied +
                                        total_progress.entries_skipped;

        auto now = std::chrono::steady_clock::now();
        total_progress.elapsed_seconds = std::chrono::duration<double>(
            now - start_time).count();

        handler->on_recovery_complete(total_progress);

        return total_progress;
    }

    Result<RecoveryProgress> recover_file(
        const std::filesystem::path& path,
        RecoveryHandler* handler,
        bool start_from_checkpoint)
    {
        RecoveryProgress progress{};
        return recover_file_internal(path, handler, start_from_checkpoint,
                                     progress, nullptr);
    }

    Result<std::vector<std::filesystem::path>> find_wal_files() const {
        std::vector<std::filesystem::path> files;

        if (!std::filesystem::exists(config_.directory)) {
            return std::unexpected(WalError::InvalidPath);
        }

        if (!std::filesystem::is_directory(config_.directory)) {
            // Single file
            files.push_back(config_.directory);
            return files;
        }

        // Build regex from pattern
        std::string pattern_str = config_.file_pattern;
        // Escape special regex characters except *
        for (auto it = pattern_str.begin(); it != pattern_str.end(); ++it) {
            if (*it == '.' || *it == '+' || *it == '?' ||
                *it == '[' || *it == ']' || *it == '(' ||
                *it == ')' || *it == '{' || *it == '}') {
                it = pattern_str.insert(it, '\\');
                ++it;
            }
        }
        // Replace * with .*
        size_t pos = 0;
        while ((pos = pattern_str.find('*', pos)) != std::string::npos) {
            pattern_str.replace(pos, 1, ".*");
            pos += 2;
        }

        std::regex file_regex(pattern_str);

        // Scan directory
        for (const auto& entry : std::filesystem::directory_iterator(config_.directory)) {
            if (!entry.is_regular_file()) {
                continue;
            }

            std::string filename = entry.path().filename().string();
            if (std::regex_match(filename, file_regex)) {
                files.push_back(entry.path());
            }
        }

        // Sort files by sequence number (extracted from filename or modification time)
        std::sort(files.begin(), files.end(),
                  [](const auto& a, const auto& b) {
                      // Try to extract sequence number from header
                      // Fallback to filename comparison
                      return a.filename() < b.filename();
                  });

        return files;
    }

    const WalRecoverConfig& get_config() const noexcept {
        return config_;
    }

private:
    Result<RecoveryProgress> recover_file_internal(
        const std::filesystem::path& path,
        RecoveryHandler* handler,
        bool start_from_checkpoint,
        RecoveryProgress& progress,
        RecoveryProgressCallback progress_callback)
    {
        WalReaderConfig reader_config;
        reader_config.path = path;
        reader_config.verify_checksums = config_.verify_checksums;
        reader_config.stop_on_corruption = !config_.skip_corrupted;
        reader_config.use_mmap = true;

        WalReader reader(reader_config);
        auto result = reader.open();
        if (!result) {
            return std::unexpected(result.error());
        }

        // Seek to starting position
        if (start_from_checkpoint) {
            reader.seek_to_checkpoint();
        }

        // Get file header for sequence number
        auto header = reader.get_header();
        if (header) {
            progress.current_sequence = header->sequence_number;

            // Check sequence range filter
            if (config_.start_sequence > 0 &&
                header->sequence_number < config_.start_sequence) {
                return RecoveryProgress{};
            }
            if (config_.end_sequence > 0 &&
                header->sequence_number > config_.end_sequence) {
                return RecoveryProgress{};
            }
        }

        RecoveryProgress file_progress{};
        auto start_time = std::chrono::steady_clock::now();

        // Read and apply entries
        reader.for_each([&](const ReadResult& entry) {
            bool applied = false;

            // Skip entries with bad checksums if configured
            if (!entry.checksum_valid && config_.verify_checksums) {
                ++file_progress.entries_skipped;
                return config_.skip_corrupted;
            }

            // Apply entry based on type
            switch (entry.type()) {
                case WalEntryType::OrderPlaced:
                    if (auto* p = entry.as<OrderPlacedPayload>()) {
                        applied = handler->apply_order_placed(*p);
                    }
                    break;

                case WalEntryType::OrderModified:
                    if (auto* p = entry.as<OrderModifiedPayload>()) {
                        applied = handler->apply_order_modified(*p);
                    }
                    break;

                case WalEntryType::OrderCancelled:
                    if (auto* p = entry.as<OrderCancelledPayload>()) {
                        applied = handler->apply_order_cancelled(*p);
                    }
                    break;

                case WalEntryType::TradeExecuted:
                    if (auto* p = entry.as<TradeExecutedPayload>()) {
                        applied = handler->apply_trade_executed(*p);
                    }
                    break;

                case WalEntryType::PriceLevelUpdate:
                    if (auto* p = entry.as<PriceLevelUpdatePayload>()) {
                        applied = handler->apply_price_level_update(*p);
                    }
                    break;

                case WalEntryType::SessionBegin:
                    if (auto* p = entry.as<SessionBeginPayload>()) {
                        applied = handler->apply_session_begin(*p);
                    }
                    break;

                case WalEntryType::SessionEnd:
                    if (auto* p = entry.as<SessionEndPayload>()) {
                        applied = handler->apply_session_end(*p);
                    }
                    break;

                case WalEntryType::Checkpoint:
                    if (auto* p = entry.as<CheckpointPayload>()) {
                        applied = handler->process_checkpoint(*p);
                    }
                    break;

                default:
                    ++file_progress.entries_skipped;
                    return true;  // Continue
            }

            if (applied) {
                ++file_progress.entries_applied;
            } else {
                ++file_progress.entries_skipped;
            }

            file_progress.bytes_processed = reader.get_position();

            // Update elapsed time
            auto now = std::chrono::steady_clock::now();
            file_progress.elapsed_seconds = std::chrono::duration<double>(
                now - start_time).count();

            // Report progress
            if (progress_callback) {
                RecoveryProgress total = progress;
                total.entries_applied += file_progress.entries_applied;
                total.entries_skipped += file_progress.entries_skipped;
                total.bytes_processed += file_progress.bytes_processed;
                progress_callback(total);
            }

            // Check max entries limit
            if (config_.max_entries > 0) {
                uint64_t total_applied = progress.entries_applied +
                                         file_progress.entries_applied;
                if (total_applied >= config_.max_entries) {
                    return false;  // Stop
                }
            }

            return true;  // Continue
        });

        file_progress.total_entries = file_progress.entries_applied +
                                       file_progress.entries_skipped;

        return file_progress;
    }

    WalRecoverConfig config_;
};

// WalRecover implementation
WalRecover::WalRecover(WalRecoverConfig config)
    : impl_(std::make_unique<Impl>(std::move(config)))
{}

WalRecover::~WalRecover() = default;

WalRecover::WalRecover(WalRecover&&) noexcept = default;
WalRecover& WalRecover::operator=(WalRecover&&) noexcept = default;

Result<RecoveryProgress> WalRecover::recover(
    RecoveryHandler* handler,
    RecoveryProgressCallback progress_callback)
{
    return impl_->recover(handler, std::move(progress_callback));
}

Result<RecoveryProgress> WalRecover::recover_file(
    const std::filesystem::path& path,
    RecoveryHandler* handler,
    bool start_from_checkpoint)
{
    return impl_->recover_file(path, handler, start_from_checkpoint);
}

Result<std::vector<std::filesystem::path>> WalRecover::find_wal_files() const {
    return impl_->find_wal_files();
}

const WalRecoverConfig& WalRecover::get_config() const noexcept {
    return impl_->get_config();
}

// Convenience functions
Result<RecoveryProgress> recover_from_file(
    const std::filesystem::path& path,
    RecoveryHandler* handler)
{
    WalRecoverConfig config;
    config.directory = path;

    WalRecover recover(config);
    return recover.recover_file(path, handler);
}

Result<RecoveryProgress> recover_from_directory(
    const std::filesystem::path& directory,
    RecoveryHandler* handler)
{
    WalRecoverConfig config;
    config.directory = directory;

    WalRecover recover(config);
    return recover.recover(handler);
}

}  // namespace agn::wal
