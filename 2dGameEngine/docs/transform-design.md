# Transform: design notes and build plan

Scope: the `Transform` struct (position, Euler rotation, scale), the rotation helper that wraps `glm::rotate`, and the free functions you listed (`Translation`, `Rotation`, `Scale`, `LocalMat`, `Forward`, `Right`, `Up`).

This is a plan with prototypes, pros and cons, and tests. The function bodies are left for you to write.

---

## 1. How the pieces fit together

```
Transform  (data only: position, rotation, scale)
   |
   |-- Translation(t) --+
   |-- Rotation(t) -----+--> LocalMat(t) = T * R * S
   |-- Scale(t) --------+
   |        |
   |        +-- built from MakeRotation(angle, axis)   <- wraps glm::rotate
   |
   +-- Forward(t), Right(t), Up(t)  <-- Rotation(t) applied to the local basis vectors
```

Three layers, each with one job:

| Layer | Job | Knows about |
|---|---|---|
| `MakeRotation(angle, axis)` | One angle about one axis, as a `mat4` | GLM only |
| `Translation / Rotation / Scale` | Turn one field of `Transform` into one matrix | `Transform` + layer 1 |
| `LocalMat`, `Forward`, `Right`, `Up` | Combine or interrogate the matrices | layer 2 only |

If a bug shows up (an object orbiting instead of spinning, a camera looking the wrong way), this layering tells you which function to test first.

---

## 2. Conventions to lock in before writing any code

Every function above depends on these. Decide them once, write them in a comment at the top of the header, and never mix them.

| Decision | Recommendation | Why |
|---|---|---|
| Handedness | Right-handed | Matches `lookAt` and `perspectiveRH_ZO` |
| World up | +Z (`WorldUp = 0,0,1`) | Matches your Camera |
| Angle units in the struct | Radians | `glm::rotate` wants radians; convert degrees only in editor/UI code |
| Matrix order | `M = T * R * S`, column vectors, column-major | GLM's native layout |
| Rotation order | `R = R_up(yaw) * R_right(pitch) * R_forward(roll)` | Yaw stays anchored to world up; pitch and roll are relative to where you face |
| Signs | +yaw turns left, +pitch looks up, +roll drops the right side | Right-hand rule about Up, Right, Forward |

A correction to my earlier examples in this chat: I wrote them Y-up (yaw about the Y axis). In a Z-up engine, **yaw is a rotation about Up, which is Z**, not about Y. The field called `rotation.y` can still mean "yaw"; it just doesn't rotate about the Y axis any more. That is why the plan below defines rotations about *semantic* axes (Up, Right, Forward) instead of X, Y, Z.

### Pick your local forward direction

Local forward is the direction the object faces when its rotation is zero. Right and Up follow from it.

| | A: forward = +Y | B: forward = +X |
|---|---|---|
| Right | +X | -Y |
| Up | +Z | +Z |
| Columns of `R` | col0 = Right, col1 = Forward, col2 = Up | col0 = Forward, col1 = Left, col2 = Up |
| Reads like | Blender's front view | The usual spherical-coordinate camera formula |
| Catch | Yaw 0 looks along +Y | `Right = -col1`, one sign flip to remember |

**Rule of thumb:** check which way your Camera looks at yaw 0, pitch 0, and pick the option that matches. Two systems answering "which way is forward?" differently is a bug generator.

Because everything is expressed through three constants, switching later only changes these lines:

```cpp
// constexpr if Eng::vec3's constructor allows it, otherwise inline const
inline constexpr Eng::vec3 kLocalRight;    // A: ( 1, 0, 0)   B: (0,-1, 0)
inline constexpr Eng::vec3 kLocalForward;  // A: ( 0, 1, 0)   B: (1, 0, 0)
inline constexpr Eng::vec3 kLocalUp;       //    ( 0, 0, 1) in both
```

---

## 3. The pieces

### 3.1 `Transform` (data only)

```cpp
struct Transform
{
    Eng::vec3 position{0.0f};

    // Radians. Applied in the order yaw, pitch, roll (see Section 2).
    //   x = pitch  (about Right)
    //   y = yaw    (about Up)
    //   z = roll   (about Forward)
    Eng::vec3 rotation{0.0f};

    Eng::vec3 scale{1.0f};
};
```

Improvements over the current comment:
- State the units in the comment.
- State that the field names are *meanings*, not axes.
- Keep it a plain aggregate with no methods. Behaviour lives in the free functions.

### 3.2 The rotation helper

