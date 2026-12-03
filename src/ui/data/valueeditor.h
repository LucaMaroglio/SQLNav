// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QDialog>
#include <QVariant>

class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QScrollArea;
class QTabWidget;

namespace SQLNav::Ui
{

/// Editor di un valore di cella: schede Testo, JSON, Esadecimale e Immagine,
/// caricamento e salvataggio su file, NULL.
class ValueEditorDialog : public QDialog
{
    Q_OBJECT

public:
    struct Options {
        QString column;
        QString type;
        bool binary = false; // il valore va restituito come QByteArray
        bool nullable = true;
        bool readOnly = false;
    };

    ValueEditorDialog(const QVariant &value, const Options &options, QWidget *parent = nullptr);
    ~ValueEditorDialog() override;

    /// Valore modificato: QVariant() = NULL, QByteArray per le colonne binarie,
    /// QString per le altre.
    QVariant value() const;

    void accept() override;

private:
    enum Tab {
        TextTab,
        JsonTab,
        HexTab,
        ImageTab,
    };

    /// Legge il contenuto della scheda corrente in m_bytes; false se non valido.
    bool commitTab(int tab);
    void loadTab(int tab);
    void onTabChanged(int tab);
    void updateNullState();
    void updateInfo();
    void loadFromFile();
    void saveToFile();
    void formatJson();
    void checkJson();

    Options m_options;
    QByteArray m_bytes; // valore corrente in byte (UTF-8 per il testo)
    int m_currentTab = TextTab;

    QTabWidget *m_tabs;
    QPlainTextEdit *m_text;
    QPlainTextEdit *m_json;
    QLabel *m_jsonStatus;
    QPlainTextEdit *m_hex;
    QScrollArea *m_imageArea;
    QLabel *m_image;
    QLabel *m_info;
    QCheckBox *m_null;
};

} // namespace SQLNav::Ui
