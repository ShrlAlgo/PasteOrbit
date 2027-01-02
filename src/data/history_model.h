#pragma once

#include "history_store.h"

#include <QAbstractListModel>
#include <QAtomicInteger>
#include <QFutureWatcher>
#include <QHash>
#include <QImage>
#include <QSharedPointer>
#include <QSet>

struct ThumbnailResult {
    QString id;
    QImage image;
    QString format;
    bool unavailable = false;
    QString cardText;
    bool markdown = false;
};

class HistoryModel final : public QAbstractListModel {
    Q_OBJECT
public:
    enum Role { IdRole = Qt::UserRole + 1, KindRole, PreviewRole, SourceRole, UpdatedRole,
                PinnedRole, SizeRole, TextLengthRole, ThumbnailRole, QuickPasteRole, FormatRole,
                GroupRole, UnavailableRole, NoteRole, CardTextRole, CardMarkdownRole, SensitiveRole };

    explicit HistoryModel(QString databasePath, QObject *parent = nullptr);
    ~HistoryModel() override;
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    void setFirstPage(const HistoryPage &page);
    void appendPage(const HistoryPage &page);
    const HistoryItem *itemAt(int row) const;
    int rowForId(const QString &id) const;
    int quickPasteRow(int number) const;
    void setQuickPasteEnabled(bool enabled);
    void setPinned(const QString &id, bool pinned);
    void setSensitive(const QString &id, bool itemSensitive, bool effectiveSensitive);
    void setGroup(const QString &id, int groupId);
    void setText(const QString &id, const QString &text, qint64 contentSize, const QString &format);
    void remove(const QString &id);
    void setVisibleRows(int first, int last);
    void releaseThumbnails();

private:
    void cancelThumbnailLoads();
    void rebuildRowIndex();
    QString databasePath_;
    QVector<HistoryItem> items_;
    QHash<QString, int> rowIndex_;
    QHash<QString, QImage> thumbnails_;
    QHash<QString, QString> cardTexts_;
    QSet<QString> markdownCards_;
    QSet<QString> visibleIds_;
    QHash<QString, QSharedPointer<QAtomicInteger<bool>>> thumbnailLoads_;
    bool quickPasteEnabled_ = true;
};
