#pragma once

#include <memory>

class QString;
struct StageFrame;
namespace fleet_hall { class Renderer; }

// Created and destroyed on the Qt Quick render thread with its GL context current.
class HallRenderer {
public:
    HallRenderer();
    ~HallRenderer();
    bool initialize(QString &error);
    void render(const StageFrame &frame, unsigned targetFbo);

private:
    std::unique_ptr<fleet_hall::Renderer> renderer_;
};
