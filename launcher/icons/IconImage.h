// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QByteArray>
#include <QImage>
#include <QString>

namespace IconImage {
constexpr int Size = 96;
constexpr qint64 MaxBytes = 16 * 1024 * 1024;
constexpr int MaxDimension = 4096;
constexpr qint64 MaxPixels = 16 * 1024 * 1024;

struct Decoded {
    QImage image;
    QByteArray format;
    QString qtError;
    QString error;
};

QString signature(const QByteArray& data);
Decoded decode(const QByteArray& data);
QImage normalize(const QImage& image);
QImage readPng(const QString& path, QString* error = nullptr);
bool savePng(const QString& path, const QImage& image, QString* error = nullptr);
}  // namespace IconImage
