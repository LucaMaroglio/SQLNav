// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only

#include "core/transfer/sqlimport.h"

#include "core/sql/sqlscript.h"
#include "core/transfer/sqlfile.h"

#include <KLocalizedString>

#include <QElapsedTimer>
#include <QRegularExpression>
#include <QStringDecoder>

namespace SQLNav::Core
{

namespace
{
constexpr int kErrorSqlLength = 500;

/// Ultimo DELIMITER impostato nel testo (MySQL), vuoto se nessuno.
QString lastDelimiter(QStringView text)
{
    static const QRegularExpression re(QStringLiteral("^[ \\t]*DELIMITER[ \\t]+(\\S+)[ \\t]*$"),
                                       QRegularExpression::MultilineOption | QRegularExpression::CaseInsensitiveOption);
    QString found;
    auto it = re.globalMatchView(text);
    while (it.hasNext()) {
        found = it.next().captured(1);
    }
    return found;
}
} // namespace

bool SqlImporter::run(Connection *c, const QString &path, const SqlImportOptions &options, const std::atomic_bool *stop, SqlImportStatus *statusOut, QString *fatal)
{
    SqlImportStatus status;
    QElapsedTimer clock;
    clock.start();
    qint64 lastReport = -1000;
    auto report = [&](bool force) {
        status.elapsedMs = clock.elapsed();
        if (statusOut) {
            *statusOut = status;
        }
        if (onProgress && (force || status.elapsedMs - lastReport >= 100)) {
            lastReport = status.elapsedMs;
            onProgress(status);
        }
    };
    auto fail = [&](const QString &message) {
        if (fatal) {
            *fatal = message;
        }
        report(true);
        return false;
    };

    if (!c || !c->isOpen()) {
        return fail(i18n("The connection is not open."));
    }
    SqlFileReader reader;
    QString error;
    if (!reader.open(path, &error)) {
        return fail(error);
    }
    status.fileSize = reader.fileSize();

    QStringDecoder decoder(options.encoding.toUtf8().constData()); // con stato: i caratteri multibyte possono stare a cavallo di due blocchi
    if (!decoder.isValid()) {
        return fail(i18n("Unknown encoding: %1", options.encoding));
    }
    const Engine engine = c->engine();
    const SqlDialect dialect = c->dialect();
    const bool mysql = engine == Engine::MySQL || engine == Engine::MariaDB;

    bool inTransaction = false;
    auto rollback = [&] {
        if (inTransaction) {
            QueryResult r;
            DbError e;
            c->execute(QStringLiteral("ROLLBACK"), &r, &e);
            inTransaction = false;
        }
    };
    if (options.singleTransaction) {
        QueryResult r;
        DbError e;
        if (!c->execute(dialect.beginTransaction(), &r, &e)) {
            return fail(e.message);
        }
        inTransaction = true;
    }

    QString text; // testo letto e non ancora eseguito
    int baseLine = 0; // riga del file in cui inizia text
    const qint64 baseChunk = qMax<qint64>(64, options.chunkSize);
    qint64 chunk = baseChunk;
    bool first = true;
    while (true) {
        if (stop && stop->load()) {
            rollback();
            return fail(i18n("Interrupted by the user."));
        }
        const QByteArray bytes = reader.read(chunk, &error);
        if (!error.isEmpty()) {
            rollback();
            return fail(error);
        }
        const bool eof = reader.atEnd();
        QString decoded = decoder.decode(bytes);
        if (first && decoded.startsWith(QChar(0xfeff))) {
            decoded.remove(0, 1); // BOM
        }
        first = false;
        text += decoded;
        status.filePosition = reader.filePosition();

        const QList<SqlStatement> statements = splitSql(text, engine);
        qsizetype consumed = 0;
        int executedHere = 0;
        for (const SqlStatement &st : statements) {
            const bool complete = st.delimiterEnd > st.end;
            if (!complete && !eof) {
                break; // potrebbe continuare nel blocco successivo
            }
            if (stop && stop->load()) {
                rollback();
                return fail(i18n("Interrupted by the user."));
            }
            ++status.statements;
            ++executedHere;
            QueryResult result;
            DbError dbError;
            if (c->execute(st.text, &result, &dbError)) {
                if (result.affectedRows > 0) {
                    status.affectedRows += result.affectedRows;
                }
            } else {
                ++status.errors;
                SqlImportError e;
                e.statement = status.statements;
                // Riga e testo dal primo elemento che non è un commento.
                int offset = 0;
                for (const SqlToken &tk : tokenizeSql(st.text, engine)) {
                    if (tk.type != SqlToken::Type::Whitespace && tk.type != SqlToken::Type::Comment) {
                        offset = tk.start;
                        break;
                    }
                }
                e.line = baseLine + st.line + int(QStringView(st.text).left(offset).count(QLatin1Char('\n'))) + 1;
                e.sql = st.text.mid(offset, kErrorSqlLength);
                e.error = dbError;
                if (onError) {
                    onError(e);
                }
                if (!options.continueOnError) {
                    rollback();
                    return fail(i18n("Stopped at line %1: %2", e.line, dbError.message));
                }
            }
            consumed = st.delimiterEnd;
            report(false);
        }
        if (eof) {
            break;
        }
        if (consumed > 0) {
            const QStringView done = QStringView(text).left(consumed);
            baseLine += int(done.count(QLatin1Char('\n')));
            const QString delimiter = mysql ? lastDelimiter(done) : QString();
            text.remove(0, consumed);
            if (!delimiter.isEmpty() && delimiter != QLatin1String(";")) {
                // Il DELIMITER vale anche per il testo che resta: lo si ripete.
                // La riga aggiunta sposta i numeri di riga di uno.
                text.prepend(QStringLiteral("DELIMITER ") + delimiter + QLatin1Char('\n'));
                --baseLine;
            }
            chunk = baseChunk;
        } else if (executedHere == 0) {
            // Istruzione più lunga del blocco: si legge di più alla volta.
            chunk = qMin<qint64>(chunk * 2, 64 * 1024 * 1024);
        }
    }

    if (inTransaction) {
        QueryResult r;
        DbError e;
        if (!c->execute(QStringLiteral("COMMIT"), &r, &e)) {
            inTransaction = false;
            return fail(e.message);
        }
        inTransaction = false;
    }
    status.filePosition = status.fileSize;
    report(true);
    return true;
}

} // namespace SQLNav::Core
