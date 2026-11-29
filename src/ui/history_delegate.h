#pragma once

#include "history_model.h"

#include <QStyledItemDelegate>
#include <QCache>
#include <QHash>
#include <QTextDocument>

class HistoryDelegate final : public QStyledItemDelegate {
    Q_OBJECT
public:
    enum Action { Preview = 0, Pin = 1, More = 2 };
    explicit HistoryDelegate(QObject *parent = nullptr);
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    bool editorEvent(QEvent *event, QAbstractItemModel *model, const QStyleOptionViewItem &option,
                     const QModelIndex &index) override;
    int actionAt(const QRect &itemRect, const QPoint &position) const;
    QRect actionGeometry(const QRect &itemRect, Action action) const;
    void setActivePreviewId(const QString &id);

signals:
    void actionTriggered(const QString &id, int action);

private:
    QString activePreviewId_;
    mutable QCache<QString, QTextDocument> textDocuments_{16};
    mutable QHash<qint64, QString> timeLabels_;
};