What you were building with the `Rotate` template. Two simplifications fit your engine:

- **Drop the template.** `Eng::` types are float-based, so `template <typename T>` buys nothing and moves compile errors from the call site into the function body.
- **Make the axis semantic.** `Axis::Up` is clearer than `Axis::Z`, and it keeps working if you change convention.

```cpp
namespace detail
{
    enum class Axis { Right, Forward, Up };

    Eng::vec3 ToVec(Axis axis);                    // returns kLocalRight / kLocalForward / kLocalUp
    Eng::mat4 MakeRotation(float radians, Axis axis);   // glm::rotate on an identity matrix
}
```

Axis representation, pros and cons:

| | `enum class` of X/Y/Z | `enum class` of Right/Forward/Up | Wrapped `vec3` struct |
|---|---|---|---|
| Invalid values | Impossible | Impossible | Possible (`{0,0,0}` gives NaN) |
| Survives a convention change | No, you edit every call site | Yes, edit three constants | Yes |
| Arbitrary axis | No | No | Yes |
| Constexpr everywhere | Yes | Yes | Depends on `Eng::vec3` |
| Verdict | Fine for Y-up prototypes | **Recommended here** | Add later as an overload if needed |

Notes:
- Use `glm::mat4{1.0f}` (not `1.0`) for the identity. The scalar constructor fills the diagonal only, so any value other than 1 would scale the `w` row too and break the matrix.
- `glm::rotate` normalises the axis internally. A zero axis gives NaN, which the enum prevents.
- Because `MakeRotation` returns a pure rotation from identity, its name should say "make", not "rotate".

### 3.3 Function reference

All take `const Transform&`. Suggested decoration on each: `[[nodiscard]]`.

| Prototype | Returns | Built from | Watch out for |
|---|---|---|---|
| `Eng::mat4 Translation(const Transform&)` | Pure translation | `glm::translate(identity, position)` | Nothing; the simplest of the set |
| `Eng::mat4 Rotation(const Transform&)` | Pure rotation, no translation or scale | `MakeRotation` three times, multiplied in the Section 2 order | Order matters: yaw-then-pitch is not pitch-then-yaw |
| `Eng::mat4 Scale(const Transform&)` | Pure scale | `glm::scale(identity, scale)` | A zero component makes the matrix singular (not invertible, NaN normals). Worth a debug assert |
| `Eng::mat4 LocalMat(const Transform&)` | The model matrix | `Translation * Rotation * Scale` | Multiply in that order. Reversed gives objects that orbit the origin |
| `Eng::vec3 Forward(const Transform&)` | Unit vector the object faces | `mat3(Rotation) * kLocalForward` | Use `Rotation`, **not** `LocalMat`: scale would stretch the result |
| `Eng::vec3 Right(const Transform&)` | Unit vector to its right | `mat3(Rotation) * kLocalRight` | Same |
| `Eng::vec3 Up(const Transform&)` | Unit vector above it | `mat3(Rotation) * kLocalUp` | Same |

Why `T * R * S` works: matrices act on a vertex right to left. The vertex is scaled around the object's own origin, then rotated around that origin, then moved into place. `glm::translate`, `glm::rotate` and `glm::scale` each post-multiply, so calling them in the order translate, rotate, scale on one matrix produces the same `T * R * S`.

---

## 4. Design decisions, with pros and cons

### 4.1 Free functions vs member functions

| | Free functions (your choice) | Members |
|---|---|---|
| Data/behaviour split | Clean; `Transform` stays a plain struct | Mixed together |
| Extensibility | Add new functions without editing the struct | Struct grows |
| Discoverability | Weaker (no `t.` autocomplete) | Better |
| Fits | Data-oriented and ECS-style layouts | Classic OOP layouts |

Free functions are a good fit alongside your custom-allocator and data-structure work, since a plain struct is trivially storable and copyable.

### 4.2 Recompute vs cache

Right now every call to `LocalMat`, `Forward`, `Right` or `Up` recomputes from the three fields.

| | Recompute on demand | Cache with dirty flag |
|---|---|---|
| Stale data | Impossible | Possible if someone forgets to mark dirty |
| Cost | Three sin/cos pairs per `Rotation` | Computed once per change |
| Struct stays a plain aggregate | Yes | No (fields need setters) |

Start with recompute. Add caching only once profiling shows it matters. If you call `Forward`, `Right` and `Up` together, a small internal helper that computes `Rotation` once and returns all three is a cheaper first optimisation than caching.

