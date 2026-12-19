# C++ Tips, Tricks and References (engine-flavoured)

A working reference for the C++ you'll write while building the rendering resource system. Each tip says **why** it matters and shows a small example tied to the engine. It pairs with `rendering-resource-system-design.md` (section 10 there is the concept table; this guide is the practical companion) and with `cpp-custom-data-structures-and-allocators.md`.

Code uses brace initialization. `=` stays where C++ requires it: default arguments, `= default`/`= delete`/`= 0`, `using` and `concept` definitions, enumerator values and plain assignment.

---

## Contents

1. Tooling that finds bugs for you
2. Initialization, types and conversions
3. Ownership, lifetimes and views
4. Writing APIs
5. Templates, `constexpr` and compile-time checks
6. Containers and algorithms
7. Performance habits
8. Debugging habits
9. Pitfall checklist
10. What to adopt, by C++ standard
11. Practice plan
12. References

---

## 1. Tooling that finds bugs for you

The cheapest bugs to fix are the ones the compiler reports. Turn everything on before you write much code.

**Warnings**

| Compiler | Flags to start with |
|---|---|
| GCC / Clang | `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Wold-style-cast -Wnon-virtual-dtor -Woverloaded-virtual` and `-Werror=return-type` |
| MSVC | `/W4 /permissive-` (and `/WX` once the code is clean) |

`-Wconversion` is noisy at first. It is also the flag that flags `GLsizei` and `std::uint32_t` mix-ups, which matter when you pass sizes to GL.

**Sanitizers (debug builds)**

| Tool | Catches | Flag |
|---|---|---|
| AddressSanitizer | Use-after-free, out-of-bounds, stack/heap misuse | `-fsanitize=address` (MSVC: `/fsanitize=address`) |
| UndefinedBehaviorSanitizer | Signed overflow, misaligned access, bad casts | `-fsanitize=undefined` |
| ThreadSanitizer | Data races (once you add threads) | `-fsanitize=thread` (not with ASan) |

Keep a dedicated "debug-asan" build in your build system and run your tests under it regularly. ASan is the tool that proves the generation-check idea from the design guide: create a use-after-free on purpose once and watch it fire.

**Standard-library checks.** Debug builds can bounds-check `operator[]` and validate iterators: define `_GLIBCXX_ASSERTIONS` (libstdc++), `_LIBCPP_HARDENING_MODE` (libc++), or use MSVC's debug iterator level (on by default in Debug).

**Other tools**

| Tool | Use |
|---|---|
| `clang-tidy` | Static checks. Start with `bugprone-*`, `performance-*`, `modernize-use-nodiscard`, `cppcoreguidelines-*` (skip the noisiest) |
| `clang-format` | One formatting file in the repo; stops style arguments |
| Compiler Explorer (godbolt.org) | See the assembly, compare `final` vs virtual calls, check what a template instantiates |
| `compile_commands.json` | Lets editors and clang-tidy see your real flags (`CMAKE_EXPORT_COMPILE_COMMANDS`) |
| `ccache`/`sccache` plus Ninja | Faster rebuilds |

---

## 2. Initialization, types and conversions

