#pragma once
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
struct Transform;

namespace Eng {
//========LINEAR ALGEBRA======
 
//-----TYPE WARAPPERS-------

using vec2 = glm::vec2;
using vec3 = glm::vec3;
using vec4 = glm::vec4;
using mat2 = glm::mat2;
using mat3 = glm::mat3;
using mat4 = glm::mat4;
using quat = glm::quat;




//------FUNCTION WRAPPERS------

template <typename T>
auto Cos(T t) {
  return glm::cos(t);
}

template <typename T>
auto Sin(T t) {
  return glm::sin(t);
}
template <typename T>
auto Radians(T t) {
  return glm::radians(t);
}

template <typename T>
auto Dot(T t, T k) {
  return glm::dot(t, k);
}

template <typename T>
auto Cross(T t, T k) {
  return glm::cross(t, k);
}

template <typename T>
auto Length(T t, T k) {
  return glm::length();
}

template <typename T>
auto Normalize(T t, T k) {
  return glm::normalize(t, k);
}


enum class Axis { Right, Forward, Up };

vec3 ToVec(Axis axis);  // returns kLocalRight / kLocalForward / kLocalUp

mat4 MakeRotation(float radians,Axis axis);  // glm::rotate on an identity matrix


mat4 Translation(const Transform& transform);

mat4 Rotation(const Transform& transform);

mat4 Scale(const Transform& transform);

mat4 LocalMat(const Transform& transform);

vec3 Forward(const Transform& transform);

vec3 Right(const Transform& transform);

vec3 Up(const Transform& transform);
}


  


      
