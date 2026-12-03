// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QByteArray>
#include <QString>

namespace SQLNav::Core
{

/// true se il nome del file indica la compressione gzip (".gz").
bool isGzipPath(const QString &path);

/// Scrittura di un file SQL, compresso con gzip se il nome finisce in ".gz".
/// Si scrive su "<file>.part" e il file definitivo compare solo con commit():
/// un dump interrotto o fallito non lascia un file incompleto.
class SqlFileWriter
{
public:
    SqlFileWriter() = default;
    ~SqlFileWriter(); // senza commit() il file parziale viene eliminato
    SqlFileWriter(const SqlFileWriter &) = delete;
    SqlFileWriter &operator=(const SqlFileWriter &) = delete;

    bool open(const QString &path, QString *error);
    bool write(const QString &text);
    /// Byte scritti (non compressi).
    qint64 bytesWritten() const
    {
        return m_written;
    }
    /// Chiude e rinomina il file definitivo (sovrascrive se esiste).
    bool commit(QString *error);
    /// Chiude ed elimina il file parziale.
    void discard();
    QString errorString() const
    {
        return m_error;
    }

private:
    void *m_gz = nullptr; // gzFile
    QString m_path;
    QString m_partPath;
    QByteArray m_buffer;
    qint64 m_written = 0;
    QString m_error;
    bool flush();
};

/// Lettura a blocchi di un file SQL, compresso o no (gzip si riconosce dal
/// contenuto, non dal nome).
class SqlFileReader
{
public:
    SqlFileReader() = default;
    ~SqlFileReader();
    SqlFileReader(const SqlFileReader &) = delete;
    SqlFileReader &operator=(const SqlFileReader &) = delete;

    bool open(const QString &path, QString *error);
    /// Legge fino a maxBytes byte decompressi; vuoto alla fine del file.
    /// error è compilato in caso di errore di lettura.
    QByteArray read(qint64 maxBytes, QString *error);
    bool atEnd() const
    {
        return m_eof;
    }
    /// Dimensione del file su disco e posizione di lettura nel file (compresso),
    /// per la barra di avanzamento.
    qint64 fileSize() const
    {
        return m_size;
    }
    qint64 filePosition() const;
    bool isCompressed() const
    {
        return m_compressed;
    }

private:
    void *m_gz = nullptr; // gzFile
    qint64 m_size = 0;
    bool m_eof = false;
    bool m_compressed = false;
};

} // namespace SQLNav::Core
