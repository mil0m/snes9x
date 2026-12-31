#pragma once
#include "corrupt/effect_probe.h"

#include <QString>
#include <QWidget>

#include <memory>

class QLabel;

// What the game did ahead with some of its code changed (#106, #108): in a few words, in a sentence.
QString effect_short(const corrupt::FunctionEffect &e);
QString effect_long(const corrupt::FunctionEffect &e);

// The two pictures where they were furthest apart, as it is and with the change, and the sentence under them.
class EffectView : public QWidget
{
  public:
    // The labels are called <name>_as_is, <name>_with and <name>_text.
    EffectView(const QString &name, const QString &with_caption, const QString &with_tip, QWidget *parent = nullptr);
    void putTextBeside(); // instead of under the pictures: for a wide window
    // Nothing: it hides. `before` (rich text) goes before the sentence.
    void setEffect(std::shared_ptr<const corrupt::FunctionEffect> effect, const QString &before = {});

  private:
    QLabel *as_is, *with, *as_is_caption, *with_caption, *text;
    std::shared_ptr<const corrupt::FunctionEffect> shown;
};
