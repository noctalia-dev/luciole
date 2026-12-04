#pragma once

#include "render/backend/render_extension.h"
#include "render/core/mat3.h"
#include "render/core/shader_program.h"
#include "render/scene/custom_draw_node.h"
#include "ui/style.h"

namespace luciole {
  // GLES2-compatible RenderExtension that masks pixels outside a rounded rectangle via DestinationOut blending.
  class WindowCornerMaskProgram final : public RenderExtension {
  public:
    void ensureInitialized();
    void destroy() override;
    void abandon() noexcept override;

    void draw(
        float surfaceWidth, float surfaceHeight, float width, float height, float radius, float pixelScale,
        const Mat3& transform = Mat3::identity()
    ) const;

  private:
    ShaderProgram m_program;
    GLint m_positionLocation = -1;
    GLint m_surfaceSizeLocation = -1;
    GLint m_quadSizeLocation = -1;
    GLint m_radiusLocation = -1;
    GLint m_aaLocation = -1;
    GLint m_transformLocation = -1;
  };

  // Top-most non-interactive node that clips all rendered window layers to antialiased rounded corners.
  class WindowCornerMaskNode final : public CustomDrawNode {
  public:
    explicit WindowCornerMaskNode(float baseRadius = Style::radiusXl);

    void setBaseRadius(float baseRadius);
    void draw(RenderBackend& backend, const CustomDrawContext& context) const override;

  private:
    float m_baseRadius = Style::radiusXl;
    Signal<>::ScopedConnection m_radiusConn;
  };
} // namespace luciole
