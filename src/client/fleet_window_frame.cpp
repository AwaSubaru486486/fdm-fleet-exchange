#include "fleet_window_frame.h"

#include <QQuickWindow>

#ifdef Q_OS_WIN
#include <QAbstractNativeEventFilter>
#include <QCoreApplication>
#include <QPointer>
#include <QQuickItem>
#include <qt_windows.h>
#include <windowsx.h>

namespace fdm::client {

// Preserve a real Windows frame for snap, drag-to-restore, double click, the
// system menu and DWM transitions. Only the three glyphs are drawn by Quick.
class FleetWindowFrame final : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT
public:
    FleetWindowFrame(QQuickWindow *window, QQuickItem *controls)
        : QObject(window), controls_(controls), handle_(reinterpret_cast<HWND>(window->winId()))
    {
        QCoreApplication::instance()->installNativeEventFilter(this);
        // Qt gives the HWND a popup style. Use the standard desktop frame
        // so DWM and the shell can animate to the taskbar and back.
        const auto requested = window->size();
        const auto style = GetWindowLongPtrW(handle_, GWL_STYLE);
        SetWindowLongPtrW(handle_, GWL_STYLE, (style & ~WS_POPUP) | WS_OVERLAPPEDWINDOW);
        SetWindowPos(handle_, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER | SWP_FRAMECHANGED);
        // Reclaiming the caption as client space otherwise adds its height twice.
        window->resize(requested);
        window->setProperty("frameController", QVariant::fromValue(static_cast<QObject *>(this)));
    }

    ~FleetWindowFrame() override
    {
        QCoreApplication::instance()->removeNativeEventFilter(this);
    }

    Q_INVOKABLE void minimize() const
    {
        // Let Windows remember whether a taskbar restore should be maximized.
        PostMessageW(handle_, WM_SYSCOMMAND, SC_MINIMIZE, 0);
    }

    Q_INVOKABLE void toggleMaximized() const
    {
        PostMessageW(handle_, WM_SYSCOMMAND, IsZoomed(handle_) ? SC_RESTORE : SC_MAXIMIZE, 0);
    }

    bool nativeEventFilter(const QByteArray &, void *message, qintptr *result) override
    {
        const auto *msg = static_cast<MSG *>(message);
        if (msg->hwnd != handle_ || !controls_ || !controls_->window())
            return false;
        // Let Windows choose the per-monitor borders, then reclaim only the
        // title strip. The maximized frame overhangs all four screen edges.
        if (msg->message == WM_NCCALCSIZE && msg->wParam &&
            controls_->window()->visibility() != QWindow::FullScreen) {
            auto &proposed = reinterpret_cast<NCCALCSIZE_PARAMS *>(msg->lParam)->rgrc[0];
            const RECT frame = proposed;
            DefWindowProcW(handle_, msg->message, msg->wParam, msg->lParam);
            proposed.top = frame.top + (IsZoomed(handle_) ? proposed.left - frame.left : 0);
            *result = 0;
            return true;
        }
        if (msg->message != WM_NCHITTEST || !controls_->isVisible()) return false;

        // Native screen positions are signed (a secondary screen can be to
        // the left or above us). Map once into the same client area as QML.
        POINT pt {GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
        RECT client {};
        if (!ScreenToClient(handle_, &pt) || !GetClientRect(handle_, &client)) return false;
        const auto dpr = controls_->window()->devicePixelRatio();
        const int edge = IsZoomed(handle_) ? 0 : qRound(5 * dpr);
        const bool left = pt.x < edge;
        const bool right = pt.x >= client.right - edge;
        const bool top = pt.y < edge;
        const bool bottom = pt.y >= client.bottom - edge;
        if (top)
            *result = left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
        else if (bottom)
            *result = left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
        else if (left || right)
            *result = left ? HTLEFT : HTRIGHT;
        else if (pt.y < qRound(controls_->height() * dpr) &&
                 pt.x < client.right - qRound(controls_->width() * dpr))
            *result = HTCAPTION;
        else
            *result = HTCLIENT;
        return true;
    }

private:
    QPointer<QQuickItem> controls_;
    HWND handle_;
};

void installFleetWindowFrame(QQuickWindow *window)
{
    if (!window->property("expanded").toBool()) return;
    if (auto *controls = window->findChild<QQuickItem *>("captionControls"))
        new FleetWindowFrame(window, controls);
}
}

#include "fleet_window_frame.moc"
#else
void fdm::client::installFleetWindowFrame(QQuickWindow *) {}
#endif
