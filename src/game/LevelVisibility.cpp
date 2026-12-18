#include "game/LevelVisibility.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace jddvd::game {

void LevelVisibility::set(std::vector<VisObject> objects, std::vector<std::vector<std::uint32_t>> lists) {
    objects_ = std::move(objects);
    // The original takes the lists only when their count is its object count.
    lists_ = lists.size() == objects_.size() ? std::move(lists) : std::vector<std::vector<std::uint32_t>>{};
    marked_.assign(objects_.size(), 1); // all, until a camera is in a box
    visible_ = marked_;
    containing_ = 0;
}

bool LevelVisibility::mark(const std::array<float, 3>& eye) {
    std::vector<char> m(objects_.size(), 0);
    std::size_t inside = 0;
    for (std::size_t i = 0; i < objects_.size(); ++i) {
        const auto& o = objects_[i];
        if (eye[0] < o.lo[0] || eye[0] > o.hi[0] || eye[1] < o.lo[1] || eye[1] > o.hi[1] || eye[2] < o.lo[2] || eye[2] > o.hi[2]) continue;
        ++inside;
        m[i] = 1;
        if (i < lists_.size())
            for (auto j : lists_[i])
                if (j < m.size()) m[j] = 1;
    }
    containing_ = inside;
    if (inside == 0 || lists_.empty()) {
        if (lists_.empty()) std::fill(marked_.begin(), marked_.end(), 1); // no MLIN: everything is a candidate
        return inside != 0;
    }
    marked_ = std::move(m);
    return true;
}

void LevelVisibility::cull(const std::function<bool(const std::array<float, 3>&, float)>& inView) {
    visible_.assign(objects_.size(), 0);
    for (std::size_t i = 0; i < objects_.size(); ++i) {
        if (!marked_[i]) continue;
        const auto& o = objects_[i];
        const std::array<float, 3> c{(o.lo[0] + o.hi[0]) * 0.5f, (o.lo[1] + o.hi[1]) * 0.5f, (o.lo[2] + o.hi[2]) * 0.5f};
        const float dx = o.hi[0] - c[0], dy = o.hi[1] - c[1], dz = o.hi[2] - c[2];
        visible_[i] = inView(c, std::sqrt(dx * dx + dy * dy + dz * dz)) ? 1 : 0;
    }
}

std::size_t LevelVisibility::visibleCount() const { return static_cast<std::size_t>(std::count(visible_.begin(), visible_.end(), 1)); }

} // namespace jddvd::game
