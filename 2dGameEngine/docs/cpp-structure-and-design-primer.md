# C++ Structure and Design Primer

For building the engine from the guides when you're about a year and a half into C++, self-taught. It covers how to lay out a project, how to design a type and an API, how to grow a design without it collapsing, how to read compiler errors (using your own `Handle` draft as the example), and a glossary of the jargon the other guides use.

You don't need to read this front to back. Section 0 says what to read first.

Code uses brace initialization. `=` stays where C++ requires it.

---

## Contents

0. How to use the guides without drowning
1. Project structure
2. Designing a type
3. Designing an API
4. Growing a design safely
5. Reading compiler errors (worked example)
6. A debugging routine
7. Structure and design traps
8. Glossary
9. A sustainable rhythm
10. References for self-taught learners

---

## 0. How to use the guides without drowning

The guides are deliberately thorough, and some parts assume more experience than you have. That's fine, because you can skip a lot of it for now.

**Reading path (essential first, rest when you reach it)**

| Order | Guide | Read now | Read later |
|---|---|---|---|
| 1 | This primer | Sections 1 to 5 | The rest |
| 2 | `pipelines-and-bind-groups.md` | Part 1 (your `Handle`), section 2, stages A to C in section 8 | Bind groups (stage E) |
| 3 | `resource-storage-and-cache-locality.md` | Sections 0 to 3 (handles, pools, hot/cold) | Decision tables D1 to D8 |
| 4 | `rendering-resource-system-design.md` | Sections 0 to 3 and 9 (the shape and the build order) | Sections 4 to 8, 10 to 14 as you reach them |
| 5 | `cpp-tips-tricks-and-references.md` | Sections 1 to 4 | The rest |
| 6 | `descriptors-review.md`, `glmesh-*.md`, `glshader-*.md` | Skim | Each when you reach that piece |
| 7 | `cpp-custom-data-structures-and-allocators.md` | Sections 0 to 2 | Build steps S1 onward, at your pace |

**Markers to look for.** Where a guide says "lean" it's my recommendation, not a rule. "Later", "optional" and "revisit when" mean exactly that. If something isn't clicking, skip it and come back; the first working triangle doesn't need the parts you skip.

**The one rule that matters most:** get something small working end to end (a triangle), then widen. Section 4 explains why.

---

## 1. Project structure

### 1.1 Headers and source files

| | Header (`.h`) | Source (`.cpp`) |
|---|---|---|
| Purpose | **What** exists: declarations other files need | **How** it works: definitions |
| Contains | Type definitions, function declarations, `constexpr` values, templates, `inline` functions | Function bodies, private helpers, data that only this file uses |
| Included by | Many files | Compiled once into the program |

A **translation unit** is one `.cpp` file plus everything it includes. Each is compiled separately, then the linker joins them. Two consequences you will meet:

- **Templates and `constexpr`/`inline` code must be in headers**, because the compiler needs the full definition wherever it's used. That is why `ResourcePool.h` and `Handle.h` are header-only.
- **Putting definitions of ordinary functions in a header** causes "multiple definition" linker errors, because every file that includes it gets its own copy. Mark such a function `inline`, or move it to a `.cpp`.

### 1.2 Include hygiene

| Rule | Why |
|---|---|
| `#pragma once` at the top of every header | Stops a header being included twice in one file |
| Include what you use, and nothing else | Fewer includes, faster builds, clearer dependencies |
| Include your own header first in a `.cpp` | If the header is missing an include it needs, you find out immediately |
| Group includes: own header, project, third-party, standard library | Predictable; pick one order and keep it |
| **Forward declare** instead of including when you only need the name | `struct Mesh;` is enough for a pointer or reference; it keeps headers light |
| No `using namespace` in headers | It silently changes meaning for everyone who includes the header |
| A header should compile on its own | Test it: a `.cpp` that only includes that header must build |

### 1.3 A layout that follows the dependency rule

