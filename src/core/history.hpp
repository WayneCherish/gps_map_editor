#pragma once

#include "core/document.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

namespace gme {

class LaneHistory {
public:
  explicit LaneHistory(const Lane& initial = Lane{}, std::size_t maxDepth = 100)
      : states_{initial}, maxDepth_(std::max<std::size_t>(1, maxDepth)) {}

  const Lane& current() const { return states_[index_]; }
  bool canUndo() const { return index_ > 0; }
  bool canRedo() const { return index_ + 1 < states_.size(); }

  void push(const Lane& lane) {
    states_.erase(states_.begin() + static_cast<std::ptrdiff_t>(index_ + 1), states_.end());
    states_.push_back(lane);
    ++index_;
    if (states_.size() > maxDepth_) {
      states_.erase(states_.begin());
      --index_;
    }
  }

  bool undo() {
    if (!canUndo()) return false;
    --index_;
    return true;
  }

  bool redo() {
    if (!canRedo()) return false;
    ++index_;
    return true;
  }

  void reset(const Lane& lane) {
    states_ = {lane};
    index_ = 0;
  }

private:
  std::vector<Lane> states_;
  std::size_t index_ = 0;
  std::size_t maxDepth_;
};

}  // namespace gme
