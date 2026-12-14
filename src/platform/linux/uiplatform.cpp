// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "platform/uiplatform.h"

// Plasma provvede già a tema, icone, cataloghi e menu.
namespace SQLNav::Platform
{

void beforeApplication()
{
}

void setupApplication()
{
}

QStringList frameworkLocaleDirs()
{
    return {};
}

void installSystemTexts()
{
}

void setNativeColorScheme(Qt::ColorScheme)
{
}

void setupMainWindow(KXmlGuiWindow *)
{
}

void setupPageDialog(KPageDialog *)
{
}

void setupSidebar(QAbstractItemView *)
{
}

bool editMenuFollowsFocus()
{
    return false;
}

void onFileOpened(QObject *, const std::function<void(const QString &)> &)
{
}

QString commandKeyName()
{
    return QStringLiteral("Ctrl");
}

QList<QKeySequence> deleteObjectShortcuts()
{
    return {QKeySequence(Qt::Key_Delete)};
}

QList<QKeySequence> addRecordShortcuts()
{
    return {QKeySequence(Qt::CTRL | Qt::Key_Insert)};
}

QList<QKeySequence> deleteRecordShortcuts()
{
    return {QKeySequence(Qt::CTRL | Qt::Key_Delete)};
}

QList<QKeySequence> reservedShortcuts()
{
    return {};
}

void setupTextEditor(KTextEditor::View *)
{
}

} // namespace SQLNav::Platform
