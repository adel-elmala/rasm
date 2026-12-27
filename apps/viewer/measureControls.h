// clang-format off
#pragma once

#include "coordinateSystem.h"
#include "measure.h"
#include "picture.h"
#include "scanView.h"

#include "rasm/rasm.h"

#include "glm/glm.hpp"
#include "imgui.h"

#include <cstdint>
#include <vector>

namespace viewer
{

    // Measuring by clicking points of the scan. Only its points count: not the map, and not what is cut away.
    class MeasureTool
    {
    public:
        // For another scan: nothing is measured yet.
        void                                clear();
        void                                add(const Measurement& measurement);
        bool                                isEmpty() const { return shapes.empty(); }
        // Both inside the engine's UI callback. The tool's choice and the results, for a panel.
        void                                drawPanel(const CoordinateSystem& system);
        // The measurements over the picture of a perspective camera, and the user's clicks on it.
        void                                drawPicture(const CoordinateSystem& system, rasm::Engine& engine, rasm::CameraHandle camera);
        // Once a frame, before Engine::render: finds the points under the pointer and the clicks. view fills the window.
        void                                update(rasm::Engine& engine, const rasm::View& view, ScanView& scan);

    private:
        enum class Tool : uint32_t
        {
            NONE,
            DISTANCE,
            AREA,
        };

        struct Corner
        {
            uint32_t                        id              = 0;            // ScanView::findPoint's
            glm::dvec3                      position        = glm::dvec3(0.0);
            glm::dvec3                      drawn           = glm::dvec3(0.0);  // the GPU's, which position was at first
        };

        struct Shape
        {
            std::vector<Corner>             corners;
            bool                            area            = false;
        };

        // A question to the GPU.
        struct Pick
        {
            rasm::PickHandle                handle;
            bool                            click           = false;        // else what is under the pointer
            uint32_t                        drawing         = 0;            // of that time
        };

        void                                choose(Tool chosen);
        void                                finish();                       // the area under way
        void                                click(const Picture& picture, const ImVec2& at);
        void                                addCorner(const Corner& corner);

        Tool                                tool            = Tool::NONE;
        std::vector<Shape>                  shapes;                         // done
        Shape                               current;                        // the one under way
        uint32_t                            drawing         = 0;            // counts the ones begun: a late answer is for none of the others
        uint32_t                            lastId          = 0;
        std::vector<Pick>                   picks;
        bool                                pressed         = false;        // on the picture, and not dragged since
        std::vector<ImVec2>                 clicks;                         // since the last update
        bool                                hovering        = false;        // the pointer is on the picture, with a tool
        ImVec2                              pointer;
        bool                                hoverFound      = false;
        glm::dvec3                          hoverPosition   = glm::dvec3(0.0);
    };

}
// clang-format on
