// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/transfer/sqlfile.h"

#include <KLocalizedString>

#include <QFile>
#include <QFileInfo>

#include <cerrno>
#include <cstring>

#include <zlib.h>

namespace SQLNav::Core
{

namespace
{
constexpr qsizetype kWriteBuffer = 256 * 1024;

gzFile gz(void *p)
{
    return static_cast<gzFile>(p);
}

QString gzError(void *file)
{
    int code = Z_OK;
    const char *msg = file ? gzerror(gz(file), &code) : nullptr;
    if (code == Z_ERRNO || !msg || !*msg) {
        return QString::fromLocal8Bit(std::strerror(errno));
    }
    return QString::fromUtf8(msg);
}
} // namespace

bool isGzipPath(const QString &path)
{
    return path.endsWith(QLatin1String(".gz"), Qt::CaseInsensitive);
}

// --- SqlFileWriter ---------------------------------------------------------

SqlFileWriter::~SqlFileWriter()
{
    discard();
}

bool SqlFileWriter::open(const QString &path, QString *error)
{
    discard();
    m_path = path;
    m_partPath = path + QStringLiteral(".part");
    m_written = 0;
    m_error.clear();
    // "T": scrittura trasparente (nessuna compressione) per i file .sql.
    const char *mode = isGzipPath(path) ? "wb6" : "wbT";
    m_gz = gzopen(QFile::encodeName(m_partPath).constData(), mode);
    if (!m_gz) {
        m_error = i18n("Cannot create %1: %2", m_partPath, QString::fromLocal8Bit(std::strerror(errno)));
        if (error) {
            *error = m_error;
        }
        return false;
    }
    QFile::setPermissions(m_partPath, QFile::ReadOwner | QFile::WriteOwner); // i dati possono essere riservati
    m_buffer.reserve(kWriteBuffer + 4096);
    return true;
}

bool SqlFileWriter::write(const QString &text)
{
    if (!m_gz) {
        return false;
    }
    const QByteArray utf8 = text.toUtf8();
    m_buffer += utf8;
    m_written += utf8.size();
    return m_buffer.size() < kWriteBuffer || flush();
}

bool SqlFileWriter::flush()
{
    if (m_buffer.isEmpty()) {
        return true;
    }
    const int n = gzwrite(gz(m_gz), m_buffer.constData(), unsigned(m_buffer.size()));
    if (n <= 0 || n != m_buffer.size()) {
        m_error = i18n("Cannot write %1: %2", m_partPath, gzError(m_gz));
        return false;
    }
    m_buffer.clear();
    return true;
}

bool SqlFileWriter::commit(QString *error)
{
    if (!m_gz) {
        return false;
    }
    bool ok = flush();
    const int rc = gzclose(gz(m_gz));
    m_gz = nullptr;
    if (ok && rc != Z_OK) {
        m_error = i18n("Cannot write %1: %2", m_partPath, QString::fromLocal8Bit(std::strerror(errno)));
        ok = false;
    }
    if (ok) {
        QFile::remove(m_path);
        if (!QFile::rename(m_partPath, m_path)) {
            m_error = i18n("Cannot rename %1 to %2", m_partPath, m_path);
            ok = false;
        }
    }
    if (!ok) {
        QFile::remove(m_partPath);
        if (error) {
            *error = m_error;
        }
    }
    m_partPath.clear();
    return ok;
}

void SqlFileWriter::discard()
{
    if (m_gz) {
        gzclose(gz(m_gz));
        m_gz = nullptr;
    }
    if (!m_partPath.isEmpty()) {
        QFile::remove(m_partPath);
        m_partPath.clear();
    }
    m_buffer.clear();
}

// --- SqlFileReader ---------------------------------------------------------

SqlFileReader::~SqlFileReader()
{
    if (m_gz) {
        gzclose(gz(m_gz));
    }
}

bool SqlFileReader::open(const QString &path, QString *error)
{
    QFile probe(path);
    if (!probe.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = i18n("Cannot open %1: %2", path, probe.errorString());
        }
        return false;
    }
    const QByteArray magic = probe.read(2);
    m_compressed = magic.size() == 2 && uchar(magic.at(0)) == 0x1f && uchar(magic.at(1)) == 0x8b;
    m_size = probe.size();
    probe.close();
    // gzread legge in modo trasparente anche i file non compressi.
    m_gz = gzopen(QFile::encodeName(path).constData(), "rb");
    if (!m_gz) {
        if (error) {
            *error = i18n("Cannot open %1: %2", path, QString::fromLocal8Bit(std::strerror(errno)));
        }
        return false;
    }
    gzbuffer(gz(m_gz), 256 * 1024);
    m_eof = false;
    return true;
}

QByteArray SqlFileReader::read(qint64 maxBytes, QString *error)
{
    if (!m_gz || m_eof) {
        return {};
    }
    QByteArray data(qsizetype(maxBytes), Qt::Uninitialized);
    const int n = gzread(gz(m_gz), data.data(), unsigned(maxBytes));
    if (n < 0) {
        if (error) {
            *error = i18n("Read error: %1", gzError(m_gz));
        }
        m_eof = true;
        return {};
    }
    if (n == 0) {
        m_eof = true;
    }
    data.truncate(n);
    return data;
}

qint64 SqlFileReader::filePosition() const
{
    if (!m_gz) {
        return 0;
    }
    if (m_eof) {
        return m_size;
    }
    return qMin<qint64>(gzoffset(gz(m_gz)), m_size);
}

} // namespace SQLNav::Core