| Tip | Why | Example |
|---|---|---|
| Prefer `{}` initialization | Rejects narrowing; value-initializes (zeroes) when empty; one syntax everywhere (Core Guidelines ES.23) | `std::uint8_t x{300};` fails to compile; `Settings s{};` zeroes/defaults every member |
| Give every member a default | Uninitialized members are indeterminate values and a classic source of "works on my machine" | `std::uint32_t m_live{0};` |
| Designated initializers (C++20) | Call sites read like labelled fields; the order must match declaration order | `DrawItem item{.mesh{mesh}, .program{program}};` |
| Know the brace trap for containers | A braced list prefers the `initializer_list` constructor | `std::vector<int> v{3};` is one element (3). `std::vector<int> v(3);` is three zeros. `std::string s{5, 'a'};` is two chars, not "aaaaa" |
| Fixed-width integers for data you store or send to GL | `int` and `long` change size across platforms | `std::uint16_t`, `std::uint32_t`, or your `Eng::U32` |
| Signed vs unsigned | Mixing them gives surprising comparisons; unsigned wraps, signed overflow is undefined behaviour | Use `std::size_t` for sizes; cast once at the GL boundary (`static_cast<GLsizei>(...)`) after checking range |
| Reverse loop with an unsigned index | `i >= 0` is always true for unsigned | `for (std::size_t i{items.size()}; i-- > 0;) { /* items[i] */ }` |
| `static_cast`, not C casts | Greppable, narrower, safer | `static_cast<GLsizei>(count)` |
| `std::bit_cast` for reinterpretation | `reinterpret_cast` between unrelated types breaks strict aliasing | `std::bit_cast<std::uint32_t>(floatValue)` |
| `std::byte` for raw bytes | A byte isn't a character or a number | `std::span<const std::byte>` for vertex data |
| `explicit` on single-argument constructors | Stops silent conversions | `explicit ResourcePool(std::uint32_t capacity);` |

**Vertex structs and GL.** The layout GL sees must match your C++ struct exactly. Check it at compile time:

```cpp
struct PosColorUV { Eng::Vec3 position; Eng::Vec4 color; Eng::Vec2 uv; };
static_assert(std::is_standard_layout_v<PosColorUV>);
static_assert(std::is_trivially_copyable_v<PosColorUV>);
static_assert(offsetof(PosColorUV, uv) == sizeof(Eng::Vec3) + sizeof(Eng::Vec4));   // catches padding surprises
```

If you compute offsets in a `VertexLayout`, assert that they agree with `offsetof` in a test. A layout that drifts from the struct draws garbage with no error.

---

## 3. Ownership, lifetimes and views

| Tip | Why | Example |
|---|---|---|
| Default to values and `std::unique_ptr` | One clear owner; no reference counting cost | `std::unique_ptr<IRenderDevice> device{CreateRenderDevice(...)};` |
| Avoid `std::shared_ptr` unless ownership is genuinely shared | Atomic reference counts, hidden lifetimes, cycles | Handles replace most of the cases people reach for it |
| Rule of Zero | If members manage themselves, write no special members | Records of PODs and vectors need no destructor |
| Rule of Five if you write one | Destructor, copy/move constructor and assignment travel together | `ScopedHandle` is move-only: delete copy, define move |
| `noexcept` on move operations | `std::vector` only moves on growth if the move can't throw; otherwise it copies | `Record(Record&&) noexcept;` |
| A view never owns | `std::span`, `std::string_view` and `const char*` dangle when the source dies | See the example below |
| Copy what you keep | Descriptors are input; info records own their data | `MeshInfo::attributes` is a `std::vector` copied from the span |
| `string_view` is not NUL-terminated | Many C APIs need a terminator | Convert before calling: `glGetUniformLocation(program, std::string{name}.c_str())` |
| Moved-from objects are valid but unspecified | Don't read them, only assign or destroy | After `auto b{std::move(a)};` treat `a` as empty |
| Return by value; trust copy elision | `return result;` doesn't copy; `return std::move(result);` can block elision | Return `std::vector<DrawItem>` directly |

```cpp
std::string MakeName();
std::string_view bad{MakeName()};          // BUG: the temporary string dies at the end of this statement

std::string name{MakeName()};              // fix: keep the owner alive
std::string_view good{name};
```

The same rule bites in your descriptors. A `span` of const elements happily binds to a temporary vector:

```cpp
std::vector<PosColor> BuildVertices();

std::span<const PosColor> bad{BuildVertices()};     // compiles; BUG: the vector is destroyed at the end of the statement
MeshDesc desc{};
desc.vertices = std::as_bytes(bad);                 // now points at freed memory

std::vector<PosColor> vertices{BuildVertices()};    // fix: a named owner that outlives the CreateMesh call
desc.vertices = std::as_bytes(std::span<const PosColor>{vertices});
```

