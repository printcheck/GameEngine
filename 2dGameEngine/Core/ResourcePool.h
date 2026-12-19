#pragma once

#include <cstddef>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

#include "Engine/Renderer/DeviceAssets/GFXResource/ResourceHandle.h"

namespace Eng {

template <typename Hot, typename Cold>
struct Removed {
  Hot hot;
  Cold cold;
};

template <typename Tag, typename Hot, typename Cold>
class ResourcePool {
 public:
  explicit ResourcePool(U32 capacity)
      : m_slots(ValidateCapacity(capacity)), m_cold(capacity) {
    m_freeList.reserve(capacity);
    for (U32 index = capacity; index > 0; --index) {
      m_freeList.push_back(index - 1);
    }
  }

  Handle<Tag> Insert(const Hot& hot, Cold&& cold) {
    if (m_freeList.empty()) {
      return {};
    }

    const U32 index = m_freeList.back();
    Slot& slot = m_slots[index];
    slot.hot = hot;
    m_cold[index].emplace(std::forward<Cold>(cold));
    slot.live = true;
    m_freeList.pop_back();
    ++m_live;
    return Handle<Tag>::Make(index, slot.generation);
  }

  std::optional<Removed<Hot, Cold>> Remove(Handle<Tag> handle) {
    if (!Contains(handle)) {
      return std::nullopt;
    }

    const U32 index = handle.Index();
    Slot& slot = m_slots[index];
    Removed<Hot, Cold> removed{std::move(slot.hot),
                               std::move(*m_cold[index])};
    m_cold[index].reset();
    slot.live = false;
    slot.generation = static_cast<U16>(slot.generation + 1);
    if (slot.generation == 0) {
      slot.generation = 1;
    }
    m_freeList.push_back(index);
    --m_live;
    return removed;
  }

  bool Contains(Handle<Tag> handle) const {
    if (!handle.IsValid() || handle.Index() >= m_slots.size()) {
      return false;
    }

    const Slot& slot = m_slots[handle.Index()];
    return slot.live && slot.generation == handle.Generation();
  }

  Hot* TryGetHot(Handle<Tag> handle) {
    return Contains(handle) ? &m_slots[handle.Index()].hot : nullptr;
  }

  const Hot* TryGetHot(Handle<Tag> handle) const {
    return Contains(handle) ? &m_slots[handle.Index()].hot : nullptr;
  }

  Cold* TryGetCold(Handle<Tag> handle) {
    return Contains(handle) ? &*m_cold[handle.Index()] : nullptr;
  }

  const Cold* TryGetCold(Handle<Tag> handle) const {
    return Contains(handle) ? &*m_cold[handle.Index()] : nullptr;
  }

  template <typename Fn>
  void ForEachLive(Fn&& fn) {
    for (U32 index = 0; index < m_slots.size(); ++index) {
      Slot& slot = m_slots[index];
      if (slot.live) {
        fn(Handle<Tag>::Make(index, slot.generation), slot.hot,
           *m_cold[index]);
      }
    }
  }

  U32 LiveCount() const { return m_live; }
  U32 Capacity() const { return static_cast<U32>(m_slots.size()); }

 private:
  static U32 ValidateCapacity(U32 capacity) {
    constexpr U32 maxCapacity = Handle<Tag>::IndexMask + 1;
    if (capacity > maxCapacity) {
      throw std::length_error("ResourcePool capacity exceeds handle index range");
    }
    return capacity;
  }

  struct Slot {
    Hot hot{};
    U16 generation{1};
    bool live{false};
  };

  std::vector<Slot> m_slots;
  std::vector<std::optional<Cold>> m_cold;
  std::vector<U32> m_freeList;
  U32 m_live{0};
};

}  // namespace Eng
