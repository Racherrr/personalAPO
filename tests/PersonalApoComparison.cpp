#include "../PersonalUI/ComparisonWindow.h"
#include "../PersonalUI/InlineEditor.h"
#include "../PersonalUI/ComparisonControls.h"
#include "../PersonalUI/ResponsePlot.h"
#include <QApplication>
#include <QDialog>
#include <QKeyEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSlider>
#include <QTabBar>
#include <QTableWidget>
#include <QToolButton>
#include <algorithm>
#include <cassert>
#include <cmath>

using namespace ui;
using namespace Qt::StringLiterals;

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    const auto input = u"Preamp: -3.5 dB\n"
        u"Filter 1: ON LSC Fc 105 Hz Gain -2.1 dB Q 0.70\n"
        u"Filter 2: ON PK Fc 63 Hz Gain 1.9 dB Q 1.17\n"
        u"Filter 3: ON PK Fc 533 Hz Gain 2.1 dB Q 1.35\n"
        u"Filter 4: ON PK Fc 1509 Hz Gain -2.3 dB Q 1.04\n"
        u"Filter 5: OFF PK Fc 3557 Hz Gain 3.8 dB Q 2.67"_s;
    const auto parsed = importComparisonText(input);
    assert(parsed.errors.isEmpty());
    assert(validateComparison(parsed.nodes).isEmpty());
    auto eq = comparisonEq(parsed.nodes);
    assert(eq.filters.size() == 5 && eq.preampGain() == -3.5);
    assert(!eq.filters.last().toObject().value("enabled").toBool());
    const auto out = exportPresetText({{"nodes", eq.nodes()}}, {});
    assert(out.error.isEmpty());
    const auto roundtrip = importComparisonText(QString::fromUtf8(out.bytes));
    assert(roundtrip.errors.isEmpty());
    assert(comparisonEq(roundtrip.nodes).preampGain() == -3.5);
    assert(!comparisonEq(roundtrip.nodes).filters.last().toObject().value("enabled").toBool());
    assert(importComparisonText(u"Filter: ON PEQ Fc 80 Hz Gain 3 dB Q 1"_s).errors.isEmpty());
    const auto invalid = importComparisonText(u"Preamp: -3 dB\nFilter: ON PK Fc -20 Hz Gain 4 dB Q 1\n"
        u"Filter: ON PK Fc 200 Hz Q 1\nInclude: external.txt\nChannel: L"_s);
    assert(invalid.errors.size() == 4);
    for (int i = 0; i < 4; ++i) assert(invalid.errors[i].startsWith(QString::number(i + 2)));
    assert(importComparisonText(u"Filter: OFF PK Fc 200 Hz Gain 4 dB Q 0"_s).errors.size() == 1);
    assert(!validateComparison(importNodes("Device: test\nFilter: ON PK Fc 1000 Hz Gain 3 dB Q 1\n")).isEmpty());

    const auto shelf = editComparisonFilter(eq.filters.at(0).toObject(), "q", "1.1875");
    assert(shelf.value("editorParameters").toString().contains("LSC Fc 105 Hz") &&
        shelf.value("q").toDouble() == 1.1875);
    const auto centerNodes = importNodes("Filter: ON LSC Fc 105 Hz Gain 6 dB Q 0.70");
    const auto cornerNodes = importNodes("Filter: ON LS Fc 105 Hz Gain 6 dB Q 0.70");
    ResponseCalculator center, corner;
    center.rebuild(comparisonEq(centerNodes).filters, 600, false);
    corner.rebuild(comparisonEq(cornerNodes).filters, 600, false);
    assert(std::abs(center.gainAt(105) - 3) < 1e-8);
    assert(std::abs(center.gainAt(105) - corner.gainAt(105)) > .1);
    const auto narrow = importNodes("Filter: ON PK Fc 3789.123 Hz Gain 12 dB Q 800");
    center.rebuild(comparisonEq(narrow).filters, 200, false);
    const auto peak = maximumResponse(center.combined(), -3.5);
    assert(peak.valid && std::abs(peak.frequency - 3789.123) < .001 && std::abs(peak.gain - 8.5) < 1e-6);
    assert(needsClippingConfirmation(true, peak) && !needsClippingConfirmation(false, peak));
    assert(!needsClippingConfirmation(true, maximumResponse(center.combined(), -15)));
    assert(ResponsePlot::showComparisonRegions(2) && !ResponsePlot::showComparisonRegions(3));

    ComparisonSession session;
    const auto first = session.add("first", parsed.nodes).id;
    const auto second = session.add("second", parsed.nodes).id;
    const auto third = session.add("third", {}).id;
    assert(first != second && second != third && session.reference == first);
    assert(session.find(first)->color != session.find(second)->color);
    auto* edited = session.find(second);
    edited->history.record(edited->nodes, true);
    auto filters = eq.filters;
    const auto picked = filters.at(1);
    assert(moveComparisonFilters(filters, {1, 3}, 5) == QList<int>({3, 4}));
    assert(filters.at(3) == picked);
    assert(moveComparisonFilters(filters, {3, 1}, 1).isEmpty());
    eq.filters = filters;
    edited->nodes = eq.nodes();
    edited->history.record(edited->nodes, true);
    eq.filters.append(picked);
    edited->nodes = eq.nodes();
    edited->history.endGesture();
    assert(session.modified() && session.find(first)->nodes == parsed.nodes);
    assert(edited->history.step(edited->nodes, false));
    assert(edited->nodes == parsed.nodes);
    assert(edited->history.step(edited->nodes, true) && comparisonEq(edited->nodes).filters.size() == 6);
    assert(session.remove(first) && session.reference == second);

    const std::vector<double> flat(240, 0), plus(240, 3.5);
    assert(estimateMatch(flat, flat).gain == 0 && !estimateMatch(flat, flat).uncertain);
    assert(estimateMatch(flat, plus).gain == -3.5);
    auto localized = plus;
    localized[139] += 30;
    assert(estimateMatch(flat, localized).gain == -3.5);
    std::fill_n(localized.begin(), 120, -4.0);
    assert(estimateMatch(flat, localized).uncertain);
    assert(estimateMatch(flat, {1}).uncertain);
    assert(eq.preampGain() == -3.5);
    const auto disabledPreamp = importNodes("# Preamp: -3.5 dB");
    assert(comparisonEq(disabledPreamp).preamp.value("editorParameters").toString() == "-3.5 dB");
    assert(comparisonForCommit(disabledPreamp).isEmpty());
    assert(comparisonForCommit(importNodes("Preamp: -0.0 dB")).isEmpty());
    assert(!comparisonForCommit(importNodes("Preamp: 1e-12 dB")).isEmpty());
    session.selectInitial(false, parsed.nodes);
    assert(session.original && session.find(session.selected));
    session.selectInitial(true, {});
    assert(session.original);
    session.selectInitial(true, parsed.nodes);
    assert(!session.original);

    const QString firstGuid = "{00000000-0000-0000-0000-000000000001}";
    const QString otherGuid = "{00000000-0000-0000-0000-000000000002}";
    auto initial = prepareConfig({}, {}, otherGuid, importNodes("Preamp: -4 dB"), true);
    assert(initial.error.isEmpty());
    auto next = prepareConfig(initial.bytes, configHash(initial.bytes), firstGuid, parsed.nodes, true);
    assert(next.error.isEmpty());
    const auto after = inspectManagedConfig(next.bytes);
    assert(after.blocks.value(otherGuid).commands == inspectManagedConfig(initial.bytes).blocks.value(otherGuid).commands);
    assert(after.blocks.value(firstGuid).commands.contains("Preamp: -3.5 dB") && !after.blocks.value(firstGuid).commands.contains("3557"));
    assert(!prepareConfig(initial.bytes + "# external\n", configHash(initial.bytes), firstGuid, parsed.nodes, true).error.isEmpty());

    QWidget owner;
    int applications = 0;
    QList<AuditionEdit> audioRequests;
    ComparisonWindow window(&owner, parsed.nodes, {}, {
        [&] { return QJsonObject{{"saved", QJsonObject{{"nodes", parsed.nodes}}}}; },
        [](const QString&, const QJsonArray&, const QJsonObject&, bool) { return QString{}; },
        [&](const QJsonArray&) { ++applications; return QString{}; }, [](const QJsonObject&) { return true; },
        [&](AuditionEdit edit) { audioRequests.push_back(std::move(edit)); }, {}});
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    window.resize(800, 560);
    window.show();
    const auto tool = [&](const QString& name) {
        for (auto* button : window.findChildren<QToolButton*>())
            if (button->accessibleName() == name) { button->click(); return; }
        assert(false);
    };
    for (const auto& name : {u"프리셋 관리"_s, u"응답 분석"_s, u"비교 설정"_s, u"APO 텍스트 편집"_s}) tool(name);
    app.processEvents();
    auto dialogs = window.findChildren<QDialog*>(QString{}, Qt::FindDirectChildrenOnly);
    assert(dialogs.size() == 4);
    for (auto* dialog : dialogs) assert(dialog->isWindow() && dialog->isVisible());
    dialogs.front()->close();
    tool(u"프리셋 관리"_s);
    assert(window.findChildren<QDialog*>(QString{}, Qt::FindDirectChildrenOnly).size() == 4);
    auto* table = window.findChild<QTableWidget*>();
    auto* tabs = window.findChild<QTabBar*>();
    assert(table->rowCount() == 5 && tabs->count() == 3 && tabs->currentIndex() == 1);
    assert(table->cellWidget(1, 4)->findChild<QDial*>());
    assert(!audioRequests.isEmpty() && audioRequests.last().enabled);
    tabs->setCurrentIndex(0);
    assert(!audioRequests.last().enabled);
    assert(!table->isEnabled() && table->rowCount() == 5);
    for (auto* button : window.findChildren<QPushButton*>())
        if (button->text() == u"최종 적용"_s) assert(!button->isEnabled());
    tabs->setCurrentIndex(1);
    table->item(1, 4)->setText("71.25");
    assert(table->item(1, 4)->text() == "71.25");
    assert(audioRequests.last().enabled && comparisonEq(audioRequests.last().nodes).filters.at(1).toObject().value("hz").toDouble() == 71.25);
    for (int i = 0; i < 12; ++i) tabs->setCurrentIndex(1 + i % 2);
    assert(table->item(1, 4)->text() == "63");
    tabs->setCurrentIndex(1);
    assert(table->item(1, 4)->text() == "71.25");
    const auto key = [&](Qt::Key code, Qt::KeyboardModifiers modifiers) {
        QKeyEvent event(QEvent::KeyPress, code, modifiers);
        QApplication::sendEvent(table, &event);
    };
    table->selectRow(1);
    key(Qt::Key_C, Qt::ControlModifier);
    tabs->setCurrentIndex(2);
    table->clearSelection();
    key(Qt::Key_V, Qt::ControlModifier);
    assert(table->rowCount() == 6 && table->item(5, 4)->text() == "71.25");
    key(Qt::Key_Z, Qt::ControlModifier);
    assert(table->rowCount() == 5);
    key(Qt::Key_Y, Qt::ControlModifier);
    assert(table->rowCount() == 6);
    auto* slider = window.findChild<QSlider*>();
    assert(slider && slider->minimum() == -240 && slider->maximum() == 240);
    auto preamps = window.findChildren<QLineEdit*>();
    auto end = std::find_if(preamps.begin(), preamps.end(), [](const auto* field) {
        return field->accessibleName() == u"Preamp 직접 입력"_s;
    });
    assert(end != preamps.end());
    auto* preamp = *end;
    preamp->setText("40.125");
    preamp->setModified(true);
    preamp->editingFinished();
    assert(slider->value() == 240 && preamp->text() == "40.125");
    assert(comparisonEq(audioRequests.last().nodes).preampGain() == 40.125);
    slider->setValue(-52);
    assert(comparisonEq(audioRequests.last().nodes).preampGain() == -5.2);
    assert(applications == 0);
}