### 4.3 Euler angles vs quaternion storage

| | Euler (current) | Quaternion |
|---|---|---|
| Human-readable | Yes | No |
| Gimbal lock | Yes, at pitch of +/-90 degrees | None |
| Interpolation | Poor | `slerp` gives smooth, constant-speed rotation |
| Fits | Cameras, spinners, editor fields | Animation, free 3D orientation |

Euler is the right start. The usual later upgrade is to store a quaternion and expose Euler only for display and editing. Because your callers only see `Rotation(t)`, `Forward(t)` and friends, that swap stays internal.

### 4.4 Hand-built rotation vs `glm::eulerAngle*`

| | `MakeRotation` x3 | `glm::eulerAngleZYX` (`gtx/euler_angles.hpp`) |
|---|---|---|
| Learning value | High, you see the order | Low |
| Lines of code | More | One |
| Setup | None | `#define GLM_ENABLE_EXPERIMENTAL` |
| Risk | Order typo | Misreading argument order |

Build it by hand, then use the GLM call as a **cross-check in a test**. Confirm the argument order against your hand-built version rather than trusting the function name.

### 4.5 `Forward/Right/Up` by rotating basis vectors vs reading matrix columns

| | `mat3(Rotation) * kLocalX` | Read columns of `Rotation` |
|---|---|---|
| Convention-proof | Yes, constants only | No, hard-coded per option A/B |
| Speed | One matrix-vector multiply | Free |
| Recommended | **Start here** | Optimise to this after tests pass |

---

## 5. Where to improve (from what you've written so far)

1. **Typos in the first snippet:** `glm::roatate` should be `glm::rotate`, and `asd` should have been `a, s, d`.
2. **Template parameters:** `Rotate(T a, T s, T d)` gave the matrix, angle and axis the same type. Distinct types per argument fixes that, and with `Eng::` being float you can drop the template.
3. **Naming:** a function that starts from identity should be `MakeRotation`, not `Rotate`.
4. **`mat4{1.0}`:** use `1.0f`.
5. **Struct comment:** add units, and note that `y = yaw` is about Up (Z), not about the Y axis.
6. **Two forward definitions:** make sure `Forward(Transform)` and your Camera agree for the same yaw and pitch.
7. **Missing for later:** a `WorldMat` (parent times local) and an inverse for the view matrix. Non-uniform scale also needs the inverse-transpose for lighting normals.

---

## 6. Build plan

Do these in order. Each step has a "done when" so you know to move on.

| # | Step | Done when |
|---|---|---|
| 1 | Write the conventions block and the three `kLocal*` constants | The header comment answers "which way is forward, which way is up, what are the units?" |
| 2 | `Axis`, `ToVec`, `MakeRotation` | A zero angle gives identity for every axis; +90 degrees about Up turns Forward into Left |
| 3 | `Translation` and `Scale` | `Translation` puts `position` in column 3; `Scale` puts `scale` on the diagonal |
| 4 | `Rotation` | The orientation tests in Section 7 pass |
| 5 | `LocalMat` | Transforming a point `p` gives `position + R * (scale * p)` |
| 6 | `Forward`, `Right`, `Up` | Orthonormality tests pass, including with non-uniform scale |
| 7 | Cross-check against `glm::eulerAngle*` | Matrices match within epsilon for a spread of random angles |
| 8 | Use it | Model matrix feeds the renderer; a camera built from it uses `lookAt(pos, pos + Forward(t), Up(t))` (not `WorldUp`, which ignores roll and degenerates at pitch +/-90 degrees; see Section 10.6) |
| 9 | Controller | `ApplyController` passes the Section 10.8 tests and the camera moves and looks correctly |
| 10 | Later | Dirty flag, parent/child `WorldMat`, quaternion storage |

---

## 7. Test checklist

Use an epsilon comparison (for example `glm::epsilonEqual`), never `==`, because trig results are not exact. Expectations are written in terms of the semantic axes so they hold for either convention.

| Case | Expected |
|---|---|
| Zero rotation | `Rotation` is identity; `Forward/Right/Up` equal the `kLocal*` constants |
| Yaw +90 degrees | Forward becomes Left (-Right); Up unchanged |
| Pitch +90 degrees | Forward becomes Up; Up becomes -Forward |
| Roll +90 degrees | Right becomes -Up; Forward unchanged |
| Unit length | `Forward`, `Right`, `Up` each have length 1, even with scale `(1, 5, 0.2)` |
| Perpendicular | All three pairwise dot products are about 0 |
| Handedness | `cross(Right, Forward)` equals `Up` |
| Order matters | Yaw 90 + pitch 90 does **not** equal the same angles in reverse order |
| Scale isolation | Changing `scale` does not change `Forward/Right/Up` |
| Cross-check | `Rotation` matches the GLM Euler function for random angles |

