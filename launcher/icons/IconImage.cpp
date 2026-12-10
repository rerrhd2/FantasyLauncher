// SPDX-License-Identifier: GPL-3.0-only
#include "IconImage.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QSaveFile>
#include <QSvgRenderer>
#include <avif/avif.h>
#include <webp/decode.h>
#include <webp/demux.h>
#include <memory>

namespace {
bool safeSize(qint64 width, qint64 height)
{
    return width > 0 && height > 0 && width <= IconImage::MaxDimension && height <= IconImage::MaxDimension &&
           width * height <= IconImage::MaxPixels;
}

QImage decodeWebp(const QByteArray& data, QString& error)
{
    const auto* bytes = reinterpret_cast<const uint8_t*>(data.constData());
    WebPBitstreamFeatures features{};
    auto status = WebPGetFeatures(bytes, static_cast<size_t>(data.size()), &features);
    if (status != VP8_STATUS_OK || !safeSize(features.width, features.height)) {
        error = QString("WebPGetFeatures: status=%1, size=%2x%3").arg(status).arg(features.width).arg(features.height);
        return {};
    }
    if (features.has_animation) {
        WebPAnimDecoderOptions options{};
        if (!WebPAnimDecoderOptionsInit(&options)) {
            error = "WebP animation decoder ABI mismatch";
            return {};
        }
        options.color_mode = MODE_RGBA;
        options.use_threads = 0;
        WebPData source{ bytes, static_cast<size_t>(data.size()) };
        std::unique_ptr<WebPAnimDecoder, decltype(&WebPAnimDecoderDelete)> decoder(WebPAnimDecoderNew(&source, &options),
                                                                               WebPAnimDecoderDelete);
        WebPAnimInfo info{};
        uint8_t* frame = nullptr;
        int timestamp = 0;
        if (!decoder || !WebPAnimDecoderGetInfo(decoder.get(), &info) || !safeSize(info.canvas_width, info.canvas_height) ||
            !WebPAnimDecoderGetNext(decoder.get(), &frame, &timestamp)) {
            error = "WebPAnimDecoder: cannot decode first composited frame";
            return {};
        }
        // The animation decoder owns its canvas. Copy before it is destroyed.
        return QImage(frame, static_cast<int>(info.canvas_width), static_cast<int>(info.canvas_height), QImage::Format_RGBA8888).copy();
    }
    QImage image(features.width, features.height, QImage::Format_RGBA8888);
    if (image.isNull() || !WebPDecodeRGBAInto(bytes, static_cast<size_t>(data.size()), image.bits(),
                                            static_cast<size_t>(image.sizeInBytes()), static_cast<int>(image.bytesPerLine()))) {
        error = "WebPDecodeRGBAInto: cannot decode image";
        return {};
    }
    return image;
}

QImage decodeAvif(const QByteArray& data, QString& error)
{
    std::unique_ptr<avifDecoder, decltype(&avifDecoderDestroy)> decoder(avifDecoderCreate(), avifDecoderDestroy);
    if (!decoder) {
        error = "avifDecoderCreate: allocation failed";
        return {};
    }
    decoder->maxThreads = 1;
    decoder->imageDimensionLimit = IconImage::MaxDimension;
    decoder->imageSizeLimit = static_cast<uint32_t>(IconImage::MaxPixels);
    auto status = avifDecoderSetIOMemory(decoder.get(), reinterpret_cast<const uint8_t*>(data.constData()),
                                       static_cast<size_t>(data.size()));
    if (status == AVIF_RESULT_OK) {
        status = avifDecoderParse(decoder.get());
    }
    if (status == AVIF_RESULT_OK) {
        status = avifDecoderNextImage(decoder.get());  // Never iterate animation frames for an icon.
    }
    if (status != AVIF_RESULT_OK || !safeSize(decoder->image->width, decoder->image->height)) {
        error = QString("libavif: %1 (%2)").arg(QString::fromLatin1(avifResultToString(status)),
                                               QString::fromUtf8(decoder->diag.error));
        return {};
    }
    QImage image(static_cast<int>(decoder->image->width), static_cast<int>(decoder->image->height), QImage::Format_RGBA8888);
    if (image.isNull()) {
        error = "libavif: image allocation failed";
        return {};
    }
    avifRGBImage rgb{};
    avifRGBImageSetDefaults(&rgb, decoder->image);
    rgb.depth = 8;
    rgb.format = AVIF_RGB_FORMAT_RGBA;
    rgb.pixels = image.bits();
    rgb.rowBytes = static_cast<uint32_t>(image.bytesPerLine());
    status = avifImageYUVToRGB(decoder->image, &rgb);
    if (status != AVIF_RESULT_OK) {
        error = QString("avifImageYUVToRGB: %1").arg(QString::fromLatin1(avifResultToString(status)));
        return {};
    }
    return image;
}
}  // namespace

