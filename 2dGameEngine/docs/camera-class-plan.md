# Camera Class: Plan and Reference Guide

Target: a first-person camera for an OpenGL 4.5 renderer built on SDL3 and GLM.
Orientation: Euler yaw/pitch. View: `glm::lookAt`. Projection: `glm::perspectiveRH_ZO`.
Clip convention: `glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE)`, so the same matrices work for the later Vulkan backend.

This document is a plan. Write the code yourself, and use the tests in section 6 to check it.

---

## 1. Concepts you need before writing anything

Read these in order. Each one is used by the next.

| Concept | What to understand | Where it shows up in the class |
|---|---|---|
| Coordinate spaces | model → world → view → clip → NDC → pixels. The camera owns world→view and view→clip. | `View()`, `Projection()` |
| Basis vectors | Three perpendicular unit vectors (forward, right, up) describe the camera's axes in world space. | `UpdateBasis()` |
| Handedness | Right-handed, Z up (this project). At default yaw and pitch the camera looks down +X. GLM takes the up vector as an argument, so it works with either convention. | `worldUp`, cross product order |
| Column vectors | `Proj * View * v`, and matrices are column-major in memory. | Multiplication order, upload |
| View matrix as inverse | The view matrix undoes the camera's transform. It is `Rᵀ · T(-p)` because `R` is orthonormal. | Why `lookAt` takes position and target |
| Perspective divide | The projection puts distance into `w`, and the GPU divides x, y, z by `w`. | The `-1` in the projection matrix |
| NDC depth range | OpenGL default is [-1, 1]. `ZERO_TO_ONE` is [0, 1], matching Vulkan. | `perspectiveRH_ZO` and the depth clear value |
| Dirty flags | Cache matrices and rebuild only when inputs change. | Getters and setters |

**Check yourself:** can you explain why `cross(forward, worldUp)` gives the camera's right vector, and why swapping the order flips the image?

---

## 2. Design decisions

Each row is a choice you have already made or will make. Pros and cons are included so you can revisit them later.

### 2.1 Orientation: Euler (yaw/pitch) vs quaternion

| | Euler (yaw/pitch) | Quaternion |
|---|---|---|
| Pros | Simple to read and debug. Pitch clamp is one line. Matches FPS mental model. | No gimbal lock. Supports roll. Smooth interpolation with `slerp`. |
| Cons | No roll. Singular at ±90° (clamped away). | More math. Harder to inspect. Pitch clamp needs extraction. Needs normalization. |
| **Decision** | **Use this now.** | Revisit only for roll, free flight, or camera animation. |

Euler is a good choice here because the camera stays a small state object, and the controller can be swapped later without changing the matrix code.

### 2.2 View matrix: `glm::lookAt` vs hand-written

| | `glm::lookAt` | Hand-written `MakeView` |
|---|---|---|
| Pros | Correct, tested, two lines | Teaches the row/column layout. You can test it against `lookAt`. |
| Cons | Hides how the matrix is built | Easy to get wrong (row/column swap is the classic bug) |
| **Decision** | **Use for the class.** | Write once as a learning exercise and compare with `lookAt` in tests. |

### 2.3 Projection: `perspective` vs `perspectiveRH_ZO`

| | `glm::perspective` | `glm::perspectiveRH_ZO` |
|---|---|---|
| Depth range | [-1, 1] by default | [0, 1] |
| Safety | Depends on a macro set before every include | Explicit in the name |
| **Decision** | | **Use `perspectiveRH_ZO`** with `glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE)`. |

Pair this with: clear depth to `1.0`, and use `GL_LESS`.

### 2.4 Who owns yaw, pitch and position?

| Option | Pros | Cons |
|---|---|---|
| **Camera owns the state** (chosen) | Camera is self-contained. Any controller can drive it through setters. | Controller must read values back to accumulate input. |
| Controller owns the state | Input logic stays in one place | Camera cannot be used without a controller. Two sources of truth if careless. |

Rule: only one object stores yaw and pitch. The controller reads them from the camera, applies input, and writes them back.

### 2.5 Dirty flags vs recompute every frame

| | Dirty flags | Recompute each frame |
|---|---|---|
| Pros | Avoids work when nothing changed. Lazy getters prevent stale matrices. | Simplest. No flags to forget. |
| Cons | More state to get right | Slightly more work (negligible at this scale) |
| **Decision** | **Dirty flags**, since the getters make stale-matrix bugs very hard to write. | |