```
Engine/
  Core/                 Handle.h, RenderTypes.h, IRenderDevice.h, Validate*.cpp   (depends on nothing else)
  Pool/                 ResourcePool.h
  Backends/
    OpenGL/             GLDevice.*, GLTypes.h, GLFormat.*, GLError.*, Resources/
    Null/               NullDevice.*                                              (for tests)
  Renderer/             frame building, sorting, draw calls                       (depends on Core only)
  Assets/               asset loading, caches                                     (depends on Core)
  Platform/             window, context, input (SDL)
Tests/                  PoolTests.cpp, ValidateTests.cpp, ...
```

**The dependency rule, in one sentence:** arrows go from the high-level code (renderer, game) down to low-level code (Core, then backends), never up, and nothing outside the factory file includes a backend. If `Renderer` ever includes `glad.h`, the structure has broken.

### 1.4 Naming and namespaces

- Put engine code in one namespace (`Eng`), nested only where it helps (`Eng::GL`).
- Name files after the main thing they define (`ResourcePool.h` defines `ResourcePool`).
- One main type per header, plus small helpers that only exist for it.
- Pick a naming style once (types `PascalCase`, functions `PascalCase` or `camelCase`, members `m_name`, constants `kName`) and apply it everywhere. A formatter (clang-format) enforces layout; consistency in names is your job.

---

## 2. Designing a type

### 2.1 `struct` or `class`?

| Use | When | Example |
|---|---|---|
| Plain `struct` | It's just data, and any combination of values is fine | `MeshDesc`, `DrawCall`, `RenderState` |
| `struct` with a few functions | Small value type with simple rules enforced by its functions | `Handle<Tag>` (generation 0 means invalid; `Make` masks the inputs) |
| `class` with private data | There are **rules** (invariants) that must always hold, and outsiders could break them | `ResourcePool`, `Arena` |

An **invariant** is something that must always be true about the object. For `ResourcePool`: "a free index appears in the free list exactly once". If anyone can change the data directly, they can break it. Private data plus public functions lets the class guard the rule.

### 2.2 Five questions before writing a type

1. **What is it?** One sentence, no "and". ("A handle is a small value naming a slot in a pool.")
2. **What must always be true?** Write the invariants down. They become asserts and tests.
3. **Who creates it, owns it, and destroys it?** If unclear, stop and decide.
4. **How is it copied and moved?** Plain data copies freely. Something that owns a resource usually moves but doesn't copy.
5. **How will I test it?** If you can't think how, the design is probably tangled.

### 2.3 Member function or free function?

- **Member** when it needs private data or maintains the invariants (`pool.Insert(...)`).
- **Free function** when it only uses the public interface or converts data (`ValidateMeshDesc(desc)`, `ToGL(format)`).
- Free functions keep types small and make testing easy. Don't turn everything into a member out of habit.

### 2.4 Defaults and construction

- Give every data member a default (`{}`), so a freshly made object is never half-initialized.
- Make single-argument constructors `explicit`.
- If you don't write any special member functions (destructor, copy, move), the compiler's versions are usually right. This is the "Rule of Zero". Write one only when the type owns something that needs special handling.

---

## 3. Designing an API

**Write the call site first.** Before building a function or class, write the code that *uses* it, as you wish it looked:

```cpp
BufferHandle vertexBuffer{device.CreateBuffer(vertexDesc, vertexBytes, &error)};
if (!vertexBuffer.IsValid()) {
  Log(error);
  return;
}
```

Then make the implementation fit. If the call site is awkward (too many arguments, unclear order, easy to misuse), fix the design before writing any bodies.

