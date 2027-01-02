#include "lan_sync_service.h"

#include "clipboard_content.h"
#include "history_store.h"
#include "qrcodegen.hpp"

#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QHostAddress>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeDatabase>
#include <QNetworkAccessManager>
#include <QNetworkAddressEntry>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QSysInfo>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>
#include <QtCore/private/qzipreader_p.h>

#include <algorithm>
#include <cstring>
#include <memory>

namespace {
constexpr qint64 MaxHeaderBytes = 8 * 1024;
constexpr qint64 MaxBodyBytes = 64 * 1024 * 1024;
constexpr qint64 MaxPeerPushBytes = 20 * 1024 * 1024;
constexpr int MaxConcurrentConnections = 8;
constexpr int ConnectionIdleTimeoutMs = 30000;
constexpr quint16 DiscoveryPort = 48765;
constexpr int DiscoveryIntervalMs = 15000;
constexpr char PairCodePrefix[] = "pasteorbit-pair:";

bool constantTimeEquals(const QByteArray &a, const QByteArray &b) {
    if (a.size() != b.size() || a.isEmpty()) return false;
    unsigned char diff = 0;
    for (qsizetype i = 0; i < a.size(); ++i)
        diff |= static_cast<unsigned char>(a.at(i)) ^ static_cast<unsigned char>(b.at(i));
    return diff == 0;
}

bool isPrivateLanPeer(const QHostAddress &address) {
    bool ok = false;
    const quint32 ipv4 = address.toIPv4Address(&ok);
    if (!ok) return address.isLoopback();
    const quint8 a = static_cast<quint8>((ipv4 >> 24) & 0xFF);
    const quint8 b = static_cast<quint8>((ipv4 >> 16) & 0xFF);
    if (a == 127 || a == 10) return true;
    if (a == 172 && b >= 16 && b <= 31) return true;
    if (a == 192 && b == 168) return true;
    if (a == 169 && b == 254) return true;
    return false;
}

bool isSafeRecordId(const QString &id) {
    if (id.isEmpty() || id.size() > 80) return false;
    for (const QChar ch : id) {
        if (!ch.isLetterOrNumber() && ch != QLatin1Char('-') && ch != QLatin1Char('_')) return false;
    }
    return true;
}

QString sanitizeFileName(QString name) {
    name = QFileInfo(name.replace(QLatin1Char('\\'), QLatin1Char('/'))).fileName().trimmed();
    static const QRegularExpression invalidChars(QStringLiteral(R"([<>:"/\\|?*\x00-\x1F])"));
    name.replace(invalidChars, QStringLiteral("_"));
    while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' '))) name.chop(1);
    if (name.isEmpty() || name == QStringLiteral(".") || name == QStringLiteral(".."))
        name = QStringLiteral("file.bin");
    if (name.size() > 120) {
        const QFileInfo info(name);
        const QString ext = info.suffix();
        name = info.completeBaseName().left(96) + (ext.isEmpty() ? QString{} : QLatin1Char('.') + ext.left(16));
    }
    return name;
}

// 为 iOS/macOS 生成的 ZIP 补齐缺失的 UTF-8 标志位（bit 11），避免 Windows 资源管理器按 GBK 解码产生中文文件名乱码。
void normalizeZipUtf8Flags(QByteArray &data) {
    const qsizetype size = data.size();
    if (size < 22 || !data.startsWith("PK\x03\x04")) return;
    const auto readU16 = [&](qsizetype offset) -> quint16 {
        return static_cast<quint16>(static_cast<unsigned char>(data[offset])
            | (static_cast<quint16>(static_cast<unsigned char>(data[offset + 1])) << 8));
    };
    const auto readU32 = [&](qsizetype offset) -> quint32 {
        return static_cast<quint32>(static_cast<unsigned char>(data[offset]))
            | (static_cast<quint32>(static_cast<unsigned char>(data[offset + 1])) << 8)
            | (static_cast<quint32>(static_cast<unsigned char>(data[offset + 2])) << 16)
            | (static_cast<quint32>(static_cast<unsigned char>(data[offset + 3])) << 24);
    };
    const qsizetype minEocd = std::max<qsizetype>(0, size - 65557);
    qsizetype eocd = -1;
    for (qsizetype p = size - 22; p >= minEocd; --p) {
        if (readU32(p) == 0x06054b50u) {
            eocd = p;
            break;
        }
    }
    if (eocd < 0) return;
    const qsizetype cdSize = static_cast<qsizetype>(readU32(eocd + 12));
    const qsizetype cdOffset = static_cast<qsizetype>(readU32(eocd + 16));
    if (cdOffset < 0 || cdSize <= 0 || cdOffset + cdSize > eocd) return;

    const auto isStrictNonAsciiUtf8 = [](QByteArrayView view) {
        bool hasNonAscii = false;
        for (char c : view) {
            if (static_cast<unsigned char>(c) >= 0x80) {
                hasNonAscii = true;
                break;
            }
        }
        if (!hasNonAscii) return false;
        QStringDecoder decoder(QStringDecoder::Utf8);
        const QString decoded = decoder.decode(view);
        return !decoder.hasError() && !decoded.isEmpty();
    };

    qsizetype pos = cdOffset;
    const qsizetype cdEnd = cdOffset + cdSize;
    while (pos + 46 <= cdEnd && readU32(pos) == 0x02014b50u) {
        const quint16 flags = readU16(pos + 8);
        const quint16 nameLen = readU16(pos + 28);
        const quint16 extraLen = readU16(pos + 30);
        const quint16 commentLen = readU16(pos + 32);
        const qsizetype localOffset = static_cast<qsizetype>(readU32(pos + 42));
        const qsizetype nextPos = pos + 46 + nameLen + extraLen + commentLen;
        if (nextPos > cdEnd) break;
        if ((flags & 0x0800u) == 0 && nameLen > 0) {
            const QByteArrayView nameView(data.constData() + pos + 46, nameLen);
            if (isStrictNonAsciiUtf8(nameView)) {
                data[pos + 9] = static_cast<char>(static_cast<unsigned char>(data[pos + 9]) | 0x08u);
                if (localOffset >= 0 && localOffset + 30 <= cdOffset && readU32(localOffset) == 0x04034b50u) {
                    data[localOffset + 7] = static_cast<char>(static_cast<unsigned char>(data[localOffset + 7]) | 0x08u);
                }
            }
        }
        pos = nextPos;
    }
}

// 微信 iOS 转发聊天记录时会把单条文字或单张图片也打包成含「聊天记录.txt」的 ZIP。
// 仅在确认包内只有单条纯文本（返回 1）或单张图片（返回 2）时自动拆包；多文件或图文混合返回 0 保留原 ZIP。
int tryUnpackSingleWeChatChatZip(const QByteArray &zipData, QString &outText, QByteArray &outImage, QString &outImageMime) {
    QByteArray copy = zipData;
    QBuffer buffer(&copy);
    if (!buffer.open(QIODevice::ReadOnly)) return 0;
    QZipReader reader(&buffer);
    if (!reader.isReadable()) return 0;

    QString summaryEntry;
    qint64 summarySize = 0;
    QStringList attachmentEntries;
    for (const auto &info : reader.fileInfoList()) {
        const QString path = info.filePath;
        // 微信导出的 ZIP 条目 external_attr 为 0，QZipReader 会将 isFile 置为 false，只按目录特征过滤。
        if (info.isDir || path.isEmpty() || path.endsWith(QLatin1Char('/')) || path.endsWith(QLatin1Char('\\')))
            continue;
        if (path.startsWith(QStringLiteral("__MACOSX/")) || path.endsWith(QStringLiteral("/.DS_Store"))
            || path == QStringLiteral(".DS_Store")) {
            continue;
        }
        const bool isRootTxt = !path.contains(QLatin1Char('/')) && !path.contains(QLatin1Char('\\'))
            && path.endsWith(QStringLiteral(".txt"), Qt::CaseInsensitive);
        if (isRootTxt && summaryEntry.isEmpty()) {
            summaryEntry = path;
            summarySize = info.size;
        } else {
            attachmentEntries.append(path);
        }
    }
    if (summaryEntry.isEmpty()) return 0;

    // Qt QZipReader::fileInfoList 在设置 bit 11 时用 UTF-8 解码路径，但 fileData() 固定用 fromLocal8Bit 匹配；
    // 中文 Windows 下 Local8Bit 为 GBK，需同时尝试原路径和将 UTF-8 字节按 Local8Bit 解释的键名。
    const auto readEntry = [&reader](const QString &entryPath) {
        QByteArray data = reader.fileData(entryPath);
        if (data.isEmpty()) data = reader.fileData(QString::fromLocal8Bit(entryPath.toUtf8()));
        return data;
    };

    if (attachmentEntries.isEmpty()) {
        if (summarySize <= 0 || summarySize > 2 * 1024 * 1024) return 0;
        QString text = QString::fromUtf8(readEntry(summaryEntry));
        if (text.startsWith(QChar(0xFEFF))) text.remove(0, 1);
        text = text.trimmed();
        if (text.isEmpty()) return 0;
        outText = std::move(text);
        return 1;
    }

    if (attachmentEntries.size() == 1 && summarySize <= 512) {
        const QByteArray imgData = readEntry(attachmentEntries.first());
        if (imgData.isEmpty() || imgData.size() > 32 * 1024 * 1024) return 0;
        const QString mime = QMimeDatabase().mimeTypeForData(imgData).name();
        if (!mime.startsWith(QStringLiteral("image/"))) return 0;
        outImage = imgData;
        outImageMime = mime;
        return 2;
    }
    return 0;
}