### 2.6 Matrix storage and upload

- Use `glm::mat4`, which is column-major, matching OpenGL. Upload with `glm::value_ptr` and `GL_FALSE` (no transpose).
- Put the camera data in a uniform buffer (UBO) at binding 0 using `layout(std140, binding = 0)`.
- Struct layout: `mat4 view`, `mat4 proj`, `mat4 viewProj`, `vec4 position`. Use `vec4` for position so std140 padding does not surprise you. Add `static_assert(sizeof(CameraData) == 208)`.

### 2.7 Matrix ownership and API shape

| Option | Pros | Cons |
|---|---|---|
| Member functions only | Easy to call | Hard to unit test the math alone |
| **Free functions for the math + class for state** (chosen) | Math is testable without a window or GL context | Two places to look |

Free functions to keep pure and testable: `MakeBasis` (or `UpdateBasis` logic), `MakeView`, `MakePerspective`. You may use GLM's versions and only keep your own as tests.

---

## 3. Suggested file layout

You enjoy restructuring, so here is a starting point. Adjust it freely.

```
src/
  render/
    camera.hpp            // Camera class declaration
    camera.cpp            // state, getters, rebuild functions
    camera_math.hpp       // free functions: basis, view, projection (pure)
    camera_math.cpp
    camera_controller.hpp // FirstPersonController
    camera_controller.cpp
tests/
  camera_math_test.cpp    // no window needed
docs/
  camera-class-plan.md    // this file
```

Keep `camera_math` free of SDL and GL includes. That keeps the tests simple and the math reusable.

---

## 4. Class layout (first draft, superseded by section 13)

Implement these yourself. Names and types are a suggestion.

```cpp
// camera.hpp
#include <glm/glm.hpp>

struct CameraData {
    glm::mat4 view;
    glm::mat4 proj;
    glm::mat4 viewProj;
    glm::vec4 position;   // w unused, kept for std140 alignment
};
static_assert(sizeof(CameraData) == 208);

class Camera {
public:
    Camera();

    // state setters (mark the relevant matrix dirty)
    void SetPosition(const glm::vec3& p);
    void SetYawPitch(float yaw, float pitch);   // clamps pitch
    void SetPerspective(float fovY, float aspect, float nearZ, float farZ);
    void SetAspect(float aspect);               // call on resize

    // state getters
    const glm::vec3& Position() const;
    float Yaw() const;
    float Pitch() const;

    // derived basis (valid after SetYawPitch)
    const glm::vec3& Forward() const;
    const glm::vec3& Right() const;
    const glm::vec3& Up() const;

    // matrices (rebuild lazily if dirty)
    const glm::mat4& View();
    const glm::mat4& Projection();
    const glm::mat4& ViewProj();
    CameraData GetGPUData();

private:
    void UpdateBasis();        // yaw/pitch -> forward/right/up
    void RebuildView();        // lookAt
    void RebuildProjection();  // perspectiveRH_ZO

    glm::vec3 m_position;
    float m_yaw, m_pitch;
    float m_fovY, m_aspect, m_near, m_far;
    glm::vec3 m_forward, m_right, m_up;
    glm::vec3 m_worldUp{0.0f, 0.0f, 1.0f};
    glm::mat4 m_view, m_proj, m_viewProj;
    bool m_viewDirty = true, m_projDirty = true;
};
```

```cpp
// controller
class FirstPersonController {
public:
    void OnMouseMotion(float xrel, float yrel);            // radians per pixel is applied here
    void Update(Camera& cam, const bool* keys, float dt);  // WASD, then writes back to cam
    float sensitivity = 0.0025f;  // radians per pixel
    float speed = 5.0f;           // world units per second
};
```

---

## 5. Build order with checkpoints

Each step has a "done when" line. Do not move on until it holds.

### Step 1: Basis vectors
- **Write:** `UpdateBasis()` using the formulas in section 7.1.
- **Done when:** yaw = 0, pitch = 0 gives forward (1,0,0), right (0,-1,0), up (0,0,1). Test case in section 6.

