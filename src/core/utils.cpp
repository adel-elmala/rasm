#include <fstream>
#include <sstream>

#include "core/utils.h"
#include "platform/paths.h"
#include "spdlog/spdlog.h"

namespace rasm
{
    void setProjectionAspect(CameraProjection &projection, float aspect)
    {
        if (projection.type == CameraProjection::Type::PERSPECTIVE)
        {
            projection.perspective.aspect = aspect;
        }
        else if (projection.type == CameraProjection::Type::ORTHOGRAPHIC)
        {
            // calculate the orthographic aspect ratio based on the new aspect
            auto centerX = (projection.orthographic.left + projection.orthographic.right) * 0.5f;
            auto centerY = (projection.orthographic.bottom + projection.orthographic.top) * 0.5f;
            auto halfWidth = (projection.orthographic.right - projection.orthographic.left) * 0.5f;
            auto halfHeight = halfWidth / aspect;

            projection.orthographic.left = centerX - halfWidth;
            projection.orthographic.right = centerX + halfWidth;
            projection.orthographic.bottom = centerY - halfHeight;
            projection.orthographic.top = centerY + halfHeight;
        }
    }

    std::string readFile(const std::filesystem::path &filePath)
    {
        std::ifstream file(filePath);
        if (!file.is_open())
        {
            spdlog::error("Failed to open shader file: {}", pathToUtf8(filePath));
            return "";
        }

        std::stringstream buffer;
        buffer << file.rdbuf();
        return buffer.str();
    }
}