AddressSanitizer reports the first form as a heap-use-after-free the moment `CreateMesh` reads the bytes.

---

## 4. Writing APIs

| Tip | Why | Example |
|---|---|---|
| Take `std::span<const T>` instead of `const std::vector<T>&` | Accepts vectors, arrays and sub-ranges | `Submit(std::span<const DrawItem> items)` |
| Small types by value, big types by `const&` | Copying 8 bytes is cheaper than an indirection | `Handle<Tag>` is passed by value |
| `[[nodiscard]]` on factories and queries | A dropped handle is a leak; a dropped error is a bug | `[[nodiscard]] MeshHandle CreateMesh(...)` |
| `std::optional<T>` for "maybe a value" | Clearer than a sentinel | Prefer it over `-1` or a null pointer when absence is normal |
| Out-parameter vs returned struct | `errorLog` out-params keep the success path clean; a result struct makes failure unignorable | Both work; pick one rule for the whole engine |
| `const` correctness | The compiler checks your intent | `const MeshInfo* GetInfo(MeshHandle) const;` |
| `mutable` only for caches | Lets a `const` method update a cache | A lazily filled lookup table |
| Don't put defaults on virtual functions | Defaults bind to the static type | Use a non-virtual wrapper (see the NVI pattern in the design doc) |
| Overload carefully | Implicit conversions pick surprising overloads | Prefer distinct names when meanings differ |
| `enum class` for every closed set | No implicit int conversion, scoped names | `enum class IndexType : std::uint8_t { None, U16, U32 };` |
| Descriptor structs instead of long parameter lists | Call sites are self-documenting; adding a field doesn't change every caller | You already do this with `MeshDesc`, `TextureDesc` |
| `std::source_location` for logging (C++20) | File and line without macros | A `Log` function whose default argument is `std::source_location::current()` (default arguments need `=`) |

---

## 5. Templates, `constexpr` and compile-time checks

Compile-time checks are free at runtime and can't be forgotten once written.

| Tip | Why | Example |
|---|---|---|
| `static_assert` for sizes and layout | A hot record growing by accident is a performance bug nobody notices | `static_assert(sizeof(GLMeshHot) == 12);` |
| `constexpr` lookup tables with a size check | A forgotten enum value becomes a compile error | See below |
| `if constexpr` | Compile only the branch that applies | Different code per backend type in a template |
| Concepts | Readable errors; constraints as documentation | `template <TriviallyStorable Hot> class ResourcePool;` |
| Type traits | Ask the compiler about a type | `std::is_trivially_copyable_v<T>`, `std::is_standard_layout_v<T>`, `std::is_trivially_destructible_v<T>` |
| `consteval`/`constexpr` hashing | Compute string IDs at compile time | A `constexpr` FNV-1a for `StringId` |
| Keep templates in headers | The compiler needs the definition at the point of use | `ResourcePool.h` is header-only |
| `extern template` and explicit instantiation | Cuts compile time when one instantiation is used in many files | `extern template class ResourcePool<MeshTag, GLMeshHot, MeshInfo>;` |
| Read template errors from the bottom up | The last "required from here" lines show your call site | Practise on purpose with a wrong tag type |

```cpp
enum class Topology : std::uint8_t { Triangles, TriangleStrip, Lines, Points, Count };

constexpr auto kTopologyToGL{std::to_array<GLenum>({GL_TRIANGLES, GL_TRIANGLE_STRIP, GL_LINES, GL_POINTS})};
static_assert(kTopologyToGL.size() == static_cast<std::size_t>(Topology::Count));
```

`std::to_array` deduces the size from the list, so the `static_assert` fires if you add an enumerator and forget the table entry. A plain `std::array<GLenum, N>` with a shorter list would silently zero-fill the rest.

