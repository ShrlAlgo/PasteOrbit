#include "portable_icons.h"
#include "history_delegate.h"

#include "localization.h"
#include "text_formats.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCursor>
#include <QFontInfo>
#include <QDateTime>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QStyle>
#include <QTextLayout>
#include <QAbstractTextDocumentLayout>
#include <QTextCursor>
#include <QTextBlock>
#include <QTextFrame>
#include <QTextTable>

namespace {
// 卡片只渲染文字，不访问富文本引用的文件、网络或内嵌图片。
class CardTextDocument final : public QTextDocument {
protected:
    QVariant loadResource(int, const QUrl &) override { return {}; }
};

QRect cardRect(const QRect &row) {
    // 滚动条已在视口外单独占位，卡片右侧仅保留小间距。
    constexpr int gutter = 4;
    return row.adjusted(0, 0, -gutter, -6);
}

QRect actionRect(const QRect &card, int action) {
    return QRect(card.right() - 84 + action * 26, card.top() + 6, 24, 24);
}

// 仅布局前两行；最后一行省略剩余内容，避免长文本挤占卡片元数据。
void drawPreviewText(QPainter *painter, const QRect &rect, const QString &text) {
    if (rect.width() <= 0 || rect.height() <= 0) return;
    QTextLayout layout(text, painter->font());
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(option);
    const QFontMetrics metrics(painter->font());
    const int lines = qMin(2, qMax(1, rect.height() / metrics.lineSpacing()));
    layout.beginLayout();
    for (int i = 0; i < lines; ++i) {
        QTextLine line = layout.createLine();
        if (!line.isValid()) break;
        line.setLineWidth(rect.width());
        const QPointF position(rect.left(), rect.top() + i * metrics.lineSpacing());
        if (i == lines - 1 && line.textStart() + line.textLength() < text.size()) {
            painter->drawText(QRect(position.toPoint(), QSize(rect.width(), metrics.lineSpacing())),
                Qt::AlignLeft | Qt::AlignVCenter,
                metrics.elidedText(text.mid(line.textStart()), Qt::ElideRight, rect.width()));
        } else {
            line.draw(painter, position);
        }
    }
    layout.endLayout();
}
}

HistoryDelegate::HistoryDelegate(QObject *parent) : QStyledItemDelegate(parent) {}

void HistoryDelegate::setActivePreviewId(const QString &id) {
    if (activePreviewId_ == id) return;
    activePreviewId_ = id;
    // 只刷新预览按钮状态，保持卡片高度和布局不变。
    if (auto *view = qobject_cast<QAbstractItemView *>(parent())) view->viewport()->update();
}

QSize HistoryDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const {
    return QSize(option.rect.width(), 64);
}

void HistoryDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                            const QModelIndex &index) const {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    const QRect card = cardRect(option.rect);
    const QPalette palette = option.palette;
    // 列表窗口背景透明时，Window 色不代表卡片主题；以实际文字色判断明暗。
    const bool dark = palette.color(QPalette::Text).lightness() > 128;
    QColor fill = dark ? QColor("#303030") : QColor("#FFFFFF");
    if (option.state.testFlag(QStyle::State_MouseOver)) fill = dark ? QColor("#393939") : QColor("#F5F5F5");
    QColor border = palette.color(QPalette::Mid);
    if (option.state.testFlag(QStyle::State_Selected)) border = palette.color(QPalette::Highlight);
    painter->setBrush(fill);
    painter->setPen(QPen(border, option.state.testFlag(QStyle::State_Selected) ? 1.4 : 0.7));
    // 半像素对齐细边框，圆弧与直边平滑相切。
    painter->drawRoundedRect(QRectF(card).adjusted(0.5, 0.5, -0.5, -0.5), 11, 11);
    const bool pinned = index.data(HistoryModel::PinnedRole).toBool();
    const int quickPasteNumber = index.data(HistoryModel::QuickPasteRole).toInt();
    if (pinned || quickPasteNumber > 0) {
        // 编号和收藏共用贴边角标，直接用圆角路径裁剪，避免每帧布尔路径求交。
        QPainterPath outline;
        outline.addRoundedRect(QRectF(card).adjusted(1, 1, -1, -1), 10, 10);
        QPainterPath corner;
        corner.moveTo(card.left(), card.top());
        corner.lineTo(card.left() + 30, card.top());
        corner.lineTo(card.left(), card.top() + 30);
        corner.closeSubpath();
        painter->save();
        painter->setClipPath(outline, Qt::IntersectClip);
        painter->fillPath(corner, pinned
            ? (dark ? QColor("#70BE96") : QColor("#339468"))
            : (dark ? QColor("#50545E") : QColor("#DCE1EA")));
        painter->restore();
        if (quickPasteNumber > 0) {
            QFont numberFont = option.font;
            numberFont.setPixelSize(10);
            painter->setFont(numberFont);
            painter->setPen(pinned ? (dark ? QColor("#143D2B") : QColor(Qt::white))
                                   : palette.color(QPalette::PlaceholderText));
            painter->drawText(QRect(card.left() + 2, card.top() + 1, 15, 16),
                Qt::AlignCenter, QString::number(quickPasteNumber));
        }
    }

    // 元数据与操作按钮共用右侧一列，把来源应用占用的宽度还给内容。
    const int kind = index.data(HistoryModel::KindRole).toInt();
    const QString formatKey = kind == 1 ? QStringLiteral("ImageFormat") : index.data(HistoryModel::FormatRole).toString();
    const QString format = (formatKey.endsWith(QStringLiteral("Format")))
        ? AppLocalization::get(formatKey) : formatKey;
    QFont formatFont = option.font;
    formatFont.setPixelSize(10);
    const QFontMetrics formatMetrics(formatFont);
    const int formatWidth = format.isEmpty() ? 0 : qMin(96, formatMetrics.horizontalAdvance(format) + 16);
    QFont detailFont = option.font;
    detailFont.setPixelSize(12);
    const qint64 updatedAt = index.data(HistoryModel::UpdatedRole).toLongLong();
    auto timeIt = timeLabels_.constFind(updatedAt);
    if (timeIt == timeLabels_.cend()) {
        if (timeLabels_.size() >= 256) timeLabels_.clear();
        timeIt = timeLabels_.insert(updatedAt, QDateTime::fromMSecsSinceEpoch(updatedAt)
            .toLocalTime().toString(QStringLiteral("HH:mm")));
    }
    const QString &time = timeIt.value();
    const int timeWidth = QFontMetrics(detailFont).horizontalAdvance(time);
    // 整组元数据靠右，仅按实际文字与编号宽度给摘要让位。
    const int rightX = qMin(actionRect(card, Preview).left(),
                           card.right() - 9 - formatWidth - timeWidth + 1);
    const QString note = index.data(HistoryModel::NoteRole).toString();
    // 仅带角标的卡片避让角标，其余卡片沿用原来的左边距。
    const bool hasCorner = pinned || quickPasteNumber > 0;
    const int contentInset = hasCorner ? 28 : 10;
    const int noteInset = hasCorner ? 34 : 10;
    if (!note.isEmpty()) {
        QFont noteFont = option.font;
        noteFont.setPixelSize(11);
        const QFontMetrics metrics(noteFont);
        const int availableWidth = qMax(0, rightX - card.left() - noteInset - 8);
        const QRect badge(card.left() + noteInset, card.top() + 2,
            qMin(availableWidth, metrics.horizontalAdvance(note) + 12), 17);
        painter->setPen(Qt::NoPen);
        painter->setBrush(dark ? QColor("#42354E") : QColor("#F1EAF8"));
        painter->drawRoundedRect(badge, 4, 4);
        painter->setFont(noteFont);
        painter->setPen(dark ? QColor("#D7BFED") : QColor("#694491"));
        painter->drawText(badge.adjusted(6, 0, -6, 0), Qt::AlignLeft | Qt::AlignVCenter,
            metrics.elidedText(note, Qt::ElideRight, qMax(0, badge.width() - 12)));
    }
    // 紧凑卡片高度下无备注展示两行正文，有备注展示一行正文；富文本/表格卡片充分利用可用高度避免边框被裁切。
    const int lines = note.isEmpty() ? 2 : 1;
    const int bodyTop = card.top() + (note.isEmpty() ? 7 : 22);
    const int bodyBottom = card.bottom() - 6;
    const int availableHeight = qMax(0, bodyBottom - bodyTop + 1);
    const QString cardSource = (kind == 0) ? index.data(HistoryModel::CardTextRole).toString() : QString{};
    const int bodyHeight = (kind == 1 || !cardSource.isEmpty()) ? availableHeight
        : qMax(0, qMin(lines * QFontMetrics(option.font).lineSpacing(), availableHeight));
    const QRect left(card.left() + contentInset, bodyTop, qMax(48, rightX - card.left() - contentInset - 8), bodyHeight);
    const bool sensitive = index.data(HistoryModel::SensitiveRole).toBool();
    const QImage image = sensitive ? QImage{} : qvariant_cast<QImage>(index.data(HistoryModel::ThumbnailRole));
    if (sensitive) {
        painter->setFont(option.font);
        painter->setPen(palette.color(QPalette::PlaceholderText));
        drawPreviewText(painter, left, QStringLiteral("••••••••"));
    } else if (kind == 1 && !image.isNull()) {
        const QSize fitted = image.size().scaled(QSize(qMin(300, left.width()), left.height()), Qt::KeepAspectRatio);
        const QRect target(QPoint(left.left(), left.top() + (left.height() - fitted.height()) / 2), fitted);
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        painter->drawImage(target, image, image.rect());
    } else if (kind == 2) {
        const int iconSize = qMin(24, left.height());
        const QRect iconRect(left.left() + 2, left.top() + (left.height() - iconSize) / 2, iconSize, iconSize);
        if (!image.isNull()) {
            painter->setRenderHint(QPainter::SmoothPixmapTransform);
            painter->drawImage(iconRect, image);
        } else {
            QFont fileFont;
            fileFont.setFamilies({QStringLiteral("Segoe Fluent Icons"), QStringLiteral("Segoe MDL2 Assets")});
            fileFont.setPixelSize(qMax(1, iconSize));
            painter->setFont(fileFont);
            painter->setPen(palette.color(QPalette::PlaceholderText));
#ifdef Q_OS_WIN
            painter->drawText(iconRect, Qt::AlignLeft | Qt::AlignVCenter, QChar(0xE8A5));
#else
            drawPortableIcon(painter, QRectF(iconRect), QChar(0xE8A5),
                             palette.color(QPalette::PlaceholderText));
#endif
        }
        const QRect textRect(left.left() + 34, left.top(), left.width() - 34, left.height());
        const bool unavailable = index.data(HistoryModel::UnavailableRole).toBool();
        QFont fileTextFont = option.font;
        if (unavailable) fileTextFont.setStrikeOut(true);
        painter->setFont(fileTextFont);
        painter->setPen(unavailable ? QColor("#D13438") : palette.color(QPalette::Text));
        const auto names = index.data(HistoryModel::CardTextRole).toString();
        drawPreviewText(painter, textRect, names.isEmpty() ? AppLocalization::get(QStringLiteral("ContentTypeFiles")) : names);
    } else if (kind == 0) {
        painter->setFont(option.font);
        painter->setPen(palette.color(QPalette::Text));
        const QString source = index.data(HistoryModel::CardTextRole).toString();
        if (source.isEmpty()) {
            drawPreviewText(painter, left, index.data(HistoryModel::PreviewRole).toString());
        } else {
            const bool markdown = index.data(HistoryModel::CardMarkdownRole).toBool();
            const QColor textColor = palette.color(QPalette::Text);
            // 用内容哈希和布局元数据作缓存键，避免每帧拼接整段富文本源码。
            const QString key = index.data(HistoryModel::IdRole).toString() + QLatin1Char('|')
                + QString::number(left.width()) + QLatin1Char('|')
                + QString::number(source.size()) + QLatin1Char('|')
                + QString::number(qHash(source)) + QLatin1Char('|')
                + option.font.key() + textColor.name(QColor::HexArgb) + (markdown ? QLatin1Char('M') : QLatin1Char('H'));
            auto *document = textDocuments_.object(key);
            if (!document) {
                document = new CardTextDocument;
                document->setUndoRedoEnabled(false);
                document->setDocumentMargin(0);
                document->setDefaultFont(option.font);
                if (markdown) document->setMarkdown(source);
                else document->setHtml(source);
                // 保留文字背景、强调和代码字体，统一字号并按实际底色校正文字对比度。
                QTextCursor cursor(document);
                cursor.select(QTextCursor::Document);
                QTextCharFormat sizeFormat;
                sizeFormat.setFontPointSize(QFontInfo(option.font).pointSizeF());
                cursor.mergeCharFormat(sizeFormat);
                struct InkSpan { int position; int length; QColor color; };
                QList<InkSpan> inkChanges;
                for (auto block = document->begin(); block.isValid(); block = block.next()) {
                    QTextCursor blockCursor(block);
                    auto blockFormat = block.blockFormat();
                    blockFormat.setTopMargin(0);
                    blockFormat.setBottomMargin(0);
                    blockCursor.setBlockFormat(blockFormat);
                    const QBrush blockBg = blockFormat.background();
                    for (auto it = block.begin(); !it.atEnd(); ++it) {
                        const auto fragment = it.fragment();
                        if (!fragment.isValid()) continue;
                        const auto charFormat = fragment.charFormat();
                        const QBrush charBg = charFormat.background();
                        const bool hasBg = (charBg.style() != Qt::NoBrush && charBg.color().alpha() > 0)
                            || (blockBg.style() != Qt::NoBrush && blockBg.color().alpha() > 0);
                        QColor targetInk = textColor;
                        if (hasBg) {
                            const QColor bg = (charBg.style() != Qt::NoBrush && charBg.color().alpha() > 0)
                                ? charBg.color() : blockBg.color();
                            const bool lightBg = (0.299 * bg.red() + 0.587 * bg.green() + 0.114 * bg.blue()) > 140.0;
                            const QColor original = charFormat.foreground().style() != Qt::NoBrush
                                ? charFormat.foreground().color() : QColor();
                            if (original.isValid() && qAbs(original.lightness() - bg.lightness()) >= 96) {
                                targetInk = original;
                            } else {
                                targetInk = lightBg ? QColor("#1F1F1F") : QColor("#F2F2F2");
                            }
                        }
                        inkChanges.push_back({fragment.position(), fragment.length(), targetInk});
                    }
                }
                for (const auto &change : inkChanges) {
                    QTextCursor spanCursor(document);
                    spanCursor.setPosition(change.position);
                    spanCursor.setPosition(change.position + change.length, QTextCursor::KeepAnchor);
                    QTextCharFormat inkFormat;
                    inkFormat.setForeground(change.color);
                    spanCursor.mergeCharFormat(inkFormat);
                }
                cursor = QTextCursor(document);
                while (!(cursor = document->find(QString(QChar::ObjectReplacementCharacter), cursor)).isNull())
                    cursor.removeSelectedText();
                stylePreviewTables(document, textColor, 2.0);
                document->setTextWidth(left.width());
                textDocuments_.insert(key, document);
            }
            painter->save();
            painter->setClipRect(left, Qt::IntersectClip);
            painter->translate(left.topLeft());
            QAbstractTextDocumentLayout::PaintContext context;
            context.palette = palette;
            context.clip = QRectF(0, 0, left.width(), left.height());
            document->documentLayout()->draw(painter, context);
            painter->restore();
        }
    }

    const int metaY = card.top() + 36;
    const QRect timeRect(card.right() - 9 - timeWidth + 1, metaY, timeWidth, 14);
    const QRect formatRect(timeRect.left() - formatWidth, metaY, qMax(0, formatWidth - 6), 14);
    const auto drawBadge = [&](const QRect &rect, const QString &text) {
        painter->setBrush(palette.color(QPalette::AlternateBase));
        painter->setPen(QPen(palette.color(QPalette::Mid), 0.7));
        painter->drawRoundedRect(rect, 3, 3);
        painter->setFont(formatFont);
        painter->setPen(palette.color(QPalette::PlaceholderText));
        painter->drawText(rect, Qt::AlignCenter, formatMetrics.elidedText(text, Qt::ElideRight, qMax(0, rect.width() - 4)));
    };
    if (!format.isEmpty()) drawBadge(formatRect, format);
    painter->setFont(detailFont);
    painter->setPen(palette.color(QPalette::PlaceholderText));
    painter->drawText(timeRect, Qt::AlignRight | Qt::AlignVCenter, time);
    static const QFont iconFont = [] {
        QFont font;
        font.setFamilies({QStringLiteral("Segoe Fluent Icons"), QStringLiteral("Segoe MDL2 Assets")});
        font.setPixelSize(13);
        return font;
    }();
    painter->setFont(iconFont);
    const auto *view = qobject_cast<const QAbstractItemView *>(parent());
    const QPoint cursor = view ? view->viewport()->mapFromGlobal(QCursor::pos()) : QPoint(-1, -1);
    for (int action = 0; action < 3; ++action) {
        const auto rect = actionRect(card, action);
        const bool hovered = view && view->viewport()->rect().contains(cursor) && rect.contains(cursor);
        const bool previewActive = action == Preview
            && index.data(HistoryModel::IdRole).toString() == activePreviewId_;
        if (hovered || previewActive) {
            const bool pressed = hovered && QApplication::mouseButtons().testFlag(Qt::LeftButton);
            QColor feedback = palette.color(previewActive ? QPalette::Highlight : QPalette::Text);
            feedback.setAlpha(pressed ? 55 : 25);
            painter->setPen(Qt::NoPen);
            painter->setBrush(feedback);
            painter->drawRoundedRect(QRectF(rect).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
        }
        QColor iconColor = palette.color(QPalette::PlaceholderText);
        if (previewActive || (action == Pin && index.data(HistoryModel::PinnedRole).toBool()))
            iconColor = palette.color(QPalette::Highlight);
        else if (hovered) iconColor = palette.color(QPalette::Text);
        painter->setPen(iconColor);
        // 预览开启时显示隐藏图标，关闭时恢复查看图标。
        const QChar glyph = action == Preview ? QChar(previewActive ? 0xED1A : 0xE890)
            : action == Pin ? QChar(index.data(HistoryModel::PinnedRole).toBool() ? 0xE735 : 0xE734)
                            : QChar(0xE712);
#ifdef Q_OS_WIN
        painter->drawText(rect, Qt::AlignCenter, glyph);
#else
        drawPortableIcon(painter, QRectF(rect).adjusted(4, 4, -4, -4), glyph, iconColor);
#endif
    }

    painter->restore();
}

QRect HistoryDelegate::actionGeometry(const QRect &itemRect, Action action) const {
    // 菜单锚点复用绘制和命中测试的按钮边界，不另外维护一套坐标。
    return actionRect(cardRect(itemRect), action);
}

int HistoryDelegate::actionAt(const QRect &itemRect, const QPoint &position) const {
    const auto card = cardRect(itemRect);
    for (int action = 0; action < 3; ++action) if (actionRect(card, action).contains(position)) return action;
    return -1;
}

bool HistoryDelegate::editorEvent(QEvent *event, QAbstractItemModel *, const QStyleOptionViewItem &option,
                                  const QModelIndex &index) {
    if (event->type() != QEvent::MouseButtonRelease) return false;
    const auto *mouse = static_cast<QMouseEvent *>(event);
    if (mouse->button() != Qt::LeftButton) return false;
    const int action = actionAt(option.rect, mouse->position().toPoint());
    if (action < 0) return false;
    emit actionTriggered(index.data(HistoryModel::IdRole).toString(), action);
    return true;
}
