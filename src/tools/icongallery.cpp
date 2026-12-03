// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// Strumento di sviluppo: mostra tutte le icone SQLNav a 16, 22, 32 e 48 px,
// anche nello stato "disabilitato" (usato per le connessioni chiuse).

#include "ui/appearance.h"
#include "ui/icons.h"

#include <QApplication>
#include <QTimer>
#include <QGridLayout>
#include <QLabel>
#include <QScrollArea>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    SQLNav::Ui::registerIcons();
    // --dark: palette Breeze Scuro, per verificare la variante scura.
    if (QCoreApplication::arguments().contains(QStringLiteral("--dark"))) {
        SQLNav::Ui::applyColorMode(SQLNav::Ui::ColorMode::Dark);
    }

    auto *content = new QWidget;
    auto *layout = new QGridLayout(content);
    const int sizes[] = {16, 22, 32, 48};
    const int columnsPerRow = 2; // due icone per riga

    const QStringList names = SQLNav::Ui::bundledIconNames();
    for (int i = 0; i < names.size(); ++i) {
        const int row = i / columnsPerRow;
        const int baseCol = (i % columnsPerRow) * 7;
        const QIcon icon = SQLNav::Ui::icon(names.at(i));
        int col = baseCol;
        for (int size : sizes) {
            auto *label = new QLabel;
            label->setPixmap(icon.pixmap(size, size));
            layout->addWidget(label, row, col++, Qt::AlignCenter);
        }
        auto *disabled = new QLabel;
        disabled->setPixmap(icon.pixmap(22, 22, QIcon::Disabled));
        layout->addWidget(disabled, row, col++, Qt::AlignCenter);
        auto *name = new QLabel(names.at(i));
        layout->addWidget(name, row, col++);
        layout->setColumnMinimumWidth(col, 24);
    }

    QScrollArea scroll;
    scroll.setWidget(content);
    scroll.setWindowTitle(QStringLiteral("SQLNav — icone temporanee (%1)").arg(names.size()));
    scroll.resize(content->sizeHint().width() + 30, 900);
    scroll.show();

    // --save <file.png>: salva l'immagine della galleria ed esce (non dipende dal focus).
    const QStringList args = QCoreApplication::arguments();
    const qsizetype saveIdx = args.indexOf(QStringLiteral("--save"));
    if (saveIdx > 0 && saveIdx + 1 < args.size()) {
        const QString file = args.at(saveIdx + 1);
        QTimer::singleShot(800, &app, [content, file]() {
            content->grab().save(file);
            QCoreApplication::quit();
        });
    }
    return app.exec();
}
