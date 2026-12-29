#pragma once
#include <QMatrix4x4>
#include <QVector3D>
#include <QSize>
#include <QString>
#include <array>

// Immutable copy at the Qt Quick synchronization barrier. No model access on the render thread.
struct StageDevice {
    int state{}, fault{}, unacked{}, severity{}, model{-1};
    bool offline{}, stale{}, hidden{};
    float progress{}, fan{}, filament{}, hotend{}, bed{};
    QVector3D color{.4f,.4f,.4f};
};
struct StageFrame {
    unsigned sharedMsaa{}; // sequential HDR passes resolve before the next scene begins
    QSize size; // physical pixels of destination
    QMatrix4x4 view, projection, vp, inverseView;
    QVector3D eye;
    float distance{}, elevation{}, azimuth{}, fov{}, dof{}, k{}, time{}, dt{}, morph{}, scale{1};
    int tier{2}, selected{}, hovered{}, focus{}, revision{}, doorId{}, spoolId{}, hour{-1};
    int bedId{}, bedSerial{}, towerCol{-1}, towerRow{-1};
    bool pinned{};
    float door{}, spool{}, revealTime{9}, opening{1};
    bool preview{}, animated{true};
    std::array<StageDevice,100> devices{};
    std::array<unsigned char,14400> raster{}; // device-major, 144 consecutive 10-minute samples
    std::array<int,24> completed{};
    std::array<unsigned char,14400> finishes{};
    double now{};
};
