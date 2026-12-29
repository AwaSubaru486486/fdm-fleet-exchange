#pragma once
#include <memory>
#include <QString>

struct StageFrame;

// All methods and destruction run on Qt Quick's render thread with the
// corresponding desktop OpenGL context current.
class DialRenderer final {
public:
    DialRenderer();
    ~DialRenderer();
    bool initialize(QString &error);
    void render(const StageFrame &frame, unsigned targetFbo);
private:
    struct Impl;
    std::unique_ptr<Impl> renderer_;
};
