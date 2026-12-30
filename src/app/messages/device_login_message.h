#pragma once
#include "support/strings.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/style/scale.h"
#include <lunasvg.h>
#include <QPainter>

namespace kobalt {
// The Storyteller sign-in code: the server's QR code above the address and
// code to enter by hand. The caller shows it and handles Cancel and dismissal.
inline ui::NoticeModal *deviceLoginMessage(QWidget *parent, const QString &url, const QString &code,
                                           const QByteArray &svg)
{
    auto *dialog = new ui::NoticeModal(parent,
                                       { strings::get("storyteller.qr_instructions").arg(url, code),
                                         strings::get("storyteller.qr_title"),
                                         {} },
                                       { strings::get("common.cancel"), "storytellerQrCancel" });
    dialog->setObjectName("storytellerQrDialog");
    dialog->descriptionLabel()->setTextFormat(Qt::PlainText);
    const auto document = svg.isEmpty()
            ? nullptr
            : lunasvg::Document::loadFromData(svg.constData(), size_t(svg.size()));
    if (!document)
        return dialog;
    const int side = qMin(ui::px(260), parent->height() / 3);
    auto bitmap = document->renderToBitmap(side, side, 0xffffffff);
    if (!bitmap.data())
        return dialog;
    const QImage image(bitmap.data(), bitmap.width(), bitmap.height(), bitmap.stride(),
                       QImage::Format_ARGB32_Premultiplied);
    const int margin = ui::px(16);
    QImage padded(image.width() + 2 * margin, image.height() + 2 * margin, QImage::Format_RGB32);
    padded.fill(Qt::white);
    {
        QPainter painter(&padded);
        painter.drawImage(margin, margin, image);
    }
    dialog->card()->image(padded);
    return dialog;
}
} // namespace kobalt