### Step 2: View matrix
- **Write:** `RebuildView()` as `glm::lookAt(m_position, m_position + m_forward, m_up)`.
- **Done when:** camera at origin looks down +X, so world (5,0,0) maps to view (0,0,-5). In Z-up the view matrix at the origin is not the identity.
- **Note:** pass `m_up` (the camera's up), not `worldUp`. Both give the same result without roll, but `m_up` is the honest choice if roll is ever added.

### Step 3: Projection matrix
- **Write:** `RebuildProjection()` as `glm::perspectiveRH_ZO(m_fovY, m_aspect, m_near, m_far)`.
- **Done when:** points at distance `-near` map to NDC z = 0, and points at `-far` map to NDC z = 1.

### Step 4: Getters and dirty flags
- **Write:** `View()`, `Projection()`, `ViewProj()`. `ViewProj` is `m_proj * m_view`. Order matters.
- **Done when:** changing position once and reading `ViewProj()` twice rebuilds only once (add a temporary counter if you want to see it).

### Step 5: Setters
- **Write:** each setter writes its field and sets the correct dirty flag. `SetYawPitch` also calls `UpdateBasis()`. Clamp pitch to ±1.55 rad (about ±89°).
- **Done when:** pitch beyond the clamp stays at the limit.

### Step 6: Free-function tests (optional but recommended)
- **Write:** `MakeView` and `MakePerspective` by hand (section 7.2 and 7.3), and compare each element against GLM within 1e-5 for random inputs.
- **Done when:** all elements match. If they don't, the bug is in your layout, not in GLM.

### Step 7: Context and UBO (outside the camera)
- **Write:** GL 4.5 core context via SDL3 attributes, glad loading via `SDL_GL_GetProcAddress`, `glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE)`, and a UBO with `glNamedBufferStorage` using `GL_DYNAMIC_STORAGE_BIT`.
- **Done when:** the frame loop clears to a colour and the UBO binds without GL errors (`glGetError` or a debug callback).

### Step 8: Test scene
- **Write:** three hardcoded triangles at (0,0,0), (3,0,0), and (0,0,-5) with a fixed camera. Vertex shader: `gl_Position = viewProj * vec4(pos, 1.0);`
- **Done when:** the triangles sit where you expect on screen. This is the first real test of the whole chain.

### Step 9: Controller
- **Write:** mouse look first (yaw/pitch from `xrel`/`yrel`), then WASD with normalized direction.
- **Note:** vertical movement uses worldUp (0,0,1). A walking camera should zero out `forward.z`, not `forward.y`, before normalizing.
- **Done when:** moving the mouse right turns right, moving it up looks up, and diagonal movement is not faster than straight movement.

### Step 10: Resize
- **Write:** on `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED`, call `SetAspect(w/h)` with pixel size from `SDL_GetWindowSizeInPixels` and `glViewport`.
- **Done when:** resizing the window does not stretch the triangles.

---

## 6. Test checklist

Use the expected values below. Print them, or assert them in a small test program.

| Test | Input | Expected |
|---|---|---|
| Default basis | yaw 0, pitch 0 | forward (1,0,0), right (0,-1,0), up (0,0,1) |
| Yaw 90° | yaw = π/2, pitch 0 | forward (0,1,0), right (1,0,0) |
| Pitch up | yaw 0, pitch 45° | forward.z > 0, and forward.x > 0 |
| Orthonormal | random yaw/pitch | dot products of right, up, forward are ~0; lengths ~1 |
| Pitch clamp | pitch = 3.0 | stored pitch = 1.55 |
| View at origin | position 0, default | world (5,0,0) → view (0,0,-5) |
| View offset | position (0,0,5), default | world (5,0,5) → view (0,0,-5) |
| View yaw | position 0, yaw π/2 | world (0,5,0) → view (0,0,-5) |
| Projection near | point (0,0,-near) | NDC z = 0 |
| Projection far | point (0,0,-far) | NDC z = 1 |
| Projection centre | point (0,0,-10) | NDC x = 0, y = 0 |
| Projection top edge | (0, d·tan(fovY/2), -d) | NDC y = 1 |
| Projection right edge | (d·tan(fovY/2)·aspect, 0, -d) | NDC x = 1 |
| Behind camera | point with z > 0 | w < 0 |
| Matches GLM | random inputs | your matrix vs `glm::lookAt` / `perspectiveRH_ZO` within 1e-5 |

To check NDC from a clip position `c`, compute `c.xyz / c.w`.

---

## 7. Reference formulas

### 7.1 Basis from yaw and pitch
```
forward = ( cos(yaw)·cos(pitch),  sin(yaw)·cos(pitch),  sin(pitch) )
right   = normalize( cross(forward, worldUp) )
up      = cross(right, forward)
```
Why this works: yaw spins around world Z, pitch tilts the view up or down, and the cross products keep the three vectors perpendicular.

### 7.2 View matrix (what `lookAt` builds)
```
| r.x   r.y   r.z   -dot(r, p) |
| u.x   u.y   u.z   -dot(u, p) |
| -f.x  -f.y  -f.z   dot(f, p) |
|  0     0     0       1       |
```
Each row is a camera axis. The translation column is the negated dot product of each axis with the position.

### 7.3 Perspective matrix (`perspectiveRH_ZO`, Y up)
With `f = 1 / tan(fovY / 2)`:
```
| f/aspect  0    0                    0                  |
|   0       f    0                    0                  |
|   0       0    far/(near-far)       far·near/(near-far)|
|   0       0   -1                    0                  |
```
The `-1` in the bottom row copies `-z` into `w`, which creates perspective when the GPU divides.

---

## 8. Common bugs and symptoms

| Symptom | Likely cause |
|---|---|
| Nothing visible | `near`/`far` swapped, depth test off, or camera inside an object |
| Image mirrored left/right | `cross` operands in the wrong order |
| Stretched image | Aspect computed with integer division, or not updated on resize |
| Looking up moves the view down | Sign error on `yrel` or in `forward.y` |
| Mouse turns the wrong way | Flip the sign on `xrel` |
| Camera orbits instead of turning in place | Rotating around the origin instead of building the view from position |
| Movement backwards when pressing W | `forward` sign or `-forward` used by mistake |
| Flicker or z-fighting | `near` too small, or depth precision poor. Raise `near`. |
| Black screen | Matrix transposed on upload, wrong binding, or `viewProj` built as `view * proj` |
| Diagonal movement faster | Direction not normalized before scaling |
| Stale image after moving | Dirty flag not set in a setter |
| Degenerate `right` at ±90° | Pitch not clamped, so `forward` is parallel to `worldUp` |

---

## 9. Where to improve later

These are deliberately left out of the first version. Add them one at a time.

1. **Roll.** Requires moving to quaternions or a third angle, and you will need to change `lookAt` to use `m_up` (already planned).
2. **Quaternion orientation.** Use `glm::angleAxis`, `glm::mat4_cast`, and `glm::slerp` for smooth camera transitions.
3. **Reversed-Z.** Swap the depth range to [1, 0] and use `GL_GREATER` with a `0.0` clear. Improves depth precision a lot for distant objects.
4. **Frustum extraction and culling.** Pull the six planes from `viewProj` and skip objects outside. Good first culling step.
5. **Transform component.** Once a game object exists, the camera can be a child of a transform instead of holding its own position.
6. **Input abstraction.** Map keys to actions so the controller does not read `SDL_GetKeyboardState` directly. Makes rebinding and gamepad support easier.
7. **Multiple cameras and a camera stack.** Useful for mirrors, shadow maps, and cutscenes.
8. **Smoothing and acceleration.** Interpolate velocity toward the target speed instead of snapping.
9. **Vulkan backend.** Projection is already Vulkan-ready. You will need to flip the viewport in Vulkan (negative height via `VK_KHR_maintenance1`) if you want to keep Y-up NDC.

### Pros and cons of the next step (reversed-Z)

| Pros | Cons |
|---|---|
| Much better depth precision with floats | Needs a flipped depth clear and comparison, so easy to forget in one place |
| Small change in the projection and clear | Some tools and tutorials assume the normal convention |

---

## 10. References

### Math and linear algebra
- **3Blue1Brown, "Essence of Linear Algebra"** (YouTube). Best intuition for matrices, bases, and change of basis.
- **Real-Time Rendering, 4th edition** (Akenine-Möller, Haines, Hoffman). Chapter 4 covers transforms, projections, and quaternions with full derivations.
- **Foundations of Game Engine Development, Vol. 1: Mathematics** (Eric Lengyel). Clean treatment of conventions and the matrix library.

### Camera and projection
- **LearnOpenGL, "Camera" and "Coordinate Systems"** (learnopengl.com). Yaw/pitch camera with a worked example.
- **Song Ho Ahn, "OpenGL Projection Matrix"** (songho.ca). Full derivation of the perspective matrix. Pairs with section 7.3.
- **NVIDIA, "Depth Precision Visualized"** (developer.nvidia.com). Why reversed-Z helps.

### Quaternions (for later)
- **Ben Eater, "Visualizing quaternions"** (eater.net/quaternions). Interactive, very good intuition.

### API references
- **GLM manual** (glm.g-truc.net). Read `gtc/matrix_transform` (`lookAt`, `perspectiveRH_ZO`), `gtc/quaternion`, and `gtc/type_ptr` (`value_ptr`).
- **OpenGL registry** (registry.khronos.org/OpenGL-Refpages). `glClipControl`, `glNamedBufferStorage`, `glNamedBufferSubData`, `glBindBufferBase`.
- **SDL3 wiki** (wiki.libsdl.org/SDL3). `SDL_SetWindowRelativeMouseMode`, `SDL_GetKeyboardState`, `SDL_GetWindowSizeInPixels`, `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED`, `SDL_GetTicksNS`.

---

## 11. Questions to answer for yourself

Working through these before you code will save time.

1. For the default orientation, why is `right = cross(forward, worldUp)` and not `cross(worldUp, forward)`? Work it out with the three vectors.
2. What breaks if `worldUp` is used to build `up` instead of `cross(right, forward)`? When would you not notice?
3. Why is the translation column of the view matrix a dot product and not just `-position`?
4. What does `glm::perspectiveRH_ZO` change compared with `glm::perspective`, and what would happen if you used the wrong one with `GL_ZERO_TO_ONE`?
5. Why does the controller read yaw and pitch back from the camera instead of keeping its own copy?
6. What should happen to the view matrix when the window is minimized (aspect = 0 or NaN)? Decide, then test it.

When you can answer all six from memory, the class is ready to write.

---

## 12. Coordinate convention: Z-up

This project uses a right-handed, Z-up world. `worldUp = (0, 0, 1)`. Blender and Unreal use the same convention. Unity uses Y-up. Pick one and keep it everywhere, including the shaders, the asset pipeline and any exporter, because mixing them is one of the hardest bugs to trace.

### 12.1 Basis from yaw and pitch

```
forward = ( cos(yaw)·cos(pitch),  sin(yaw)·cos(pitch),  sin(pitch) )
right   = normalize( cross(forward, worldUp) )
up      = cross(right, forward)
```

Work through the default case to see why `right` is not what you might expect:

```
forward = (1, 0, 0)
right   = cross((1,0,0), (0,0,1))
        = (0·1 - 0·0,  0·0 - 1·1,  1·0 - 0·0)
        = (0, -1, 0)
up      = cross((0,-1,0), (1,0,0)) = (0, 0, 1)
```

Facing +X with Z up, your left hand points to +Y, so your right hand points to -Y. The formula is correct.

Yaw 90° turns the camera to face +Y, and then `right = cross((0,1,0), (0,0,1)) = (1,0,0)`. Facing +Y, your right is +X, which is also correct.

### 12.2 What changes compared with Y-up

| Area | Y-up | Z-up (this project) |
|---|---|---|
| Default forward | (0,0,-1) | (1,0,0) |
| Default right | (1,0,0) | (0,-1,0) |
| Default up | (0,1,0) | (0,0,1) |
| View matrix at origin | identity | not identity (maps world +X to view -Z) |
| Vertical movement | along worldUp (0,1,0) | along worldUp (0,0,1) |
| Walking mode | zero `forward.y` | zero `forward.z` |
| Projection matrix | unchanged | unchanged (works on view space, which is still Y-up, looking down -Z) |

The key point is that the projection doesn't care about the world convention. Only the step from world to view depends on `worldUp`.

### 12.3 Mouse signs stay the same

With `forward.z = sin(pitch)` and `forward` rotating counter-clockwise (seen from above) as yaw increases:

- Moving the mouse right (`xrel > 0`) should turn right, which means decreasing yaw: `yaw -= xrel * sensitivity`.
- Moving the mouse down (`yrel > 0`) should look down, which means decreasing pitch: `pitch -= yrel * sensitivity`.

If the camera turns the wrong way, check this first.

### 12.4 Walking mode

```
flat = forward; flat.z = 0;
flat = normalize(flat);   // guard against the zero vector when looking straight up or down
```

Then build the movement vector from `flat`, `right`, and `worldUp` (for vertical movement, if you want flying). A walking camera should use `flat`. Forgetting this in Z-up makes the camera drop or rise as you look up and down.

---

## 13. Math types: `Eng::` wrappers vs GLM aliases

Keep all math type names in one header so the namespace can change later without touching the rest of the code.

### 13.1 Two options

| Option | Pros | Cons |
|---|---|---|
| Alias: `using vec3 = glm::vec3;` | Zero cost. Every GLM operator and function works directly. No conversions. | GLM leaks into your API. A library change later touches everything. |
| Wrapper struct with `ToGlm()` | Clean API you control. Backend can change later. | You write constructors and operators. Every call into GLM needs a conversion. |

Use the alias while the namespace design is undecided. Move to a wrapper only when you have a concrete reason, such as a second math backend or a need to control the memory layout exactly.

### 13.2 Suggested header (alias version)

```cpp
// engine/math.hpp
#pragma once
#include <glm/glm.hpp>

namespace Eng {
    using vec2 = glm::vec2;
    using vec3 = glm::vec3;
    using vec4 = glm::vec4;
    using mat4 = glm::mat4;
}
```

### 13.3 Rules that apply either way

- Convert, or use the GLM type, only inside the rendering and camera implementation files. Headers that other systems include should use `Eng::` names.
- `glm::value_ptr` for uploads belongs in the renderer, not in the camera. The camera should return matrices, and the renderer decides how to upload them.
- If you do write a wrapper, give it an explicit `ToGlm()` rather than an implicit conversion. Implicit conversions hide where the cost and the layout assumptions are.
- Make `Eng::` types trivially copyable and the same size as their GLM counterparts if you plan to memcpy them into a UBO. Otherwise, upload through the GLM types.

---

## 14. Updated class design (replaces section 4)

This version separates CPU-side state from the GPU struct, and uses a `Viewport` for aspect ratio.

```cpp
// Basic types, defined in engine code (sketch only)
struct Viewport {
    int x = 0, y = 0;     // pixel origin
    int width = 1, height = 1;
    float Aspect() const { return static_cast<float>(width) / static_cast<float>(height); }
};

struct Ray {
    Eng::vec3 origin;
    Eng::vec3 direction;  // normalized
};

// CPU-side state. Never uploaded directly.
struct CameraState {
    Eng::vec3 position{0.0f, 0.0f, 3.0f};
    float yaw = 0.0f;
    float pitch = 0.0f;
    float fovY = glm::radians(60.0f);
    float zNear = 0.1f;
    float zFar = 100.0f;
};

// GPU-side data for the UBO. Matches the layout in section 2.6.
struct CameraData {
    glm::mat4 view;
    glm::mat4 proj;
    glm::mat4 viewProj;
    glm::vec4 position;
};

class Camera3D {
public:
    explicit Camera3D(Viewport viewport);

    void SetPosition(const Eng::vec3& p);
    void SetYawPitch(float yaw, float pitch);     // clamps pitch
    void SetPerspective(float fovY, float zNear, float zFar);
    void SetViewport(const Viewport& viewport);   // aspect comes from here

    const Eng::vec3& Position() const;
    const Eng::vec3& Forward() const;
    const Eng::vec3& Right() const;
    const Eng::vec3& Up() const;

    Eng::mat4 ViewMatrix() const;
    Eng::mat4 ProjectionMatrix() const;
    Eng::mat4 ViewProjMatrix() const;
    CameraData GetGPUData() const;

    Ray ScreenToRay(Eng::vec2 pixel) const;
    Eng::vec2 WorldToScreen(Eng::vec3 world) const;

private:
    void UpdateBasis();

    CameraState m_state;
    Viewport m_viewport;
    Eng::vec3 m_forward, m_right, m_up;
};

class CameraController {
public:
    explicit CameraController(Camera3D& cam);

    void OnMouseMotion(float xrel, float yrel);
    void Update(const bool* keys, float dt);

    float sensitivity = 0.0025f;   // radians per pixel
    float speed = 5.0f;            // units per second

private:
    Camera3D& m_cam;
};
```

### 14.1 Ownership rules

- `CameraState` is the source of truth for position and orientation. Basis vectors are derived from it, so they are never set directly.
- The controller holds only a reference to the camera. It goes through setters, so dirty handling is never bypassed.
- `CameraData` is a snapshot. `GetGPUData()` copies from the state and matrices, and the UBO is updated from the snapshot once per frame.
- `Viewport` is owned by the camera, updated through `SetViewport`. Resize handling only has to call one function.

### 14.2 Caching with `const` getters

`ViewMatrix() const` can't update a dirty cache unless the cache is `mutable`. Two ways to handle that:

| Option | Pros | Cons |
|---|---|---|
| Recompute on every call | Simplest, no stale state possible | Repeated work if called many times per frame (cheap, but avoidable) |
| `mutable` cache plus dirty flags | Work happens once per change | Logical const-ness is weaker, and every setter must set the flag |

Start with recompute. Add the cache once you measure a need, or once `GetGPUData()` is called every frame from several places.

---

## 15. Picking and projection helpers

These are the next functions to write after the core camera works. They use `viewProj` in reverse and forward.

### 15.1 Pixel to NDC

SDL reports mouse positions with the origin at the top-left. OpenGL NDC has Y up, so flip Y:

```
x_ndc =  2 · px / width  - 1
y_ndc =  1 - 2 · py / height
```

Use the same pixel size as the viewport (from `SDL_GetWindowSizeInPixels`), or picking will drift on high-DPI displays.

### 15.2 `ScreenToRay`

With `zero-to-one` depth, the near plane is z = 0 and the far plane is z = 1:

```
inv = inverse(viewProj)
near_world = inv · (x_ndc, y_ndc, 0, 1);   then divide by w
far_world  = inv · (x_ndc, y_ndc, 1, 1);   then divide by w
origin     = near_world
direction  = normalize(far_world - near_world)
```

Compute `inverse(viewProj)` once per call, or cache it alongside `viewProj`.

### 15.3 `WorldToScreen`

```
clip = viewProj · (world, 1)
if clip.w <= 0: point is behind the camera (reject or clamp)
ndc  = clip.xyz / clip.w
px   = (ndc.x + 1) / 2 · width
py   = (1 - ndc.y) / 2 · height
```

### 15.4 Round-trip tests

- The centre pixel's ray direction should equal `Forward()`, within about 1e-5.
- `WorldToScreen(origin + t · direction)` should return the original pixel for any t > 0.
- A point behind the camera should return `w <= 0` and be rejected.

---

## 16. Extra guidance and pitfalls

- **Minimized windows.** When the pixel height is zero, `Aspect()` divides by zero. Either skip rendering while the window is minimized, or clamp the height to at least 1. Don't pass NaN to `perspectiveRH_ZO`.
- **Clamp `dt`.** After a breakpoint or a long load, `dt` can be seconds, and the camera teleports. Clamp it, for example to 0.1 seconds, in the controller.
- **Relative mouse mode** (`SDL_SetWindowRelativeMouseMode`) gives deltas even when the cursor leaves the window. Don't use absolute positions for mouse look.
- **Test the math without a window.** The camera has no GL dependency, so `camera_math_test.cpp` can run in CI or on the command line. Keep it that way.
- **Keep pitch clamped** to about ±1.55 rad (±89°). Exactly ±90° makes `right` undefined.
- **Degrees vs radians.** Store angles in radians everywhere. Convert only at the boundary, such as a debug UI slider.
- **Units.** Keep the world in metres, or pick one unit and write it down in the header. Speed and `zNear` depend on it.

---

## 17. Additional references

- **Blender and Unreal Engine documentation** on axis conventions. These explain why Z-up is common in content tools, and what changes when you import Y-up assets.
- **Eric Lengyel, *Foundations of Game Engine Development, Vol. 1*.** The viewport and projection chapters cover the mapping from NDC to pixels and unprojection.
- **Real-Time Rendering, 4th edition**, the math chapter covers coordinate systems and transforms in both handedness conventions.
- **GLM manual, `gtc/matrix_inverse` and `gtx/intersect`.** Useful when you extend picking.
- **SDL3 wiki:** `SDL_GetMouseState` and `SDL_GetRelativeMouseState` for the input side of picking.

---

## 18. Suggested order from here

1. Create `engine/math.hpp` with the aliases (section 13.2).
2. Write the basis and view code for Z-up (section 12), and run the test table in section 6.
3. Write the projection and `ViewProjMatrix`, and check the NDC tests.
4. Add `SetViewport`, then the resize path.
5. Write the controller and check the mouse signs (section 12.3).
6. Add `ScreenToRay` and `WorldToScreen` with the round-trip tests (section 15.4).
7. Only then start on the renderer upload and the test scene.
