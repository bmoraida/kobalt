#include "library_host_page.h"
#include "book_pages.h"
#include "library/book_metadata.h"
#include "support/strings.h"
#include "ui/controls/icons.h"
#include "ui/controls/paging.h"
#include "ui/controls/rows/list_row.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include <QPainter>
#include <QTextDocument>
#include <QTextDocumentFragment>
#include <QTextLayout>
#include <QtMath>

namespace kobalt::library {
namespace chrome = ui::metrics::chrome;

// The cover beside the title and author, with the description below. The
// description flows over as many pages as it needs; the cover stays on the first.
class BookSheet final : public QWidget
{
public:
    explicit BookSheet(QWidget *parent) : QWidget(parent) { }

    void setBook(const LibraryView::HostBook &value)
    {
        book = value;
        // Some catalogs send markup in their descriptions.
        if (Qt::mightBeRichText(book.description))
            book.description = QTextDocumentFragment::fromHtml(book.description).toPlainText();
        update();
    }

    int pageCount()
    {
        flow(nullptr, -1);
        return pages;
    }

    void showPage(int value)
    {
        current = value;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setPen(palette().color(QPalette::WindowText));
        flow(&painter, current);
    }

private:
    // Lays the sheet out, painting `page` when there is a painter.
    void flow(QPainter *painter, int page)
    {
        const int inset = chrome::inset;
        const int width = qMax(1, this->width() - 2 * inset);
        int y = inset, at = 0;
        const auto place = [&](const QString &text, const QFont &font, int x, int lineWidth) {
            QTextLayout layout(QString(text).replace(QLatin1Char('\n'), QChar::LineSeparator), font,
                               this);
            QTextOption option;
            option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
            layout.setTextOption(option);
            layout.beginLayout();
            for (auto line = layout.createLine(); line.isValid(); line = layout.createLine()) {
                line.setLineWidth(lineWidth);
                const int height = qMax(1, qCeil(line.height()));
                if (y + height > this->height() - inset && y > inset) {
                    ++at;
                    y = inset;
                }
                if (painter && at == page)
                    line.draw(painter, QPointF(x, y));
                y += height;
            }
            layout.endLayout();
        };
        int textLeft = inset, coverBottom = 0;
        if (!book.cover.isNull()) {
            const QSize size =
                    book.cover.size().scaled(width / 3, this->height() / 2, Qt::KeepAspectRatio);
            if (painter && page == 0) {
                painter->setRenderHint(QPainter::SmoothPixmapTransform);
                painter->drawImage(QRect(QPoint(inset, inset), size), book.cover);
            }
            textLeft += size.width() + inset;
            coverBottom = inset + size.height();
        }
        const int beside = qMax(1, this->width() - inset - textLeft);
        place(book.title, ui::interfaceFont(chrome::titleText), textLeft, beside);
        place(book.author, ui::interfaceFont(chrome::descriptionText), textLeft, beside);
        if (at == 0)
            y = qMax(y, coverBottom);
        y += inset;
        place(book.description, ui::interfaceFont(chrome::descriptionText), inset, width);
        pages = at + 1;
    }

    LibraryView::HostBook book;
    int current = 0, pages = 1;
};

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
    sheet = new BookSheet(this);
    sheet->setObjectName("libraryBookSheet");
    sheet->hide();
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
    if (!keepPage || showingBook)
        page = 0;
    showingBook = false;
    showingGrid = false;
    arrange();
}

Book HostPage::gridBook(int index) const
{
    Book book;
    book.key = QString::number(index);
    book.title = gridData.books.value(index).title;
    book.author = gridData.books.value(index).author;
    book.cover = QStringLiteral("host:%1:%2").arg(gridListing).arg(index);
    return book;
}

void HostPage::presentGrid(const QString &heading, const QVector<LibraryView::HostAction> &actions,
                           const LibraryView::HostGrid &books, CoverSize size,
                           std::function<void()> onBack, bool keepPage)
{
    const bool keep = keepPage && showingGrid;
    present(heading, actions, std::move(onBack), false);
    if (!grid) {
        // These covers arrive from the host, so no cover file is ever read.
        grid = new BookPages([](const QString &) { return QString(); }, this);
        grid->setObjectName("libraryHostGrid");
        const auto open = [this](const QString &key) {
            const auto action = gridData.open;
            if (action)
                action(key.toInt());
        };
        grid->openRequested = open;
        grid->holdRequested = open;
        grid->turnRequested = [this](int direction) { pageButton(direction); };
    }
    if (!keep) {
        ++gridListing;
        grid->clearCovers();
        coversAsked.clear();
    }
    gridData = books;
    QVector<Book> list;
    list.reserve(gridData.books.size());
    for (int i = 0; i < gridData.books.size(); ++i)
        list.append(gridBook(i));
    grid->showBooks(list, size, keep);
    showingGrid = true;
    arrange();
}

