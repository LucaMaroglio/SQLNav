// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/connection/connectionui.h"

#include "ui/icons.h"

#include <KLocalizedString>

namespace SQLNav::Ui
{

using namespace SQLNav::Core;

QIcon engineIcon(Engine engine, bool open)
{
    const QIcon base = icon(QStringLiteral("sqlnav-conn-") + engineId(engine));
    if (open) {
        return base;
    }
    QIcon closed;
    for (int size : {16, 22, 32, 48}) {
        closed.addPixmap(base.pixmap(size, size, QIcon::Disabled));
    }
    return closed;
}

QString environmentName(Environment env)
{
    switch (env) {
    case Environment::None:
        return i18nc("connection environment", "None");
    case Environment::Development:
        return i18nc("connection environment", "Development");
    case Environment::Test:
        return i18nc("connection environment", "Test");
    case Environment::Production:
        return i18nc("connection environment", "Production");
    }
    return {};
}

QColor environmentColor(Environment env)
{
    switch (env) {
    case Environment::None:
        return {};
    case Environment::Development:
        return QColor(0x27, 0xae, 0x60);
    case Environment::Test:
        return QColor(0xf6, 0x74, 0x00);
    case Environment::Production:
        return QColor(0xda, 0x44, 0x53);
    }
    return {};
}

} // namespace SQLNav::Ui