void writeHttpResponse(QTcpSocket *socket, int statusCode, const QByteArray &statusText,
                       const QByteArray &contentType, const QByteArray &body,
                       const QByteArray &extraHeaders = {}) {
    if (!socket || socket->state() != QAbstractSocket::ConnectedState) return;
    QByteArray response;
    response.reserve(256 + body.size());
    response += "HTTP/1.1 " + QByteArray::number(statusCode) + " " + statusText + "\r\n";
    response += "Content-Type: " + contentType + "\r\n";
    response += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    response += "Cache-Control: no-store\r\n";
    response += "Connection: close\r\n";
    if (!extraHeaders.isEmpty()) response += extraHeaders;
    response += "\r\n";
    response += body;
    socket->write(response);
    socket->disconnectFromHost();
}

void writeJson(QTcpSocket *socket, int statusCode, const QByteArray &statusText, const QJsonObject &object) {
    writeHttpResponse(socket, statusCode, statusText, "application/json; charset=utf-8",
                      QJsonDocument(object).toJson(QJsonDocument::Compact));
}

bool decodeChunkedBody(const QByteArray &raw, QByteArray &out, bool &complete) {
    complete = false;
    out.clear();
    qsizetype pos = 0;
    while (true) {
        const qsizetype lineEnd = raw.indexOf("\r\n", pos);
        if (lineEnd < 0) return true;
        QByteArray sizeLine = raw.mid(pos, lineEnd - pos);
        const qsizetype semi = sizeLine.indexOf(';');
        if (semi >= 0) sizeLine = sizeLine.left(semi);
        bool ok = false;
        const qint64 chunkSize = sizeLine.trimmed().toLongLong(&ok, 16);
        if (!ok || chunkSize < 0) return false;
        pos = lineEnd + 2;
        if (chunkSize == 0) {
            if (raw.size() < pos + 2) return true;
            complete = true;
            return true;
        }
        if (out.size() + chunkSize > MaxBodyBytes) return false;
        if (raw.size() < pos + chunkSize + 2) return true;
        out.append(raw.constData() + pos, static_cast<qsizetype>(chunkSize));
        pos += static_cast<qsizetype>(chunkSize);
        if (raw.mid(pos, 2) != "\r\n") return false;
        pos += 2;
    }
}

struct MultipartPart {
    QString name;
    QString filename;
    QByteArray contentType;
    QByteArray data;
};

