# Custom C++ Data Structures and Allocators

A plan for the allocators and containers an engine like this actually needs: what each one is for, the design choices with pros and cons, prototypes, invariants, tests, a build order, and where each fits in the rendering resource system. Prototypes only; the implementations are yours.

It extends two things you already have in progress: the `Alloc::Arena` (a `std::pmr::memory_resource` with marker/rewind) and `FastHash`. I haven't seen either implementation, so the sections on them are review checklists. Paste them when you want a review.

Code uses brace initialization; `=` appears only for default arguments, `= default`/`= delete`/`= 0`, and plain assignment.

---

## Contents

0. TL;DR
1. First principles: allocators are about lifetimes
2. Allocator catalog
3. Interface decisions
4. Prototypes: arena, pool, ring, helpers
5. Data structures: fixed vector, small vector, sparse set, flat hash map
6. Hashing
7. Debugging and tracking memory
8. Where each piece fits in the engine
9. Testing and benchmarking
10. Build order
11. Pitfalls
12. When not to write your own
13. References

---

## 0. TL;DR

1. **Choose an allocator by object lifetime, not by speed.** "Dies at the end of the frame" means an arena. "Dies in any order, same size" means a pool. "Lives forever" means anything.
2. **An arena does no work on free.** That is where its speed and its restrictions both come from: no destructors run on rewind, so store only trivially destructible types (or destroy them yourself).
3. **Make every allocator report problems:** alignment, overflow, double free and use-after-rewind should all be caught in debug builds.
4. **Data structures for engines are mostly flat arrays with small tricks:** fixed-capacity vectors, sparse sets, open-addressing hash maps, ring buffers.
5. **Test against the standard library** (differential testing) and **measure against it**; a custom container that is slower or buggier than `std::` is a loss.
6. In this engine, `ResourcePool` already is a generational arena of fixed-size slots, and your arena's biggest job is per-frame scratch memory, not asset storage.

---

## 1. First principles: allocators are about lifetimes

**Why `malloc` is not always enough.** A general allocator must handle any size, any lifetime, any order, and several threads. That generality costs time (searching free lists, locking), memory (headers, fragmentation) and predictability (a call may take microseconds or a syscall). Real-time code wants allocation cost to be constant and small, and wants to free many things at once.

**Lifetime taxonomy and the natural allocator**

| Lifetime | Example in the engine | Natural allocator |
|---|---|---|
| One call | Temporary buffers inside a function | Stack or small arena with a scoped marker |
| One frame | Scratch lists, temporary strings, sort scratch | Frame arena, reset once per frame |
| One level or scene | Scene graph nodes, level-local assets | Level arena, freed on unload |
| Whole program | Pool storage, device, caches | Startup arena or plain heap |
| Many objects, same size, any order | Scene nodes, events, particles, resource slots | Pool (fixed-size blocks) |
| FIFO across frames | Upload staging, per-frame uniform data | Ring buffer |
| Unpredictable | Loaded files, general data | General heap |

**Alignment.** Every allocation must satisfy the type's alignment (`alignof(T)`), and over-aligned types (SIMD, cache-line aligned) need more than `malloc` guarantees. Rounding up to a power of two:

```cpp
[[nodiscard]] constexpr bool IsPowerOfTwo(std::size_t value) { return value != 0 && (value & (value - 1)) == 0; }
[[nodiscard]] constexpr std::size_t AlignUp(std::size_t value, std::size_t alignment) {
  return (value + alignment - 1) & ~(alignment - 1);        // alignment must be a power of two
}
```

**Fragmentation.** External fragmentation is free memory that is split into pieces too small to use. Arenas and pools avoid it by construction: the arena never has holes, the pool's blocks are all the same size.

---

## 2. Allocator catalog

