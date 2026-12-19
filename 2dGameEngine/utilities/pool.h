#pragma once


template <typename T , int Sz>
class Pool {
 public:
	Pool() = default;
  const Pool& operator=(const Pool&) = delete;
        Pool(Pool&& a) = delete;
 private:
    const int size{Sz};
    T[Sz] pool;
    int elems{0};
    bool Full() const {return elems >= size; }
    bool empty() const { return elems == 0; }
};