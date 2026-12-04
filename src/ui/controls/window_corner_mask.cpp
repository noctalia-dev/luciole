#include "ui/controls/window_corner_mask.h"

#include "render/backend/render_backend.h"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace {
  constexpr char kVertexShaderSource[] = R"(
precision highp float;

attribute vec2 a_position;
uniform vec2 u_surface_size;
uniform vec2 u_quad_size;
uniform mat3 u_transform;
varying vec2 v_local;

vec2 to_ndc(vec2 pixel_pos) {
    vec2 normalized = pixel_pos / u_surface_size;
    return vec2(normalized.x * 2.0 - 1.0, 1.0 - normalized.y * 2.0);
}

void main() {
    vec2 local = a_position * u_quad_size;
    vec3 pixel = u_transform * vec3(local, 1.0);
    v_local = local;
    gl_Position = vec4(to_ndc(pixel.xy), 0.0, 1.0);
}
)";

  constexpr char kFragmentShaderSource[] = R"(
precision highp float;

uniform vec2 u_quad_size;
uniform float u_radius;
uniform float u_aa;
varying vec2 v_local;

void main() {
    vec2 half_size = u_quad_size * 0.5;
    float r = min(u_radius, min(half_size.x, half_size.y));
    vec2 q = abs(v_local - half_size) - (half_size - vec2(r));
    float dist = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
    float outside = smoothstep(-u_aa, u_aa, dist);
    if (outside <= 0.0) {
        discard;
    }
    gl_FragColor = vec4(0.0, 0.0, 0.0, outside);
}
)";
} // namespace

void luciole::WindowCornerMaskProgram::ensureInitialized() {
  if (m_program.isValid()) {
    return;
  }

  m_program.create(kVertexShaderSource, kFragmentShaderSource);
  m_positionLocation = glGetAttribLocation(m_program.id(), "a_position");
  m_surfaceSizeLocation = glGetUniformLocation(m_program.id(), "u_surface_size");
  m_quadSizeLocation = glGetUniformLocation(m_program.id(), "u_quad_size");
  m_radiusLocation = glGetUniformLocation(m_program.id(), "u_radius");
  m_aaLocation = glGetUniformLocation(m_program.id(), "u_aa");
  m_transformLocation = glGetUniformLocation(m_program.id(), "u_transform");

  if (m_positionLocation < 0
      || m_surfaceSizeLocation < 0
      || m_quadSizeLocation < 0
      || m_radiusLocation < 0
      || m_aaLocation < 0
      || m_transformLocation < 0) {
    throw std::runtime_error("failed to query window corner mask shader locations");
  }
}

void luciole::WindowCornerMaskProgram::destroy() {
  m_program.destroy();
  m_positionLocation = -1;
  m_surfaceSizeLocation = -1;
  m_quadSizeLocation = -1;
  m_radiusLocation = -1;
  m_aaLocation = -1;
  m_transformLocation = -1;
}

void luciole::WindowCornerMaskProgram::abandon() noexcept { m_program.abandon(); }

void luciole::WindowCornerMaskProgram::draw(
    float surfaceWidth, float surfaceHeight, float width, float height, float radius, float pixelScale,
    const Mat3& transform
) const {
  if (!m_program.isValid() || width <= 0.0F || height <= 0.0F || radius <= 0.0F) {
    return;
  }

  const std::array<GLfloat, 12> vertices = {
      0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 1.0F, 1.0F, 0.0F, 1.0F, 1.0F,
  };
  const float aa = 0.65F / std::max(pixelScale, 0.01F);

  glUseProgram(m_program.id());
  glUniform2f(m_surfaceSizeLocation, surfaceWidth, surfaceHeight);
  glUniform2f(m_quadSizeLocation, width, height);
  glUniform1f(m_radiusLocation, radius);
  glUniform1f(m_aaLocation, aa);
  glUniformMatrix3fv(m_transformLocation, 1, GL_FALSE, transform.m.data());

  const auto posAttr = static_cast<GLuint>(m_positionLocation);
  glVertexAttribPointer(posAttr, 2, GL_FLOAT, GL_FALSE, 0, vertices.data());
  glEnableVertexAttribArray(posAttr);
  glDrawArrays(GL_TRIANGLES, 0, 6);
  glDisableVertexAttribArray(posAttr);
}

luciole::WindowCornerMaskNode::WindowCornerMaskNode(float baseRadius) : m_baseRadius(baseRadius) {
  setParticipatesInLayout(false);
  setHitTestVisible(false);
  m_radiusConn = Style::cornerRadiusChanged().connect([this] { markPaintDirty(); });
}

void luciole::WindowCornerMaskNode::setBaseRadius(float baseRadius) {
  if (m_baseRadius == baseRadius) {
    return;
  }
  m_baseRadius = baseRadius;
  markPaintDirty();
}

void luciole::WindowCornerMaskNode::draw(RenderBackend& backend, const CustomDrawContext& context) const {
  const float radius = Style::scaledRadius(m_baseRadius);
  if (radius <= 0.0F) {
    return;
  }
  auto& program = backend.extension<WindowCornerMaskProgram>();
  program.ensureInitialized();
  backend.setBlendMode(RenderBlendMode::DestinationOut);
  program.draw(
      context.surfaceWidth, context.surfaceHeight, context.width, context.height, radius,
      std::min(context.pixelScaleX, context.pixelScaleY), context.transform
  );
  backend.setBlendMode(RenderBlendMode::PremultipliedAlpha);
}