---

## 8. Gimbal lock

At pitch of +/-90 degrees, yaw and roll turn about the same axis and you lose a degree of freedom. For a controller or editor, clamp pitch to about +/-89 degrees *where the input is applied*, not inside `Rotation`. `Rotation` should stay a faithful translation of whatever values are in the struct.

---

## 9. References

- **LearnOpenGL**, "Transformations" and "Camera" chapters (learnopengl.com): matrix order and the Euler-angle camera derivation.
- **GLM manual**, plus the headers `gtc/matrix_transform.hpp` and `gtx/euler_angles.hpp`: exact signatures and what each function multiplies.
- **Eric Lengyel, *Foundations of Game Engine Development, Volume 1: Mathematics***: transforms, rotations, quaternions.
- **Dunn and Parberry, *3D Math Primer for Graphics and Game Development***: Euler angles, gimbal lock, converting between representations.
- **Akenine-Moller, Haines, Hoffman, *Real-Time Rendering***, the "Transforms" chapter: the standard reference for model/view/projection composition and normal matrices.
- **Jason Gregory, *Game Engine Architecture***, the math section: how production engines structure transforms.

---

## 10. Controller: driving a Transform from input

### 10.1 Who owns what

The Camera owns a `Transform`. The controller does **not** own a second one: it receives a `Transform&` and changes it. Camera-specific calculations are separate free functions that sit on top of the Transform functions.

```
Input (SDL events, keyboard state)
   |
   v
ControllerInput  ->  ApplyController(Transform&, input, settings, dt)
                                   |
                                   v
                     Transform  (owned by the Camera)
                                   |
        Transform layer:  Rotation, Forward, Right, Up, LocalMat
                                   |
        Camera layer:     ViewMat, ProjMat, and any camera-only maths you add
```

Rule for the camera layer: **call the Transform functions, don't re-derive them.** If `ViewMat` works out its own forward vector, you now have two places that decide which way forward is, and they will drift apart.

Pros and cons of the controller taking `Transform&` instead of `Camera&`:

| | Takes `Transform&` | Takes `Camera&` |
|---|---|---|
| Reusable on other entities (debug cam, player, light) | Yes | No |
| Knows about projection, FOV, etc. | No (good) | Yes (unneeded coupling) |
| Camera-specific behaviour | Camera layer handles it | Controller handles it |

### 10.2 How each field takes a change

| Field | How it combines | Why |
|---|---|---|
| `position` | `+=`, after rotating the move into world space | "Forward" depends on where you face: use `Right(t)`, `Forward(t)`, `Up(t)` |
| `rotation` yaw, pitch | `+=` on the angles | In `R = Ryaw * Rpitch * Rroll`, yaw is outermost, so adding to it turns about Up exactly. Pitch turns about Right in yaw's frame, which is what a first-person camera wants |
| `rotation` roll | Leave at 0 | First-person cameras don't roll |
| `scale` | Not touched | Cameras ignore scale; never build a view from `LocalMat` |

Two whole `Transform`s can't be added field by field. Rotations combine by matrix multiplication, and Euler vectors don't add because order matters. Composing transforms (a camera riding on a player) is `parent.LocalMat() * child.LocalMat()`, which belongs to the later `WorldMat` step.

### 10.3 Prototypes

`ControllerInput` is the per-frame "delta transform".

```cpp
struct ControllerInput {
    Eng::vec3 move{0.0f};   // x = right, y = forward, z = up, each in [-1, 1]
    float lookX = 0.0f;     // mouse movement this frame, in pixels
    float lookY = 0.0f;
};

struct ControllerSettings {
    float moveSpeed   = 5.0f;      // world units per second
    float sensitivity = 0.0025f;   // radians per pixel
    float maxPitch    = glm::radians(89.0f);
};

void ApplyController(Transform& t, const ControllerInput& in,
                     const ControllerSettings& s, float dt);
```

### 10.4 What `ApplyController` does, in order

1. **Look first.**
   - `yaw -= lookX * sensitivity`: mouse right should turn you right, and +yaw turns left.
   - `pitch -= lookY * sensitivity`: SDL's y grows downward, so mouse-up looks up.
   - Clamp pitch to +/- `maxPitch`.
   - **Do not multiply by `dt`.** A mouse delta is already a distance moved; scaling it makes look speed depend on frame rate.