void HostPage::setGridCover(int index, const QImage &cover)
{
    if (!grid || !showingGrid || index < 0 || index >= gridData.books.size() || cover.isNull())
        return;
    // The Library's own thumbnails have this size, which bounds the cache.
    grid->cacheCover(
            gridBook(index),
            cover.width() > coverSize.width() || cover.height() > coverSize.height()
                    ? cover.scaled(coverSize, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                    : cover);
    if (grid->visibleKeys().contains(QString::number(index)))
        grid->update();
}

QImage HostPage::gridCover(int index) const
{
    return grid && index >= 0 && index < gridData.books.size()
            ? grid->cachedCover(gridBook(index), false)
            : QImage();
}

void HostPage::presentBook(const QString &heading, const LibraryView::HostBook &book,
                           const LibraryView::HostAction &action, std::function<void()> onBack,
                           bool keepPage)
{
    const bool keep = keepPage && showingBook;
    const int kept = page;
    present(heading, { action }, std::move(onBack), false);
    showingBook = true;
    page = keep ? kept : 0;
    sheet->setBook(book);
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
    if (showingGrid) {
        if (pager->isHidden())
            return;
        grid->setPage(pager->turnTarget(direction));
        arrange();
        return;
    }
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
    sheet->setVisible(showingBook);
    viewport->setVisible(true);
    if (grid)
        grid->setVisible(showingGrid);
    if (showingGrid) {
        arrangeGrid();
        return;
    }
    if (showingBook) {
        arrangeBook();
        return;
    }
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

void HostPage::arrangeBook()
{
    const int rowHeight = ui::metrics::list::twoLines;
    const int body = qMax(1, height() - chrome::actionHeight - rowHeight);
    sheet->setGeometry(0, chrome::actionHeight, width(), body);
    int pages = sheet->pageCount();
    const bool paging = pages > 1;
    if (paging) {
        sheet->resize(width(), qMax(1, body - int(chrome::actionHeight)));
        pages = sheet->pageCount();
    }
    page = qBound(0, page, pages - 1);
    sheet->showPage(page);
    const int bottom = paging ? int(chrome::actionHeight) : 0;
    viewport->setGeometry(0, height() - bottom - rowHeight, width(), rowHeight);
    for (auto *row : rows) {
        row->setGeometry(0, 0, width(), rowHeight);
        row->show();
    }
    pager->setGeometry(0, height() - chrome::actionHeight, width(), chrome::actionHeight);
    pager->setPage(page, pages, {}, true);
    pager->setVisible(paging);
}

void HostPage::arrangeGrid()
{
    const int rowHeight = ui::metrics::list::twoLines;
    const int rowsHeight = int(rows.size()) * rowHeight;
    viewport->setGeometry(0, chrome::actionHeight, width(), qMax(1, rowsHeight));
    viewport->setVisible(!rows.isEmpty());
    for (int i = 0; i < rows.size(); ++i) {
        rows[i]->setGeometry(0, i * rowHeight, width(), rowHeight);
        rows[i]->show();
    }
    const int top = chrome::actionHeight + rowsHeight;
    const int body = qMax(1, height() - top);
    grid->setGeometry(0, top, width(), body);
    grid->invalidateLayout();
    int pages = grid->pageCount();
    const bool paging = pages > 1;
    if (paging) {
        grid->setGeometry(0, top, width(), qMax(1, body - int(chrome::actionHeight)));
        grid->invalidateLayout();
        pages = grid->pageCount();
    }
    pager->setGeometry(0, height() - chrome::actionHeight, width(), chrome::actionHeight);
    pager->setPage(grid->currentPage(), pages, {}, true);
    pager->setVisible(paging);
    grid->update();
    // Ask once for each page of each listing. A cover that fails stays plain.
    const auto asked = QStringLiteral("%1:%2:%3:%4x%5")
                               .arg(gridListing)
                               .arg(grid->currentPage())
                               .arg(gridData.books.size())
                               .arg(width())
                               .arg(height());
    if (asked == coversAsked)
        return;
    coversAsked = asked;
    QVector<int> missing;
    for (const auto &key : grid->visibleKeys())
        if (grid->cachedCover(gridBook(key.toInt()), false).isNull())
            missing.append(key.toInt());
    const auto wanted = gridData.coversWanted;
    const auto last = gridData.lastPageShown;
    const bool atEnd = grid->currentPage() >= pages - 1;
    if (!missing.isEmpty() && wanted)
        wanted(missing);
    if (atEnd && last)
        last();
}
} // namespace kobalt::library
