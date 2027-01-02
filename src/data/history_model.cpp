#include "history_model.h"
#include "text_formats.h"

#include <QCache>
#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QImageReader>
#include <QMutex>
#include <QMutexLocker>
#include <QScopeGuard>
#include <QtConcurrent>
#ifdef Q_OS_WIN
#include <windows.h>
#include <shellapi.h>
#endif

#include <utility>

namespace {
QImage fileTypeIcon(const QByteArray &content) {
#ifndef Q_OS_WIN
    Q_UNUSED(content);
    return {}; // 卡片使用跨平台的文件矢量图标，避免工作线程调用 GUI 图标提供器。
#else
    const auto paths = QJsonDocument::fromJson(content).array();
    // 多文件保留组合图标；单文件只按扩展名查关联，不访问可能已失效的本地或网络路径。
    if (paths.size() != 1 || !paths.first().isString()) return {};
    auto suffix = QFileInfo(paths.first().toString()).suffix().toLower();
    if (suffix.size() > 32) suffix.clear();
    const auto key = suffix.isEmpty() ? QString{} : QStringLiteral(".") + suffix;
    static QMutex mutex;
    static QCache<QString, QImage> cache(256); // 成本按 KiB 计算，缓存最多约 256 KiB。
    // 只在后台持锁，同类文件并发加载时也只查一次 Shell，避免缓存重复分配。
    QMutexLocker lock(&mutex);
    if (const auto *cached = cache.object(key)) return *cached;
    const auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE) return {};
    const auto releaseCom = qScopeGuard([&] { if (SUCCEEDED(initialized)) CoUninitialize(); });
    // Shell 查询在工作线程执行，取到的 HICON 转为图像后立即释放。
    const auto query = [](const QString &extension) {
        const auto name = QStringLiteral("PasteOrbit") + extension;
        SHFILEINFOW info{};
        QImage image;
        if (SHGetFileInfoW(reinterpret_cast<LPCWSTR>(name.utf16()), FILE_ATTRIBUTE_NORMAL, &info, sizeof(info),
                           SHGFI_USEFILEATTRIBUTES | SHGFI_ICON | SHGFI_LARGEICON) && info.hIcon)
            image = QImage::fromHICON(info.hIcon);
        if (info.hIcon) DestroyIcon(info.hIcon);
        return image;
    };
    const auto fallback = QStringLiteral(".pasteorbit_unknown");
    auto image = query(key.isEmpty() ? fallback : key);
    if (image.isNull() && !key.isEmpty()) image = query(fallback);
    const int cost = qMax(1, int((image.sizeInBytes() + 1023) / 1024));
    cache.insert(key, new QImage(image), cost);
    return image;
#endif
}
}

HistoryModel::HistoryModel(QString databasePath, QObject *parent)
    : QAbstractListModel(parent), databasePath_(std::move(databasePath)) {}

HistoryModel::~HistoryModel() {
    cancelThumbnailLoads();
}

void HistoryModel::cancelThumbnailLoads() {
    for (const auto &cancelled : std::as_const(thumbnailLoads_)) cancelled->storeRelaxed(true);
    thumbnailLoads_.clear();
}

int HistoryModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : items_.size();
}

QVariant HistoryModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= items_.size()) return {};
    const auto &item = items_.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
    case PreviewRole: return item.preview;
    case IdRole: return item.id;
    case KindRole: return item.kind;
    case SourceRole: return item.sourceApplication;
    case UpdatedRole: return item.updatedAt;
    case PinnedRole: return item.pinned;
    case SizeRole: return item.contentSize;
    case TextLengthRole: return item.searchTextLength;
    case ThumbnailRole: return thumbnails_.value(item.id);
    case CardTextRole: return cardTexts_.value(item.id);
    case CardMarkdownRole: return markdownCards_.contains(item.id);
    case NoteRole: return item.note;
    case SensitiveRole: return item.sensitive;
    case FormatRole: return item.formatLabel;
    case GroupRole: return item.groupId;
    case UnavailableRole: return item.unavailable;
    case QuickPasteRole: {
        // 收藏分类同样支持数字粘贴，编号与当前列表的可见顺序一致。
        if (!quickPasteEnabled_ || index.row() >= 9) return {};
        return index.row() + 1;
    }
    case Qt::SizeHintRole: return QSize(1, 64);
    default: return {};
    }
}

void HistoryModel::rebuildRowIndex() {
    rowIndex_.clear();
    rowIndex_.reserve(items_.size());
    for (int i = 0; i < items_.size(); ++i) rowIndex_.insert(items_.at(i).id, i);
}

void HistoryModel::setFirstPage(const HistoryPage &page) {
    cancelThumbnailLoads();
    beginResetModel();
    items_ = page.items;
    rebuildRowIndex();
    thumbnails_.clear();
    cardTexts_.clear();
    markdownCards_.clear();
    visibleIds_.clear();
    endResetModel();
}