```cpp
template <typename T>
concept TriviallyStorable = std::is_trivially_copyable_v<T> && std::is_standard_layout_v<T>;
```

---

## 6. Containers and algorithms

**Iterator and reference invalidation**

| Container | Operation | What breaks |
|---|---|---|
| `std::vector` | `push_back`/`insert` that reallocates | All iterators, pointers and references |
| `std::vector` | `erase` | Iterators and references at and after the erase point |
| `std::deque` | `push_back`/`push_front` | Iterators (references stay valid) |
| `std::unordered_map` | Insertion that rehashes | Iterators (references and pointers to elements stay valid) |
| `std::map`, `std::list` | Insert | Nothing (erase breaks only the erased element) |

This is why the pool hands out handles, not pointers: a `Get` result is only valid until the next `Create` or `Destroy`.

| Tip | Why | Example |
|---|---|---|
| `reserve` before filling | One allocation instead of many | `items.reserve(20000);` |
| `clear()` keeps capacity | Reusing a per-frame vector means zero allocations after warm-up | Clear `items` at the start of each frame, don't re-create it |
| `emplace_back` | Constructs in place | `items.emplace_back(DrawItem{...});` |
| Swap-and-pop for unordered removal | O(1) instead of shifting | See below |
| `std::erase_if` (C++20) | Replaces the erase-remove idiom | `std::erase_if(v, [](const Item& i) { return i.dead; });` |
| `std::ranges::sort` with a projection | Sort by a key without writing a comparator | `std::ranges::sort(items, {}, &DrawItem::sortKey);` |
| `std::lower_bound` on a sorted vector | A "flat map" beats a tree for small, read-mostly data | Lookup of a few hundred names |
| Avoid `std::list` | One heap node per element, no locality | Use a vector with indices |
| Be wary of `std::unordered_map` in hot paths | Node-based, pointer-chasing | Reason to write or use a flat open-addressing map |
| `std::array<T, N>` | A fixed-size array with a real type | `std::array<GLuint, 8> m_boundTextures{}` |
| `std::vector<bool>` is not a normal vector | Bit-packed; `operator[]` returns a proxy | Use `std::vector<std::uint8_t>` or `std::bitset` |
| Structured bindings and `if` with init | Less nesting | `if (auto it{m_names.find(id)}; it != m_names.end()) { /* use it */ }` |

```cpp
template <typename T>
void RemoveUnordered(std::vector<T>& v, std::size_t index) {
  if (index != v.size() - 1) {
    v[index] = std::move(v.back());     // assignment, not initialization
  }
  v.pop_back();
}
```

---

## 7. Performance habits

| Habit | Detail |
|---|---|
| **Measure first** | Profile in a Release build (`-O2`/`/O2`). Debug-build numbers mislead, and so does intuition |
| **Data layout beats micro-optimizing** | Hot/cold splitting and contiguous arrays are bigger wins than clever code |
| **No allocation in the frame loop** | Reuse vectors (`clear`), use a per-frame arena for scratch data. Count allocations by overriding `operator new` in a dev build |
| **Virtual calls are fine at the right granularity** | A few per frame is free; per-asset in a tight loop is not. This is why the device is the virtual boundary |
| **Avoid `std::function` in hot loops** | Type erasure can allocate and blocks inlining; use templates or plain function pointers |
| **Branches on data are cheap if predictable** | Sorting draws makes `if (program != bound)` almost always the same answer |
| **Alignment and padding** | Print `sizeof` and `alignof`; reorder fields largest-first to remove padding |
| **Avoid false sharing** | Separate hot data written by different threads onto different cache lines (64 bytes; write `alignas(64)`) |
| **Benchmark carefully** | Release build, fixed inputs, repeat runs, stop the optimizer deleting your work (`benchmark::DoNotOptimize` in Google Benchmark), and compare against a baseline |
| **Read the assembly when puzzled** | godbolt.org |

