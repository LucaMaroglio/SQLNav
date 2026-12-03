// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/icons.h"

#include "ui/appearance.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPixmapCache>
#include <QStyle>
#include <QStyleOption>
#include <QSvgRenderer>

namespace SQLNav::Ui
{

namespace
{
const QString kIconPath = QStringLiteral(":/sqlnav-icons");

/// Variante per la palette scura: i contorni grigio scuro diventano chiari e i
/// corpi bianchi grigio scuro (come Breeze Scuro); gli accenti più cupi si
/// schiariscono per restare leggibili sul fondo scuro. I testi bianchi e le
/// forme piene scure (schermi, terminali) restano come sono.
QByteArray darkVariant(const QByteArray &svg)
{
    static const QList<std::pair<QByteArray, QByteArray>> anyElement{
        {QByteArrayLiteral("stroke=\"#4d5656\""), QByteArrayLiteral("stroke=\"#cfd4d6\"")},
        {QByteArrayLiteral("stroke=\"#7f8c8d\""), QByteArrayLiteral("stroke=\"#a1a9b1\"")},
        {QByteArrayLiteral("fill=\"#7f8c8d\""), QByteArrayLiteral("fill=\"#a1a9b1\"")},
        {QByteArrayLiteral("fill=\"#9b59b6\""), QByteArrayLiteral("fill=\"#c08ee0\"")},
        {QByteArrayLiteral("fill=\"#2980b9\""), QByteArrayLiteral("fill=\"#4fa3dd\"")},
        {QByteArrayLiteral("fill=\"#336791\""), QByteArrayLiteral("fill=\"#5f93c9\"")},
        {QByteArrayLiteral("fill=\"#16a085\""), QByteArrayLiteral("fill=\"#1abc9c\"")},
        {QByteArrayLiteral("fill=\"#a0522d\""), QByteArrayLiteral("fill=\"#c8784a\"")},
    };
    static const std::pair<QByteArray, QByteArray> whiteBody{QByteArrayLiteral("fill=\"#fcfcfc\""), QByteArrayLiteral("fill=\"#31363b\"")};
    QByteArray out;
    out.reserve(svg.size());
    qsizetype pos = 0;
    while (pos < svg.size()) {
        const qsizetype open = svg.indexOf('<', pos);
        if (open < 0) {
            out += svg.mid(pos);
            break;
        }
        const qsizetype close = svg.indexOf('>', open);
        if (close < 0) {
            out += svg.mid(pos);
            break;
        }
        out += svg.mid(pos, open - pos);
        QByteArray tag = svg.mid(open, close - open + 1);
        for (const auto &[from, to] : anyElement) {
            tag.replace(from, to);
        }
        if (!tag.startsWith("<text")) {
            tag.replace(whiteBody.first, whiteBody.second);
        }
        out += tag;
        pos = close + 1;
    }
    return out;
}

/// Icona SVG incorporata, disegnata al momento con la variante adatta alla
/// palette corrente: cambiando tema le icone si aggiornano senza ricrearle.
class BundledIconEngine : public QIconEngine
{
public:
    BundledIconEngine(QString name, bool alwaysDisabled)
        : m_name(std::move(name))
        , m_alwaysDisabled(alwaysDisabled)
    {
        QFile f(kIconPath + QLatin1Char('/') + m_name + QStringLiteral(".svg"));
        if (f.open(QIODevice::ReadOnly)) {
            m_light = f.readAll();
            m_dark = darkVariant(m_light);
        }
    }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
        return scaledPixmap(size, mode, state, 1.0);
    }

    QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State state, qreal scale) override
    {
        Q_UNUSED(state)
        if (m_alwaysDisabled) {
            mode = QIcon::Disabled;
        }
        const bool dark = isDarkPalette();
        const QSize px = size * scale;
        const QString key = QStringLiteral("sqlnav:%1:%2x%3:%4:%5").arg(m_name).arg(px.width()).arg(px.height()).arg(int(mode)).arg(dark ? 1 : 0);
        QPixmap pm;
        if (QPixmapCache::find(key, &pm)) {
            return pm;
        }
        QImage image(px, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QSvgRenderer renderer(dark ? m_dark : m_light);
        if (renderer.isValid()) {
            QPainter p(&image);
            renderer.render(&p, QRectF(QPointF(0, 0), QSizeF(px)));
        }
        pm = QPixmap::fromImage(std::move(image));
        if (mode == QIcon::Disabled) {
            QStyleOption opt;
            opt.palette = QApplication::palette();
            pm = QApplication::style()->generatedIconPixmap(QIcon::Disabled, pm, &opt);
        }
        pm.setDevicePixelRatio(scale);
        QPixmapCache::insert(key, pm);
        return pm;
    }

    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State state) override
    {
        const qreal scale = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        painter->drawPixmap(rect, scaledPixmap(rect.size(), mode, state, scale));
    }

    QSize actualSize(const QSize &size, QIcon::Mode, QIcon::State) override
    {
        return size;
    }

    QList<QSize> availableSizes(QIcon::Mode, QIcon::State) override
    {
        return {QSize(16, 16), QSize(22, 22), QSize(24, 24), QSize(32, 32), QSize(48, 48)};
    }

    QIconEngine *clone() const override
    {
        return new BundledIconEngine(*this);
    }

    QString key() const override
    {
        return QStringLiteral("sqlnav-bundled");
    }

    QString iconName() override
    {
        return m_name;
    }

    bool isNull() override
    {
        return m_light.isEmpty();
    }

private:
    QString m_name;
    bool m_alwaysDisabled = false;
    QByteArray m_light;
    QByteArray m_dark;
};

bool isBundled(const QString &name)
{
    return QFile::exists(kIconPath + QLatin1Char('/') + name + QStringLiteral(".svg"));
}
} // namespace

void registerIcons()
{
    QStringList paths = QIcon::fallbackSearchPaths();
    if (!paths.contains(kIconPath)) {
        paths.append(kIconPath);
        QIcon::setFallbackSearchPaths(paths);
    }
}

QIcon icon(const QString &name, bool disabled)
{
    if (isBundled(name)) {
        return QIcon(new BundledIconEngine(name, disabled));
    }
    const QIcon themed = QIcon::fromTheme(name);
    if (!disabled || themed.isNull()) {
        return themed;
    }
    QIcon grey;
    for (int size : {16, 22, 32, 48}) {
        grey.addPixmap(themed.pixmap(size, size, QIcon::Disabled));
    }
    return grey;
}

QStringList bundledIconNames()
{
    QStringList names;
    const auto files = QDir(kIconPath).entryList({QStringLiteral("*.svg")}, QDir::Files, QDir::Name);
    for (const QString &file : files) {
        names.append(file.chopped(4));
    }
    return names;
}

QImage appLogo()
{
    QImage logo(QStringLiteral(":/sqlnav-app/logo.png"));
    if (logo.isNull() || !isDarkPalette()) {
        return logo;
    }
    // La scritta occupa la fascia sotto il riquadro dell'icona (ultimo quarto
    // circa): i pixel blu scuri diventano chiari, conservando la trasparenza
    // dei bordi sfumati. L'arancione di "Nav" resta com'è.
    logo = logo.convertToFormat(QImage::Format_ARGB32);
    const QColor light(0xe6, 0xec, 0xf5);
    for (int y = logo.height() * 3 / 4; y < logo.height(); ++y) {
        auto *line = reinterpret_cast<QRgb *>(logo.scanLine(y));
        for (int x = 0; x < logo.width(); ++x) {
            const QRgb px = line[x];
            if (qAlpha(px) == 0) {
                continue;
            }
            const QColor c = QColor::fromRgba(px);
            if (c.blue() > c.red() && c.lightness() < 110) {
                line[x] = qRgba(light.red(), light.green(), light.blue(), qAlpha(px));
            }
        }
    }
    return logo;
}

} // namespace SQLNav::Ui
