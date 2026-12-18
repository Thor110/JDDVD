#pragma once
// Which level objects are drawn, as the original decides it each frame
// (0x41A8F0; docs/EXECUTABLE.md ("The level renderer") "Visibility"). In our own words:
//   1. every object whose box holds the camera is marked, with every object
//      on its MLIN list (the box test is 0x41BA50: min <= p <= max on each
//      axis, in the object's own box);
//   2. a marked object stays only if its bounding sphere touches the view
//      (0x41D180).
// The original draws nothing of the level when the camera is in no box.
// Ours keeps the last set drawn in that case (or all objects, before
// there is one), so a camera that leaves the level's boxes still sees it.

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace jddvd::game {

struct VisObject {
    std::array<float, 3> lo{}, hi{}; // box, engine space
};

class LevelVisibility {
public:
    void set(std::vector<VisObject> objects, std::vector<std::vector<std::uint32_t>> lists);
    void clear() { *this = {}; }
    [[nodiscard]] bool empty() const { return objects_.empty(); }
    [[nodiscard]] std::size_t size() const { return objects_.size(); }
    [[nodiscard]] bool hasLists() const { return !lists_.empty(); }

    // Step 1 for a camera at `eye`. Returns false when no box holds it (the
    // previous marks stay). `visible` is then read per object.
    bool mark(const std::array<float, 3>& eye);
    // Step 2: drops marked objects whose sphere `inView` rejects
    // (centre, radius in engine space).
    void cull(const std::function<bool(const std::array<float, 3>&, float)>& inView);
    [[nodiscard]] bool visible(std::size_t object) const { return object < visible_.size() && visible_[object]; }
    [[nodiscard]] std::size_t visibleCount() const;
    [[nodiscard]] std::size_t containing() const { return containing_; }

private:
    std::vector<VisObject> objects_;
    std::vector<std::vector<std::uint32_t>> lists_;
    std::vector<char> marked_, visible_;
    std::size_t containing_ = 0;
};

} // namespace jddvd::game
