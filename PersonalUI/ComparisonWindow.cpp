#include "ComparisonWindow.h"
#include "EditorLabels.h"
#include "InlineEditor.h"
#include "ResponsePlot.h"
#include "Theme.h"
#include <QAbstractItemView>
#include <QCloseEvent>
#include <QDialogButtonBox>
#include <QDropEvent>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabBar>
#include <QTextDocument>
#include <QDoubleSpinBox>
#include <QDialog>
#include <QMouseEvent>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <utility>

using namespace Qt::StringLiterals;

namespace ui
{
namespace
{
const QStringList filterNames{"Low Pass", "High Pass", "Band Pass", "Notch", "All Pass", "Peaking", "Low Shelf", "High Shelf"};
enum Column { Grip, Power, Number, Type, Frequency, Gain, Width };

QIcon shapeIcon(int type, QColor color)
{
    static const QList<QPolygonF> shapes{
        {{1,4},{8,4},{11,6},{18,14}}, {{1,14},{8,6},{11,4},{18,4}},
        {{1,14},{6,9},{9,4},{12,9},{18,14}}, {{1,5},{6,5},{9,14},{12,5},{18,5}},
        {{1,9},{18,9}}, {{1,10},{5,10},{9,4},{13,10},{18,10}},
        {{1,4},{6,4},{11,11},{18,11}}, {{1,11},{6,11},{11,4},{18,4}}
    };
    QPixmap image(20, 16);
    image.fill(Qt::transparent);
    QPainter paint(&image);
    paint.setRenderHint(QPainter::Antialiasing);
    paint.setPen(QPen(color, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    paint.drawPolyline(shapes.value(type));
    return QIcon(image);
}

class FilterTable final : public QTableWidget
{
public:
    using QTableWidget::QTableWidget;
    std::function<bool(QKeyEvent*)> shortcut;
    std::function<void(int)> dropRows;
protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        if (state() != EditingState && shortcut && shortcut(event)) return;
        QTableWidget::keyPressEvent(event);
    }
    void startDrag(Qt::DropActions supported) override
    {
        if (currentColumn() == Grip) QTableWidget::startDrag(supported);
    }
    void dropEvent(QDropEvent* event) override
    {
        if (event->source() != this || !dropRows) return;
        const auto index = indexAt(event->position().toPoint());
        const int row = index.row();
        dropRows(row < 0 ? rowCount() : row + (event->position().y() >= visualRect(index).center().y()));
        // The session already moved the rows. Do not let the model remove them a second time.
        event->setDropAction(Qt::IgnoreAction);
        event->accept();
    }
};
}

ComparisonWindow::ComparisonWindow(QWidget* parent, const QJsonArray& nodes, const QJsonObject& settings, Actions actions)
    : QMainWindow(parent, Qt::Window), actions_(std::move(actions)), options_(settings)
{
    setWindowTitle(u"EQ 비교"_s);
    setAttribute(Qt::WA_DeleteOnClose);
    setMinimumSize(640, 470);
    auto* surface = new QWidget;
    surface->setObjectName("comparisonSurface");
    setCentralWidget(surface);
    auto* layout = new QVBoxLayout(surface);
    layout->setContentsMargins(14, 8, 14, 10);
    layout->setSpacing(6);

    const auto tool = [this](QHBoxLayout* row, Glyph icon, const QString& label, auto handler) {
        auto* button = new QToolButton;
        button->setIcon(glyph(icon));
        button->setToolTip(label);
        button->setAccessibleName(label);
        row->addWidget(button);
        connect(button, &QToolButton::clicked, this, handler);
        return button;
    };
    auto* top = new QHBoxLayout;
    top->addStretch();
    tool(top, Glyph::folder, u"프리셋 관리"_s, [this] { openPanel(Panel::presets); });
    tool(top, Glyph::devices, u"응답 분석"_s, [this] { openPanel(Panel::analysis); });
    tool(top, Glyph::settings, u"비교 설정"_s, [this] { openPanel(Panel::settings); });
    layout->addLayout(top);

    graph_ = new ResponsePlot({}, surface);
    graph_->setAccessibleName(u"EQ 비교 응답, 48 kHz 가정"_s);
    layout->addWidget(graph_, 5);
    auto* tabRow = new QHBoxLayout;
    tabs_ = new QTabBar;
    tabs_->setExpanding(false);
    tabs_->setUsesScrollButtons(true);
    tabs_->setElideMode(Qt::ElideRight);
    tabRow->addWidget(tabs_, 1);
    tool(tabRow, Glyph::add, u"비교 프리셋 추가"_s, [this] {
        if (session_.entries.size() >= 16) return;
        session_.add(u"새 EQ"_s, {});
        updateTabs();
    });
    layout->addLayout(tabRow);
    connect(tabs_, &QTabBar::currentChanged, this, [this](int index) {
        if (index < 0) return;
        current().history.endGesture();
        session_.selected = tabs_->tabData(index).toString();
        updateTable();
        refreshAnalysis();
    });

    auto* preampRow = new QHBoxLayout;
    preampPower_ = new QCheckBox(u"Preamp"_s);
    preampRow->addWidget(preampPower_);
    preamp_ = new QLineEdit;
    preamp_->setAccessibleName(u"Preamp (dB)"_s);
    preamp_->setMaximumWidth(115);
    preampRow->addWidget(preamp_);
    preampRow->addWidget(new QLabel("dB"));
    preampRow->addStretch();
    auto* dry = tool(preampRow, Glyph::power, u"Dry 청음은 임시 설정 복원 검증 후 제공됩니다"_s, [] {});
    dry->setEnabled(false);
    // Disabled controls do not consistently show tooltips across Windows styles.
    preampRow->addWidget(new QLabel(u"청음 준비 중"_s));
    tool(preampRow, Glyph::edit, u"APO 텍스트 편집"_s, [this] { openPanel(Panel::text); });
    tool(preampRow, Glyph::add, u"필터 추가"_s, [this] { addFilter(); });
    layout->addLayout(preampRow);
    const auto updatePreamp = [this](bool textEdited) {
        if (textEdited && !preamp_->isModified()) return;
        auto eq = comparisonEq(current().nodes);
        if (eq.preamp.isEmpty() && !textEdited && !preampPower_->isChecked()) return;
        const auto value = preamp_->text().trimmed();
        bool ok{};
        const double gain = value.toDouble(&ok);
        if (!ok || !std::isfinite(gain)) { updateTable(selectedRows()); return; }
        eq.preamp = QJsonObject{{"kind", 0}, {"enabled", preampPower_->isChecked() || (eq.preamp.isEmpty() && textEdited)},
            {"editorParameters", QString::number(gain, 'g', 17) + " dB"}};
        setNodes(eq.nodes(), false, selectedRows());
    };
    connect(preamp_, &QLineEdit::editingFinished, this, [updatePreamp] { updatePreamp(true); });
    connect(preampPower_, &QCheckBox::clicked, this, [updatePreamp] { updatePreamp(false); });

    auto* table = new FilterTable(0, 7);
    table_ = table;
    table->setAlternatingRowColors(true);
    table->setHorizontalHeaderLabels({{}, {}, "#", u"필터 유형"_s, u"Frequency · Hz"_s, u"Gain · dB"_s, u"Q / BW / Slope"_s});
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(28);
    table->verticalHeader()->setMinimumSectionSize(24);
    for (const auto column : {Grip, Power, Number})
        table->horizontalHeader()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    for (const auto column : {Type, Frequency, Gain, Width})
        table->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Stretch);
    table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setDragDropMode(QAbstractItemView::InternalMove);
    table->setDragDropOverwriteMode(false);
    table->setDefaultDropAction(Qt::MoveAction);
    table->setShowGrid(false);
    table->setContextMenuPolicy(Qt::CustomContextMenu);
    table->setMinimumHeight(116);
    layout->addWidget(table, 3);
    table->dropRows = [this](int position) { reorder(selectedRows(), position); };
    const auto shortcut = [this](QKeyEvent* event) {
        const auto mod = event->modifiers();
        if (event->matches(QKeySequence::Undo)) tableAction(TableAction::undo);
        else if (event->matches(QKeySequence::Redo) || (event->key() == Qt::Key_Y && mod == Qt::ControlModifier) ||
            (event->key() == Qt::Key_Z && mod == (Qt::ControlModifier | Qt::ShiftModifier)))
            tableAction(TableAction::redo);
        else if (event->matches(QKeySequence::Copy)) tableAction(TableAction::copy);
        else if (event->matches(QKeySequence::Paste)) tableAction(TableAction::paste);
        else if (event->key() == Qt::Key_Delete && mod == Qt::NoModifier) tableAction(TableAction::remove);
        else if (event->key() == Qt::Key_D && mod == Qt::ControlModifier) tableAction(TableAction::duplicate);
        else if ((event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) && mod == Qt::AltModifier)
            tableAction(event->key() == Qt::Key_Up ? TableAction::up : TableAction::down);
        else if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Space) && table_->currentColumn() == Type)
            chooseType(table_->currentRow(), QCursor::pos());
        else if (event->key() == Qt::Key_Space && table_->currentColumn() == Power)
            table_->cellClicked(table_->currentRow(), Power);
        else return false;
        return true;
    };
    table->shortcut = shortcut;
    graph_->keyAction = [shortcut](QKeyEvent* event) {
        return event->modifiers() != Qt::NoModifier && shortcut(event);
    };
    connect(table_, &QTableWidget::cellClicked, this, [this](int row, int column) {
        if (column != Power || row < 0) return;
        auto eq = comparisonEq(current().nodes);
        auto node = eq.filters.at(row).toObject();
        node["enabled"] = !node.value("enabled").toBool(true);
        eq.filters.replace(row, node);
        setNodes(eq.nodes(), false, selectedRows());
    });
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int row, int column) {
        if (column == Type) chooseType(row, QCursor::pos());
    });
    connect(table_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) {
        if (updating_ || item->column() < Frequency) return;
        const auto field = QStringList{"hz", "gain", "q"}[item->column() - Frequency];
        auto eq = comparisonEq(current().nodes);
        const auto mode = item->data(Qt::UserRole).toString();
        auto rows = selectedRows();
        if (!rows.contains(item->row())) rows = {item->row()};
        for (const auto row : rows)
        {
            const auto* cell = table_->item(row, item->column());
            if (!(cell->flags() & Qt::ItemIsEditable) || cell->data(Qt::UserRole).toString() != mode) continue;
            const auto next = editComparisonFilter(eq.filters.at(row).toObject(), field, item->text().trimmed());
            if (next.isEmpty())
            {
                updateTable(rows);
                return;
            }
            eq.filters.replace(row, next);
        }
        setNodes(eq.nodes(), false, rows);
    });
    connect(table_, &QWidget::customContextMenuRequested, this, [this](QPoint at) {
        QMenu menu(this);
        const int row = table_->rowAt(at.y());
        if (row >= 0)
        {
            if (!selectedRows().contains(row)) table_->selectRow(row);
            menu.addAction(u"필터 유형"_s, this, [this, row] { chooseType(row, QCursor::pos()); });
            menu.addAction(u"필터 세부 모드"_s, this, [this, row] { advanced(row); });
            menu.addSeparator();
            for (const auto& entry : {qMakePair(u"복사"_s, TableAction::copy), qMakePair(u"복제"_s, TableAction::duplicate),
                qMakePair(u"삭제"_s, TableAction::remove), qMakePair(u"위로 이동"_s, TableAction::up), qMakePair(u"아래로 이동"_s, TableAction::down)})
                menu.addAction(entry.first, this, [this, action = entry.second] { tableAction(action); });
        }
        menu.addAction(u"필터 붙여넣기"_s, this, [this] { tableAction(TableAction::paste); })->setEnabled(!copiedFilters_.isEmpty());
        menu.exec(table_->viewport()->mapToGlobal(at));
    });

    graph_->pointMoved = [this](int row, double hz, double gain) {
        auto eq = comparisonEq(current().nodes);
        if (row < 0 || row >= eq.filters.size()) return;
        auto node = editComparisonFilter(eq.filters.at(row).toObject(), "hz", QString::number(hz, 'g', 17));
        if (!node.isEmpty() && node.value("type").toInt() >= 5)
            node = editComparisonFilter(node, "gain", QString::number(gain, 'g', 17));
        if (node.isEmpty()) return;
        eq.filters.replace(row, node);
        setNodes(eq.nodes(), true, {row});
    };
    graph_->gestureFinished = [this] { current().history.endGesture(); };
    graph_->pointEdited = [this](int row) { advanced(row); };
    graph_->pointDeleted = [this](int row) { table_->selectRow(row); tableAction(TableAction::remove); };
    graph_->setFocusPolicy(Qt::StrongFocus);

    auto* footer = new QHBoxLayout;
    footer->addStretch();
    auto* commit = new QPushButton(ui::glyph(Glyph::save), u"최종 적용"_s);
    commit->setObjectName("vstSettings");
    footer->addWidget(commit);
    layout->addLayout(footer);
    connect(commit, &QPushButton::clicked, this, [this] { apply(); });

    session_.add(u"현재 EQ"_s, nodes);
    session_.add(u"비교 EQ"_s, nodes);
    session_.selected = session_.entries.first().id;
    updateTabs();
}

