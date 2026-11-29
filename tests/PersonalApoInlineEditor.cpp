#include "../PersonalUI/InlineEditor.h"
#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QJsonArray>
#include <memory>
#include <cassert>

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QJsonObject edited;
    const auto change = [&](const QJsonObject& data) { edited = data; };
    std::unique_ptr<QWidget> gain(ui::inlineEditor(QJsonObject{{"kind", 0}, {"gain", -4.5}}, {}, change));
    assert(gain && gain->findChild<QDoubleSpinBox*>("doubleSpinBox")->value() == -4.5 && edited.isEmpty());
    gain->findChild<QDoubleSpinBox*>("doubleSpinBox")->setValue(45.5);
    app.processEvents();
    assert(edited.value("editorParameters").toString() == "45.5 dB");
    assert(ui::nodeSummary(edited) == "45.5 dB");
    const QJsonObject legacyAndCommand{{"kind", 0}, {"gain", 0.9}, {"editorParameters", "8 dB"}};
    std::unique_ptr<QWidget> reopenedGain(ui::inlineEditor(legacyAndCommand, {}, change));
    assert(ui::nodeSummary(legacyAndCommand) == "8 dB");
    assert(reopenedGain->findChild<QDoubleSpinBox*>("doubleSpinBox")->value() == 8);
    reopenedGain->findChild<QDoubleSpinBox*>("doubleSpinBox")->setValue(9.25);
    app.processEvents();
    assert(ui::nodeSummary(edited) == "9.25 dB");
    assert(edited.value("gain").toDouble() == 0.9);
    std::unique_ptr<QWidget> delay(ui::inlineEditor(QJsonObject{{"kind", 6}, {"delayMs", 1.25}}, {}, change));
    delay->findChild<QComboBox*>("unitComboBox")->setCurrentIndex(1);
    delay->findChild<QDoubleSpinBox*>("delaySpinBox")->setValue(12);
    app.processEvents();
    assert(edited.value("editorParameters").toString() == "12 samples");
    std::unique_ptr<QWidget> filter(ui::inlineFilter(QJsonObject{{"type", 5}, {"hz", 1000}, {"q", 1}}, change));
    filter->findChild<QComboBox*>("qComboBox")->setCurrentIndex(1);
    filter->findChild<QDoubleSpinBox*>("qSpinBox")->setValue(1.2);
    app.processEvents();
    assert(edited.value("editorParameters").toString().contains("BW Oct 1.2"));
    std::unique_ptr<QWidget> reopened(ui::inlineFilter(edited, change));
    assert(reopened->findChild<QComboBox*>("qComboBox")->currentIndex() == 1);
    assert(reopened->findChild<QDoubleSpinBox*>("qSpinBox")->value() == 1.2);
    std::unique_ptr<QWidget> graphic(ui::inlineEditor(QJsonObject{{"kind", 2}, {"editorParameters", "20 0; 1000 2"}}, {}, change));
    assert(graphic);
    graphic->show();
    app.processEvents();
}
