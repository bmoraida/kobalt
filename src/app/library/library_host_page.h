#pragma once
#include "library_view.h"

class QLabel;

namespace kobalt::library {
class HostPage final : public ui::Panel
{
public:
    explicit HostPage(QWidget *parent);
    void present(const QString &heading, const QVector<LibraryView::HostAction> &actions,
                 std::function<void()> back, bool keepPage);
    void goBack();
    void pageButton(int direction);

protected:
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void arrange();
    ui::CellButton *back;
    QLabel *title;
    QWidget *viewport;
    ui::PagerBar *pager;
    QVector<QPushButton *> rows;
    std::function<void()> backAction;
    int page = 0;
};
} // namespace kobalt::library
