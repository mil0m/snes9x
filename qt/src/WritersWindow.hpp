#pragma once
#include "FunctionSource.hpp"

#include <QDialog>

class QLabel;
class QPushButton;
class QTableWidget;
class QTimer;
namespace ui
{
class StatusLine;
}

// Who sets this value (#112)? Watches a place in work RAM while you play and lists the instructions
// that write it, each with the lines that ran just before. Any of them can be opened in Change It.
class WritersWindow : public QDialog
{
  public:
    WritersWindow(FunctionSource &source, uint32_t first, uint32_t last, QWidget *parent = nullptr);
    void refresh();

  protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

  private:
    void start();
    void showBefore();
    void change();
    int selectedWriter() const;
    const WriterRow::Line *selectedLine() const;

    FunctionSource &source;
    uint32_t first, last;
    WritesState state;
    std::vector<WriterRow::Line> story; // the lower list, in the order they ran
    QTimer *timer;
    ui::StatusLine *news, *message;
    QTableWidget *writers, *before;
    QLabel *before_label;
    QPushButton *change_button, *again_button;

    enum { Line, In, Did, Times, kWriterCols };
    enum { Address, Instruction, Function, Means, kBeforeCols };
};
