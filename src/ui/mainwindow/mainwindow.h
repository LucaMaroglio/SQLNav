// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/driver/engine.h"

#include <KXmlGuiWindow>

class QLabel;
class QSplitter;
class QTabWidget;
class QWidget;
class KToggleAction;

namespace SQLNav::Ui
{

class ConnectionManager;
class Navigator;

/// Finestra principale: navigatore | area a schede | pannello informazioni.
/// Menu e toolbar sono definiti in data/sqlnavui.rc (KXmlGui).
class MainWindow : public KXmlGuiWindow
{
    Q_OBJECT

public:
    /// manager: gestore delle connessioni; se nullo ne crea uno con il portachiavi di sistema.
    explicit MainWindow(ConnectionManager *manager = nullptr, QWidget *parent = nullptr);
    ConnectionManager *connectionManager() const;
    ~MainWindow() override;

protected:
    bool queryClose() override;

private:
    void setupCentralWidget();
    void setupActions();
    void notImplemented();

    void newConnection(Core::Engine engine);
    void editConnection();
    void duplicateConnection();
    void deleteConnection();
    void openConnection();
    void closeConnection();
    void refreshConnection();
    void importConnections();
    void exportConnections();
    void autoConnect();

    void updateActions();
    void updateInfoPane();
    void updateStatusBar();
    void showNavigatorMenu(const QPoint &globalPos);

    ConnectionManager *m_manager = nullptr;
    QSplitter *m_splitter = nullptr;
    Navigator *m_navigator = nullptr;
    QTabWidget *m_tabs = nullptr;
    QWidget *m_infoPane = nullptr;
    QLabel *m_infoLabel = nullptr;
    QLabel *m_statusLabel = nullptr;

    KToggleAction *m_showNavigator = nullptr;
    KToggleAction *m_showInfo = nullptr;
};

} // namespace SQLNav::Ui
