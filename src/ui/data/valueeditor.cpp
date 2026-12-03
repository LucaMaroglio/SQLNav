// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "ui/data/valueeditor.h"

#include "ui/data/tabledatamodel.h"
#include "ui/highlight.h"

#include <KFormat>
#include <KLocalizedString>
#include <KMessageBox>

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QImage>
#include <QJsonDocument>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QStringDecoder>
#include <QTextDocument>
#include <QTabWidget>
#include <QVBoxLayout>

namespace SQLNav::Ui
{

namespace
{
constexpr qint64 kMaxFileSize = 256LL * 1024 * 1024;

bool isValidUtf8(const QByteArray &bytes)
{
    QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString s = decoder.decode(bytes);
    return !decoder.hasError() && !s.contains(QChar(u'\0'));
}

QString toHex(const QByteArray &bytes)
{
    QString out;
    out.reserve(bytes.size() * 3);
    for (qsizetype i = 0; i < bytes.size(); ++i) {
        if (i > 0) {
            out += (i % 16 == 0) ? QLatin1Char('\n') : QLatin1Char(' ');
        }
        out += QString::number(quint8(bytes.at(i)), 16).rightJustified(2, QLatin1Char('0'));
    }
    return out;
}

bool fromHex(const QString &text, QByteArray *out)
{
    QByteArray digits;
    digits.reserve(text.size());
    for (const QChar c : text) {
        if (c.isSpace()) {
            continue;
        }
        if (!isxdigit(c.toLatin1())) {
            return false;
        }
        digits.append(c.toLatin1());
    }
    if (digits.size() % 2 != 0) {
        return false;
    }
    *out = QByteArray::fromHex(digits);
    return true;
}

QPlainTextEdit *makeEditor(bool fixedFont)
{
    auto *e = new QPlainTextEdit;
    if (fixedFont) {
        e->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    }
    e->setTabChangesFocus(false);
    return e;
}
} // namespace

ValueEditorDialog::ValueEditorDialog(const QVariant &value, const Options &options, QWidget *parent)
    : QDialog(parent)
    , m_options(options)
    , m_tabs(new QTabWidget)
    , m_text(makeEditor(false))
    , m_json(makeEditor(true))
    , m_jsonStatus(new QLabel)
    , m_hex(makeEditor(true))
    , m_imageArea(new QScrollArea)
    , m_image(new QLabel)
    , m_info(new QLabel)
    , m_null(new QCheckBox(QStringLiteral("NULL")))
{
    setWindowTitle(options.readOnly ? i18nc("@title:window", "Value of %1 (read only)", options.column) : i18nc("@title:window", "Value of %1", options.column));
    resize(720, 520);

    const bool isNull = !value.isValid() || value.isNull();
    m_bytes = value.typeId() == QMetaType::QByteArray ? value.toByteArray() : value.toString().toUtf8();
    m_null->setChecked(isNull);

    // Scheda JSON: editor, stato della validazione e pulsante Formatta.
    auto *jsonPage = new QWidget;
    auto *jsonLayout = new QVBoxLayout(jsonPage);
    jsonLayout->setContentsMargins(0, 0, 0, 0);
    jsonLayout->addWidget(m_json);
    auto *jsonBar = new QHBoxLayout;
    jsonBar->setContentsMargins(6, 0, 6, 6);
    jsonBar->addWidget(m_jsonStatus, 1);
    auto *format = new QPushButton(QIcon::fromTheme(QStringLiteral("format-indent-more")), i18n("Format"));
    format->setEnabled(!options.readOnly);
    jsonBar->addWidget(format);
    jsonLayout->addLayout(jsonBar);
    highlightJson(m_json);
    connect(format, &QPushButton::clicked, this, &ValueEditorDialog::formatJson);
    connect(m_json, &QPlainTextEdit::textChanged, this, &ValueEditorDialog::checkJson);

    m_image->setAlignment(Qt::AlignCenter);
    m_imageArea->setWidget(m_image);
    m_imageArea->setWidgetResizable(true);
    m_imageArea->setAlignment(Qt::AlignCenter);

    m_text->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    m_hex->setLineWrapMode(QPlainTextEdit::NoWrap);
    for (QPlainTextEdit *e : {m_text, m_json, m_hex}) {
        e->setReadOnly(options.readOnly);
        connect(e, &QPlainTextEdit::textChanged, this, &ValueEditorDialog::updateInfo);
    }

    m_tabs->setDocumentMode(true);
    m_tabs->addTab(m_text, QIcon::fromTheme(QStringLiteral("text-plain")), i18nc("value editor tab", "Text"));
    m_tabs->addTab(jsonPage, QIcon::fromTheme(QStringLiteral("application-json")), i18nc("value editor tab", "JSON"));
    m_tabs->addTab(m_hex, QIcon::fromTheme(QStringLiteral("application-octet-stream")), i18nc("value editor tab", "Hexadecimal"));
    m_tabs->addTab(m_imageArea, QIcon::fromTheme(QStringLiteral("image-x-generic")), i18nc("value editor tab", "Image"));

    // Scheda iniziale secondo il contenuto.
    int initial = TextTab;
    if (!isNull) {
        const QString trimmed = QString::fromUtf8(m_bytes).trimmed();
        if (!TableDataModel::imageFormat(m_bytes).isEmpty()) {
            initial = ImageTab;
        } else if (!isValidUtf8(m_bytes)) {
            initial = HexTab;
        } else if ((trimmed.startsWith(QLatin1Char('{')) || trimmed.startsWith(QLatin1Char('['))) && !QJsonDocument::fromJson(m_bytes).isNull()) {
            initial = JsonTab;
        }
    }
    m_currentTab = initial;
    loadTab(initial);
    m_tabs->setCurrentIndex(initial);
    connect(m_tabs, &QTabWidget::currentChanged, this, &ValueEditorDialog::onTabChanged);

    // Barra inferiore: NULL, file, informazioni, OK/Annulla.
    auto *load = new QPushButton(QIcon::fromTheme(QStringLiteral("document-open")), i18n("Load from File…"));
    auto *save = new QPushButton(QIcon::fromTheme(QStringLiteral("document-save-as")), i18n("Save to File…"));
    load->setEnabled(!options.readOnly);
    m_null->setEnabled(!options.readOnly && options.nullable);
    m_null->setToolTip(options.nullable ? i18n("Set the value to NULL") : i18n("The column does not accept NULL"));
    connect(load, &QPushButton::clicked, this, &ValueEditorDialog::loadFromFile);
    connect(save, &QPushButton::clicked, this, &ValueEditorDialog::saveToFile);
    connect(m_null, &QCheckBox::toggled, this, &ValueEditorDialog::updateNullState);

    auto *buttons = new QDialogButtonBox(options.readOnly ? QDialogButtonBox::Close : (QDialogButtonBox::Ok | QDialogButtonBox::Cancel));
    connect(buttons, &QDialogButtonBox::accepted, this, &ValueEditorDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &ValueEditorDialog::reject);

    auto *fileBar = new QHBoxLayout;
    fileBar->addWidget(m_null);
    fileBar->addWidget(load);
    fileBar->addWidget(save);
    fileBar->addStretch(1);
    fileBar->addWidget(m_info);

    auto *header = new QLabel(QStringLiteral("<b>%1</b> %2").arg(options.column.toHtmlEscaped(), options.type.toHtmlEscaped()));
    header->setTextInteractionFlags(Qt::TextSelectableByMouse);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(header);
    layout->addWidget(m_tabs, 1);
    layout->addLayout(fileBar);
    layout->addWidget(buttons);

    updateNullState();
    updateInfo();
}

ValueEditorDialog::~ValueEditorDialog() = default;

QVariant ValueEditorDialog::value() const
{
    if (m_null->isChecked()) {
        return QVariant();
    }
    return m_options.binary ? QVariant(m_bytes) : QVariant(QString::fromUtf8(m_bytes));
}

void ValueEditorDialog::accept()
{
    if (!m_options.readOnly && !m_null->isChecked() && !commitTab(m_tabs->currentIndex())) {
        return;
    }
    QDialog::accept();
}

bool ValueEditorDialog::commitTab(int tab)
{
    // Solo se l'editor è stato modificato: la scheda Testo non deve
    // riconvertire (e rovinare) un binario non UTF-8 solo perché è stata aperta.
    const auto modified = [](QPlainTextEdit *e) {
        return e->document()->isModified();
    };
    if ((tab == TextTab && !modified(m_text)) || (tab == JsonTab && !modified(m_json)) || (tab == HexTab && !modified(m_hex))) {
        return true;
    }
    switch (tab) {
    case TextTab:
        m_bytes = m_text->toPlainText().toUtf8();
        return true;
    case JsonTab:
        m_bytes = m_json->toPlainText().toUtf8();
        return true;
    case HexTab: {
        QByteArray bytes;
        if (!fromHex(m_hex->toPlainText(), &bytes)) {
            KMessageBox::error(this, i18n("The hexadecimal text is not valid: use pairs of digits 0-9 and a-f, separated by spaces if you like."));
            return false;
        }
        m_bytes = bytes;
        return true;
    }
    case ImageTab:
        return true; // l'immagine non si modifica qui (si carica da file)
    }
    return true;
}

void ValueEditorDialog::loadTab(int tab)
{
    switch (tab) {
    case TextTab: {
        QSignalBlocker block(m_text);
        m_text->setPlainText(QString::fromUtf8(m_bytes));
        break;
    }
    case JsonTab: {
        QSignalBlocker block(m_json);
        m_json->setPlainText(QString::fromUtf8(m_bytes));
        checkJson();
        break;
    }
    case HexTab: {
        QSignalBlocker block(m_hex);
        m_hex->setPlainText(toHex(m_bytes));
        break;
    }
    case ImageTab: {
        const QImage image = QImage::fromData(m_bytes);
        if (image.isNull()) {
            m_image->setPixmap(QPixmap());
            m_image->setText(i18n("The value is not an image in a supported format."));
        } else {
            m_image->setText(QString());
            m_image->setPixmap(QPixmap::fromImage(image));
        }
        break;
    }
    }
    updateInfo();
}

void ValueEditorDialog::onTabChanged(int tab)
{
    if (!m_options.readOnly && !commitTab(m_currentTab)) {
        QSignalBlocker block(m_tabs);
        m_tabs->setCurrentIndex(m_currentTab);
        return;
    }
    m_currentTab = tab;
    loadTab(tab);
}

void ValueEditorDialog::updateNullState()
{
    const bool null = m_null->isChecked();
    m_tabs->setEnabled(!null);
    updateInfo();
}

void ValueEditorDialog::updateInfo()
{
    if (m_null->isChecked()) {
        m_info->setText(QStringLiteral("NULL"));
        return;
    }
    QByteArray bytes = m_bytes;
    switch (m_tabs->currentIndex()) {
    case TextTab:
        if (m_text->document()->isModified()) {
            bytes = m_text->toPlainText().toUtf8();
        }
        break;
    case JsonTab:
        if (m_json->document()->isModified()) {
            bytes = m_json->toPlainText().toUtf8();
        }
        break;
    default:
        break;
    }
    QString text = KFormat().formatByteSize(double(bytes.size()));
    if (m_tabs->currentIndex() == ImageTab) {
        const QImage image = QImage::fromData(bytes);
        if (!image.isNull()) {
            text = i18nc("image format, width, height, size", "%1, %2×%3 px, %4", TableDataModel::imageFormat(bytes), QString::number(image.width()),
                         QString::number(image.height()), text);
        }
    }
    m_info->setText(text);
}

void ValueEditorDialog::loadFromFile()
{
    const QString file = QFileDialog::getOpenFileName(this, i18nc("@title:window", "Load Value from File"));
    if (file.isEmpty()) {
        return;
    }
    QFile f(file);
    if (f.size() > kMaxFileSize) {
        KMessageBox::error(this, i18n("The file is too large (limit: %1).", KFormat().formatByteSize(double(kMaxFileSize))));
        return;
    }
    if (!f.open(QIODevice::ReadOnly)) {
        KMessageBox::error(this, i18n("Cannot read %1: %2", file, f.errorString()));
        return;
    }
    m_bytes = f.readAll();
    m_null->setChecked(false);
    const int tab = !TableDataModel::imageFormat(m_bytes).isEmpty() ? ImageTab : (isValidUtf8(m_bytes) ? TextTab : HexTab);
    m_currentTab = tab;
    {
        QSignalBlocker block(m_tabs);
        m_tabs->setCurrentIndex(tab);
    }
    loadTab(tab);
}

void ValueEditorDialog::saveToFile()
{
    if (!m_options.readOnly && !m_null->isChecked() && !commitTab(m_tabs->currentIndex())) {
        return;
    }
    QString suggested = m_options.column;
    const QString format = TableDataModel::imageFormat(m_bytes);
    if (!format.isEmpty()) {
        suggested += QLatin1Char('.') + format.toLower();
    }
    const QString file = QFileDialog::getSaveFileName(this, i18nc("@title:window", "Save Value to File"), suggested);
    if (file.isEmpty()) {
        return;
    }
    QFile f(file);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(m_bytes) != m_bytes.size()) {
        KMessageBox::error(this, i18n("Cannot write %1: %2", file, f.errorString()));
    }
}

void ValueEditorDialog::formatJson()
{
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(m_json->toPlainText().toUtf8(), &error);
    if (doc.isNull()) {
        checkJson();
        return;
    }
    m_json->setPlainText(QString::fromUtf8(doc.toJson(QJsonDocument::Indented)).trimmed());
    m_json->document()->setModified(true);
}

void ValueEditorDialog::checkJson()
{
    const QByteArray text = m_json->toPlainText().toUtf8();
    if (text.trimmed().isEmpty()) {
        m_jsonStatus->clear();
        return;
    }
    QJsonParseError error;
    if (QJsonDocument::fromJson(text, &error).isNull()) {
        m_jsonStatus->setText(i18n("JSON not valid: %1 (position %2)", error.errorString(), QString::number(error.offset)));
    } else {
        m_jsonStatus->setText(i18n("JSON valid"));
    }
}

} // namespace SQLNav::Ui