QList<MultipartPart> parseMultipart(const QByteArray &body, const QByteArray &boundary) {
    QList<MultipartPart> parts;
    if (boundary.isEmpty()) return parts;
    const QByteArray delimiter = "--" + boundary;
    qsizetype pos = body.indexOf(delimiter);
    while (pos >= 0) {
        pos += delimiter.size();
        if (body.mid(pos, 2) == "--") break;
        if (body.mid(pos, 2) == "\r\n") pos += 2;
        const qsizetype next = body.indexOf("\r\n" + delimiter, pos);
        if (next < 0) break;
        const QByteArray chunk = body.mid(pos, next - pos);
        const qsizetype headerEnd = chunk.indexOf("\r\n\r\n");
        if (headerEnd >= 0) {
            MultipartPart part;
            const QByteArray headerBlock = chunk.left(headerEnd);
            part.data = chunk.mid(headerEnd + 4);
            for (const QByteArray &line : headerBlock.split('\n')) {
                const QByteArray trimmed = line.trimmed();
                const qsizetype colon = trimmed.indexOf(':');
                if (colon <= 0) continue;
                const QByteArray key = trimmed.left(colon).trimmed().toLower();
                const QByteArray value = trimmed.mid(colon + 1).trimmed();
                if (key == "content-disposition") {
                    static const QRegularExpression nameRe(QStringLiteral(R"RE(name="([^"]*)")RE"));
                    static const QRegularExpression fileStarRe(QStringLiteral(R"RE(filename\*=(?:UTF-8''|utf-8'')([^;\r\n]+))RE"));
                    static const QRegularExpression fileRe(QStringLiteral(R"RE(filename="([^"]*)")RE"));
                    const QString text = QString::fromUtf8(value);
                    const auto nameMatch = nameRe.match(text);
                    if (nameMatch.hasMatch()) part.name = nameMatch.captured(1);
                    const auto starMatch = fileStarRe.match(text);
                    if (starMatch.hasMatch()) {
                        part.filename = QUrl::fromPercentEncoding(starMatch.captured(1).toUtf8());
                    } else {
                        const auto fileMatch = fileRe.match(text);
                        if (fileMatch.hasMatch()) part.filename = fileMatch.captured(1);
                    }
                } else if (key == "content-type") {
                    part.contentType = value;
                }
            }
            parts.append(std::move(part));
        }
        pos = next + 2;
    }
    return parts;
}

QByteArray renderMobileWebPage(const QString &token, const QString &hostName) {
    QString html = QString::fromUtf8(R"HTML(<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>PasteOrbit · __HOST__</title>
<style>
:root{--bg:#f4f5f7;--card:#fff;--text:#1a1a1a;--muted:#6d6d6d;--border:#dcdcdc;--accent:#0078d4;--btn:#eef0f3}
@media(prefers-color-scheme:dark){:root{--bg:#1c1c1c;--card:#2a2a2a;--text:#f3f3f3;--muted:#a8a8a8;--border:#444;--accent:#3b9eff;--btn:#363636}}
*{box-sizing:border-box}
body{margin:0;font-family:-apple-system,BlinkMacSystemFont,"SF Pro Text","PingFang SC",sans-serif;background:var(--bg);color:var(--text);padding:14px;max-width:640px;margin:0 auto}
header{display:flex;align-items:center;justify-content:space-between;margin-bottom:12px}
h1{font-size:19px;margin:0}
button,.btn{border:0;border-radius:10px;padding:9px 14px;font-size:14px;font-weight:600;cursor:pointer;background:var(--btn);color:var(--text);text-decoration:none;display:inline-flex;align-items:center;justify-content:center}
.primary{background:var(--accent);color:#fff}
.card{background:var(--card);border:1px solid var(--border);border-radius:14px;padding:12px;margin-bottom:12px}
textarea{width:100%;min-height:76px;border:1px solid var(--border);border-radius:10px;padding:10px;font-size:15px;background:var(--bg);color:var(--text);resize:vertical}
.row{display:flex;gap:8px;margin-top:8px;flex-wrap:wrap;align-items:center}
.status{font-size:13px;color:var(--muted);min-height:18px;margin-top:6px}
.item{background:var(--card);border:1px solid var(--border);border-radius:12px;padding:11px;margin-bottom:9px}
.meta{display:flex;justify-content:space-between;align-items:center;font-size:12px;color:var(--muted);margin-bottom:6px;gap:8px}
.badge{background:var(--btn);padding:2px 7px;border-radius:6px;font-size:11px;flex-shrink:0}
.note{display:inline-block;background:#f1eaf8;color:#694491;padding:2px 7px;border-radius:6px;font-size:11px;max-width:50%;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
@media(prefers-color-scheme:dark){.note{background:#42354e;color:#d7bfed}}
.preview{font-size:14px;line-height:1.45;word-break:break-word;white-space:pre-wrap;max-height:92px;overflow:hidden}
.thumb{max-width:100%;max-height:180px;border-radius:8px;display:block;margin-top:6px}
.files{display:flex;flex-direction:column;gap:6px;margin-top:6px}
</style>
</head>
<body>
<header>
  <h1>PasteOrbit · __HOST__</h1>
  <button id="refreshBtn" onclick="loadHistory(false)">刷新</button>
</header>
<div class="card">
  <textarea id="inputBox" placeholder="粘贴文字或图片自动添加到剪贴板，或输入后点击添加"></textarea>
  <div class="row">
    <button class="primary" onclick="sendText()">添加到剪贴板</button>
    <label class="btn">添加图片 / 文件<input id="fileInput" type="file" multiple style="display:none" onchange="sendFiles(this.files)"></label>
  </div>
  <div id="status" class="status"></div>
</div>
<div class="card" style="padding:8px 10px">
  <input id="searchBox" type="search" placeholder="搜索剪贴板历史…" style="width:100%;border:0;outline:0;font-size:15px;background:transparent;color:var(--text)">
</div>
<div id="list"></div>
<button id="loadMoreBtn" style="width:100%;display:none;margin-bottom:14px" onclick="loadHistory(false,true)">加载更多</button>
<script>
const TOKEN = "__TOKEN__";
const headers = {"Authorization": "Bearer " + TOKEN};
const statusEl = document.getElementById("status");
const inputBox = document.getElementById("inputBox");
const searchBox = document.getElementById("searchBox");
const loadMoreBtn = document.getElementById("loadMoreBtn");
let searchTimer = null;
let nextCursor = null;
let loadedPages = 1;

function setStatus(msg) { statusEl.textContent = msg; }

async function normalizePastedImage(file) {
  if (!file) return file;
  const type = (file.type || "").toLowerCase();
  if (type === "image/png" || type === "image/jpeg") return file;
  if (type && !type.startsWith("image/")) return file;
  try {
    const url = URL.createObjectURL(file);
    const img = await new Promise((resolve, reject) => {
      const el = new Image();
      el.onload = () => resolve(el);
      el.onerror = reject;
      el.src = url;
    });
    URL.revokeObjectURL(url);
    const canvas = document.createElement("canvas");
    canvas.width = img.naturalWidth || img.width;
    canvas.height = img.naturalHeight || img.height;
    canvas.getContext("2d").drawImage(img, 0, 0);
    const blob = await new Promise(resolve => canvas.toBlob(resolve, "image/png"));
    if (blob) return new File([blob], "pasted-image.png", {type: "image/png"});
  } catch (_) {}
  return file;
}

async function handlePasteEvent(e) {
  const cd = e.clipboardData;
  if (cd) {
    const files = [];
    if (cd.items) {
      for (const it of cd.items) {
        if (it.kind === "file") {
          const f = it.getAsFile();
          if (f) files.push(f);
        }
      }
    }
    if (!files.length && cd.files && cd.files.length) {
      for (const f of cd.files) files.push(f);
    }
    if (files.length) {
      e.preventDefault();
      if (files.length === 1) files[0] = await normalizePastedImage(files[0]);
      sendFiles(files);
      return;
    }
  }
  if (e.target === inputBox) {
    setTimeout(() => { if (inputBox.value.trim()) sendText(); }, 30);
  }
}

inputBox.addEventListener("paste", handlePasteEvent);
document.addEventListener("paste", (e) => {
  if (e.target !== inputBox) handlePasteEvent(e);
});

searchBox.addEventListener("input", () => {
  clearTimeout(searchTimer);
  searchTimer = setTimeout(() => { lastFingerprint = ""; loadHistory(false, false); }, 250);
});

async function sendText() {
  const text = inputBox.value;
  if (!text) return;
  setStatus("正在添加…");
  try {
    const res = await fetch("/api/send", {
      method: "POST",
      headers: {...headers, "Content-Type": "text/plain; charset=utf-8"},
      body: text
    });
    if (!res.ok) throw new Error(res.statusText);
    inputBox.value = "";
    setStatus("已添加到剪贴板");
    loadHistory(false);
  } catch (e) { setStatus("添加失败：" + e.message); }
}

async function sendFiles(fileList) {
  if (!fileList || !fileList.length) return;
  setStatus("正在添加 " + fileList.length + " 项…");
  const form = new FormData();
  for (const f of fileList) form.append("file", f, f.name || "pasted-image.png");
  try {
    const res = await fetch("/api/send", { method: "POST", headers, body: form });
    if (!res.ok) throw new Error(res.statusText);
    document.getElementById("fileInput").value = "";
    setStatus("已添加到剪贴板");
    loadHistory(false);
  } catch (e) { setStatus("添加失败：" + e.message); }
}

async function copyText(id) {
  try {
    const res = await fetch("/api/item/" + encodeURIComponent(id) + "/text", { headers });
    if (!res.ok) throw new Error(res.statusText);
    const text = await res.text();
    if (navigator.clipboard && navigator.clipboard.writeText) {
      try { await navigator.clipboard.writeText(text); setStatus("已复制到本机剪贴板"); return; } catch (_) {}
    }
    const ta = document.createElement("textarea");
    ta.value = text;
    ta.style.position = "fixed";
    ta.style.opacity = "0";
    document.body.appendChild(ta);
    ta.focus();
    ta.select();
    const ok = document.execCommand("copy");
    document.body.removeChild(ta);
    setStatus(ok ? "已复制到本机剪贴板" : "复制失败，请手动长按复制");
  } catch (e) { setStatus("读取失败：" + e.message); }
}

function fmtTime(ms) {
  const d = new Date(ms);
  return d.toLocaleTimeString([], {hour: "2-digit", minute: "2-digit"});
}

let lastFingerprint = "";

function buildItemElement(item) {
  const el = document.createElement("div");
  el.className = "item";
  const meta = document.createElement("div");
  meta.className = "meta";
  const left = document.createElement("span");
  left.style.cssText = "display:inline-flex;align-items:center;gap:6px;min-width:0;flex:1";
  if (item.note) {
    const n = document.createElement("span");
    n.className = "note";
    n.textContent = item.note;
    left.appendChild(n);
  }
  const b = document.createElement("span");
  b.className = "badge";
  b.textContent = item.format || (item.kind===1?"图片":item.kind===2?"文件":"文本");
  left.appendChild(b);
  const t = document.createElement("span");
  t.style.flexShrink = "0";
  t.textContent = fmtTime(item.updatedAt);
  left.appendChild(t);
  meta.appendChild(left);
  if (item.kind === 0) {
    const btn = document.createElement("button");
    btn.textContent = "复制";
    btn.onclick = () => copyText(item.id);
    meta.appendChild(btn);
  } else if (item.kind === 1) {
    const actions = document.createElement("span");
    actions.style.display = "inline-flex";
    actions.style.gap = "6px";
    const imgUrl = "/api/item/" + encodeURIComponent(item.id) + "/image?token=" + encodeURIComponent(TOKEN);
    const viewBtn = document.createElement("a");
    viewBtn.className = "btn";
    viewBtn.textContent = "原图";
    viewBtn.href = imgUrl;
    viewBtn.target = "_blank";
    const dlBtn = document.createElement("a");
    dlBtn.className = "btn";
    dlBtn.textContent = "下载";
    dlBtn.href = imgUrl + "&download=1";
    actions.appendChild(viewBtn);
    actions.appendChild(dlBtn);
    meta.appendChild(actions);
  }
  el.appendChild(meta);
  if (item.kind === 0) {
    const p = document.createElement("div");
    p.className = "preview";
    p.textContent = item.preview || "";
    el.appendChild(p);
  } else if (item.kind === 1) {
    const img = document.createElement("img");
    img.className = "thumb";
    img.loading = "lazy";
    img.src = "/api/item/" + encodeURIComponent(item.id) + "/image?token=" + encodeURIComponent(TOKEN);
    el.appendChild(img);
  } else if (item.kind === 2) {
    const files = document.createElement("div");
    files.className = "files";
    (item.files || []).forEach((name, idx) => {
      const a = document.createElement("a");
      a.className = "btn";
      a.textContent = "下载 " + name;
      a.href = "/api/item/" + encodeURIComponent(item.id) + "/file/" + idx + "?token=" + encodeURIComponent(TOKEN);
      files.appendChild(a);
    });
    el.appendChild(files);
  }
  return el;
}

async function loadHistory(silent, append) {
  if (silent && loadedPages > 1) return;
  try {
    const params = new URLSearchParams({limit: "20"});
    const q = searchBox.value.trim();
    if (q) params.set("q", q);
    if (append && nextCursor) {
      params.set("cursorId", String(nextCursor.storageId));
      params.set("cursorUpdated", String(nextCursor.updatedAt));
      params.set("cursorPinned", nextCursor.pinned ? "1" : "0");
    }
    const res = await fetch("/api/history?" + params.toString(), { headers });
    if (!res.ok) throw new Error(res.statusText);
    const data = await res.json();
    const items = data.items || [];
    if (!append) {
      const fp = q + "|" + items.map(it => it.id + ":" + it.updatedAt + ":" + (it.note || "")).join(",");
      if (silent && fp === lastFingerprint) return;
      lastFingerprint = fp;
      loadedPages = 1;
    } else {
      loadedPages += 1;
    }
    nextCursor = data.next || null;
    loadMoreBtn.style.display = nextCursor ? "block" : "none";
    const list = document.getElementById("list");
    if (!append) list.innerHTML = "";
    for (const item of items) list.appendChild(buildItemElement(item));
  } catch (e) { if (!silent) setStatus("加载历史失败：" + e.message); }
}
loadHistory(false, false);
setInterval(() => {
  if (document.visibilityState === "visible") loadHistory(true, false);
}, 3000);
document.addEventListener("visibilitychange", () => {
  if (document.visibilityState === "visible") loadHistory(true, false);
});
</script>
</body>
</html>)HTML");
    html.replace(QStringLiteral("__TOKEN__"), token);
    html.replace(QStringLiteral("__HOST__"), hostName.toHtmlEscaped());
    return html.toUtf8();
}
}

struct LanSyncService::ConnectionState {
    QByteArray buffer;
    bool headerParsed = false;
    QByteArray method;
    QByteArray target;
    QHash<QByteArray, QByteArray> headers;
    qint64 contentLength = 0;
    bool chunked = false;
    qsizetype bodyOffset = 0;
    bool handled = false;
};

LanSyncService::LanSyncService(QString databasePath, QObject *parent)
    : QObject(parent), databasePath_(std::move(databasePath)) {}

LanSyncService::~LanSyncService() {
    stop();
}

QString LanSyncService::generateToken() {
    QByteArray bytes(32, Qt::Uninitialized);
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(bytes.data()), bytes.size() / 4);
    return QString::fromLatin1(bytes.toHex());
}

QString LanSyncService::generateDeviceId() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString LanSyncService::encodePairCode(const LanSyncPeer &peer) {
    QJsonObject obj;
    obj.insert(QStringLiteral("id"), peer.id);
    obj.insert(QStringLiteral("name"), peer.name);
    obj.insert(QStringLiteral("endpoint"), peer.endpoint);
    obj.insert(QStringLiteral("token"), peer.token);
    const QByteArray encoded = QJsonDocument(obj).toJson(QJsonDocument::Compact)
        .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    return QLatin1String(PairCodePrefix) + QString::fromLatin1(encoded);
}

std::optional<LanSyncPeer> LanSyncService::decodePairCode(const QString &code) {
    const QString trimmed = code.trimmed();
    QByteArray jsonBytes;
    if (trimmed.startsWith(QLatin1String(PairCodePrefix), Qt::CaseInsensitive)) {
        const QByteArray encoded = trimmed.mid(static_cast<qsizetype>(std::strlen(PairCodePrefix))).trimmed().toLatin1();
        jsonBytes = QByteArray::fromBase64(encoded, QByteArray::Base64UrlEncoding);
    } else if (trimmed.startsWith(QLatin1Char('{'))) {
        jsonBytes = trimmed.toUtf8();
    } else {
        return std::nullopt;
    }
    const auto doc = QJsonDocument::fromJson(jsonBytes);
    if (!doc.isObject()) return std::nullopt;
    const auto obj = doc.object();
    LanSyncPeer peer;
    peer.id = obj.value(QStringLiteral("id")).toString().trimmed();
    peer.name = obj.value(QStringLiteral("name")).toString().trimmed();
    if (peer.name.isEmpty()) peer.name = obj.value(QStringLiteral("host")).toString().trimmed();
    peer.endpoint = obj.value(QStringLiteral("endpoint")).toString().trimmed();
    while (peer.endpoint.endsWith(QLatin1Char('/'))) peer.endpoint.chop(1);
    peer.token = obj.value(QStringLiteral("token")).toString().trimmed();
    const QUrl url(peer.endpoint);
    if (peer.id.isEmpty() || peer.token.isEmpty() || !url.isValid() || url.scheme() != QStringLiteral("http")
        || url.host().isEmpty()) {
        return std::nullopt;
    }
    if (peer.name.isEmpty()) peer.name = url.host();
    return peer;
}

void LanSyncService::requestPairWithRemote(const LanSyncPeer &remote, const LanSyncPeer &self, QObject *context,
                                           std::function<void(bool, const LanSyncPeer &, const QString &)> callback) {
    auto *nam = new QNetworkAccessManager(context);
    QNetworkRequest req(QUrl(remote.endpoint + QStringLiteral("/api/pair")));
    req.setTransferTimeout(5000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Authorization", "Bearer " + remote.token.toUtf8());
    QJsonObject payload;
    payload.insert(QStringLiteral("id"), self.id);
    payload.insert(QStringLiteral("name"), self.name);
    payload.insert(QStringLiteral("endpoint"), self.endpoint);
    payload.insert(QStringLiteral("token"), self.token);
    auto *reply = nam->post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    QObject::connect(reply, &QNetworkReply::finished, context, [nam, reply, remote, callback = std::move(callback)] {
        const QByteArray data = reply->readAll();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString netErr = reply->errorString();
        reply->deleteLater();
        nam->deleteLater();
        if (reply->error() != QNetworkReply::NoError || status < 200 || status >= 300) {
            callback(false, {}, netErr.isEmpty() ? QStringLiteral("HTTP %1").arg(status) : netErr);
            return;
        }
        LanSyncPeer resolved = remote;
        const auto obj = QJsonDocument::fromJson(data).object();
        const QString remoteId = obj.value(QStringLiteral("id")).toString().trimmed();
        const QString remoteName = obj.value(QStringLiteral("name")).toString().trimmed();
        if (!remoteId.isEmpty()) resolved.id = remoteId;
        if (!remoteName.isEmpty()) resolved.name = remoteName;
        callback(true, resolved, {});
    });
}

QString LanSyncService::preferredLanAddress() {
    QString fallback;
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp)
            || !flags.testFlag(QNetworkInterface::IsRunning)
            || flags.testFlag(QNetworkInterface::IsLoopBack)) continue;
        const QString name = iface.humanReadableName().toLower();
        const bool likelyVirtual = name.contains(QStringLiteral("virtual"))
            || name.contains(QStringLiteral("vmware")) || name.contains(QStringLiteral("vethernet"))
            || name.contains(QStringLiteral("wsl")) || name.contains(QStringLiteral("hyper-v"))
            || name.contains(QStringLiteral("docker")) || name.contains(QStringLiteral("loopback"))
            || name.contains(QStringLiteral("tailscale")) || name.contains(QStringLiteral("utun"));
        for (const auto &entry : iface.addressEntries()) {
            const QHostAddress ip = entry.ip();
            if (ip.protocol() != QAbstractSocket::IPv4Protocol || ip.isLoopback()) continue;
            if (!isPrivateLanPeer(ip)) continue;
            const QString text = ip.toString();
            if (text.startsWith(QStringLiteral("169.254."))) continue;
            if (!likelyVirtual) return text;
            if (fallback.isEmpty()) fallback = text;
        }
    }
    return fallback;
}

QImage LanSyncService::renderQrCode(const QString &text, int scale, int quietZone) {
    if (text.isEmpty() || scale <= 0) return {};
    try {
        const auto qr = qrcodegen::QrCode::encodeText(text.toUtf8().constData(), qrcodegen::QrCode::Ecc::LOW);
        const int size = qr.getSize();
        const int total = (size + quietZone * 2) * scale;
        QImage image(total, total, QImage::Format_RGB32);
        image.fill(Qt::white);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                if (!qr.getModule(x, y)) continue;
                const int px = (x + quietZone) * scale;
                const int py = (y + quietZone) * scale;
                for (int dy = 0; dy < scale; ++dy) {
                    auto *row = reinterpret_cast<QRgb *>(image.scanLine(py + dy));
                    for (int dx = 0; dx < scale; ++dx) row[px + dx] = qRgb(0, 0, 0);
                }
            }
        }
        return image;
    } catch (...) {
        return {};
    }
}

bool LanSyncService::start(int preferredPort, const QString &token, const QString &deviceId, QString *error) {
    stop();
    token_ = token.trimmed();
    if (token_.isEmpty()) token_ = generateToken();
    deviceId_ = deviceId.trimmed();
    if (deviceId_.isEmpty()) deviceId_ = generateDeviceId();
    server_ = new QTcpServer(this);
    connect(server_, &QTcpServer::newConnection, this, &LanSyncService::handleNewConnection);
    const quint16 requested = (preferredPort >= 1024 && preferredPort <= 65535)
        ? static_cast<quint16>(preferredPort) : 48764;
    // 首选固定端口，被占用时回退系统分配端口，避免与其他程序冲突。
    if (!server_->listen(QHostAddress::AnyIPv4, requested) && !server_->listen(QHostAddress::AnyIPv4, 0)) {
        if (error) *error = server_->errorString();
        stop();
        return false;
    }
    startDiscovery();
    return true;
}

void LanSyncService::stop() {
    stopDiscovery();
    if (!server_) return;
    server_->close();
    server_->deleteLater();
    server_ = nullptr;
    activeConnections_ = 0;
}

QString LanSyncService::deviceId() const {
    return deviceId_;
}

void LanSyncService::setPeers(const QList<LanSyncPeer> &peers) {
    peers_ = peers;
    if (isRunning()) sendDiscoveryBeacon();
}

QList<LanSyncPeer> LanSyncService::peers() const {
    return peers_;
}

void LanSyncService::startDiscovery() {
    stopDiscovery();
    discoverySocket_ = new QUdpSocket(this);
    if (discoverySocket_->bind(QHostAddress::AnyIPv4, DiscoveryPort,
                               QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
        connect(discoverySocket_, &QUdpSocket::readyRead, this, &LanSyncService::handleDiscoveryDatagrams);
    }
    discoveryTimer_ = new QTimer(this);
    discoveryTimer_->setInterval(DiscoveryIntervalMs);
    connect(discoveryTimer_, &QTimer::timeout, this, &LanSyncService::sendDiscoveryBeacon);
    discoveryTimer_->start();
    sendDiscoveryBeacon();
}

void LanSyncService::stopDiscovery() {
    if (discoveryTimer_) {
        discoveryTimer_->stop();
        discoveryTimer_->deleteLater();
        discoveryTimer_ = nullptr;
    }
    if (discoverySocket_) {
        discoverySocket_->close();
        discoverySocket_->deleteLater();
        discoverySocket_ = nullptr;
    }
}

void LanSyncService::sendDiscoveryBeacon() {
    if (!isRunning() || !discoverySocket_ || deviceId_.isEmpty()) return;
    QJsonObject beacon;
    beacon.insert(QStringLiteral("app"), QStringLiteral("PasteOrbit"));
    beacon.insert(QStringLiteral("id"), deviceId_);
    beacon.insert(QStringLiteral("name"), QSysInfo::machineHostName());
    beacon.insert(QStringLiteral("port"), port());
    const QByteArray payload = QJsonDocument(beacon).toJson(QJsonDocument::Compact);

    // 仅向本机私有局域网 IPv4 子网广播，不携带密钥或剪贴板数据。
    bool sent = false;
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        if (!iface.flags().testFlag(QNetworkInterface::IsUp)
            || !iface.flags().testFlag(QNetworkInterface::IsRunning)
            || iface.flags().testFlag(QNetworkInterface::IsLoopBack)
            || !iface.flags().testFlag(QNetworkInterface::CanBroadcast)) {
            continue;
        }
        for (const auto &entry : iface.addressEntries()) {
            const QHostAddress ip = entry.ip();
            const QHostAddress bcast = entry.broadcast();
            if (ip.protocol() != QAbstractSocket::IPv4Protocol || !isPrivateLanPeer(ip) || bcast.isNull())
                continue;
            discoverySocket_->writeDatagram(payload, bcast, DiscoveryPort);
            sent = true;
        }
    }
    if (!sent) discoverySocket_->writeDatagram(payload, QHostAddress::Broadcast, DiscoveryPort);
}

void LanSyncService::handleDiscoveryDatagrams() {
    if (!discoverySocket_) return;
    while (discoverySocket_->hasPendingDatagrams()) {
        QByteArray datagram;
        datagram.resize(static_cast<qsizetype>(discoverySocket_->pendingDatagramSize()));
        QHostAddress sender;
        quint16 senderPort = 0;
        discoverySocket_->readDatagram(datagram.data(), datagram.size(), &sender, &senderPort);
        if (!isPrivateLanPeer(sender)) continue;
        const auto doc = QJsonDocument::fromJson(datagram);
        if (!doc.isObject()) continue;
        const auto obj = doc.object();
        if (obj.value(QStringLiteral("app")).toString() != QStringLiteral("PasteOrbit")) continue;
        const QString remoteId = obj.value(QStringLiteral("id")).toString().trimmed();
        const int remotePort = obj.value(QStringLiteral("port")).toInt();
        const QString remoteName = obj.value(QStringLiteral("name")).toString().trimmed();
        if (remoteId.isEmpty() || remoteId == deviceId_ || remotePort < 1024 || remotePort > 65535) continue;

        bool ok = false;
        const QString senderIp = QHostAddress(sender.toIPv4Address(&ok)).toString();
        if (!ok || senderIp.isEmpty()) continue;
        const QString newEndpoint = QStringLiteral("http://%1:%2").arg(senderIp, QString::number(remotePort));
        for (auto &peer : peers_) {
            if (peer.id != remoteId) continue;
            const QString updatedName = remoteName.isEmpty() ? peer.name : remoteName;
            if (peer.endpoint != newEndpoint || peer.name != updatedName) {
                peer.endpoint = newEndpoint;
                peer.name = updatedName;
                emit peerEndpointUpdated(peer.id, peer.endpoint, peer.name);
            }
            break;
        }
    }
}

void LanSyncService::pushToPeers(int kind, const QString &text, const QByteArray &imageBytes,
                                 const QStringList &filePaths) {
    if (!isRunning() || peers_.isEmpty()) return;
    QByteArray body;
    QByteArray contentType;
    QByteArray encodedFileName;
    if (kind == 0) {
        if (text.isEmpty()) return;
        body = text.toUtf8();
        if (body.size() > MaxPeerPushBytes) return;
        contentType = "text/plain; charset=utf-8";
    } else if (kind == 1) {
        if (imageBytes.isEmpty() || imageBytes.size() > MaxPeerPushBytes) return;
        body = imageBytes;
        const QByteArray mime = QMimeDatabase().mimeTypeForData(body).name().toUtf8();
        contentType = mime.startsWith("image/") ? mime : QByteArray("image/png");
    } else if (kind == 2) {
        // 仅自动推送单个且不超过 20 MB 的文件，避免复制大文件夹时占满局域网带宽。
        if (filePaths.size() != 1) return;
        QFile file(filePaths.first());
        const QFileInfo info(file);
        if (!info.isFile() || info.size() <= 0 || info.size() > MaxPeerPushBytes || !file.open(QIODevice::ReadOnly))
            return;
        body = file.readAll();
        const QByteArray mime = QMimeDatabase().mimeTypeForFile(info).name().toUtf8();
        contentType = mime.isEmpty() ? QByteArray("application/octet-stream") : mime;
        encodedFileName = QUrl::toPercentEncoding(sanitizeFileName(info.fileName()));
    } else {
        return;
    }

    if (!network_) network_ = new QNetworkAccessManager(this);
    const QByteArray selfId = deviceId_.toUtf8();
    const QByteArray selfName = QUrl::toPercentEncoding(QSysInfo::machineHostName());
    for (const auto &peer : peers_) {
        if (peer.id == deviceId_ || peer.endpoint.isEmpty() || peer.token.isEmpty()) continue;
        QNetworkRequest req(QUrl(peer.endpoint + QStringLiteral("/api/send")));
        req.setTransferTimeout(5000);
        req.setHeader(QNetworkRequest::ContentTypeHeader, QString::fromLatin1(contentType));
        req.setRawHeader("Authorization", "Bearer " + peer.token.toUtf8());
        if (!selfId.isEmpty()) req.setRawHeader("X-Peer-Id", selfId);
        if (!selfName.isEmpty()) req.setRawHeader("X-Peer-Name", selfName);
        if (!encodedFileName.isEmpty()) req.setRawHeader("X-File-Name", encodedFileName);
        auto *reply = network_->post(req, body);
        connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    }
}

bool LanSyncService::isRunning() const {
    return server_ && server_->isListening();
}

int LanSyncService::port() const {
    return isRunning() ? static_cast<int>(server_->serverPort()) : 0;
}

QString LanSyncService::token() const {
    return token_;
}

QString LanSyncService::baseUrl() const {
    if (!isRunning()) return {};
    const QString ip = preferredLanAddress();
    if (ip.isEmpty()) return {};
    return QStringLiteral("http://%1:%2").arg(ip, QString::number(server_->serverPort()));
}

QString LanSyncService::webUrl() const {
    const QString base = baseUrl();
    if (base.isEmpty() || token_.isEmpty()) return {};
    return base + QStringLiteral("/?token=") + QString::fromLatin1(QUrl::toPercentEncoding(token_));
}

void LanSyncService::handleNewConnection() {
    while (server_ && server_->hasPendingConnections()) {
        auto *socket = server_->nextPendingConnection();
        if (!socket) continue;
        if (!isPrivateLanPeer(socket->peerAddress()) || activeConnections_ >= MaxConcurrentConnections) {
            socket->disconnectFromHost();
            socket->deleteLater();
            continue;
        }
        ++activeConnections_;
        auto state = std::make_shared<ConnectionState>();
        socket->setProperty("lanSyncState", QVariant::fromValue(reinterpret_cast<quintptr>(new std::shared_ptr<ConnectionState>(state))));
        auto *timeout = new QTimer(socket);
        timeout->setSingleShot(true);
        timeout->setInterval(ConnectionIdleTimeoutMs);
        connect(timeout, &QTimer::timeout, socket, &QTcpSocket::disconnectFromHost);
        timeout->start();
        connect(socket, &QTcpSocket::readyRead, this, [this, socket, timeout] {
            timeout->start();
            handleReadyRead(socket);
        });
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            if (activeConnections_ > 0) --activeConnections_;
            const auto ptr = socket->property("lanSyncState").value<quintptr>();
            if (ptr) delete reinterpret_cast<std::shared_ptr<ConnectionState> *>(ptr);
            socket->setProperty("lanSyncState", {});
            socket->deleteLater();
        });
    }
}

void LanSyncService::handleReadyRead(QTcpSocket *socket) {
    const auto ptr = socket->property("lanSyncState").value<quintptr>();
    if (!ptr) return;
    auto state = *reinterpret_cast<std::shared_ptr<ConnectionState> *>(ptr);
    if (!state || state->handled) return;

    state->buffer.append(socket->readAll());
    if (!state->headerParsed) {
        const qsizetype headerEnd = state->buffer.indexOf("\r\n\r\n");
        if (headerEnd < 0) {
            if (state->buffer.size() > MaxHeaderBytes) {
                state->handled = true;
                writeHttpResponse(socket, 431, "Request Header Fields Too Large", "text/plain; charset=utf-8", "Header too large");
            }
            return;
        }
        if (headerEnd > MaxHeaderBytes) {
            state->handled = true;
            writeHttpResponse(socket, 431, "Request Header Fields Too Large", "text/plain; charset=utf-8", "Header too large");
            return;
        }
        const QByteArray headerBlock = state->buffer.left(headerEnd);
        const QList<QByteArray> lines = headerBlock.split('\n');
        if (lines.isEmpty()) {
            state->handled = true;
            writeHttpResponse(socket, 400, "Bad Request", "text/plain; charset=utf-8", "Bad request");
            return;
        }
        const QList<QByteArray> requestLine = lines.first().trimmed().split(' ');
        if (requestLine.size() < 2) {
            state->handled = true;
            writeHttpResponse(socket, 400, "Bad Request", "text/plain; charset=utf-8", "Bad request");
            return;
        }
        state->method = requestLine.at(0).toUpper();
        state->target = requestLine.at(1);
        for (int i = 1; i < lines.size(); ++i) {
            const QByteArray line = lines.at(i).trimmed();
            const qsizetype colon = line.indexOf(':');
            if (colon <= 0) continue;
            state->headers.insert(line.left(colon).trimmed().toLower(), line.mid(colon + 1).trimmed());
        }
        if (state->headers.value("transfer-encoding").toLower().contains("chunked")) {
            state->chunked = true;
        } else if (state->headers.contains("content-length")) {
            bool ok = false;
            state->contentLength = state->headers.value("content-length").toLongLong(&ok);
            if (!ok || state->contentLength < 0 || state->contentLength > MaxBodyBytes) {
                state->handled = true;
                writeHttpResponse(socket, 413, "Payload Too Large", "text/plain; charset=utf-8", "Payload too large");
                return;
            }
        }
        state->bodyOffset = headerEnd + 4;
        state->headerParsed = true;
    }

    QByteArray body;
    if (state->chunked) {
        const QByteArray rawBody = state->buffer.mid(state->bodyOffset);
        if (rawBody.size() > MaxBodyBytes + 64 * 1024) {
            state->handled = true;
            writeHttpResponse(socket, 413, "Payload Too Large", "text/plain; charset=utf-8", "Payload too large");
            return;
        }
        bool complete = false;
        if (!decodeChunkedBody(rawBody, body, complete)) {
            state->handled = true;
            writeHttpResponse(socket, 400, "Bad Request", "text/plain; charset=utf-8", "Invalid chunked body");
            return;
        }
        if (!complete) return;
    } else {
        if (state->buffer.size() - state->bodyOffset < state->contentLength) return;
        body = state->buffer.mid(state->bodyOffset, static_cast<qsizetype>(state->contentLength));
    }

    state->handled = true;
    processRequest(socket, state->method, state->target, state->headers, body);
}

bool LanSyncService::isAuthorized(const QHash<QByteArray, QByteArray> &headers, const QString &queryToken) const {
    const QByteArray expected = token_.toUtf8();
    const QByteArray auth = headers.value("authorization");
    if (auth.startsWith("Bearer ") && constantTimeEquals(auth.mid(7).trimmed(), expected)) return true;
    if (!queryToken.isEmpty() && constantTimeEquals(queryToken.toUtf8(), expected)) return true;
    return false;
}

void LanSyncService::processRequest(QTcpSocket *socket, const QByteArray &method, const QByteArray &target,
                                    const QHash<QByteArray, QByteArray> &headers, const QByteArray &body) {
    const QUrl url(QString::fromUtf8(target));
    const QString path = url.path();
    const QUrlQuery query(url);
    if (!isAuthorized(headers, query.queryItemValue(QStringLiteral("token")))) {
        writeJson(socket, 401, "Unauthorized", {{QStringLiteral("error"), QStringLiteral("unauthorized")}});
        return;
    }

    if (method == "GET" && path == QStringLiteral("/")) {
        writeHttpResponse(socket, 200, "OK", "text/html; charset=utf-8",
                          renderMobileWebPage(token_, QSysInfo::machineHostName()));
        return;
    }

    if (method == "GET" && path == QStringLiteral("/api/ping")) {
        writeJson(socket, 200, "OK", {
            {QStringLiteral("ok"), true},
            {QStringLiteral("host"), QSysInfo::machineHostName()},
        });
        return;
    }

    if (method == "GET" && path == QStringLiteral("/api/history")) {
        const int rawLimit = query.queryItemValue(QStringLiteral("limit")).toInt();
        const int limit = rawLimit > 0 ? qBound(1, rawLimit, 50) : 20;
        const QString searchText = query.queryItemValue(QStringLiteral("q"), QUrl::FullyDecoded).trimmed();
        std::optional<HistoryCursor> cursor;
        if (query.hasQueryItem(QStringLiteral("cursorId")) && query.hasQueryItem(QStringLiteral("cursorUpdated"))) {
            bool idOk = false;
            bool updatedOk = false;
            HistoryCursor parsed;
            parsed.storageId = query.queryItemValue(QStringLiteral("cursorId")).toLongLong(&idOk);
            parsed.updatedAt = query.queryItemValue(QStringLiteral("cursorUpdated")).toLongLong(&updatedOk);
            parsed.pinned = query.queryItemValue(QStringLiteral("cursorPinned")) == QStringLiteral("1");
            if (idOk && updatedOk) cursor = parsed;
        }
        const auto page = HistoryStore(databasePath_).search(searchText, -1, cursor, limit, std::nullopt, true);
        QJsonArray items;
        for (const auto &item : page.items) {
            QJsonObject entry;
            entry.insert(QStringLiteral("id"), item.id);
            entry.insert(QStringLiteral("kind"), item.kind);
            entry.insert(QStringLiteral("preview"), item.preview);
            entry.insert(QStringLiteral("format"), item.formatLabel);
            entry.insert(QStringLiteral("note"), item.note);
            entry.insert(QStringLiteral("updatedAt"), item.updatedAt);
            if (item.kind == 2) {
                const auto raw = HistoryStore(databasePath_).content(item.id);
                QJsonArray names;
                for (const auto &val : QJsonDocument::fromJson(raw).array()) {
                    if (val.isString()) names.append(QFileInfo(val.toString()).fileName());
                }
                entry.insert(QStringLiteral("files"), names);
            }
            items.append(entry);
        }
        QJsonObject response{{QStringLiteral("items"), items}};
        if (page.next) {
            response.insert(QStringLiteral("next"), QJsonObject{
                {QStringLiteral("storageId"), page.next->storageId},
                {QStringLiteral("updatedAt"), page.next->updatedAt},
                {QStringLiteral("pinned"), page.next->pinned},
            });
        }
        writeJson(socket, 200, "OK", response);
        return;
    }

    if (method == "GET" && path == QStringLiteral("/api/latest")) {
        const auto page = HistoryStore(databasePath_).search({}, -1, std::nullopt, 1, std::nullopt, true);
        if (page.items.isEmpty()) {
            writeJson(socket, 404, "Not Found", {{QStringLiteral("error"), QStringLiteral("empty")}});
            return;
        }
        const auto &item = page.items.first();
        const bool rawMode = query.queryItemValue(QStringLiteral("raw")) == QStringLiteral("1")
            || headers.value("accept").contains("text/plain");
        const QByteArray content = HistoryStore(databasePath_).content(item.id);
        if (item.kind == 0) {
            const auto decoded = ClipboardContent::decodeTextContent(content);
            if (rawMode) {
                writeHttpResponse(socket, 200, "OK", "text/plain; charset=utf-8", decoded.text.toUtf8());
            } else {
                writeJson(socket, 200, "OK", {
                    {QStringLiteral("id"), item.id},
                    {QStringLiteral("kind"), 0},
                    {QStringLiteral("text"), decoded.text},
                    {QStringLiteral("updatedAt"), item.updatedAt},
                });
            }
            return;
        }
        if (item.kind == 1) {
            const auto decoded = ClipboardContent::decodeImageContent(content);
            if (rawMode) {
                const QByteArray mime = QMimeDatabase().mimeTypeForData(decoded.bytes).name().toUtf8();
                writeHttpResponse(socket, 200, "OK", mime.isEmpty() ? QByteArray("image/png") : mime, decoded.bytes);
            } else {
                writeJson(socket, 200, "OK", {
                    {QStringLiteral("id"), item.id},
                    {QStringLiteral("kind"), 1},
                    {QStringLiteral("imageUrl"), QStringLiteral("/api/item/%1/image").arg(item.id)},
                    {QStringLiteral("updatedAt"), item.updatedAt},
                });
            }
            return;
        }
        QJsonArray files;
        QStringList names;
        QStringList paths;
        for (const auto &val : QJsonDocument::fromJson(content).array()) {
            if (val.isString()) {
                const QString filePath = val.toString();
                paths.append(filePath);
                const QString name = QFileInfo(filePath).fileName();
                files.append(name);
                names.append(name);
            }
        }
        if (rawMode) {
            if (paths.size() == 1) {
                QFile file(paths.first());
                if (file.exists() && file.size() <= MaxBodyBytes && file.open(QIODevice::ReadOnly)) {
                    const QString fileName = sanitizeFileName(QFileInfo(file).fileName());
                    const QByteArray mime = QMimeDatabase().mimeTypeForFile(file.fileName()).name().toUtf8();
                    const QByteArray extra = "Content-Disposition: attachment; filename*=UTF-8''"
                        + QUrl::toPercentEncoding(fileName) + "\r\n";
                    writeHttpResponse(socket, 200, "OK",
                                      mime.isEmpty() ? QByteArray("application/octet-stream") : mime,
                                      file.readAll(), extra);
                    return;
                }
            }
            writeHttpResponse(socket, 200, "OK", "text/plain; charset=utf-8", names.join(QLatin1Char('\n')).toUtf8());
        } else {
            writeJson(socket, 200, "OK", {
                {QStringLiteral("id"), item.id},
                {QStringLiteral("kind"), 2},
                {QStringLiteral("files"), files},
                {QStringLiteral("updatedAt"), item.updatedAt},
            });
        }
        return;
    }

    if (method == "GET" && path.startsWith(QStringLiteral("/api/item/"))) {
        const QStringList segments = path.mid(10).split(QLatin1Char('/'), Qt::SkipEmptyParts);
        if (segments.size() < 2 || !isSafeRecordId(segments.at(0))) {
            writeJson(socket, 400, "Bad Request", {{QStringLiteral("error"), QStringLiteral("invalid_item")}});
            return;
        }
        const QString &id = segments.at(0);
        const QString &sub = segments.at(1);
        const HistoryStore store(databasePath_);
        if (store.isSensitive(id)) {
            writeJson(socket, 404, "Not Found", {{QStringLiteral("error"), QStringLiteral("not_found")}});
            return;
        }
        const QByteArray content = store.content(id);
        if (content.isEmpty()) {
            writeJson(socket, 404, "Not Found", {{QStringLiteral("error"), QStringLiteral("not_found")}});
            return;
        }
        if (sub == QStringLiteral("text")) {
            const auto decoded = ClipboardContent::decodeTextContent(content);
            writeHttpResponse(socket, 200, "OK", "text/plain; charset=utf-8", decoded.text.toUtf8());
            return;
        }
        if (sub == QStringLiteral("image")) {
            const auto decoded = ClipboardContent::decodeImageContent(content);
            if (decoded.bytes.isEmpty()) {
                writeJson(socket, 404, "Not Found", {{QStringLiteral("error"), QStringLiteral("not_image")}});
                return;
            }
            const auto mimeInfo = QMimeDatabase().mimeTypeForData(decoded.bytes);
            const QByteArray mime = mimeInfo.name().isEmpty() ? QByteArray("image/png") : mimeInfo.name().toUtf8();
            QByteArray extra;
            if (query.queryItemValue(QStringLiteral("download")) == QStringLiteral("1")) {
                const QString ext = mimeInfo.preferredSuffix().isEmpty() ? QStringLiteral("png") : mimeInfo.preferredSuffix();
                const QString fileName = QStringLiteral("PasteOrbit_%1.%2").arg(id.left(8), ext);
                extra = "Content-Disposition: attachment; filename=\"" + fileName.toLatin1() + "\"\r\n";
            }
            writeHttpResponse(socket, 200, "OK", mime, decoded.bytes, extra);
            return;
        }
        if (sub == QStringLiteral("file") && segments.size() == 3) {
            bool ok = false;
            const int index = segments.at(2).toInt(&ok);
            const auto paths = QJsonDocument::fromJson(content).array();
            if (!ok || index < 0 || index >= paths.size() || !paths.at(index).isString()) {
                writeJson(socket, 404, "Not Found", {{QStringLiteral("error"), QStringLiteral("not_found")}});
                return;
            }
            QFile file(paths.at(index).toString());
            if (!file.exists() || file.size() > MaxBodyBytes || !file.open(QIODevice::ReadOnly)) {
                writeJson(socket, 404, "Not Found", {{QStringLiteral("error"), QStringLiteral("file_unavailable")}});
                return;
            }
            const QString fileName = sanitizeFileName(QFileInfo(file).fileName());
            const QByteArray mime = QMimeDatabase().mimeTypeForFile(file.fileName()).name().toUtf8();
            const QByteArray extra = "Content-Disposition: attachment; filename*=UTF-8''"
                + QUrl::toPercentEncoding(fileName) + "\r\n";
            writeHttpResponse(socket, 200, "OK", mime.isEmpty() ? QByteArray("application/octet-stream") : mime,
                              file.readAll(), extra);
            return;
        }
    }

    if (method == "POST" && path == QStringLiteral("/api/pair")) {
        const auto doc = QJsonDocument::fromJson(body);
        if (!doc.isObject()) {
            writeJson(socket, 400, "Bad Request", {{QStringLiteral("error"), QStringLiteral("invalid_json")}});
            return;
        }
        const auto obj = doc.object();
        LanSyncPeer incoming;
        incoming.id = obj.value(QStringLiteral("id")).toString().trimmed();
        incoming.name = obj.value(QStringLiteral("name")).toString().trimmed();
        incoming.endpoint = obj.value(QStringLiteral("endpoint")).toString().trimmed();
        while (incoming.endpoint.endsWith(QLatin1Char('/'))) incoming.endpoint.chop(1);
        incoming.token = obj.value(QStringLiteral("token")).toString().trimmed();
        if (incoming.id.isEmpty() || incoming.id == deviceId_ || incoming.token.isEmpty()) {
            writeJson(socket, 400, "Bad Request", {{QStringLiteral("error"), QStringLiteral("invalid_peer")}});
            return;
        }
        // 若对端未填有效局域网地址，用当前 TCP 来源 IP 补全。
        const QUrl epUrl(incoming.endpoint);
        if (!epUrl.isValid() || epUrl.host().isEmpty()) {
            bool ok = false;
            const QString ip = QHostAddress(socket->peerAddress().toIPv4Address(&ok)).toString();
            if (!ok || ip.isEmpty()) {
                writeJson(socket, 400, "Bad Request", {{QStringLiteral("error"), QStringLiteral("invalid_endpoint")}});
                return;
            }
            incoming.endpoint = QStringLiteral("http://%1:%2").arg(ip, QString::number(48764));
        }
        if (incoming.name.isEmpty()) incoming.name = QUrl(incoming.endpoint).host();
        bool updated = false;
        for (auto &existing : peers_) {
            if (existing.id == incoming.id) {
                existing = incoming;
                updated = true;
                break;
            }
        }
        if (!updated) peers_.append(incoming);
        emit peerPaired(incoming);
        writeJson(socket, 200, "OK", {
            {QStringLiteral("ok"), true},
            {QStringLiteral("id"), deviceId_},
            {QStringLiteral("name"), QSysInfo::machineHostName()},
            {QStringLiteral("endpoint"), baseUrl()},
        });
        return;
    }

    if (method == "POST" && path == QStringLiteral("/api/send")) {
        const QByteArray contentType = headers.value("content-type");
        const QByteArray lowerType = contentType.toLower();
        const QString peerName = QUrl::fromPercentEncoding(headers.value("x-peer-name")).trimmed();
        const QString sourceApp = peerName.isEmpty()
            ? QStringLiteral("iPhone / LAN") : QStringLiteral("%1 (LAN)").arg(peerName);
        int savedCount = 0;

        if (lowerType.startsWith("multipart/form-data")) {
            QByteArray boundary;
            const qsizetype idx = lowerType.indexOf("boundary=");
            if (idx >= 0) {
                boundary = contentType.mid(idx + 9).trimmed();
                const qsizetype semi = boundary.indexOf(';');
                if (semi >= 0) boundary = boundary.left(semi).trimmed();
                if (boundary.startsWith('"') && boundary.endsWith('"') && boundary.size() >= 2)
                    boundary = boundary.mid(1, boundary.size() - 2);
            }
            const auto parts = parseMultipart(body, boundary);
            QList<MultipartPart> fileParts;
            for (const auto &part : parts) {
                if (!part.filename.isEmpty()) {
                    fileParts.append(part);
                } else if (part.name == QStringLiteral("text") || part.name == QStringLiteral("file")) {
                    QString text = QString::fromUtf8(part.data);
                    if (text.startsWith(QChar(0xFEFF))) text.remove(0, 1);
                    if (!text.isEmpty() && saveTextItem(text, sourceApp)) ++savedCount;
                }
            }
            const QString detectedMime = fileParts.size() == 1
                ? QMimeDatabase().mimeTypeForData(fileParts.first().data).name() : QString{};
            const bool singleImage = fileParts.size() == 1
                && (fileParts.first().contentType.toLower().startsWith("image/")
                    || detectedMime.startsWith(QStringLiteral("image/")));
            if (singleImage && saveImageItem(fileParts.first().data, detectedMime, sourceApp)) {
                ++savedCount;
            } else if (fileParts.size() == 1 && fileParts.first().filename.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive)) {
                QByteArray fileData = fileParts.first().data;
                normalizeZipUtf8Flags(fileData);
                QString unpackedText;
                QByteArray unpackedImage;
                QString unpackedMime;
                const int unpacked = tryUnpackSingleWeChatChatZip(fileData, unpackedText, unpackedImage, unpackedMime);
                if (unpacked == 1 && saveTextItem(unpackedText, sourceApp)) {
                    ++savedCount;
                } else if (unpacked == 2 && saveImageItem(unpackedImage, unpackedMime, sourceApp)) {
                    ++savedCount;
                } else {
                    const QString dirPath = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                        + QStringLiteral("/PasteOrbit/LanSync/")
                        + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"))
                        + QLatin1Char('_') + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
                    if (QDir().mkpath(dirPath)) {
                        const QString fullPath = QDir(dirPath).filePath(sanitizeFileName(fileParts.first().filename));
                        QFile out(fullPath);
                        if (out.open(QIODevice::WriteOnly) && out.write(fileData) == fileData.size()
                            && saveFilesItem({fullPath}, sourceApp)) {
                            ++savedCount;
                        }
                    }
                }
            } else if (!fileParts.isEmpty()) {
                const QString dirPath = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                    + QStringLiteral("/PasteOrbit/LanSync/")
                    + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"))
                    + QLatin1Char('_') + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
                if (QDir().mkpath(dirPath)) {
                    QStringList savedPaths;
                    for (int i = 0; i < fileParts.size(); ++i) {
                        const QString baseName = sanitizeFileName(fileParts.at(i).filename);
                        QString fullPath = QDir(dirPath).filePath(baseName);
                        if (QFileInfo::exists(fullPath))
                            fullPath = QDir(dirPath).filePath(QString::number(i + 1) + QLatin1Char('_') + baseName);
                        QFile out(fullPath);
                        QByteArray fileData = fileParts.at(i).data;
                        if (fullPath.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive))
                            normalizeZipUtf8Flags(fileData);
                        if (out.open(QIODevice::WriteOnly) && out.write(fileData) == fileData.size())
                            savedPaths.append(fullPath);
                    }
                    if (!savedPaths.isEmpty() && saveFilesItem(savedPaths, sourceApp)) ++savedCount;
                }
            }
        } else {
            const QByteArray baseMime = lowerType.split(';').first().trimmed();
            // 仅当未指定文件名且 JSON 对象明确包含 text 字段时按文本接口处理；普通 .json 文件走文件保存。
            if (baseMime == "application/json" && !headers.contains("x-file-name")) {
                const auto doc = QJsonDocument::fromJson(body);
                if (doc.isObject() && doc.object().value(QStringLiteral("text")).isString()) {
                    const QString text = doc.object().value(QStringLiteral("text")).toString();
                    if (!text.isEmpty() && saveTextItem(text, sourceApp)) ++savedCount;
                }
            }

            if (savedCount == 0) {
                const QMimeDatabase mimeDb;
                const auto dataMime = mimeDb.mimeTypeForData(body);
                const auto headerMime = baseMime.isEmpty() ? QMimeType{} : mimeDb.mimeTypeForName(QString::fromLatin1(baseMime));
                const bool isImage = baseMime.startsWith("image/")
                    || dataMime.name().startsWith(QStringLiteral("image/"));
                const bool isFileLikeText = baseMime == "text/rtf" || baseMime == "text/csv"
                    || baseMime == "text/xml" || baseMime == "text/vcard" || baseMime == "text/calendar";
                const bool isPlainTextMime = baseMime.isEmpty()
                    || (baseMime.startsWith("text/") && !isFileLikeText)
                    || baseMime == "application/x-www-form-urlencoded";
                const bool isBinaryData = body.contains('\0')
                    || (!dataMime.isDefault() && !dataMime.inherits(QStringLiteral("text/plain"))
                        && !dataMime.name().startsWith(QStringLiteral("text/")));
                const bool isFilePayload = headers.contains("x-file-name") || !isPlainTextMime || isBinaryData;

                // 图片优先按图片入库；若平台 Qt 无法解码（如 HEIC/WebP/RAW），自动降级保存为文件避免丢失。
                if (isImage) {
                    const QString imgMime = baseMime.startsWith("image/")
                        ? QString::fromLatin1(baseMime) : dataMime.name();
                    if (saveImageItem(body, imgMime, sourceApp)) ++savedCount;
                }
                if (savedCount == 0 && (isImage || isFilePayload) && !body.isEmpty()) {
                    QString rawName = QUrl::fromPercentEncoding(headers.value("x-file-name")).trimmed();
                    if (rawName.isEmpty()) {
                        const QString disp = QString::fromUtf8(headers.value("content-disposition"));
                        const auto mStar = QRegularExpression(QStringLiteral(R"RE(filename\*=(?:UTF-8''|utf-8'')([^;\r\n]+))RE")).match(disp);
                        const auto mPlain = QRegularExpression(QStringLiteral(R"RE(filename="([^"]+)")RE")).match(disp);
                        if (mStar.hasMatch()) rawName = QUrl::fromPercentEncoding(mStar.captured(1).toUtf8());
                        else if (mPlain.hasMatch()) rawName = mPlain.captured(1);
                    }
                    if (rawName.isEmpty()) {
                        QString ext = headerMime.isValid() ? headerMime.preferredSuffix() : QString{};
                        if (ext.isEmpty()) ext = dataMime.preferredSuffix();
                        if (ext.isEmpty()) ext = QStringLiteral("bin");
                        rawName = QStringLiteral("PasteOrbit_%1.%2")
                            .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss")), ext);
                    }
                    QByteArray fileData = body;
                    const bool isZip = rawName.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive)
                        || fileData.startsWith("PK\x03\x04");
                    if (isZip) {
                        normalizeZipUtf8Flags(fileData);
                        QString unpackedText;
                        QByteArray unpackedImage;
                        QString unpackedMime;
                        const int unpacked = tryUnpackSingleWeChatChatZip(fileData, unpackedText, unpackedImage, unpackedMime);
                        if (unpacked == 1 && saveTextItem(unpackedText, sourceApp)) {
                            ++savedCount;
                        } else if (unpacked == 2 && saveImageItem(unpackedImage, unpackedMime, sourceApp)) {
                            ++savedCount;
                        }
                    }
                    if (savedCount == 0) {
                        const QString dirPath = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                            + QStringLiteral("/PasteOrbit/LanSync/")
                            + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"))
                            + QLatin1Char('_') + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
                        if (QDir().mkpath(dirPath)) {
                            const QString fullPath = QDir(dirPath).filePath(sanitizeFileName(rawName));
                            QFile out(fullPath);
                            if (out.open(QIODevice::WriteOnly) && out.write(fileData) == fileData.size() && saveFilesItem({fullPath}, sourceApp))
                                ++savedCount;
                        }
                    }
                } else if (savedCount == 0) {
                    QString text = QString::fromUtf8(body);
                    if (text.startsWith(QChar(0xFEFF))) text.remove(0, 1);
                    if (!text.isEmpty() && saveTextItem(text, sourceApp)) ++savedCount;
                }
            }
        }

        if (savedCount > 0) {
            emit historyUpdated();
            writeJson(socket, 200, "OK", {{QStringLiteral("ok"), true}, {QStringLiteral("count"), savedCount}});
        } else {
            writeJson(socket, 400, "Bad Request", {{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("empty_or_invalid")}});
        }
        return;
    }

    writeJson(socket, 404, "Not Found", {{QStringLiteral("error"), QStringLiteral("not_found")}});
}

bool LanSyncService::saveTextItem(const QString &text, const QString &source) {
    if (text.isEmpty()) return false;
    ClipboardCapture capture;
    capture.kind = 0;
    capture.text = text;
    capture.searchText = text;
    capture.content = text.toUtf8();
    capture.sourceApplication = source.isEmpty() ? QStringLiteral("iPhone / LAN") : source;
    if (!HistoryStore(databasePath_).save(capture).isEmpty()) return false;
    emit clipboardReceived(0, text, {}, {});
    return true;
}

bool LanSyncService::saveImageItem(const QByteArray &bytes, const QString &, const QString &source) {
    if (bytes.isEmpty()) return false;
    QImage image;
    if (!image.loadFromData(bytes)) return false;
    QByteArray encoded = bytes;
    if (encoded.size() > 20 * 1024 * 1024) {
        QBuffer buffer(&encoded);
        encoded.clear();
        buffer.open(QIODevice::WriteOnly);
        if (!image.save(&buffer, "PNG")) return false;
    }
    QByteArray thumbnail;
    const QImage scaled = image.scaled(QSize(300, 92), Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QBuffer thumbBuffer(&thumbnail);
    thumbBuffer.open(QIODevice::WriteOnly);
    scaled.save(&thumbBuffer, "PNG");

    ClipboardCapture capture;
    capture.kind = 1;
    capture.searchText = QStringLiteral("%1 x %2").arg(image.width()).arg(image.height());
    capture.content = encoded;
    capture.thumbnail = thumbnail;
    capture.sourceApplication = source.isEmpty() ? QStringLiteral("iPhone / LAN") : source;
    if (!HistoryStore(databasePath_).save(capture).isEmpty()) return false;
    emit clipboardReceived(1, {}, image, {});
    return true;
}

bool LanSyncService::saveFilesItem(const QStringList &paths, const QString &source) {
    if (paths.isEmpty()) return false;
    QJsonArray array;
    QStringList names;
    for (const QString &path : paths) {
        array.append(path);
        names.append(QFileInfo(path).fileName());
    }
    ClipboardCapture capture;
    capture.kind = 2;
    capture.content = QJsonDocument(array).toJson(QJsonDocument::Compact);
    capture.searchText = names.join(QLatin1Char('\n'));
    capture.sourceApplication = source.isEmpty() ? QStringLiteral("iPhone / LAN") : source;
    if (!HistoryStore(databasePath_).save(capture).isEmpty()) return false;
    emit clipboardReceived(2, {}, {}, paths);
    return true;
}
