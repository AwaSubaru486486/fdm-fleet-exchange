#include "console_bridge.h"

#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#include <QQuickItem>
#include <QQuickItemGrabResult>

namespace fdm::client {

void ConsoleBridge::printShift(QObject *page)
{
    auto *item = qobject_cast<QQuickItem *>(page);
    if (closing() || !item || !item->isVisible()) {
        return;
    }
    auto capture = item->grabToImage({1588, 2246});
    if (!capture) {
        reject("班次报表生成失败");
        return;
    }
    connect(capture.get(), &QQuickItemGrabResult::ready, this, [this, capture] {
        if (closing() || capture->image().isNull()) {
            return;
        }
        QPrinter printer(QPrinter::HighResolution);
        printer.setPageSize(QPageSize(QPageSize::A4));
        printer.setDocName("FDM-Fleet 车间班次报表");
        QPrintDialog dialog(&printer);
        if (dialog.exec() != QDialog::Accepted || closing()) {
            return;
        }
        QPainter painter(&printer);
        if (!painter.isActive()) {
            reject("打印设备不可用");
            return;
        }
        const auto size = capture->image().size().scaled(painter.viewport().size(), Qt::KeepAspectRatio);
        painter.drawImage(QRect(QPoint(), size), capture->image());
    }, Qt::SingleShotConnection);
}

} // namespace fdm::client
