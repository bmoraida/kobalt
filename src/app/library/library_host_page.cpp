#include "library_host_page.h"
#include "support/strings.h"
#include "ui/controls/icons.h"
#include "ui/controls/paging.h"
#include "ui/controls/rows.h"
#include "ui/controls/text.h"
#include "ui/style/look.h"
#include <QPainter>

namespace kobalt::library {
namespace chrome = ui::metrics::chrome;

HostPage::HostPage(QWidget *parent) : ui::Panel(parent)
{
    setObjectName("libraryHostPage");
    back = new ui::CellButton(ui::ControlIcon::Back, this, chrome::backIcon);
    back->setObjectName("libraryHostBack");
    back->setRule(Qt::RightEdge);
    back->setAccessibleName(strings::get("library.back"));
    connect(back, &QPushButton::clicked, this, &HostPage::goBack);
    title = new ui::InterfaceLabel({}, this);
    title->setTextFormat(Qt::PlainText);
    ui::setTreeLook(title, ui::looks::brand(chrome::titleText).transparent());
    viewport = new QWidget(this);
    pager = new ui::PagerBar(this, "libraryHost");
    pager->onTurn(this, [this](int direction) { pageButton(direction); });
}

void HostPage::present(const QString &heading, const QVector<LibraryView::HostAction> &actions,
                       std::function<void()> onBack, bool keepPage)
{
    backAction = std::move(onBack);
    title->setText(heading);
    for (auto *row : rows) {
        row->hide();
        row->deleteLater();
    }
    rows.clear();
    for (const auto &action : actions) {
        auto *row = new ui::ListRow(viewport);
        row->setObjectName(action.name);
        row->setTitle(action.title);
        row->setDetail(action.detail);
        if (action.run) {
            row->setAccessory(ui::ListRow::Chevron{});
            connect(row, &QPushButton::clicked, this, action.run);
        } else {
            row->setAttribute(Qt::WA_TransparentForMouseEvents);
            row->setFocusPolicy(Qt::NoFocus);
        }
        rows.append(row);
    }
    if (!keepPage)
        page = 0;
    arrange();
}

void HostPage::goBack()
{
    const auto action = backAction;
    if (action)
        action();
    else
        hide();
}

void HostPage::pageButton(int direction)
{
    page = pager->turnTarget(direction);
    arrange();
}

void HostPage::resizeEvent(QResizeEvent *)
{
    arrange();
}

void HostPage::paintEvent(QPaintEvent *event)
{
    ui::Panel::paintEvent(event);
    QPainter painter(this);
    painter.fillRect(0, chrome::actionHeight - chrome::heavyRule, width(), chrome::heavyRule,
                     palette().color(QPalette::WindowText));
}

void HostPage::arrange()
{
    const int bar = chrome::actionHeight - chrome::heavyRule;
    back->setGeometry(0, 0, chrome::cellWidth, bar);
    title->setGeometry(chrome::cellWidth + chrome::inset, 0,
                       qMax(1, width() - chrome::cellWidth - 2 * chrome::inset), bar);
    const int rowHeight = ui::metrics::list::twoLines;
    const int body = height() - chrome::actionHeight;
    const bool paging = rows.size() * rowHeight > body;
    const int available = body - (paging ? int(chrome::actionHeight) : 0);
    const int perPage = qMax(1, available / rowHeight);
    const int pages = qMax(1, (int(rows.size()) + perPage - 1) / perPage);
    page = qBound(0, page, pages - 1);
    for (int i = 0; i < rows.size(); ++i) {
        const int slot = i - page * perPage;
        const bool visible = slot >= 0 && slot < perPage;
        rows[i]->setVisible(visible);
        if (visible)
            rows[i]->setGeometry(0, slot * rowHeight, width(), rowHeight);
    }
    viewport->setGeometry(0, chrome::actionHeight, width(), qMax(1, available));
    pager->setGeometry(0, height() - chrome::actionHeight, width(), chrome::actionHeight);
    pager->setPage(page, pages, {}, true);
    pager->setVisible(paging);
}
} // namespace kobalt::library