void HistoryModel::appendPage(const HistoryPage &page) {
    QVector<HistoryItem> additions;
    additions.reserve(page.items.size());
    for (const auto &item : page.items) if (!rowIndex_.contains(item.id)) additions.push_back(item);
    if (additions.isEmpty()) return;
    const int first = items_.size();
    beginInsertRows({}, first, first + additions.size() - 1);
    for (auto &item : additions) {
        rowIndex_.insert(item.id, items_.size());
        items_.push_back(std::move(item));
    }
    endInsertRows();
}

const HistoryItem *HistoryModel::itemAt(int row) const {
    return row >= 0 && row < items_.size() ? &items_.at(row) : nullptr;
}

int HistoryModel::rowForId(const QString &id) const {
    return rowIndex_.value(id, -1);
}

int HistoryModel::quickPasteRow(int number) const {
    if (!quickPasteEnabled_ || number < 1 || number > 9 || number > items_.size()) return -1;
    return number - 1;
}

void HistoryModel::setQuickPasteEnabled(bool enabled) {
    if (quickPasteEnabled_ == enabled) return;
    quickPasteEnabled_ = enabled;
    if (!items_.isEmpty()) emit dataChanged(index(0), index(qMin(8, int(items_.size()) - 1)), {QuickPasteRole});
}

void HistoryModel::setPinned(const QString &id, bool pinned) {
    const int row = rowForId(id);
    if (row < 0 || items_[row].pinned == pinned) return;
    items_[row].pinned = pinned;
    // 收藏不再改变排序或数字编号，仅刷新当前卡片。
    emit dataChanged(index(row), index(row), {PinnedRole});
}

void HistoryModel::setSensitive(const QString &id, bool itemSensitive, bool effectiveSensitive) {
    const int row = rowForId(id);
    if (row < 0) return;
    items_[row].itemSensitive = itemSensitive;
    items_[row].sensitive = effectiveSensitive;
    emit dataChanged(index(row), index(row), {SensitiveRole});
}

void HistoryModel::setGroup(const QString &id, int groupId) {
    const int row = rowForId(id);
    if (row < 0 || items_[row].groupId == groupId) return;
    items_[row].groupId = groupId;
    emit dataChanged(index(row), index(row), {GroupRole});
}

void HistoryModel::setText(const QString &id, const QString &text, qint64 contentSize, const QString &format) {
    const int row = rowForId(id);
    if (row < 0 || items_[row].kind != 0) return;
    auto &item = items_[row];
    item.preview = text.left(160).replace(QLatin1Char('\r'), QLatin1Char(' ')).replace(QLatin1Char('\n'), QLatin1Char(' '));
    if (text.size() > 160) item.preview.append(QChar(0x2026));
    item.searchTextLength = text.size();
    item.contentSize = contentSize;
    if (const auto cancelled = thumbnailLoads_.take(id)) cancelled->storeRelaxed(true);
    item.formatLabel = format;
    thumbnails_.remove(id);
    cardTexts_.remove(id);
    markdownCards_.remove(id);
    // 只更新当前卡片，不重置列表或改变用户的选择、滚动位置。
    emit dataChanged(index(row), index(row), {Qt::DisplayRole, PreviewRole, TextLengthRole, SizeRole, FormatRole, CardTextRole, CardMarkdownRole});
    if (visibleIds_.contains(id)) {
        int first = row;
        int last = row;
        for (const auto &visible : std::as_const(visibleIds_)) {
            const int visibleRow = rowForId(visible);
            first = qMin(first, visibleRow);
            last = qMax(last, visibleRow);
        }
        setVisibleRows(first, last);
    }
}

void HistoryModel::remove(const QString &id) {
    const int row = rowForId(id);
    if (row < 0) return;
    beginRemoveRows({}, row, row);
    thumbnails_.remove(id);
    cardTexts_.remove(id);
    markdownCards_.remove(id);
    visibleIds_.remove(id);
    if (const auto cancelled = thumbnailLoads_.take(id)) cancelled->storeRelaxed(true);
    items_.removeAt(row);
    rebuildRowIndex();
    endRemoveRows();
}

