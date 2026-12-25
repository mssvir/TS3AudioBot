// Licensed under the Open Software License v. 3.0.
#pragma once
#include <cstdint>
#include <optional>
namespace mssv {
// Normal-order PlaylistManager::MoveIndex semantics. The owner supplies the
// current playlist length. Random/LFSR order and persistent storage remain
// separate; never substitute this cursor for shuffled playlists.
enum class PlaylistLoop { off, one, all };
enum class PlaylistMove { current, next, previous };
class PlaylistCursor final {
public:
    void set_index(std::int32_t index) noexcept { index_ = index; }
    [[nodiscard]] std::int32_t index() const noexcept { return index_; }
    [[nodiscard]] std::optional<std::int32_t> move(std::int32_t length, PlaylistLoop loop,
        PlaylistMove direction, bool manual) noexcept {
        if (length <= 0) return std::nullopt;
        if (index_ < 0 || index_ >= length) index_ = 0;
        if (direction == PlaylistMove::current || (loop == PlaylistLoop::one && !manual)) return index_;
        bool ended;
        if (direction == PlaylistMove::next) {
            ended = index_ == length - 1;
            index_ = ended ? 0 : index_ + 1;
        } else {
            ended = index_ == 0;
            index_ = ended ? length - 1 : index_ - 1;
        }
        if (ended && loop == PlaylistLoop::off && !manual) return std::nullopt;
        return index_;
    }
private:
    std::int32_t index_ = 0;
};
}
