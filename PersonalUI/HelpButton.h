#pragma once
#include <QToolButton>
#include <QVariantAnimation>

namespace ui
{
class HelpButton final : public QToolButton
{
public:
    explicit HelpButton(const QString& text);
protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
private:
    void showHelp();
    QString help_;
    QVariantAnimation iconTransition_;
};
}
