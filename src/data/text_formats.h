#pragma once

#include <QStringList>
#include <QVector>

class QColor;
class QTextDocument;

using TextTable = QVector<QStringList>;

TextTable standaloneTable(const QTextDocument *document);
QString tableEditText(const TextTable &table);
TextTable parseTableText(const QString &text, bool allowSingleColumn = false);
TextTable clipboardTable(const QString &text, const QString &html);
void stylePreviewTables(QTextDocument *document, const QColor &textColor, qreal cellPadding = 5.0);
QString tablePreviewHtml(const TextTable &table);
QByteArray delimitedTable(const TextTable &table, QChar separator);
QString formattedStructuredText(const QString &text);
