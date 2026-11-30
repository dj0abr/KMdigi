// SPDX-License-Identifier: GPL-3.0-or-later
// File assembly and text formatting adapted from hs-stv/src/receive/bulletin_receiver.cpp.
#include "bulletin.hpp"
#include "beacon_text.hpp"
#include "bulletin_zip.hpp"

#include <QCryptographicHash>
#include <QRegularExpression>
#include <QStringList>
#include <libxml/HTMLparser.h>

#include <algorithm>
#include <memory>
#include <stdexcept>

namespace kmmmbake::detail {
namespace {

bool isTag(const xmlNode* node, const char* name)
{
    return xmlStrEqual(node->name, reinterpret_cast<const xmlChar*>(name));
}

void appendHtmlText(const xmlNode* node, QString& text)
{
    for (; node; node = node->next) {
        if (node->type == XML_TEXT_NODE || node->type == XML_CDATA_SECTION_NODE) {
            text += QString::fromUtf8(reinterpret_cast<const char*>(node->content));
            continue;
        }
        if (node->type != XML_ELEMENT_NODE || isTag(node, "head") ||
            isTag(node, "script") || isTag(node, "style")) {
            continue;
        }

        const bool block = isTag(node, "p") || isTag(node, "div") || isTag(node, "li") ||
                           isTag(node, "pre") || isTag(node, "tr") || isTag(node, "blockquote") ||
                           (node->name[0] == 'h' && node->name[1] >= '1' &&
                            node->name[1] <= '6' && node->name[2] == 0);
        if (block && !text.isEmpty() && !text.endsWith('\n')) {
            text += '\n';
        }
        const auto start = text.size();
        appendHtmlText(node->children, text);
        if (isTag(node, "a")) {
            xmlChar* value = xmlGetProp(node, BAD_CAST "href");
            const auto href = QString::fromUtf8(reinterpret_cast<const char*>(value));
            xmlFree(value);
            if ((href.startsWith("https://") || href.startsWith("http://")) &&
                !text.mid(start).contains(href)) {
                text += " (" + href + ")";
            }
        }
        if (isTag(node, "br") || isTag(node, "hr") || (block && !text.endsWith('\n'))) {
            text += '\n';
        }
    }
}

QString bulletinText(QString text, const QString& filename)
{
    text.replace("\r\n", "\n");
    text.replace('\r', '\n');

    static const QRegularExpression metadata("^~[A-Za-z]:\\d+:([^~\\n]*)~\\n");
    const auto match = metadata.match(text);
    const auto title = match.hasMatch() ? match.captured(1).trimmed() : QString();
    if (match.hasMatch()) {
        text.remove(0, match.capturedLength());
    }

    static const QRegularExpression htmlTag("</?[A-Za-z][^>]*>");
    if (text.contains(htmlTag)) {
        // Parse text in memory without an application object or external resources.
        const auto utf8 = text.toUtf8();
        const std::unique_ptr<xmlDoc, decltype(&xmlFreeDoc)> document(
            htmlReadMemory(utf8.constData(), static_cast<int>(utf8.size()), nullptr, "UTF-8",
                           HTML_PARSE_NONET | HTML_PARSE_NOERROR | HTML_PARSE_NOWARNING), xmlFreeDoc);
        if (!document) {
            throw std::runtime_error("Bulletin-HTML konnte nicht gelesen werden");
        }
        text.clear();
        appendHtmlText(xmlDocGetRootElement(document.get()), text);
    }

    auto lines = text.split('\n');
    for (auto& line : lines) {
        while (!line.isEmpty() && line.back().isSpace()) {
            line.chop(1);
        }
    }
    text = lines.join('\n').trimmed();
    static const QRegularExpression emptyLines("\\n{3,}");
    text.replace(emptyLines, "\n\n");
    return (title.isEmpty() ? filename.simplified() : title) + '\n' + text;
}

} // namespace

QString BulletinAssembler::accept(const ReceivedFrame& frame)
{
    if (frame.type < 2 || frame.type > 5 || frame.status > 3 || frame.counter > 1023) {
        return {};
    }
    constexpr unsigned headerBytes = 55;
    constexpr unsigned payloadBytes = Payload{}.size();
    if (frame.status == 0 || frame.status == 3) {
        active_.clear();
        QByteArray name(reinterpret_cast<const char*>(frame.payload.data()), 50);
        const auto nul = name.indexOf('\0');
        if (nul >= 0) {
            name.truncate(nul);
        }
        auto filename = decodeBeaconText(name);
        filename.replace('\\', '/');
        filename = filename.section('/', -1);
        if (frame.type == 2 || !filename.endsWith(".blt", Qt::CaseInsensitive)) {
            return {};
        }

        const auto& p = frame.payload;
        const unsigned size = (unsigned(p[52]) << 16) | (unsigned(p[53]) << 8) | p[54];
        const unsigned expected = (size + headerBytes + payloadBytes - 1) / payloadBytes;
        if (!size || expected > 1024 || (frame.status == 0 && frame.counter != 0) ||
            (frame.status == 3 && expected != 1)) {
            return {};
        }

        QByteArray key(reinterpret_cast<const char*>(p.data()), headerBytes);
        key.append(char(frame.type));
        if (!partials_.count(key)) {
            if (partials_.size() >= 32) {
                const auto oldest = std::min_element(partials_.begin(), partials_.end(),
                    [](const auto& a, const auto& b) { return a.second.used < b.second.used; });
                partials_.erase(oldest);
            }
            Transfer transfer;
            transfer.filename = std::move(filename);
            transfer.kind = frame.type;
            transfer.fileId = (unsigned(p[50]) << 8) | p[51];
            transfer.size = size;
            transfer.blocks.resize(expected);
            partials_.emplace(key, std::move(transfer));
        }
        active_ = key;
    }
    if (active_.isEmpty()) {
        return {};
    }
    auto& transfer = partials_.at(active_);
    const unsigned index = frame.status == 3 ? 0 : frame.counter;
    if (frame.type != transfer.kind || index >= transfer.blocks.size() ||
        (frame.status == 2 && index != transfer.blocks.size() - 1)) {
        return {};
    }
    transfer.used = ++clock_;
    if (!transfer.blocks[index]) {
        ++transfer.received;
    }
    transfer.blocks[index] = frame.payload;
    if (transfer.received != transfer.blocks.size()) {
        return {};
    }

    QByteArray zip;
    zip.reserve(int(transfer.size + payloadBytes));
    for (unsigned n = 0; n < transfer.blocks.size(); ++n) {
        const auto& block = *transfer.blocks[n];
        const unsigned offset = n == 0 ? headerBytes : 0;
        zip.append(reinterpret_cast<const char*>(block.data() + offset), payloadBytes - offset);
    }
    zip.truncate(int(transfer.size));
    if (crc16(reinterpret_cast<const std::uint8_t*>(zip.constData()), zip.size()) != transfer.fileId) {
        for (unsigned n = 1; n < transfer.blocks.size(); ++n) {
            transfer.blocks[n].reset();
        }
        transfer.received = 1;
        return {};
    }

    const auto filename = transfer.filename;
    partials_.erase(active_);
    active_.clear();
    const auto bytes = readBulletinZip(zip);
    const auto key = filename.toUtf8() + '\0' + QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    if (std::find(delivered_.begin(), delivered_.end(), key) != delivered_.end()) {
        return {};
    }
    auto text = bulletinText(decodeBeaconText(bytes), filename);
    delivered_.push_back(key);
    if (delivered_.size() > 256) {
        delivered_.pop_front();
    }
    return text;
}

} // namespace kmmmbake::detail
