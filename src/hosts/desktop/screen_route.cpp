#include "screen_route.h"
#include "window.h"
#include <QAbstractButton>
#include <QApplication>
#include <QDebug>
#include <QTextStream>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QPointer>

namespace kobalt::desktop {
namespace {
void follow(Window &window, QPointer<QWidget> root, QStringList steps, const ScreenReady &ready)
{
    auto *timer = new QTimer(&window);
    QElapsedTimer elapsed;
    elapsed.start();
    QObject::connect(timer, &QTimer::timeout, timer, [=]() mutable {
        if (!root) {
            timer->stop();
            QTextStream(stderr) << "Screen closed before reaching: " << steps.first() << Qt::endl;
            ready(nullptr);
            return;
        }
        const auto name = steps.first();
        auto matches = root->findChildren<QWidget *>(name);
        if (root->objectName() == name)
            matches.prepend(root);
        for (auto *widget : matches) {
            if (!widget->isVisible() || (steps.size() > 1 && !widget->isEnabled()))
                continue;
            if (steps.size() == 1) {
                timer->stop();
                timer->deleteLater();
                ready(root);
                qInfo().noquote() << "Opened screen:" << name;
                return;
            }
            steps.removeFirst();
            elapsed.restart();
            if (auto *button = qobject_cast<QAbstractButton *>(widget)) {
                button->click();
            } else {
                QPointer<QWidget> target(widget);
                const auto point = widget->rect().center();
                const auto global = widget->mapToGlobal(point);
                QMouseEvent press(QEvent::MouseButtonPress, point, global, Qt::LeftButton,
                                  Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(widget, &press);
                if (target) {
                    QMouseEvent release(QEvent::MouseButtonRelease, point, global, Qt::LeftButton,
                                        Qt::NoButton, Qt::NoModifier);
                    QApplication::sendEvent(target, &release);
                }
            }
            return;
        }
        if (elapsed.hasExpired(10000)) {
            timer->stop();
            QTextStream(stderr) << "Could not reach screen widget: " << name << Qt::endl;
            ready(nullptr);
        }
    });
    timer->start(50);
}
} // namespace

void openScreen(Window &window, QStringList route, const QString &book, const ScreenReady &ready)
{
    if (route.takeFirst() == "library") {
        follow(window, window.libraryWidget(), route, ready);
        return;
    }
    const auto failure = QObject::connect(
            &window, &Window::bookFailed, &window,
            [ready](const QString &error) {
                QTextStream(stderr) << "Could not open screen route book: " << error << Qt::endl;
                ready(nullptr);
            },
            Qt::SingleShotConnection);
    QObject::connect(
            &window, &Window::bookOpened, &window,
            [&window, route, failure, ready] {
                QObject::disconnect(failure);
                follow(window, window.readerWindow(), route, ready);
            },
            Qt::SingleShotConnection);
    QTimer::singleShot(0, &window, [&window, book] {
        window.openBook(book.isEmpty() ? QStringLiteral(KOBALT_PREVIEW_BOOK) : book);
    });
}
} // namespace kobalt::desktop
