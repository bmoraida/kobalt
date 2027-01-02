#pragma once
#include <QStringList>
#include <functional>

class QWidget;

namespace kobalt::desktop {
class Window;
using ScreenReady = std::function<void(QWidget *)>;
void openScreen(Window &window, QStringList route, const QString &book, const ScreenReady &ready);
} // namespace kobalt::desktop
