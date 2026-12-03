// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <KXmlGuiWindow>

class QLabel;
class QSplitter;
class QTabWidget;
class QWidget;
class KToggleAction;

namespace SQLNav::Ui
{

/// Finestra principale: navigatore | area a schede | pannello informazioni.
/// Menu e toolbar sono definiti in data/sqlnavui.rc (KXmlGui).
class MainWindow : public KXmlGuiWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private:
    void setupCentralWidget();
    void setupActions();
    void notImplemented();

    QSplitter *m_splitter = nullptr;
    QWidget *m_navigatorPane = nullptr;
    QTabWidget *m_tabs = nullptr;
    QWidget *m_infoPane = nullptr;
    QLabel *m_statusLabel = nullptr;

    KToggleAction *m_showNavigator = nullptr;
    KToggleAction *m_showInfo = nullptr;
};

} // namespace SQLNav::Ui