| Check | Question |
|---|---|
| Names | Does the name say what it does? Could a stranger guess the arguments? |
| Smallness | Is every parameter needed? Would a descriptor struct read better than six arguments? |
| Hard to misuse | Can the compiler stop the wrong call? (A `MeshHandle` can't be passed where a `TextureHandle` is expected; `[[nodiscard]]` stops ignored results.) |
| Errors | What happens when it fails? Is that written down? |
| Ownership | Does the caller know who frees what? |
| Surprises | Does it do anything the name doesn't promise? |

**Keep interfaces small and implementations deep.** `IRenderDevice` has a handful of functions, and behind them is a lot of work. That's good design. A class with thirty public functions that each wrap one GL call is the opposite.

---

## 4. Growing a design safely

### 4.1 Make it work, make it right, make it fast, in that order

| Step | Goal | Don't |
|---|---|---|
| Make it work | A triangle on screen, however ugly | Don't polish structure yet |
| Make it right | Clean structure, tests, handle edge cases | Don't optimize yet |
| Make it fast | Measure, then fix what the measurements show | Don't guess where the time goes |

### 4.2 Vertical slices

A **vertical slice** is the thinnest path through every layer: window, device, shader, buffer, draw, result on screen. Build it first, even if each layer is crude, then thicken each layer. It finds the integration problems early, when they're cheap, and it keeps you motivated because something runs.

### 4.3 Habits that keep a design healthy

| Habit | How |
|---|---|
| Keep it compiling | Change a little, build, repeat. A change that touches 20 files before the next build is too big |
| Commit often (git) | Small commits with clear messages; a branch per stage; you can always go back |
| Write the test before you rely on the code | A test is how you find out that `Gen = 0 >> 16` is zero |
| Refactor only with tests passing | Restructure, run the tests, stay green |
| Migrate gradually ("strangler") | Build the new next to the old, move one user at a time, delete the old when unused |
| Delete code | Dead code confuses you later. Git remembers it |
| Don't add an interface until you need one | A reason is a second implementation or a test that needs a fake. Until then a plain class is simpler |
| Write down decisions | A line in a notes file ("chose packed 32-bit handles because...") saves re-arguing it |

### 4.4 When to stop designing

You can't resolve every question on paper. If a decision is **cheap to change later** (a function name, a private data layout), decide fast and move on. If it's **expensive to change later** (a public API many files call, the handle layout), spend the thinking now. The guides mark these as "decisions that are still yours".

---

## 5. Reading compiler errors (worked example)

Your `Handle` draft is a useful teaching case, because it contains each kind of problem:

```cpp
constexpr Eng::U32 Gen = 0 >> 16;

template <typename Tag>
struct Handle {
  Eng::U32 = Mask;
  bool IsValid() const { return generation != 0; }
  bool operator==(const Handle&) const = default;
};
```

| Line | What the compiler says (wording varies by compiler) | What it means | Fix |
|---|---|---|---|
| `Eng::U32 = Mask;` | GCC: `expected unqualified-id before '=' token`. Clang: something like "expected member name or ';' after declaration specifiers" | A data member needs a **name**; `Eng::U32 = ...` has a type and no name | `Eng::U32 bits{0};` |
| `... Mask` | GCC: `'Mask' was not declared in this scope`. Clang: `use of undeclared identifier 'Mask'` | You used a name that doesn't exist yet | Define it (`kIndexMask`) before use |
| `return generation != 0;` | Same kind of "not declared" error | `generation` isn't a member | Extract it from the stored bits (`Generation()`) |
| `0 >> 16` | **Nothing.** It compiles | Shifting zero gives zero. A legal expression with the wrong meaning | A test catches it; the compiler can't |

The lesson in the last row matters most: **the compiler checks that your code is legal, not that it is right.** Tests check that it is right.

### How to read an error, step by step

1. **Read the first error only.** Later errors are often fallout from it (a missing `;` or bad declaration confuses everything after).
2. **Go to the line it names, and read the line above too.** A missing semicolon is reported on the *next* line.
3. **Read the message in plain words.** "Not declared" is a spelling, scope or missing-include problem. "No matching function" means the arguments don't fit any overload. "Invalid conversion" means the types differ.
4. **Fix one thing and rebuild.** Don't fix five and hope.
5. **For long template errors, read from the bottom.** The last "required from here" lines usually point at *your* call.
6. **Isolate and experiment.** Paste a small version into godbolt.org and try changes quickly.
7. **Turn the warnings on** (see the tips guide). Many logic mistakes show up as warnings, not errors.

---

## 6. A debugging routine

When something is wrong and you don't know why:

1. **Reproduce it.** If you can't make it happen on demand, you can't tell when you've fixed it.
2. **Shrink it.** Remove code and inputs until the smallest case that still fails remains. A failing unit test is the best form.
3. **Guess, then check.** Form one specific hypothesis ("the generation is zero here") and check it with a print, an assert or a debugger breakpoint, instead of changing code at random.
4. **Check your assumptions.** Most bugs live in something you were sure about.
5. **Use the tools.** Debugger (breakpoints, watches, call stack), sanitizers (memory bugs), logging with context, RenderDoc (graphics bugs).
6. **Change one thing at a time**, and undo changes that didn't help.
7. **Write the test that would have caught it**, so it can't come back.
8. **Explain it out loud** (to a rubber duck, or in a note). Putting a problem into words often finds it.

---

## 7. Structure and design traps

| Trap | What it looks like | Instead |
|---|---|---|
| God class | One class or file that does everything | One job per type (split into validate, translate, create, destroy, draw) |
| "Manager" for everything | `ResourceManager`, `AssetManager`, `SystemManager` with no clear job | Name the job; the thing that creates GPU resources is a *device* |
| Abstraction too early | An interface or template for something with one use | Write the concrete version first; abstract when a second use appears |
| Premature optimization | Clever code before any measurement | Measure first |
| Copy-paste | The same block in three places | Make it a function when it appears the third time |
| Global state and singletons | Anything can change it from anywhere | Pass what a function needs, or keep state in one owner |
| Deep inheritance | `A : B : C : D` | Prefer composition (a type that *has* parts) and small interfaces |
| Header bloat | Every header includes everything | Forward declare; include what you use |
| Magic numbers | `if (x == 7)` | Named constants (`kMaxBindGroups`) |
| Unclear ownership | Raw pointers passed around and nobody frees them | Decide who owns; use values, `unique_ptr`, or handles |
| Mixing concerns | Rendering code that also parses files | Keep layers separate; follow the dependency rule |
| Names that lie | `GLShader` that holds one stage but is used as a program | Rename when the meaning drifts |

---

## 8. Glossary

| Term | Meaning |
|---|---|
| **ABI** | The binary-level agreement between compiled pieces (struct layout, calling convention). Rarely a concern until you ship libraries |
| **AoS / SoA** | Array of structs (`{x,y,z}` repeated) vs struct of arrays (all `x`, then all `y`...). SoA helps when you process one field at a time |
| **Arena** | An allocator that hands out memory by moving a pointer forward and frees everything at once |
| **Assert** | A check that stops the program in debug builds if a "can't happen" condition is false |
| **Backend** | The part that talks to a specific graphics API (OpenGL, Vulkan) |
| **Bind group** | A set of resources (buffers, textures) that a shader uses together, bound as one unit |
| **Cache line** | The 64-byte chunk the CPU loads from memory at a time |
| **Compile firewall** | Keeping a dependency out of headers so changes don't recompile everything |
| **`const`** | "This won't be modified." The compiler enforces it |
| **`constexpr`** | Can be evaluated at compile time |
| **Dangling** | A pointer, reference or view whose target no longer exists |
| **Descriptor** | A plain struct describing something to create (`MeshDesc`). Input, not storage |
| **DSA** | Direct State Access: OpenGL calls that act on an object by name, without binding it first |
| **Forward declaration** | Declaring a type's name (`struct Mesh;`) without its definition |
| **Generation** | A counter on a slot that changes when the slot is reused, so old handles are detected as stale |
| **Handle** | A small value (index + generation) that refers to a resource without being a pointer |
| **Hot / cold** | Data touched constantly vs rarely. Keeping them apart keeps caches useful |
| **Invariant** | A fact that must always be true about an object |
| **Lifetime** | The span of time an object exists and may be used |
| **Move semantics** | Transferring a resource's contents instead of copying them |
| **Namespace** | A named scope that prevents name clashes (`Eng::`) |
| **NVI** | Non-virtual interface: public non-virtual functions that call protected virtual ones |
| **ODR** | One Definition Rule: a thing may be defined only once across the program (header functions need `inline`) |
| **Owner / borrower** | The code responsible for freeing something vs code that only uses it |
| **Padding** | Unused bytes the compiler inserts to align struct members |
| **Pipeline** | In modern graphics APIs, the bundle of shaders plus fixed state used to draw |
| **POD / trivially copyable** | A type that can be copied with `memcpy`; simple data |
| **Pool** | An allocator or container of same-sized slots reused in any order |
| **RAII** | Resource Acquisition Is Initialization: an object acquires a resource in its constructor and releases it in its destructor |
| **Render state** | Settings like blending, depth testing and culling |
| **Rule of Zero / Five** | Write none of the special member functions if you can; if you write one, think about all five |
| **Sanitizer** | A tool that instruments your program to catch memory and undefined-behaviour bugs |
| **Slot** | One entry in a pool |
| **`span` / `string_view`** | A non-owning view of a range of elements / characters |
| **`static_assert`** | A check evaluated at compile time |
| **Template** | Code written once for many types |
| **Translation unit** | One `.cpp` file plus its includes, compiled as a unit |
| **Undefined behaviour (UB)** | Code the language gives no meaning to; the program may do anything |
| **Vertical slice** | The thinnest end-to-end path through all layers |
| **vtable** | The table of function pointers used to call virtual functions |

---

## 9. A sustainable rhythm

Learning this way takes months, so pace yourself.

| Cadence | Habit |
|---|---|
| Each session | Read one small section (20 minutes), write the code (an hour), write or run a test, and add two lines to a notes file: what you built, what surprised you |
| Each stage or milestone | A review pass: tidy names, delete dead code, run the sanitizers, commit |
| Weekly | Read one thing from the references (a Core Guidelines section, one talk, one chapter) |
| When stuck for more than an hour | Shrink the problem (section 6), then ask for help with the small case |

Places to ask: the C++ questions subreddit, the Graphics Programming and Handmade Network communities, and Stack Overflow. A tiny reproducible example (a few lines on godbolt) gets far better answers than a description.

---

## 10. References for self-taught learners

Titles and authors are from memory; search for them rather than trusting my wording.

**Learning C++**
- **learncpp.com**: a free, thorough, well-ordered tutorial; the best place to fill gaps.
- Bjarne Stroustrup, *Programming: Principles and Practice Using C++* (beginner-oriented) and *A Tour of C++* (compact overview).
- Stanley Lippman et al., *C++ Primer*.
- Scott Meyers, *Effective Modern C++*.
- **cppreference.com** for every standard library name, and the **C++ Core Guidelines** (isocpp.github.io/CppCoreGuidelines).
- Videos: CppCon's "Back to Basics" talks; The Cherno's C++ series; Jason Turner's *C++ Weekly*.

**Design and engineering habits**
- John Ousterhout, *A Philosophy of Software Design*.
- Martin Fowler, *Refactoring*; Kent Beck, *Test-Driven Development: By Example*; Michael Feathers, *Working Effectively with Legacy Code* (changing code safely with tests).
- Andrew Hunt and David Thomas, *The Pragmatic Programmer*.

**Games and graphics**
- Bob Nystrom, *Game Programming Patterns* (free online).
- Jason Gregory, *Game Engine Architecture*.
- Casey Muratori's *Handmade Hero* (watch how a whole engine is built and debugged).
- learnopengl.com, and the WebGPU and Vulkan tutorials listed in `pipelines-and-bind-groups.md`.

**Tools**: Compiler Explorer (godbolt.org), a debugger you're comfortable in, RenderDoc, the sanitizers from the tips guide, git.

**Companion guides:** `rendering-resource-system-design.md`, `pipelines-and-bind-groups.md`, `cpp-tips-tricks-and-references.md`, `cpp-custom-data-structures-and-allocators.md`.