void HistoryModel::setVisibleRows(int first, int last) {
    QSet<QString> nowVisible;
    if (first >= 0 && last >= first) {
        for (int row = first; row <= last && row < items_.size(); ++row) {
            nowVisible.insert(items_.at(row).id);
        }
    }
    // 离开视口时只取消未完成的后台任务，保留近期小缓存避免来回滚动重复读库和解密。
    for (const auto &id : std::as_const(visibleIds_)) {
        if (!nowVisible.contains(id)) {
            if (const auto cancelled = thumbnailLoads_.take(id)) cancelled->storeRelaxed(true);
        }
    }
    if (thumbnails_.size() > 64) {
        for (auto it = thumbnails_.begin(); it != thumbnails_.end();) {
            if (!nowVisible.contains(it.key())) {
                cardTexts_.remove(it.key());
                markdownCards_.remove(it.key());
                it = thumbnails_.erase(it);
            } else {
                ++it;
            }
        }
    }
    visibleIds_ = std::move(nowVisible);
    // 只取消移出视口的请求，仍可见卡片继续复用正在读取的任务。
    for (const auto &id : std::as_const(visibleIds_)) {
        const int row = rowForId(id);
        if (row < 0) continue;
        const auto &item = items_.at(row);
        if (thumbnails_.contains(id) || thumbnailLoads_.contains(id)) continue;
        // 摘要截断或格式未知时保留正文识别，避免漏掉后半段的表格及 Markdown。
        if (item.kind == 0 && item.formatLabel == QStringLiteral("PlainTextFormat")
            && item.searchTextLength <= 160 && item.searchTextLength == item.preview.size()
            && !ClipboardContent::mayContainFormattedText(item.preview)) continue;
        const auto cancelled = QSharedPointer<QAtomicInteger<bool>>::create(false);
        thumbnailLoads_.insert(id, cancelled);
        const int kind = item.kind;
        const QString format = item.formatLabel;
        const qint64 contentSize = item.contentSize;
        auto *watcher = new QFutureWatcher<ThumbnailResult>(this);
        connect(watcher, &QFutureWatcher<ThumbnailResult>::finished, this, [this, watcher, cancelled] {
            const auto result = watcher->result();
            watcher->deleteLater();
            if (cancelled->loadRelaxed()) return;
            thumbnailLoads_.remove(result.id);
            if (!visibleIds_.contains(result.id)) return;
            // 空图像也记为已尝试，避免可见范围内反复读取和解码失败记录。
            // 离开可见范围或重新打开面板后会清除，允许下次重试。
            thumbnails_.insert(result.id, result.image);
            if (!result.cardText.isEmpty()) cardTexts_.insert(result.id, result.cardText);
            if (result.markdown) markdownCards_.insert(result.id);
            const int row = rowForId(result.id);
            if (row >= 0 && !result.format.isEmpty()) items_[row].formatLabel = result.format;
            if (row >= 0 && items_[row].kind == 2) items_[row].unavailable = result.unavailable;
            if (row >= 0) emit dataChanged(index(row), index(row), {ThumbnailRole, FormatRole, UnavailableRole, CardTextRole, CardMarkdownRole});
        });
        const QString path = databasePath_;
        watcher->setFuture(QtConcurrent::run([path, id, cancelled, kind, format, contentSize] {
            if (cancelled->loadRelaxed()) return ThumbnailResult{id, {}};
            const QString label = format.isEmpty() ? HistoryStore(path).contentMetadata(id).formatLabel : format;
            if (cancelled->loadRelaxed()) return ThumbnailResult{id, {}};
            if (kind == 0) {
                ThumbnailResult result{id, {}, label};
                // 大记录仍用轻量摘要；只为可见且大小受限的文本读取、解密正文。
                if (contentSize > 512 * 1024 || cancelled->loadRelaxed()) return result;
                const auto text = ClipboardContent::decodeTextContent(HistoryStore(path).content(id));
                if (cancelled->loadRelaxed()) return result;
                // 与查看窗口保持相同的表格识别顺序，优先保留原始 HTML。
                const auto table = text.markdown ? TextTable{} : clipboardTable(text.text, text.html);
                result.markdown = table.isEmpty() && ClipboardContent::isMarkdownContent(text);
                QString source = result.markdown ? text.text : text.html;
                if (source.isEmpty() && !table.isEmpty()) source = tablePreviewHtml(table);
                if (source.size() <= 32 * 1024) result.cardText = source;
                return result;
            }
            if (kind == 2) {
                const auto content = HistoryStore(path).content(id);
                if (cancelled->loadRelaxed()) return ThumbnailResult{id, {}};
                QStringList paths;
                for (const auto &path : QJsonDocument::fromJson(content).array())
                    if (path.isString()) paths.append(path.toString());
                // 摘要可能在文件名前截断，直接从原始路径生成卡片文字。
                QString names;
                for (const auto &path : paths) {
                    const auto name = QFileInfo(QDir::cleanPath(path)).fileName();
                    if (!names.isEmpty()) names += QStringLiteral(", ");
                    names += name.isEmpty() ? path : name;
                    if (names.size() > 160) {
                        names.truncate(160);
                        names += QChar(0x2026);
                        break;
                    }
                }
                return ThumbnailResult{id, fileTypeIcon(content), label,
                    !ClipboardContent::firstUnavailableFilePath(paths).isEmpty(), names};
            }
            const auto bytes = HistoryStore(path).thumbnail(id);
            if (cancelled->loadRelaxed()) return ThumbnailResult{id, {}};
            // 解码与缩放均在工作线程执行，GUI 只接收卡片所需尺寸的图像。
            QBuffer buffer;
            buffer.setData(bytes);
            if (!buffer.open(QIODevice::ReadOnly)) return ThumbnailResult{id, {}};
            QImageReader reader(&buffer);
            if (reader.size().isValid()) reader.setScaledSize(reader.size().scaled(300, 46, Qt::KeepAspectRatio));
            return ThumbnailResult{id, reader.read(), label};
        }));
    }
}

void HistoryModel::releaseThumbnails() {
    // 面板隐藏或开始恢复备份时，让尚未执行的缩略图任务直接退出并释放缓存。
    cancelThumbnailLoads();
    visibleIds_.clear();
    thumbnails_.clear();
    cardTexts_.clear();
    markdownCards_.clear();
}
