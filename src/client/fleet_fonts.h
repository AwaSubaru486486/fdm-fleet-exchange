// FleetFonts.h — 加载三个字体文件并接好两个别名。建好 QGuiApplication 之后、加载 QML 之前调一次
#pragma once

#include <QDebug>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QString>
#include <QStringList>

namespace fdm::client {

// 默认从 qrc 里取，路径和 CMakeLists.txt 的 RESOURCES 一致。返回 false 时文字会退回系统字体，界面照样能用
inline bool registerFleetFonts(const QString &directory = QStringLiteral(":/console/FleetUi/fonts/"))
{
    const QIcon logo(QStringLiteral(":/console/fleet.ico"));
    if (!logo.isNull()) QGuiApplication::setWindowIcon(logo);
    bool loaded = true;
    const QStringList files { QStringLiteral("FleetLatin.ttf"), QStringLiteral("FleetHan.ttf"),
                              QStringLiteral("FleetHanMedium.ttf") };
    for (const QString &file : files) {
        if (QFontDatabase::addApplicationFont(directory + file) < 0) {
            qWarning() << "字体没有加载：" << directory + file;
            loaded = false;
        }
    }
    // 拉丁字母和数字是同一个可变字体，字重走 wght 轴；汉字分 Regular、Medium 两个文件，所以要两个别名
    QFont::insertSubstitutions(QStringLiteral("Fleet"),
                               { QStringLiteral("Fleet Latin"), QStringLiteral("Fleet Han") });
    QFont::insertSubstitutions(QStringLiteral("Fleet Medium"),
                               { QStringLiteral("Fleet Latin"), QStringLiteral("Fleet Han Medium") });
    return loaded;
}

} // namespace fdm::client