2. **Then move.**
   - `wish = Right(t)*move.x + Forward(t)*move.y + Up(t)*move.z`
   - If `length(wish) > 0`, normalise it. Otherwise diagonals are about 41% faster.
   - `position += wish * moveSpeed * dt`

Look before move, so movement uses this frame's orientation. Because `Forward/Right/Up` are recomputed on demand (Section 4.2), they are never stale. With a cached matrix you'd have to mark it dirty after changing yaw.

### 10.5 Free-fly or walking

`Forward(t)` includes pitch, so looking up and pressing W climbs.

| | Free-fly | Walking |
|---|---|---|
| Move direction | `Forward(t)` as is | `Forward(t)` with z zeroed, then normalised |
| Vertical movement | Along camera up | From world up (+Z) only |
| Catch | None | Zeroing z fails at pitch near 90 degrees, which the clamp already prevents |

### 10.6 Camera-layer calculations (the view matrix)

The camera is where you are free to add maths the Transform functions don't do. The first one is the view matrix, and there are two ways to build it.

| | `lookAt(pos, pos + Forward(t), Up(t))` | Inverse of the rigid transform |
|---|---|---|
| Idea | Let GLM build the view from position, target, up | `view = BasisChange * transpose(mat3(R)) * translate(-pos)` |
| Handles axis conversion | Yes, automatically | No: you supply `BasisChange` yourself |
| Cost | A few normalises and cross products | Cheaper (a transpose, no cross products) |
| Respects roll | Yes, when `Up(t)` is passed | Yes |
| Recommended | **Start here** | Optimise later, with tests against `lookAt` |

**The gotcha with the second approach.** Your engine's local axes are right = +X, forward = +Y, up = +Z. OpenGL's view space looks down **-Z** with +Y up. The inverse of the camera's own matrix puts the camera at the origin but leaves the engine's axes in place, so it needs one constant change-of-basis matrix. Its rows are:

```
row 0 = ( 1,  0,  0)    view x = engine right
row 1 = ( 0,  0,  1)    view y = engine up
row 2 = ( 0, -1,  0)    view z = -(engine forward)
```

Check it: engine forward `(0,1,0)` maps to `(0,0,-1)`, which is GL's look direction. `lookAt` does this conversion for you, which is why it's the safe first choice.

Two more rules for camera-only functions:
- Use `position` and `Rotation(t)` only. Assert `scale == (1,1,1)` for cameras.
- Cross-check any hand-built view matrix against `lookAt` in a test, within epsilon.

### 10.7 SDL3 input notes (confirm names against your SDL3 version)

- `SDL_SetWindowRelativeMouseMode(window, true)` locks and hides the cursor and gives raw deltas.
- In `SDL_EVENT_MOUSE_MOTION`, **add** `motion.xrel` and `motion.yrel` into `lookX` and `lookY`, since several events can arrive in one frame. Reset to 0 after applying.
- Keys: poll `SDL_GetKeyboardState(nullptr)` once per frame and index it by `SDL_SCANCODE_W` and so on to build `move`.
- Clamp `dt` (for example to 0.1 s) so a long stall, like a breakpoint, doesn't fling the camera across the map.

### 10.8 Controller tests

| Setup | Expected |
|---|---|
| yaw 0, `move = (0,1,0)`, `dt = 1`, speed 1 | position `(0, 1, 0)` |
| same, yaw 90 degrees | position `(-1, 0, 0)` |
| `move = (1,1,0)` | distance travelled is `speed * dt`, not 1.41 times that |
| huge `lookY` | pitch stops at exactly +/- `maxPitch` |
| positive `lookX` | yaw decreases |
| camera at yaw 40, pitch 20, position `(3,-2,5)` | hand-built view matrix equals `lookAt` within epsilon |
| view matrix applied to the camera position | gives the origin |
| view matrix applied to `position + Forward(t)` | gives `(0, 0, -1)` |

### 10.9 References

- **LearnOpenGL**, "Camera" chapter: yaw and pitch from mouse input, the pitch clamp, and `lookAt`.
- **Glenn Fiedler, "Fix Your Timestep"**: why movement scales by `dt`.
- **SDL3 wiki**: relative mouse mode and keyboard state.
- **Real-Time Rendering**, the "Transforms" chapter: view transform as the inverse of the camera's rigid transform.