---

## 8. Debugging habits

| Habit | Detail |
|---|---|
| Asserts with messages | `assert` disappears when `NDEBUG` is set. Write your own `ENG_ASSERT(cond, "message")` macro so you control what stays in which build |
| Layered logging | Levels (error, warn, info, debug), a category per subsystem, and file and line |
| Make failures say what and where | `errorLog` strings that name the stage, the asset and the call |
| Debugger visualizers | A `.natvis` file (MSVC) or a pretty-printer (GDB/LLDB) that shows `Handle<Tag>` as `index:generation` saves hours |
| Reproduce with the smallest case | A unit test beats stepping through a frame |
| Use the sanitizers first | Most memory bugs are caught in seconds |
| Binary-search regressions | `git bisect` with a test that fails |
| Capture with RenderDoc | When a frame is wrong, inspect the draw, its state and its resources; object labels from `debugName` make this readable |
| Frame pointers for profilers | Build with frame pointers (`-fno-omit-frame-pointer`) so sampling profilers show full stacks |

---

## 9. Pitfall checklist

| Pitfall | Symptom | Fix |
|---|---|---|
| Dangling `string_view`/`span` | Garbage text or data, intermittent | Keep the owner alive; build into a named variable |
| Iterator or pointer invalidation | Crashes after adding elements | Use indices or handles; don't hold pointers across insertions |
| Uninitialized members | Different behaviour per run | `{}` defaults on every member |
| Slicing | A derived object copied into a base value loses state | Pass base by reference or pointer |
| Missing `virtual` destructor on a polymorphic base | Leaks, undefined behaviour on delete | Declare `virtual ~Base() = default;` |
| Virtual call in a constructor or destructor | Calls the base version | Don't; use a factory or `Init()` |
| Static initialization order | Crashes before `main` | Function-local statics, or `constexpr`/`constinit` |
| ODR violations | Linker errors or silent wrong code | `inline` for header functions; `inline constexpr` variables |
| Signed overflow | Undefined behaviour; optimizer assumes it doesn't happen | Use unsigned for wrapping math; check ranges |
| `const` data members | Make a type non-assignable and block moves | Prefer private non-const members with `const` accessors |
| `return std::move(local)` | Blocks copy elision | `return local;` |
| `auto` dropping a reference | A silent copy | `auto&` or `const auto&` when you mean a reference |
| Forgetting `override` | You hid instead of overriding | Always write `override` (and `final` where appropriate) |
| Exceptions escaping destructors | Calls `std::terminate` (destructors are `noexcept` by default) | Don't throw from destructors |
| Mixing `new[]` with `delete` | Undefined behaviour | Use containers or `unique_ptr<T[]>` |
| Macros with side effects | Arguments evaluated twice | Prefer functions, `constexpr`, templates |
| Comparing floats with `==` | Surprising results | Compare within a tolerance |
| `shared_ptr` cycles | Leak with no crash | `weak_ptr`, or handles |

---

## 10. What to adopt, by C++ standard

Check your compiler's support (cppreference lists it) before relying on the newer items.

| Standard | Worth adopting |
|---|---|
| **C++11/14** | `auto`, range-for, move semantics, lambdas, `unique_ptr`, `constexpr`, `enum class` |
| **C++17** | `std::optional`, `string_view`, structured bindings, `if`/`switch` with init, `[[nodiscard]]`, `inline` variables, fold expressions, `std::filesystem`, class template argument deduction |
| **C++20** | Concepts, ranges, `std::span`, `<bit>` (`std::countr_zero`, `std::popcount`, `std::has_single_bit`), designated initializers, `consteval`, `std::erase_if`, `std::to_array`, `std::source_location`, `contains()` on maps and sets, `std::format` (compiler-dependent) |
| **C++23** | `std::expected`, `std::to_underlying`, `std::unreachable`, `std::print`, `std::flat_map`, deducing `this` (support varies) |
| **C++26 (coming)** | `std::inplace_vector` (fixed-capacity vector), hardening for the standard library; check support before depending on it |

