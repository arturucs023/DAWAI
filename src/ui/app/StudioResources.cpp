#include "ui/app/StudioResources.hpp"

#include <QFile>
#include <QFontDatabase>
#include <QStringList>

namespace daw::ui {

QString registerStudioFonts() {
    static QString registeredFamily;
    if (!registeredFamily.isEmpty()) return registeredFamily;
    const QStringList candidates = {
        QStringLiteral(":/qt/qml/Dawai/Studio/assets/fonts/InterVariable.ttf"),
        QStringLiteral(":/assets/fonts/InterVariable.ttf"),
    };
    for (const QString& path : candidates) {
        if (!QFile::exists(path)) continue;
        const int id = QFontDatabase::addApplicationFont(path);
        if (id < 0) continue;
        const QStringList families = QFontDatabase::applicationFontFamilies(id);
        for (const QString& f : families) {
            if (f.compare(QStringLiteral("Inter"), Qt::CaseInsensitive) == 0) {
                registeredFamily = f;
                return registeredFamily;
            }
        }
        if (registeredFamily.isEmpty() && !families.isEmpty()) registeredFamily = families.first();
    }
    return registeredFamily;
}

} // namespace daw::ui
