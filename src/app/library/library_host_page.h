#pragma once
#include "library_view.h"

class QLabel;

namespace kobalt::library {
class BookPages;
class BookSheet;

class HostPage final : public ui::Panel
{
public:
    explicit HostPage(QWidget *parent);
    void present(const QString &heading, const QVector<LibraryView::HostAction> &actions,
                 std::function<void()> back, bool keepPage);
    void presentBook(const QString &heading, const LibraryView::HostBook &book,
                     const LibraryView::HostAction &action, std::function<void()> back,
                     bool keepPage);
    void presentGrid(const QString &heading, const QVector<LibraryView::HostAction> &actions,
                     const LibraryView::HostGrid &books, CoverSize size, std::function<void()> back,
                     bool keepPage);
    void setGridCover(int index, const QImage &cover);
    QImage gridCover(int index) const;
    void goBack();
    void pageButton(int direction);

protected:
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void arrange();
    void arrangeBook();
    void arrangeGrid();
    Book gridBook(int index) const;
    ui::CellButton *back;
    QLabel *title;
    QWidget *viewport;
    ui::PagerBar *pager;
    QVector<QPushButton *> rows;
    // Set while the page shows one book; its single row is the action.
    BookSheet *sheet;
    bool showingBook = false;
    // Set while the page shows a grid of covers below its rows.
    BookPages *grid = nullptr;
    LibraryView::HostGrid gridData;
    bool showingGrid = false;
    // Names the listing in cover keys, so a new listing never shows old covers.
    int gridListing = 0;
    // The listing, page and size last asked for covers.
    QString coversAsked;
    std::function<void()> backAction;
    int page = 0;
};
} // namespace kobalt::library