| Allocator | How it works | Alloc / free cost | Frees | Good for | Pitfalls |
|---|---|---|---|---|---|
| **Linear (bump) arena** | A pointer moves forward through a block | Add and compare / none (bulk `Reset`) | Everything at once | Per-frame and per-level scratch | No destructors run; can't free one item |
| **Stack allocator** (arena with `Mark`/`Rewind`) | Linear arena plus a saved offset to return to | Same / pop to a marker | In reverse order (LIFO) | Nested temporary scopes | Rewinding past a live object leaves a dangling pointer |
| **Double-ended stack** | One block, growing from both ends | Same | Each end independently | Frame data from one end, persistent from the other | Ends colliding must be handled |
| **Pool (fixed-size blocks)** | Free blocks form an intrusive linked list | Pop head / push head | Any order | Scene nodes, events, small objects | One block size per pool; double free corrupts the list |
| **Free list (variable size)** | Linked list of free ranges, search on alloc | Search / insert and coalesce | Any order | General-purpose use | Slower; fragmentation |
| **Slab / size classes** | A pool per size class, requests rounded up | Pool cost | Any order | Replacing `malloc` for small objects | Internal fragmentation; more pools to manage |
| **Ring buffer** | Head and tail chase each other around a block | Add / advance tail | In FIFO order | Upload staging, per-frame buffers | Must not overwrite data the GPU or consumer still needs |
| **TLSF, buddy** | Size-segregated free lists with coalescing | Constant (TLSF) | Any order | Real-time general-purpose heaps | Complex; build only after the simple ones |

Start with the first, second, fourth and seventh. The others are optional extensions.

---

## 3. Interface decisions

### 3.1 How containers use your allocator

| Option | Pros | Cons |
|---|---|---|
| **`std::pmr::memory_resource`** (you already chose this) | Works with every `std::pmr::` container; allocators don't change a container's type; a nested pmr container inherits its parent's resource | A virtual call per allocation; one pointer stored per container |
| Template `Allocator` parameter | No virtual call; zero overhead when stateless | The allocator becomes part of the type (`vector<T, A>` differs from `vector<T>`), so code that takes either becomes a template |
| Your own base class | Full control | You rebuild what pmr gives you and nothing else understands it |

Lean: **pmr** as the interface, with the allocator classes themselves usable directly through their own typed API (`Create<T>`, `Allocate`) when you don't need a standard container.

### 3.2 What happens when an allocator is out of memory

| Policy | Pros | Cons |
|---|---|---|
| Throw `std::bad_alloc` (the `memory_resource` convention) | Standard containers handle it | Requires exceptions enabled |
| Return `nullptr` | No exceptions; callers decide | pmr containers do not check for null |
| Fall back to an upstream resource | Never fails while memory remains | Hides sizing mistakes and breaks "no heap in the frame loop" |
| Assert and abort in debug, grow or fail in release | Loud during development | Behaviour differs between builds |

Lean: **fixed capacity, assert in debug, and a clearly logged failure in release.** If your project builds without exceptions, make `do_allocate` abort with a message rather than return null into a container.

### 3.3 Threading

Start with **no locks**: one arena per thread (thread-local frame arenas are the usual pattern), and a single owner for each pool. A shared allocator needs a lock or lock-free design, and that is a later project.

### 3.4 Destructors

A bump arena can't run destructors on rewind. Two rules:
- `Create<T>` requires `std::is_trivially_destructible_v<T>` (enforce it with `static_assert`).
- Anything that needs a destructor (a `std::string`, a `std::vector`) either uses the arena as its *allocator* (`std::pmr::string`, `std::pmr::vector`, where freeing is a no-op and nothing is leaked) or is destroyed manually before the rewind.

An arena-allocated struct holding a normal `std::string` never destroys it, so the string's heap block leaks. This is the most common arena bug.

### 3.5 Debug features worth building in

| Feature | Catches |
|---|---|
| Fill new memory (`0xCD`) and freed or rewound memory (`0xDD`) | Use of uninitialized data; use after free |
| ASan poisoning of unused regions (`ASAN_POISON_MEMORY_REGION` / `ASAN_UNPOISON_MEMORY_REGION` from `<sanitizer/asan_interface.h>`) | Reads and writes past the live region, and after rewind |
| Marker epochs | A marker taken before a `Reset` being used after it |
| Guard bytes around pool blocks | Buffer overruns |
| High-water mark and counters | Capacity sizing; leaks |
| Names/tags on each allocator | Readable reports |

---

## 4. Prototypes

### 4.1 Arena (stack/bump), extending your `Alloc::Arena`

