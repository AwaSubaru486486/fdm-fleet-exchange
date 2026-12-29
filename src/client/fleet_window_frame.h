#pragma once

class QQuickWindow;

namespace fdm::client {
// Install after QML construction, before the first show().
void installFleetWindowFrame(QQuickWindow *window);
}
