#pragma once
#include "ipc/scene_camera.hpp"

namespace guest {
// In the verified Mac 1.0.0 build, these two glLoadMatrixf callers restore
// the camera's world->view transform. The object path (0x4ff270) supplies
// view*model data, and a later orthographic pass overwrites the GL stacks.
class SceneCameraCapture {
    wire::Matrix4 restored{};
    wire::SceneCamera frame{};
    bool incompatible = false;
    float sx = 0, sy = 0, closestRange = 1;

  public:
    void loadModelView(uint32_t resume, const wire::Matrix4& matrix) {
        if (resume == 0x50a6d1 || resume == 0x4fe142)
            restored = matrix;
    }
    bool worldSpace(const wire::Matrix4* model) const { return model && *model == restored; }
    void draw(const wire::Matrix4* model, const wire::Matrix4* projection, float minZ) {
        ++frame.sceneDraws;
        if (incompatible)
            return;
        // Check every perspective pass, including the sky. A single camera
        // cannot reproject a frame with two different XY mappings.
        if (!projection || !wire::SceneCamera::perspective(*projection) ||
            (sx && (sx != (*projection)[0] || sy != (*projection)[5]))) {
            incompatible = true;
            return;
        }
        sx = (*projection)[0];
        sy = (*projection)[5];
        if (!worldSpace(model))
            return;
        if (!frame.available()) {
            if (!wire::SceneCamera::rigid(restored))
                return;
            frame.view = restored;
        } else if (frame.view != restored) {
            incompatible = true;
            return;
        }
        if (!frame.available() || minZ < closestRange) {
            frame.projection = *projection;
            closestRange = minZ;
        }
        ++frame.viewDraws;
    }
    void clear() {
        // Clear the frame observations, not the current GL matrix state.
        frame = {};
        sx = sy = 0;
        closestRange = 1;
        incompatible = false;
    }
    wire::SceneCamera finish() {
        auto result = frame;
        if (incompatible)
            result = {{}, {}, frame.sceneDraws, 0};
        clear();
        return result;
    }
};
} // namespace guest