```cpp
namespace Alloc {

class Arena final : public std::pmr::memory_resource {
 public:
  struct Marker { std::size_t offset{0}; std::uint32_t epoch{0}; };

  Arena(void* buffer, std::size_t capacity, const char* name = "Arena") noexcept;      // non-owning block
  Arena(std::size_t capacity, std::pmr::memory_resource* upstream, const char* name = "Arena");   // owns one block
  ~Arena() override;

  Arena(const Arena&)            = delete;
  Arena& operator=(const Arena&) = delete;

  [[nodiscard]] Marker Mark() const noexcept;
  void Rewind(Marker marker) noexcept;        // debug: asserts marker.epoch == m_epoch and marker.offset <= m_offset
  void Reset() noexcept;                      // offset to 0; epoch++ so stale markers are detected

  // Typed helpers (static_assert trivially destructible)
  template <typename T, typename... Args> [[nodiscard]] T* Create(Args&&... args);
  template <typename T>                   [[nodiscard]] T* AllocateArray(std::size_t count);

  [[nodiscard]] std::size_t Used() const noexcept;
  [[nodiscard]] std::size_t Capacity() const noexcept;
  [[nodiscard]] std::size_t HighWater() const noexcept;

 protected:
  void* do_allocate(std::size_t bytes, std::size_t alignment) override;
  void  do_deallocate(void*, std::size_t, std::size_t) override {}          // individual frees are no-ops
  bool  do_is_equal(const std::pmr::memory_resource& other) const noexcept override { return this == &other; }

 private:
  std::byte*    m_base{nullptr};
  std::size_t   m_capacity{0};
  std::size_t   m_offset{0};
  std::size_t   m_highWater{0};
  std::uint32_t m_epoch{0};
  std::pmr::memory_resource* m_upstream{nullptr};   // non-null when this arena owns its block
  const char*   m_name{nullptr};
};

class ScopedMarker {                         // RAII wrapper around Mark/Rewind
 public:
  explicit ScopedMarker(Arena& arena) noexcept;
  ~ScopedMarker();
  ScopedMarker(const ScopedMarker&)            = delete;
  ScopedMarker& operator=(const ScopedMarker&) = delete;
 private:
  Arena&        m_arena;
  Arena::Marker m_marker;
};

}  // namespace Alloc
```

**Review checklist for `do_allocate`** (the part most often wrong):

