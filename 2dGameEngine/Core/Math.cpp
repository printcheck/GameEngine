#include "Math.hpp"
#include<assert.h>
#include <Scene/Transform.h>

namespace Eng {
namespace TR {
inline constexpr mat4 ID{1.0f};
// constexpr if Eng::vec3's constructor allows it, otherwise inline const
inline constexpr vec3 kLocalRight{1.0f, 0.0f,
                                  0.0f};  // A: ( 1, 0, 0)   B: (0,-1, 0)
inline constexpr vec3 kLocalForward{0.0f, 1.0f,
                                    0.0f};  // A: ( 0, 1, 0)   B: (1, 0, 0)
inline constexpr vec3 kLocalUp{0.0f, 0.0f,
                               1.0f};  //    ,mp\kjm( 0, 0, 1) in both

}  // namespace TR

Eng::vec3 Eng::ToVec(Axis axis) {
  switch (axis) {
    case Axis::Right: {
      return Eng::TR::kLocalRight;
    }
    case Axis::Forward: {
      return Eng::TR::kLocalForward;
    }
    case Axis::Up: {
      return Eng::TR::kLocalUp;
    }
  };
}

mat4 MakeRotation(float radians, Axis axis) {
  
  return glm::rotate(TR::ID, radians, ToVec(axis));
}

mat4 Eng::Translation(const Transform& transform) 
{
  return glm::translate(TR::ID, transform.position);
  // FINISH ASSERT    assert(transform.position == ec3{0, 0, 0}
}

mat4 Rotation(const Transform& transform) {
  float pitch = transform.rotation.x;
  float yaw = transform.rotation.y;
  float roll = transform.rotation.z;

  mat4 Y = MakeRotation(yaw, Axis::Up);
  mat4 P = MakeRotation(pitch, Axis::Right);
  mat4 R = MakeRotation(roll, Axis::Forward);
  return Y * P * R;
}

mat4 Eng::Scale(const Transform& transform)
{
  return glm::scale(TR::ID, transform.position);
}

mat4 Eng::LocalMat(const Transform& transform) 
{
  return Translation(transform) * Rotation(transform) * Scale(transform);
}

vec3 Forward(const Transform& transform) 
{
  mat3 R{Eng::Rotation(transform)};
  return R * Eng::TR::kLocalForward;
}

vec3 Right(const Transform& transform) {
  mat3 R{Eng::Rotation(transform)};
  return R * Eng::TR::kLocalRight;
}
vec3 Up(const Transform& transform) {
  mat3 R{Eng::Rotation(transform)};
  return R * Eng::TR::kLocalUp;
}
}  // namespace Eng