ComparisonSlot& ComparisonWindow::current() { return *session_.find(session_.selected); }

void ComparisonWindow::setDark(bool dark)
{
    dark_ = dark;
    centralWidget()->setStyleSheet(dark_ ? QString{} : QStringLiteral("#comparisonSurface { background: #faf8f0; }"));
    updateTabs();
}

bool ComparisonWindow::confirmDiscard(const ComparisonSlot& slot)
{
    return !slot.modified() || QMessageBox::question(this, u"비교 프리셋"_s,
        u"‘%1’의 저장하지 않은 변경을 버릴까요?"_s.arg(slot.name),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes;
}

bool ComparisonWindow::canClose()
{
    return (!session_.modified() && (!input_ || !input_->document()->isModified())) || QMessageBox::question(this, u"EQ 비교"_s,
        u"저장하거나 적용하지 않은 비교 편집을 버릴까요?"_s, QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No) == QMessageBox::Yes;
}

void ComparisonWindow::closeEvent(QCloseEvent* event)
{
    if (!canClose()) { event->ignore(); return; }
    for (auto* panel : panels_) panel->hide();
    event->accept();
}

void ComparisonWindow::updateTabs()
{
    const QSignalBlocker blocker(tabs_);
    while (tabs_->count()) tabs_->removeTab(0);
    for (const auto& slot : session_.entries)
    {
        const int index = tabs_->addTab(slot.name + (slot.modified() ? " *" : ""));
        tabs_->setTabData(index, slot.id);
        tabs_->setTabToolTip(index, slot.name);
        tabs_->setTabTextColor(index, dark_ ? slot.color.lighter(160) : slot.color);
        if (slot.id == session_.selected) tabs_->setCurrentIndex(index);
    }
    updateTable();
    refreshAnalysis();
}

QList<int> ComparisonWindow::selectedRows() const
{
    QList<int> rows;
    for (const auto& index : table_->selectionModel()->selectedRows()) rows.append(index.row());
    std::sort(rows.begin(), rows.end());
    return rows;
}

void ComparisonWindow::updateTable(QList<int> selection)
{
    const QSignalBlocker blocker(table_);
    updating_ = true;
    const auto eq = comparisonEq(current().nodes);
    const auto pos = table_->currentIndex();
    table_->setRowCount(eq.filters.size());
    const auto number = [](double value) { return QString::number(value, 'g', 16); };
    for (int row = 0; row < eq.filters.size(); ++row)
    {
        const auto entry = eq.filters.at(row).toObject();
        const auto type = entry.value("type").toInt(5);
        const auto params = entry.value("editorParameters").toString();
        const bool gain = type >= 5 && (params.isEmpty() || params.contains(" Gain "));
        const auto width = params.contains(" BW Oct ") ? u"BW Oct"_s : params.contains(" Q ") || params.isEmpty() ?
            u"Q"_s : params.section(" Fc ", 0, 0).endsWith(" dB") ? u"Slope"_s : QString{};
        const QStringList cells{QString{}, QString{}, QString::number(row + 1), filterNames.value(type),
            number(entry.value("hz").toDouble()), gain ? number(entry.value("gain").toDouble()) : u"—"_s,
            width.isEmpty() ? u"—"_s : number(entry.value("q").toDouble())};
        for (int column = 0; column < cells.size(); ++column)
        {
            auto* cell = new QTableWidgetItem(cells[column]);
            auto flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
            if (column == Grip) { cell->setIcon(glyph(Glyph::grip)); flags |= Qt::ItemIsDragEnabled; }
            if (column == Power)
            {
                const bool active = entry.value("enabled").toBool(true);
                cell->setIcon(glyph(Glyph::power));
                cell->setText(active ? u"켜짐"_s : u"꺼짐"_s);
                cell->setToolTip(active ? u"필터 끄기"_s : u"필터 켜기"_s);
                if (!active) cell->setForeground(palette().color(QPalette::Disabled, QPalette::Text));
            }
            if (column == Type)
            {
                cell->setIcon(shapeIcon(type, palette().color(QPalette::Text)));
                cell->setToolTip(params);
            }
            if (column == Frequency || (column == Gain && gain) || (column == Width && !width.isEmpty()))
                flags |= Qt::ItemIsEditable;
            if (column == Width)
            {
                cell->setData(Qt::UserRole, width);
                cell->setToolTip(width);
            }
            cell->setFlags(flags);
            table_->setItem(row, column, cell);
        }
    }
    table_->clearSelection();
    if (pos.isValid() && pos.row() < table_->rowCount())
        table_->selectionModel()->setCurrentIndex(table_->model()->index(pos.row(), pos.column()), QItemSelectionModel::NoUpdate);
    for (const auto row : selection)
        if (row >= 0 && row < table_->rowCount())
            table_->selectionModel()->select(table_->model()->index(row, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
    const auto preampText = eq.preamp.contains("editorParameters") ? eq.preamp.value("editorParameters").toString().section(u' ', 0, 0) :
        number(eq.preamp.value("gain").toDouble());
    preamp_->setText(preampText);
    preampPower_->setChecked(!eq.preamp.isEmpty() && eq.preamp.value("enabled").toBool(true));
    updating_ = false;
}

void ComparisonWindow::setNodes(const QJsonArray& nodes, bool gesture, QList<int> selection)
{
    const auto error = validateComparison(nodes);
    if (!error.isEmpty())
    {
        if (!gesture) QMessageBox::warning(this, u"EQ 비교"_s, error);
        updateTable(selection);
        if (gesture) refreshAnalysis();
        return;
    }
    auto& slot = current();
    if (slot.nodes != nodes)
    {
        slot.history.record(slot.nodes, gesture);
        slot.nodes = nodes;
        tabs_->setTabText(tabs_->currentIndex(), slot.name + (slot.modified() ? " *" : ""));
    }
    updateTable(selection);
    refreshAnalysis();
}

void ComparisonWindow::addFilter()
{
    QMenu menu(this);
    for (int type = 0; type < filterNames.size(); ++type)
        menu.addAction(shapeIcon(type, palette().color(QPalette::Text)), filterNames[type], this, [this, type] {
            auto eq = comparisonEq(current().nodes);
            eq.filters.append(newFilter(type, 1000, 0));
            setNodes(eq.nodes(), false, {static_cast<int>(eq.filters.size() - 1)});
        });
    menu.exec(QCursor::pos());
}

void ComparisonWindow::chooseType(int row, QPoint position)
{
    if (row < 0) return;
    QMenu menu(this);
    for (int type = 0; type < filterNames.size(); ++type)
        menu.addAction(shapeIcon(type, palette().color(QPalette::Text)), filterNames[type], this, [this, row, type] {
            auto eq = comparisonEq(current().nodes);
            const auto old = eq.filters.at(row).toObject();
            if (type == old.value("type").toInt()) return;
            auto node = newFilter(type, 1000, 0);
            node = editComparisonFilter(node, "hz", QString::number(old.value("hz").toDouble(), 'g', 17));
            if (type >= 5) node = editComparisonFilter(node, "gain", QString::number(old.value("gain").toDouble(), 'g', 17));
            if (node.isEmpty()) return;
            node["enabled"] = old.value("enabled").toBool(true);
            eq.filters.replace(row, node);
            setNodes(eq.nodes(), false, {row});
        });
    menu.exec(position);
}

void ComparisonWindow::advanced(int row)
{
    auto eq = comparisonEq(current().nodes);
    if (row < 0 || row >= eq.filters.size()) return;
    auto filter = eq.filters.at(row).toObject();
    // The original widget has narrower numeric controls. Preserve out-of-range imported values.
    const auto fits = [](double value, int decimals, double lower, double upper) {
        const auto scale = std::pow(10., decimals);
        return value >= lower && value <= upper && std::abs(std::round(value * scale) / scale - value) < 1e-10;
    };
    const auto params = filter.value("editorParameters").toString();
    const bool explicitWidth = params.isEmpty() || params.contains(" Q ") || params.contains(" BW Oct ") ||
        params.section(" Fc ", 0, 0).endsWith(" dB");
    if (!fits(filter.value("hz").toDouble(), 2, .01, 99999.99) ||
        !fits(filter.value("gain").toDouble(), 2, -199.99, 199.99) ||
        (explicitWidth && !fits(filter.value("q").toDouble(), 4, .0001, 999.9999)))
    {
        QMessageBox::information(this, u"필터 세부 모드"_s, u"가져온 값을 보존하려면 표 또는 APO 텍스트에서 편집하세요."_s);
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(u"필터 세부 모드"_s);
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(inlineFilter(filter, [&](const QJsonObject& next) { filter = next; }));
    auto* actions = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(actions);
    connect(actions, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(actions, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return;
    eq.filters.replace(row, filter);
    setNodes(eq.nodes(), false, {row});
}

void ComparisonWindow::reorder(const QList<int>& rows, int insertion)
{
    auto eq = comparisonEq(current().nodes);
    const auto selected = moveComparisonFilters(eq.filters, rows, insertion);
    if (!selected.isEmpty()) setNodes(eq.nodes(), false, selected);
}

void ComparisonWindow::tableAction(TableAction action)
{
    auto& slot = current();
    if (action == TableAction::undo || action == TableAction::redo)
    {
        slot.history.endGesture();
        if (slot.history.step(slot.nodes, action == TableAction::redo)) updateTabs();
        return;
    }
    auto eq = comparisonEq(slot.nodes);
    const auto rows = selectedRows();
    if (action == TableAction::up || action == TableAction::down)
    {
        if (rows.isEmpty()) return;
        if (action == TableAction::up && rows.front() > 0) reorder(rows, rows.front() - 1);
        if (action == TableAction::down && rows.back() + 1 < eq.filters.size()) reorder(rows, rows.back() + 2);
        return;
    }
    if (action == TableAction::remove)
    {
        for (auto it = rows.crbegin(); it != rows.crend(); ++it) eq.filters.removeAt(*it);
        setNodes(eq.nodes());
        return;
    }
    QJsonArray chosen;
    for (const auto row : rows) chosen.append(eq.filters.at(row));
    if (action == TableAction::copy) { if (!chosen.isEmpty()) copiedFilters_ = chosen; return; }
    if (action == TableAction::paste) chosen = copiedFilters_;
    int pos = rows.isEmpty() ? eq.filters.size() : rows.back() + 1;
    QList<int> selected;
    for (const auto& entry : chosen)
    {
        eq.filters.insert(pos, entry);
        selected.append(pos++);
    }
    if (!selected.isEmpty()) setNodes(eq.nodes(), false, selected);
}

void ComparisonWindow::refreshAnalysis()
{
    for (const auto& slot : session_.entries)
    {
        auto& result = analysis_[slot.id];
        if (!result.points.empty() && result.nodes == slot.nodes) continue;
        result = {};
        result.nodes = slot.nodes;
        const auto eq = comparisonEq(slot.nodes);
        ResponseCalculator calculator;
        calculator.rebuild(eq.filters, 600, false);
        result.points = calculator.combined();
        result.peak = calculator.valid() ? maximumResponse(result.points, eq.preampGain()) : ResponsePeak{};
        for (auto& point : result.points) point.ry() += eq.preampGain();
        const auto sample = [&](double hz) {
            result.samples.push_back(calculator.valid() ? calculator.gainAt(hz) + eq.preampGain() : qQNaN());
        };
        for (int i = 0; i <= 239; ++i) sample(20 * std::pow(2.0, i / 24.0));
        sample(20000);
    }
    const auto mode = options_.value("matching").toInt();
    const auto& measurements = std::as_const(analysis_);
    const auto& reference = measurements.find(session_.reference)->samples;
    QList<ResponsePlot::Curve> curves;
    const auto offset = [&](const ComparisonSlot& slot) {
        const auto match = estimateMatch(reference, measurements.find(slot.id)->samples);
        matches_[slot.id] = match;
        return mode == 1 ? match.gain : mode == 2 ? slot.manualGain : 0.0;
    };
    double selectedOffset = 0;
    for (const auto& slot : session_.entries)
    {
        const auto correction = offset(slot);
        if (!slot.visible || !analysis_[slot.id].peak.valid) continue;
        auto points = analysis_[slot.id].points;
        for (auto& point : points) point.ry() += correction;
        const auto color = dark_ ? slot.color.lighter(160) : slot.color;
        curves.append({slot.name, color, std::move(points), slot.id == session_.selected});
        if (slot.id == session_.selected) selectedOffset = correction + comparisonEq(slot.nodes).preampGain();
    }
    graph_->setFilters(current().visible && analysis_[current().id].peak.valid ? comparisonEq(current().nodes).filters : QJsonArray{});
    graph_->setComparison(std::move(curves), selectedOffset, qBound(12, options_.value("range").toInt(24), 96),
        options_.value("difference").toBool(true), options_.value("clippingFill").toBool(true));
    refreshPanels();
}

void ComparisonWindow::apply()
{
    const auto id = current().id;
    const auto nodes = current().nodes;
    const auto peak = analysis_.value(id).peak;
    if (!peak.valid)
    {
        QMessageBox::warning(this, u"최종 적용"_s, u"현재 필터 응답을 확인할 수 없습니다."_s);
        return;
    }
    if (needsClippingConfirmation(options_.value("warning").toBool(true), peak) &&
        QMessageBox::warning(this, u"클리핑 가능성"_s,
            u"설정을 적용하면 계산상 최대 응답이 0 dB보다 %1 dB 높습니다. 실제 클리핑은 입력 신호에 따라 달라집니다. 그대로 적용할까요?"_s.arg(peak.gain, 0, 'f', 3),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
    const auto error = actions_.apply(nodes);
    if (!error.isEmpty()) { QMessageBox::warning(this, u"최종 적용"_s, error); return; }
    auto* slot = session_.find(id);
    slot->cleanNodes = nodes;
    slot->cleanName = slot->name;
    updateTabs();
    QMessageBox::information(this, u"최종 적용"_s, u"장치 설정을 저장했습니다. 실제 음향 처리는 별도로 확인하세요."_s);
}
}
