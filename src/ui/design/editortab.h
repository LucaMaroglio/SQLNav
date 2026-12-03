// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/catalog/catalog.h"

#include <QUuid>
#include <QWidget>

namespace SQLNav::Ui
{

/// Scheda che modifica la struttura di un oggetto del database (designer di
/// tabelle, editor di viste e routine): la finestra la tratta in modo uniforme.
class EditorTab : public QWidget
{
    Q_OBJECT

public:
    using QWidget::QWidget;

    virtual QUuid connectionId() const = 0;
    /// Oggetto modificato (nome vuoto finché un oggetto nuovo non è salvato).
    virtual const Core::ObjectRef &object() const = 0;
    virtual QString title() const = 0;
    virtual QString statusText() const = 0;
    virtual bool hasChanges() const = 0;
    /// Chiede cosa fare delle modifiche non salvate (salva/scarta/annulla).
    /// true se si può chiudere subito.
    virtual bool confirmDiscard() = 0;

Q_SIGNALS:
    void titleChanged();
    void statusChanged();
    /// Oggetto salvato nel database: il catalogo va riletto. previous: com'era
    /// prima (nome vuoto se nuovo).
    void saved(const QUuid &connection, const Core::ObjectRef &object, const Core::ObjectRef &previous);
};

} // namespace SQLNav::Ui