QString IconImage::signature(const QByteArray& data)
{
    if (data.startsWith(QByteArray::fromHex("89504e470d0a1a0a")))
        return "PNG";
    if (data.startsWith(QByteArray::fromHex("ffd8ff")))
        return "JPEG";
    if (data.startsWith("GIF87a") || data.startsWith("GIF89a"))
        return "GIF";
    if (data.startsWith("BM"))
        return "BMP";
    if (data.startsWith("RIFF") && data.mid(8, 4) == "WEBP")
        return "WebP";
    avifROData source{ reinterpret_cast<const uint8_t*>(data.constData()), static_cast<size_t>(data.size()) };
    if (avifPeekCompatibleFileType(&source))
        return "AVIF";
    if (data.left(4096).contains("<svg"))
        return "SVG";
    return "unknown";
}

IconImage::Decoded IconImage::decode(const QByteArray& data)
{
    Decoded result;
    if (data.isEmpty() || data.size() > MaxBytes) {
        result.error = "Empty image or encoded image exceeds 16 MiB";
        return result;
    }
    QBuffer buffer;
    buffer.setData(data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setDecideFormatFromContent(true);
    reader.setAutoTransform(true);
    result.format = reader.format();
    auto size = reader.size();
    if (size.isValid() && !safeSize(size.width(), size.height())) {
        result.error = QString("Image dimensions exceed icon safety limit: %1x%2").arg(size.width()).arg(size.height());
        result.qtError = reader.errorString();
        return result;
    }
    // Qt is the primary decoder, keeping the working PNG/JPEG/GIF/BMP path.
    result.image = reader.read();
    result.qtError = reader.errorString();
    if (result.image.isNull()) {
        const auto type = signature(data);
        if (type == "WebP") {
            result.image = decodeWebp(data, result.error);
            result.format = "webp/libwebp";
        } else if (type == "AVIF") {
            result.image = decodeAvif(data, result.error);
            result.format = "avif/libavif";
        } else if (type == "SVG") {
            QSvgRenderer renderer;
            renderer.setAnimationEnabled(false);
            if (renderer.load(data)) {
                auto target = renderer.defaultSize();
                if (!target.isValid())
                    target = QSize(Size, Size);
                target.scale(Size, Size, Qt::KeepAspectRatio);
                result.image = QImage(target, QImage::Format_RGBA8888);
                result.image.fill(Qt::transparent);
                QPainter painter(&result.image);
                renderer.render(&painter);
                result.format = "svg/QSvgRenderer";
            } else {
                result.error = "QSvgRenderer: invalid SVG";
            }
        }
    }
    if (result.image.isNull() && result.error.isEmpty())
        result.error = result.qtError;
    if (!result.image.isNull() && !safeSize(result.image.width(), result.image.height())) {
        result.image = {};
        result.error = "Decoded image exceeds icon safety limit";
    }
    result.image = normalize(result.image);
    return result;
}

QImage IconImage::normalize(const QImage& image)
{
    if (image.isNull())
        return {};
    auto scaled = image.convertToFormat(QImage::Format_RGBA8888).scaled(Size, Size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QImage normalized(Size, Size, QImage::Format_RGBA8888);
    normalized.fill(Qt::transparent);
    QPainter painter(&normalized);
    painter.drawImage((Size - scaled.width()) / 2, (Size - scaled.height()) / 2, scaled);
    return normalized;
}

QImage IconImage::readPng(const QString& path, QString* error)
{
    if (QFileInfo(path).size() > MaxBytes) {
        if (error)
            *error = "Cached icon exceeds 16 MiB";
        return {};
    }
    QImageReader reader(path);
    reader.setDecideFormatFromContent(true);
    if (reader.format() != "png" || reader.size() != QSize(Size, Size)) {
        if (error)
            *error = QString("Not a normalized 96x96 PNG: %1").arg(reader.errorString());
        return {};
    }
    auto image = reader.read();
    if (error)
        *error = image.isNull() ? reader.errorString() : QString();
    return image.convertToFormat(QImage::Format_RGBA8888);
}

bool IconImage::savePng(const QString& path, const QImage& image, QString* error)
{
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    if (image.isNull() || !normalize(image).save(&buffer, "PNG")) {
        if (error)
            *error = "Cannot encode normalized icon as PNG";
        return false;
    }
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        if (error)
            *error = "Cannot create icon cache directory";
        return false;
    }
    QSaveFile output(path);
    output.setDirectWriteFallback(false);
    if (!output.open(QIODevice::WriteOnly) || output.write(png) != png.size() || !output.commit()) {
        if (error)
            *error = output.errorString();
        return false;
    }
    // Validate the actual on-disk file, not just the decoded source.
    if (readPng(path, error).isNull()) {
        QFile::remove(path);
        return false;
    }
    return true;
}
