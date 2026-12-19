#pragma once
#include <vector>
#include<memory>
#include<concepts>
#include"EngTypes.h"

 namespace Eng{
template <typename T, size_t S>
class DArray
{
 private:
  union object {
    T data;
    U32 freeitem;
  };
  std::vector<object> container;

 public:
  void pushback(T data);
 
};

template <typename T, size_t S>
inline void DArray<T, S>::pushback(T data) {
  {
    U32 idx = container[0].freeitem;

    if (!idx == 0) {
      container[0].freeitem = container[idx].freeitem;
      container[idx].data = data;
      return;
    }
    container.push_back(data);
    return;
  }
}

}  // namespace Eng