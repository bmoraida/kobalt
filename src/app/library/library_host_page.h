#pragma once
#include "library_view.h"

class QLabel;

namespace kobalt::library {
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
    void goBack();
    void pageButton(int direction);

protected:
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void arrange();
    void arrangeBook();
    ui::CellButton *back;
    QLabel *title;
    QWidget *viewport;
    ui::PagerBar *pager;
    QVector<QPushButton *> rows;
    // Set while the page shows one book; its single row is the action.
    BookSheet *sheet;
    bool showingBook = false;
    std::function<void()> backAction;
    int page = 0;
};
} // namespace kobalt::library
