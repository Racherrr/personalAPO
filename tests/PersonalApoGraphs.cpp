#include "../PersonalUI/InlineEditor.h"
#include "../PersonalUI/ResponsePlot.h"
#include <QApplication>
#include <QElapsedTimer>
#include <cstdio>
#include <QBoxLayout>
#include <QGraphicsView>
#include <QJsonArray>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QScrollArea>
#include <cmath>
#include <cstdlib>

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    const auto require = [](bool condition) { if (!condition) std::abort(); };
    int edits = 0;
    QScrollArea area;
    auto* graphic = ui::inlineEditor(QJsonObject{{"kind", 2}, {"editorParameters", "20 -18; 1000 0; 20000 18"}},
        {}, [&](const QJsonObject&) { ++edits; });
    require(graphic != nullptr);
    area.setWidgetResizable(true);
    area.setWidget(graphic);
    area.resize(490, 520);
    area.show();
    for (const int width : {490, 780, 490})
    {
        area.resize(width, 520);
        app.processEvents();
        app.processEvents();
        auto* view = graphic->findChild<QGraphicsView*>();
        auto* layout = qobject_cast<QBoxLayout*>(graphic->layout());
        require(view && view->isVisible() && view->viewport()->width() > 100 && layout);
        require(layout->direction() == QBoxLayout::TopToBottom && layout->itemAt(0)->widget() == view);
        require(view->sceneRect().width() <= view->viewport()->width());
    }
    require(edits == 0);

    ResponsePlot plot(QJsonArray{QJsonObject{{"type", 5}, {"hz", 1000}, {"gain", 0}, {"q", 1}}}, nullptr);
    plot.resize(420, 190);
    plot.show();
    app.processEvents();
    require(plot.gainRange() == 6);
    require(ResponsePlot::automaticRange(2.5, 0, 0) == 6);
    require(ResponsePlot::automaticRange(5.3, 0, 0) == 8);
    require(ResponsePlot::automaticRange(9, 0, 0) == 11);
    require(ResponsePlot::automaticRange(15, 0, 0) == 17);
    const QPointF start(42 + (420 - 42 - 24) * std::log10(50.0) / 3, (14 + (190 - 23)) / 2.0);
    int dragUpdates = 0;
    plot.pointMoved = [&](int row, double hz, double db) {
        require(row == 0 && hz > 1000 && db > 0);
        ++dragUpdates;
    };
    QMouseEvent press(QEvent::MouseButtonPress, start, start, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&plot, &press);
    for (const int offset : {10, 20})
    {
        const auto point = start + QPointF(offset, -offset);
        QMouseEvent move(QEvent::MouseMove, point, point, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&plot, &move);
        plot.grab();
        require(plot.gainRange() == 6);
    }
    require(dragUpdates == 2);
    const auto end = start + QPointF(20, -20);
    QMouseEvent release(QEvent::MouseButtonRelease, end, end, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&plot, &release);

    plot.setFilters(QJsonArray{QJsonObject{{"type", 5}, {"hz", 1000}, {"gain", 8}, {"q", 1}, {"enabled", false}}});
    plot.grab();
    require(plot.gainRange() == 10);
    const auto handle = start - QPointF(0, 8 * (190 - 14 - 23) / 20.0);
    QMouseEvent select(QEvent::MouseButtonPress, handle, handle, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&plot, &select);
    int deleted = -1;
    plot.pointDeleted = [&](int row) { deleted = row; };
    QKeyEvent remove(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
    QApplication::sendEvent(&plot, &remove);
    require(deleted == 0);

    plot.setResponseEnabled(false);
    plot.grab();
    const int beforeDisabled = dragUpdates;
    QApplication::sendEvent(&plot, &select);
    const QPointF raised = handle - QPointF(0, 1);
    QMouseEvent disabledMove(QEvent::MouseMove, raised, raised, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    plot.pointMoved = [&](int row, double hz, double db) {
        require(row == 0 && std::abs(hz - 1000) < 1e-8 && db > 8);
        ++dragUpdates;
    };
    QApplication::sendEvent(&plot, &disabledMove);
    require(dragUpdates == beforeDisabled + 1);
    QMouseEvent disabledRelease(QEvent::MouseButtonRelease, raised, raised, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&plot, &disabledRelease);
    ResponsePlot comparison({}, nullptr);
    comparison.resize(460, 240);
    comparison.show();
    const ResponsePlot::Curve upper{"upper", QColor("#ee4411"), {{20, 12}, {20000, 12}}, true};
    const ResponsePlot::Curve lower{"lower", QColor("#1155cc"), {{20, -12}, {20000, -12}}, false};
    const ResponsePlot::Curve third{"third", QColor("#880088"), {{20, -18}, {20000, -18}}, false};
    comparison.setComparison({upper, lower}, 0, 0, false, false);
    const auto base = comparison.grab().toImage();
    comparison.setComparison({upper, lower}, 0, 0, false, true);
    const auto clip = comparison.grab().toImage();
    require(clip.pixelColor(220, 90) != base.pixelColor(220, 90));
    require(clip.pixelColor(220, 20) == base.pixelColor(220, 20));
    require(clip.pixelColor(220, 140) == base.pixelColor(220, 140));
    comparison.setComparison({upper, lower}, 0, 0, true, false);
    require(comparison.grab().toImage().pixelColor(220, 140) != base.pixelColor(220, 140));
    comparison.setComparison({upper, lower, third}, 0, 0, true, true);
    const auto overlay = comparison.grab().toImage();
    require(overlay.pixelColor(220, 90) == base.pixelColor(220, 90));
    require(overlay.pixelColor(220, 140) == base.pixelColor(220, 140));

    // A spectrum is an independent visual layer, and clearing it restores the graph.
    std::vector<float> bins(4097, -120.f);
    for (size_t i = 40; i < 400; ++i) bins[i] = -24.f;
    comparison.setSpectrum(48000, bins);
    const auto spectrum = comparison.grab().toImage();
    require(spectrum != overlay);
    comparison.setSpectrum(48000, std::vector<float>(4097, -120.f));
    require(comparison.grab().toImage() != overlay); // gradual release
    comparison.setSpectrum(0, {});
    require(comparison.grab().toImage() == overlay);

    // A new sample rate or FFT size must reset the display smoothing and frequency grid.
    comparison.setSpectrum(32000, std::vector<float>(1025, -40.f));
    require(comparison.grab().toImage() != spectrum);
    comparison.setSpectrum(48000, bins);
    require(comparison.grab().toImage() == spectrum);
    if (qEnvironmentVariableIsSet("PERSONALAPO_BENCH_UI"))
    {
        require(spectrum.save("spectrum.png"));
        ResponsePlot frame({}, nullptr);
        frame.resize(1000, 420);
        auto a = upper, b = lower;
        a.points.clear();
        b.points.clear();
        for (int i = 0; i <= 1800; ++i)
        {
            const double x = 20 * std::pow(1000., i / 1800.);
            a.points.emplace_back(x, 6 * std::sin(i * .018));
            b.points.emplace_back(x, 3 * std::cos(i * .01));
        }
        for (bool regions : {false, true})
        {
            QElapsedTimer timer;
            timer.start();
            for (int i = 0; i < 30; ++i)
            {
                a.points[450].ry() += .001;
                frame.setComparison({a, b}, 0, 0, regions, regions);
                require(!frame.grab().isNull());
            }
            std::printf("Two curves regions=%d 30 frames %lld us\n", int(regions), timer.nsecsElapsed() / 1000);
        }
        for (int batch = 0; batch < 5; ++batch)
        {
            QElapsedTimer timer;
            timer.start();
            for (int i = 0; i < 2000; ++i) comparison.setSpectrum(48000, bins);
            std::printf("setSpectrum 2000 frames %lld us\n", timer.nsecsElapsed() / 1000);
        }
    }

    ui::ResponseCalculator response;
    const QJsonObject active{{"type", BiQuad::PEAKING}, {"hz", 1000}, {"gain", 7}, {"q", 12}};
    auto bypassed = active;
    bypassed["gain"] = -4;
    bypassed["enabled"] = false;
    auto overlapping = active;
    overlapping["gain"] = 5;
    response.rebuild(QJsonArray{active, bypassed, overlapping}, 200, false);
    const auto combined = response.combined();
    const auto selected = response.selected(1);
    require(!combined.empty() && selected.size() == combined.size());
    require(response.combined() == combined);
    for (size_t i = 0; i < combined.size(); ++i)
    {
        require(combined[i].x() == selected[i].x());
        if (std::abs(combined[i].x() - 1000) < 1e-9)
        {
            require(std::abs(combined[i].y() - 12) < 1e-8);
            require(std::abs(selected[i].y() + 4) < 1e-8);
        }
    }
    require(std::abs(response.handles().at(0).y() - 7) < 1e-8);
    require(response.handles().at(1) == QPointF(1000, -4));
    require(response.handles().at(2) == QPointF(1000, 5));
    response.rebuild(QJsonArray{QJsonObject{{"type", BiQuad::LOW_PASS}, {"hz", 1000}, {"gain", 20}, {"q", 1}}}, 200, false);
    require(response.handles().front() == QPointF(1000, 0));
    require(response.combined().back().y() < -30);
    response.rebuild(QJsonArray{QJsonObject{{"hz", 1000}, {"gain", 20}}}, 200, true);
    require(response.handles().front() == QPointF(1000, 20));
}
