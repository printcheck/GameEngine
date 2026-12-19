#include "Camera3D.h"
#include<Core/Math.hpp>

 Camera3D::Camera3D( Viewport& viewport,  Transform& transform)
    : m_viewport(viewport),
      m_transform(transform),
      m_aspect(viewport.aspect()) {}


Eng::mat4 Camera3D::ProjectionMatrix() const
{
   return glm::perspectiveRH_ZO(fovY, m_viewport.aspect(), zNear, zFar);
}



Eng::mat4 Camera3D::ViewMatrix() const
 {
  const Eng::vec3 position = m_transform.position;

  const Eng::vec3 forward = Eng::Forward(m_transform);
  const Eng::vec3 up = Eng::Up(m_transform);

  return glm::lookAtRH(position, position + forward, up);
}