---

## 11. Practice plan

Do these in order. Each is small and each reinforces a piece of the engine.

| # | Exercise | You learn | Engine link |
|---|---|---|---|
| 1 | Turn on the warnings and sanitizers from section 1 for a tiny project; add a deliberate bug of each kind | How the tools report | Every later step |
| 2 | Write `Handle<Tag>` and prove with a compile error that two tags can't mix | Templates, type safety | Milestone 0 |
| 3 | Write a noisy type (prints in every special member). Push it into a `std::vector` and watch copies and moves | Move semantics, `noexcept` | Pool growth and `Removed<Hot, Cold>` |
| 4 | Print `sizeof` and `alignof` for a hot record with fields reordered; add `static_assert`s | Padding and layout | Hot/cold records |
| 5 | Write a `FixedVector<T, N>` with placement `new` and manual destruction | Object lifetime, alignment | `cpp-custom-data-structures-and-allocators.md` |
| 6 | Create `string_view` and `span` bugs deliberately; catch them with ASan | Views and lifetimes | Descriptors |
| 7 | Write a `constexpr` FNV-1a hash and use it in a `static_assert` | Compile-time evaluation | String IDs, `AssetId` |
| 8 | Override global `operator new` to count allocations; assert zero inside the frame loop | Allocation behaviour | Frame loop |
| 9 | Read the source of one `std::vector::push_back` in your standard library | How growth and `noexcept` interact | Pool storage |
| 10 | Benchmark `std::unordered_map` against a sorted vector for 100 and 10,000 keys | Measuring, locality | Choosing containers |

---

## 12. References

Titles and authors are from memory; search for them rather than trusting my wording.

**Books**
- Bjarne Stroustrup, *A Tour of C++*: a short overview of modern C++.
- Scott Meyers, *Effective Modern C++* (move semantics, smart pointers, `auto`, lambdas) and *Effective C++*.
- Anthony Williams, *C++ Concurrency in Action* (when you add threads).
- Jason Gregory, *Game Engine Architecture*: engine-scale design.
- Bob Nystrom, *Game Programming Patterns* (free online).

**Guidelines and reference**
- **C++ Core Guidelines** (isocpp.github.io/CppCoreGuidelines): ES.23 on `{}` initialization, the resource-management and interface sections.
- **cppreference.com**: the reference for every standard library name used here, including compiler support tables.
- **isocpp.org FAQ.**
- **Compiler Explorer** (godbolt.org).

**Talks and blogs**
- CppCon talks on YouTube: the "Back to Basics" series; Mike Acton, *Data-Oriented Design and C++* (2014); Chandler Carruth on performance and data structures (2014); Howard Hinnant on move semantics (ACCU 2014).
- Herb Sutter's blog; Bartek Filipek's C++ Stories (cppstories.com); Fluent C++ (fluentcpp.com); Jason Turner's *C++ Weekly* videos.

**Code to read (study how real engines are structured)**
- `sokol` (github.com/floooh/sokol): small, readable C with handles and pools.
- `bgfx` (github.com/bkaradzic/bgfx): handle-based renderer API over many backends.
- Filament (github.com/google/filament): a documented C++ renderer with a design write-up.
- Diligent Engine (github.com/DiligentGraphics/DiligentCore): an interface-heavy renderer, useful as a contrast.
- LLVM's `SmallVector` and `DenseMap` (llvm.org/docs/ProgrammersManual.html): excellent examples of data structures built for speed.

**Tools**: Clang/GCC/MSVC sanitizers, clang-tidy, RenderDoc, Tracy, Google Benchmark, Catch2 or doctest for unit tests.

**Companion guides:** `rendering-resource-system-design.md` (section 10 is the concept table), `cpp-custom-data-structures-and-allocators.md`.