1. Align the **actual address**, not the offset. The buffer's base address may itself be misaligned for the requested alignment: compute `aligned{AlignUp(baseAddress + offset, alignment)}`, then convert back to an offset.
2. Check overflow without overflowing: verify `alignedOffset <= capacity` first, then `bytes <= capacity - alignedOffset`.
3. Handle `bytes == 0` (return a valid non-null pointer or document that you don't).
4. Update the high-water mark.
5. Debug: fill with `0xCD`, unpoison the returned range for ASan.
6. `Rewind`: debug-fill the freed range with `0xDD`, poison it for ASan, assert the epoch matches.
7. `alignment` is always a power of two; assert it.

**Containers on an arena.** Reserve up front:

```cpp
Alloc::Arena frameArena{frameBuffer, frameBufferSize, "Frame"};
std::pmr::vector<DrawItem> scratch{&frameArena};
scratch.reserve(20000);      // the arena can't reclaim the old blocks when a vector grows, so size it once
```

### 4.2 Pool (fixed-size blocks)

```cpp
namespace Alloc {

class PoolAllocator {
 public:
  PoolAllocator(std::size_t blockSize, std::size_t blockAlignment, std::size_t blockCount,
                std::pmr::memory_resource* upstream, const char* name = "Pool");
  ~PoolAllocator();

  [[nodiscard]] void* Allocate() noexcept;     // nullptr when exhausted
  void Free(void* block) noexcept;             // debug: range, alignment and double-free checks

  [[nodiscard]] std::size_t LiveCount() const noexcept;
  [[nodiscard]] std::size_t Capacity() const noexcept;
  [[nodiscard]] std::size_t HighWater() const noexcept;
 private:
  // m_head points at the first free block; each free block stores the next pointer in its first bytes
};

template <typename T>
class ObjectPool {                              // typed wrapper that runs constructors and destructors
 public:
  explicit ObjectPool(std::size_t capacity, std::pmr::memory_resource* upstream);
  template <typename... Args> [[nodiscard]] T* Create(Args&&... args);   // nullptr when exhausted
  void Destroy(T* object) noexcept;
};

}  // namespace Alloc
```

Design notes:
- The block must be at least `sizeof(void*)` (the free pointer lives inside it) and aligned for both the type and a pointer. Round the block size up with `AlignUp`.
- Thread the free list in address order on construction, so the first allocations are neighbours in memory.
- A free-list pointer written into a freed block means a use-after-free overwrites your list. In debug, fill freed blocks with `0xDD` and check the pattern on `Allocate`.
- Index-based free lists (32-bit indices instead of pointers) halve the link size on 64-bit systems and can't be forged into wild pointers. `ResourcePool` already does this with its separate free-list vector.

### 4.3 Frame ring for staging and uniform data

```cpp
namespace Alloc {

struct RingAllocation { std::byte* cpu{nullptr}; std::size_t offset{0}; };   // offset into the GPU buffer

class FrameRingAllocator {                 // one buffer split into framesInFlight regions
 public:
  FrameRingAllocator(std::byte* mappedBase, std::size_t totalSize, std::uint32_t framesInFlight);

  void BeginFrame(std::uint64_t frameIndex);      // switches region and resets it; caller has already waited on that frame's fence
  [[nodiscard]] RingAllocation Allocate(std::size_t bytes, std::size_t alignment) noexcept;   // cpu == nullptr when the region is full
};

}  // namespace Alloc
```

This is the structure behind the `MemoryType::Upload` buffer from `descriptors-review.md`: a persistently mapped buffer divided into per-frame regions, each guarded by a fence, so the CPU never overwrites data the GPU is still reading.

### 4.4 A memory-tag helper

```cpp
enum class MemTag : std::uint8_t { Core, Render, Assets, Scratch, Count };

struct MemStats { std::size_t bytesLive{0}; std::size_t allocCount{0}; std::size_t highWater{0}; };
```

Each allocator takes a tag and updates its stats. A debug overlay prints one line per tag, and a test asserts that `Scratch` allocations in the frame loop equal zero.

---

## 5. Data structures

### 5.1 `FixedVector<T, N>` (inline storage, no heap)

```cpp
template <typename T, std::size_t N>
class FixedVector {
  static_assert(N > 0);
 public:
  FixedVector() noexcept = default;
  ~FixedVector();                                      // destroys the live elements
  FixedVector(const FixedVector&);
  FixedVector(FixedVector&&) noexcept(std::is_nothrow_move_constructible_v<T>);
  FixedVector& operator=(const FixedVector&);
  FixedVector& operator=(FixedVector&&) noexcept(std::is_nothrow_move_constructible_v<T>);

  [[nodiscard]] bool PushBack(const T& value);         // false when full (no exceptions)
  template <typename... Args> [[nodiscard]] T* EmplaceBack(Args&&... args);   // nullptr when full
  void PopBack();
  void Clear();

  [[nodiscard]] T&       operator[](std::size_t i);
  [[nodiscard]] const T& operator[](std::size_t i) const;
  [[nodiscard]] std::size_t Size() const noexcept;
  [[nodiscard]] static constexpr std::size_t Capacity() noexcept { return N; }
  [[nodiscard]] T*       begin() noexcept;   [[nodiscard]] T*       end() noexcept;
  [[nodiscard]] const T* begin() const noexcept;   [[nodiscard]] const T* end() const noexcept;

 private:
  alignas(T) std::byte m_storage[N * sizeof(T)];
  std::uint32_t        m_size{0};
};
```

What it teaches: placement `new`, explicit destructor calls, `alignas`, exception-safety of copy, and why `std::launder` exists. A C++26 `std::inplace_vector` is the standard version of the same idea.

Uses: attribute lists in a vertex layout (`FixedVector<VertexAttribute, 16>`), per-draw temporary lists, anything small whose maximum you know.

### 5.2 `SmallVector<T, N>`

Like `FixedVector` but spills to the heap (or an arena) when it grows beyond `N`. Mostly the same code plus a pointer/size/capacity triple and a flag for "using inline storage". LLVM's `SmallVector` is the reference. Build `FixedVector` first; only add this if you find places where "usually small, occasionally large" appears.

### 5.3 `SparseSet<T>` (dense iteration with O(1) lookup)

```cpp
template <typename T>
class SparseSet {                                    // ids are small integers
 public:
  explicit SparseSet(std::uint32_t maxId);
  bool Insert(std::uint32_t id, T value);            // false if already present
  bool Erase(std::uint32_t id);                      // swap with the last dense element
  [[nodiscard]] bool Contains(std::uint32_t id) const noexcept;
  [[nodiscard]] T*   TryGet(std::uint32_t id) noexcept;
  [[nodiscard]] std::span<T> Dense() noexcept;       // contiguous, iterable

 private:
  std::vector<std::uint32_t> m_sparse;               // id -> dense index
  std::vector<std::uint32_t> m_denseIds;             // dense index -> id
  std::vector<T>             m_dense;
};
```

Invariant: `Contains(id)` means `m_sparse[id] < size` and `m_denseIds[m_sparse[id]] == id`. This is the "dense plus indirection" option (D2) from the cache-locality guide, so it's what you'd switch the pool to if something starts iterating every asset each frame.

### 5.4 `FlatHashMap<Key, Value>` (your `FastHash`)

Review your design against these choices.

| Choice | Options | Lean |
|---|---|---|
| Collision strategy | Chaining (node per entry); open addressing | **Open addressing** (no per-entry allocation, contiguous) |
| Probing | Linear; quadratic; Robin Hood; Swiss-table groups | **Robin Hood with linear probing** to keep probe lengths short; consider Swiss-style control bytes later |
| Deletion | Tombstones; backward-shift | **Backward-shift deletion**: no tombstones accumulate, lookups stay fast |
| Capacity | Any size with `%`; power of two with a mask | **Power of two** (`index & (capacity - 1)`); needs a good hash |
| Load factor | 0.5 to 0.9 | About 0.75 for Robin Hood; lower for plain linear probing |
| Layout | Array of structs (key, value, metadata together); separate arrays | **Array of structs** first; separate metadata array if profiling shows probing dominates |
| Growth | Rehash all into a double-size table | Same; expose `Reserve` so you can avoid rehashing |
| Pointer stability | None (elements move on rehash) | Document it; store handles or indices if you need stability |

```cpp
template <typename Key, typename Value, typename Hasher = Hash<Key>>
class FlatHashMap {
 public:
  explicit FlatHashMap(std::size_t initialCapacity = 16, std::pmr::memory_resource* resource = std::pmr::get_default_resource());

  [[nodiscard]] Value* Find(const Key& key) noexcept;
  [[nodiscard]] const Value* Find(const Key& key) const noexcept;
  std::pair<Value*, bool> TryEmplace(const Key& key, Value value);      // {pointer, inserted}
  bool Erase(const Key& key);
  void Reserve(std::size_t count);
  void Clear() noexcept;                                                 // keeps capacity
  [[nodiscard]] std::size_t Size() const noexcept;

  template <class Fn> void ForEach(Fn&& fn);                             // order is unspecified
};
```

Invariants to assert in tests: size equals the number of occupied slots; every key is reachable from its home slot without crossing an empty slot; and, for Robin Hood with backward-shift deletion, in every contiguous run of occupied slots the first slot has probe distance 0 and each following slot has a distance at most one greater than its predecessor.

---

## 6. Hashing

| Topic | Guidance |
|---|---|
| Integer keys (handles, ids) | Mix the bits. An identity hash with a power-of-two mask collapses patterns such as multiples of 16. Use a finalizer like the one in `splitmix64` or MurmurHash3's `fmix` |
| String keys | FNV-1a is simple and fine for short names; for long data use a library hash (xxHash, wyhash) |
| Compile-time string ids | A `constexpr` FNV-1a lets `StringId{"albedo"}` be computed during compilation and used in `switch` cases and `static_assert` |
| Collisions in id spaces | In debug builds, keep a table of hash to original string and assert no two different strings share a hash. This matters for your `AssetId` design too |
| Quality check | Insert 1,000,000 sequential keys and measure the longest probe length |

---

## 7. Debugging and tracking memory

- **Allocation counter.** Override global `operator new` and `operator delete` in a development build to count calls, and assert that the count doesn't change inside `Renderer::Draw`. This is the test that makes "no allocation in the frame loop" real.
- **Leak report.** Every allocator reports live bytes and a name at shutdown. A pool with live slots lists their debug names.
- **Sanitizers.** Run the allocator tests under ASan and UBSan. If you add manual poisoning, ASan will report reads of rewound memory with the exact address.
- **Overlay.** One line per `MemTag`: live bytes, high-water, allocation count.

---

## 8. Where each piece fits in the engine

| Piece | Where | Notes |
|---|---|---|
| **Frame arena** | Scratch for the renderer (temporary lists, strings, sort scratch), reset once per frame | A `DrawItem` vector that you `reserve` once and `clear` every frame already allocates nothing; use an arena for variable or throwaway data, not to replace that |
| **Level arena** | Scene data with the lifetime of a level | Freed in one call on unload |
| **Startup arena or heap** | `ResourcePool` storage, caches | Allocated once; never freed until exit |
| **Pool** | Scene nodes, events, short-lived small objects | `ResourcePool` already covers GPU resources |
| **Ring/frame allocator** | Upload staging, per-frame uniform data | Needs fences per region (see section 4.3) |
| **`FixedVector`** | Vertex attribute lists, per-draw temporary lists | Avoids heap churn in descriptors |
| **`SparseSet`** | Systems that need dense iteration | Alternative to the sparse pool layout (D2) |
| **`FlatHashMap`** | `AssetId` to `Handle` in a `ResourceCache`; uniform-location cache; string interning | Load-time lookups, never in the draw loop |
| **Memory tags and stats** | Every allocator | Feeds the debug overlay and the zero-allocation test |

---

## 9. Testing and benchmarking

**Unit tests (each allocator)**
- Alignment: for alignments 1 to 64, every returned pointer satisfies `address % alignment == 0`, including when the base buffer is deliberately misaligned.
- Capacity: the last byte is usable; one more fails cleanly; `bytes > capacity` doesn't overflow arithmetic.
- Rewind and reset: allocations after rewind reuse the same addresses; a stale marker (after `Reset`) is caught.
- Pool: fill, free in random order, refill; live count matches; double free is detected in debug.
- Ring: regions don't overlap; `BeginFrame` resets only the region whose frame has completed.

**Differential tests (containers).** Run the same random sequence of operations against your container and the standard one, and compare results after every step:

```
for seed in 1..1000:
    ops = random sequence of Insert / Erase / Find / Clear
    apply to FlatHashMap and to std::unordered_map
    assert both give the same answers and the same size at every step
```

Run these under ASan and UBSan. Fixed seeds make failures reproducible.

**Benchmarks.** Release build, same data for each candidate, several runs, results compared against `std::unordered_map` and one well-known library. Measure insert, lookup hit, lookup miss, erase and iteration, at small (100) and large (1,000,000) sizes. If you can't beat `std::` on the workload you care about, you've still learned why, which is also the point.

---

## 10. Build order

| Step | Build | Done when | You practise |
|---|---|---|---|
| S1 | `IsPowerOfTwo`, `AlignUp`, alignment tests | All alignment tests pass, including misaligned bases | Bit tricks, `constexpr`, edge cases |
| S2 | Review and extend `Alloc::Arena`: epochs, `ScopedMarker`, stats, debug fill, ASan poisoning | Section 9 arena tests pass under ASan | Memory resources, RAII, overflow-safe arithmetic |
| S3 | `FixedVector<T, N>` with tests | Differential test against `std::vector` (within capacity) passes | Placement new, manual destruction, `alignas` |
| S4 | `PoolAllocator` and `ObjectPool<T>` | Random alloc/free test passes; double free detected | Intrusive lists, invariants |
| S5 | `SparseSet<T>` | Differential test against a `std::map` | Index invariants |
| S6 | `FlatHashMap` (Robin Hood, backward-shift) | Differential test passes; benchmark recorded | Hashing, probing, rehash |
| S7 | `FrameRingAllocator` | Region and fence tests (with a fake fence) pass | Producer/consumer reasoning |
| S8 | Memory tags, stats, zero-allocation frame test | The test fails when you add an allocation and passes when you remove it | Instrumentation |
| S9 | Wire in: frame arena in the renderer, `FlatHashMap` in `ResourceCache`, ring in the upload path | Frame loop allocates nothing; numbers on the overlay | Integration |

You can interleave S1 to S6 with the engine milestones from `rendering-resource-system-design.md`: S1 and S2 fit around milestone 2, S3 around milestone 1 (descriptor attribute lists), S6 around milestone 9 (`ResourceCache`), S7 with milestone 8 (buffers).

---

## 11. Pitfalls

| Pitfall | Symptom | Fix |
|---|---|---|
| Aligning the offset instead of the address | Crashes on SIMD loads; misaligned-access reports from UBSan | Align `baseAddress + offset` |
| Integer overflow in `offset + bytes` | A huge request "fits" and writes out of bounds | Compare against the remaining space instead of adding |
| Objects with destructors in an arena | Leaks from members like `std::string` | `static_assert` trivially destructible, or use `pmr` types |
| Vectors growing inside an arena | Old blocks never reused; arena fills up | `reserve` up front |
| Rewinding below a live pointer | Use-after-rewind | Epoch-checked markers, ASan poisoning |
| Pool block smaller than a pointer | Free-list link overwrites live data | `blockSize >= sizeof(void*)` and aligned |
| Double free in a pool | A cycle in the free list | Debug check, fill patterns, optional generation counters |
| Hash with poor low bits | Long probe runs, slow lookups | Mix bits before masking |
| Using a custom container as an unmeasured "optimization" | Slower than `std::` | Benchmark first |
| Allocators shared across threads | Data races | One per thread, or a lock; run ThreadSanitizer |
| Pointers into a flat hash map held across inserts | Dangling after a rehash | Hold keys or handles |

---

## 12. When not to write your own

- **Cold paths.** Config files, tools, editor code: use `std::vector`, `std::unordered_map`, `std::string` and move on.
- **As a baseline and oracle.** `std::pmr::monotonic_buffer_resource` and `std::pmr::unsynchronized_pool_resource` already exist. Use them to check your arena and pool against, and to discover whether your own version earns its keep.
- **Mature hash maps.** Abseil's `flat_hash_map`, `ankerl::unordered_dense` and `tsl::robin_map` are excellent speed baselines and good code to read.
- **Production use.** If you ever ship, a library such as `mimalloc` can replace the global heap with almost no code. Custom allocators then serve the *lifetime* patterns above, not general speed.

The reason to write these yourself here is to understand lifetimes, layout and invariants. That is a good reason, and it is different from "to be faster than the standard library".

---

## 13. References

Titles and authors are from memory; search for them rather than trusting my wording.

**Allocators**
- Ginger Bill, *Memory Allocation Strategies* (gingerbill.org): a multi-part series covering linear, stack, pool, free-list and buddy allocators. The closest match to this guide.
- John Lakos, *Local ("Arena") Memory Allocators* (CppCon 2017) and *Allocator-Aware Software* talks.
- Pablo Halpern, *Allocators: the Good Parts* (CppCon 2017).
- Andrei Alexandrescu, *std::allocator Is to Allocation what std::vector Is to Vexation* (CppCon 2015).
- Jason Gregory, *Game Engine Architecture*: the memory management chapter.
- Masmano et al., *TLSF: a New Dynamic Memory Allocator for Real-Time Systems* (2004), and Doug Lea's `dlmalloc` notes.
- Foonathan's blog and memory library (foonathan.net).
- cppreference: `std::pmr::memory_resource`, `monotonic_buffer_resource`, `unsynchronized_pool_resource`, `polymorphic_allocator`.

**Data structures**
- Bob Nystrom, *Game Programming Patterns*: Object Pool, Data Locality.
- Emmanuel Goossaert, *Robin Hood Hashing* series (codecapsule.com).
- Abseil's Swiss tables design notes (abseil.io).
- Malte Skarupke's hash table articles (probablydance.com).
- LLVM Programmer's Manual: `SmallVector`, `DenseMap`.
- Mike Acton, *Data-Oriented Design and C++* (CppCon 2014); Richard Fabian, *Data-Oriented Design*.
- Ulrich Drepper, *What Every Programmer Should Know About Memory*.

**Tools**: AddressSanitizer (including manual poisoning), UndefinedBehaviorSanitizer, Google Benchmark, Tracy (memory profiling zones), godbolt.org.

**Companion guides:** `rendering-resource-system-design.md`, `cpp-tips-tricks-and-references.md`, `resource-storage-and-cache-locality.md`, `descriptors-review.md`.
