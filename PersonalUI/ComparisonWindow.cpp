#include "ComparisonWindow.h"
#include "ComparisonControls.h"
#include "IntegratedCaption.h"
#include "EditorLabels.h"
#include "InlineEditor.h"
#include "ResponsePlot.h"
#include "Theme.h"
#include <QAbstractItemView>
#include <QApplication>
#include <QCloseEvent>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QDropEvent>
#include <QHeaderView>
#include <QScreen>
#include <QSplitter>
#include <QGroupBox>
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
#include <QStyledItemDelegate>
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

// Keep the model's exact value for editing and tests, but never paint it behind a live control.
class ParameterCellDelegate final : public QStyledItemDelegate
{
public:
    explicit ParameterCellDelegate(QTableWidget* table) : QStyledItemDelegate(table), table_(table) {}
protected:
    void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override
    {
        QStyledItemDelegate::initStyleOption(option, index);
        if (table_->cellWidget(index.row(), index.column())) option->text.clear();
    }
private:
    QTableWidget* table_;
};

class FilterTable final : public QTableWidget
{
public:
    using QTableWidget::QTableWidget;
    std::function<bool(QKeyEvent*)> shortcut;
    std::function<void(int)> dropRows;
protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        const auto* focus = QApplication::focusWidget();
        if (!qobject_cast<const QLineEdit*>(focus) && state() != EditingState && shortcut && shortcut(event)) return;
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

ComparisonWindow::ComparisonWindow(QWidget* parent, const QJsonArray& nodes, const QJsonObject& settings, Actions actions, bool powered, const QString& renderEndpoint)
    : QMainWindow(parent, Qt::Window), actions_(std::move(actions)), options_(settings), renderEndpoint_(renderEndpoint)
{
    setWindowTitle(u"EQ 스튜디오"_s);
    options_.remove("range");
    responseTimer_.setSingleShot(true);
    responseTimer_.setInterval(16);
    connect(&responseTimer_, &QTimer::timeout, this, [this] { refreshAnalysis(); });
    outputTimer_.setTimerType(Qt::PreciseTimer);
    outputTimer_.setInterval(OutputAnalysisIntervalMs);
    connect(&outputTimer_, &QTimer::timeout, this, [this] { pollAnalysis(); });
    setAttribute(Qt::WA_DeleteOnClose);
    setMinimumSize(640, 480);
    auto* surface = new QWidget;
    surface->setObjectName("comparisonSurface");
    setCentralWidget(surface);
    auto* root = new QVBoxLayout(surface);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    const auto tool = [](QHBoxLayout* row, Glyph icon, const QString& label, auto handler) {
        auto* button = new QToolButton;
        button->setIcon(glyph(icon));
        button->setIconSize(QSize(16, 16));
        button->setToolTip(label);
        button->setAccessibleName(label);
        button->setFocusPolicy(Qt::StrongFocus);
        row->addWidget(button);
        connect(button, &QToolButton::clicked, row->parentWidget(), handler);
        return button;
    };
    caption_ = new QWidget;
    caption_->setObjectName("studioHeader");
    caption_->setFixedHeight(44);
    auto* top = new QHBoxLayout(caption_);
    top->setContentsMargins(16, 0, 0, 0);
    top->setSpacing(6);
    top->addWidget(heading(u"EQ 스튜디오"_s));
    rateBadge_ = new QLabel(u"48 kHz"_s);
    rateBadge_->setProperty("pill", true);
    rateBadge_->setToolTip(u"응답 계산 기준 샘플레이트"_s);
    top->addWidget(rateBadge_);
    top->addStretch();
    tool(top, Glyph::folder, u"프리셋 관리"_s, [this] { openPanel(Panel::presets); });
    tool(top, Glyph::edit, u"APO 텍스트 편집"_s, [this] { openPanel(Panel::text); });
    tool(top, Glyph::analysis, u"응답 분석"_s, [this] { openPanel(Panel::analysis); });
    tool(top, Glyph::settings, u"스튜디오 설정"_s, [this] { openPanel(Panel::settings); });
#ifdef Q_OS_WIN
    const auto captionBtn = [this](Glyph icon, const QString& label, auto action) {
        auto* button = new QToolButton;
        button->setProperty("captionButton", true);
        button->setFixedSize(46, 44);
        button->setIcon(glyph(icon));
        button->setIconSize(QSize(16, 16));
        button->setFocusPolicy(Qt::StrongFocus);
        button->setToolTip(label);
        button->setAccessibleName(label);
        connect(button, &QToolButton::clicked, this, action);
        return button;
    };
    auto* winControls = new QWidget;
    auto* winButtons = new QHBoxLayout(winControls);
    winButtons->setContentsMargins(6, 0, 0, 0);
    winButtons->setSpacing(0);
    winButtons->addWidget(captionBtn(Glyph::minimize, u"최소화"_s, [this] { showMinimized(); }));
    maximize_ = captionBtn(Glyph::maximize, u"최대화"_s, [this] { toggleMaximize(); });
    winButtons->addWidget(maximize_);
    auto* closeBtn = captionBtn(Glyph::close, u"닫기"_s, [this] { close(); });
    closeBtn->setObjectName("captionClose");
    winButtons->addWidget(closeBtn);
    top->addWidget(winControls);
#else
    tool(top, Glyph::close, u"EQ 스튜디오 닫기"_s, [this] { close(); });
#endif
    root->addWidget(caption_);
#ifdef Q_OS_WIN
    SetWindowPos(reinterpret_cast<HWND>(winId()), nullptr, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    updateMaximizeButton();
#endif

    auto* workspace = new QWidget;
    auto* layout = new QVBoxLayout(workspace);
    layout->setContentsMargins(14, 10, 14, 10);
    layout->setSpacing(10);
    root->addWidget(workspace, 1);

    auto* tabRow = new QHBoxLayout;
    tabRow->setContentsMargins(0, 0, 0, 0);
    tabRow->setSpacing(6);
    tabs_ = new QTabBar;
    tabs_->setExpanding(false);
    tabs_->setUsesScrollButtons(true);
    tabs_->setElideMode(Qt::ElideRight);
    tabRow->addWidget(tabs_, 1);
    auto* addTabBtn = new QToolButton;
    addTabBtn->setIcon(glyph(Glyph::add));
    addTabBtn->setText(u"비교 EQ 추가"_s);
    addTabBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    addTabBtn->setToolTip(u"빈 EQ 탭 추가 (최대 16개) · Ctrl+V로 APO 텍스트 붙여넣기"_s);
    addTabBtn->setAccessibleName(u"비교 프리셋 추가"_s);
    tabRow->addWidget(addTabBtn);
    connect(addTabBtn, &QToolButton::clicked, this, [this] {
        if (session_.entries.size() >= 16) return;
        int suffix = 1;
        const auto label = [&] { return u"비교 EQ %1"_s.arg(suffix); };
        while (std::any_of(session_.entries.cbegin(), session_.entries.cend(),
            [&](const auto& entry) { return entry.name == label(); })) ++suffix;
        session_.add(label(), {});
        holdAudition();
        updateTabs();
    });
    layout->addLayout(tabRow);

    auto* splitter = new QSplitter(Qt::Vertical);
    splitter->setChildrenCollapsible(false);
    layout->addWidget(splitter, 1);
    auto* upper = new QWidget;
    upper->setObjectName("studioPlotCard");
    auto* upperLayout = new QVBoxLayout(upper);
    upperLayout->setContentsMargins(8, 8, 8, 8);
    splitter->addWidget(upper);
    auto* lower = new QWidget;
    auto* lowerLayout = new QHBoxLayout(lower);
    lowerLayout->setContentsMargins(0, 0, 0, 0);
    lowerLayout->setSpacing(10);
    splitter->addWidget(lower);
    splitter->setStretchFactor(0, 58);
    splitter->setStretchFactor(1, 42);
    graph_ = new ResponsePlot({}, upper);
    graph_->setMinimumHeight(160);
    graph_->setAccessibleName(u"EQ 스튜디오 응답, 48 kHz 가정"_s);
    upperLayout->addWidget(graph_, 1);
    tabs_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tabs_, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        const auto index = tabs_->tabAt(at);
        if (index <= 0) return;
        const auto id = tabs_->tabData(index).toString();
        QMenu menu(this);
        menu.addAction(u"이름 변경"_s, this, [this, id] { renamePreset(id); });
        menu.addAction(u"복제"_s, this, [this, id] { duplicatePreset(id); })->setEnabled(session_.entries.size() < 16);
        menu.addAction(u"비교에서 제거"_s, this, [this, id] { removePreset(id); })->setEnabled(session_.entries.size() > 1);
        menu.exec(tabs_->mapToGlobal(at));
    });
    connect(tabs_, &QTabBar::currentChanged, this, [this](int index) {
        if (index < 0) return;
        current().history.endGesture();
        held_ = false;
        resume_->hide();
        session_.original = index == 0;
        if (index) session_.selected = tabs_->tabData(index).toString();
        graph_->setSelectedHandle(-1);
        updateTable();
        refreshAnalysis();
    });

    auto* filters = new QWidget;
    auto* filtersLayout = new QVBoxLayout(filters);
    filtersLayout->setContentsMargins(0, 0, 0, 0);
    filtersLayout->setSpacing(6);

    auto* filterBar = new QHBoxLayout;
    filterBar->setContentsMargins(0, 0, 0, 0);
    filterBar->setSpacing(4);
    addFilterButton_ = new QPushButton(glyph(Glyph::add), u"필터 추가"_s);
    filterBar->addWidget(addFilterButton_);
    connect(addFilterButton_, &QPushButton::clicked, this, [this] { addFilter(); });
    detailFilterButton_ = new QToolButton;
    detailFilterButton_->setIcon(glyph(Glyph::edit));
    detailFilterButton_->setText(u"세부"_s);
    detailFilterButton_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    detailFilterButton_->setToolTip(u"선택한 필터 세부 편집"_s);
    connect(detailFilterButton_, &QToolButton::clicked, this, [this] {
        const auto rows = selectedRows();
        if (!rows.isEmpty()) advanced(rows.front());
    });
    filterBar->addWidget(detailFilterButton_);
    duplicateButton_ = new QToolButton;
    duplicateButton_->setIcon(glyph(Glyph::duplicate));
    duplicateButton_->setToolTip(u"선택한 필터 복제 (Ctrl+D)"_s);
    connect(duplicateButton_, &QToolButton::clicked, this, [this] { tableAction(TableAction::duplicate); });
    filterBar->addWidget(duplicateButton_);
    removeFilterButton_ = new QToolButton;
    removeFilterButton_->setIcon(glyph(Glyph::remove));
    removeFilterButton_->setToolTip(u"선택한 필터 삭제 (Delete)"_s);
    connect(removeFilterButton_, &QToolButton::clicked, this, [this] { tableAction(TableAction::remove); });
    filterBar->addWidget(removeFilterButton_);
    filterBar->addStretch();
    undoButton_ = new QToolButton;
    undoButton_->setIcon(glyph(Glyph::undo));
    undoButton_->setToolTip(u"실행 취소 (Ctrl+Z)"_s);
    connect(undoButton_, &QToolButton::clicked, this, [this] { tableAction(TableAction::undo); });
    filterBar->addWidget(undoButton_);
    redoButton_ = new QToolButton;
    redoButton_->setIcon(glyph(Glyph::redo));
    redoButton_->setToolTip(u"다시 실행 (Ctrl+Y)"_s);
    connect(redoButton_, &QToolButton::clicked, this, [this] { tableAction(TableAction::redo); });
    filterBar->addWidget(redoButton_);
    filtersLayout->addLayout(filterBar);

    auto* table = new FilterTable(0, 7);
    table_ = table;
    auto* parameterDelegate = new ParameterCellDelegate(table);
    for (const auto column : {Frequency, Gain, Width}) table->setItemDelegateForColumn(column, parameterDelegate);
    table->setAlternatingRowColors(true);
    table->setHorizontalHeaderLabels({{}, u"전원"_s, "#", u"필터 유형"_s, u"Frequency · Hz"_s, u"Gain · dB"_s, u"Q / BW / Slope"_s});
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(48);
    table->verticalHeader()->setMinimumSectionSize(42);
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
    table->setMinimumHeight(100);
    filtersLayout->addWidget(table, 1);
    lowerLayout->addWidget(filters, 1);

    auto* sidebar = new QWidget;
    sidebar->setObjectName("studioMeterRail");
    sidebar->setFixedWidth(122);
    auto* sidebarLayout = new QVBoxLayout(sidebar);
    sidebarLayout->setContentsMargins(10, 10, 10, 10);
    sidebarLayout->setSpacing(6);
    auto* preampTitle = new QLabel(u"Preamp · dB"_s);
    preampTitle->setAlignment(Qt::AlignCenter);
    preampTitle->setProperty("muted", true);
    sidebarLayout->addWidget(preampTitle);
    auto* scale = new QHBoxLayout;
    scale->setSpacing(4);
    preampSlider_ = new QSlider(Qt::Vertical);
    preampSlider_->setProperty("comparisonWheel", true);
    preampSlider_->setAccessibleName(u"Preamp (dB)"_s);
    preampSlider_->setRange(-240, 240);
    preampSlider_->setSingleStep(1);
    preampSlider_->setPageStep(10);
    auto* ticks = new QVBoxLayout;
    ticks->setContentsMargins(0, 0, 0, 18);
    auto* t24 = new QLabel("+24"); t24->setProperty("muted", true);
    auto* t0 = new QLabel("0"); t0->setProperty("muted", true);
    auto* tm24 = new QLabel("−24"); tm24->setProperty("muted", true);
    ticks->addWidget(t24);
    ticks->addStretch(1);
    ticks->addWidget(t0);
    ticks->addStretch(1);
    ticks->addWidget(tm24);
    scale->addWidget(preampSlider_);
    scale->addLayout(ticks);
    auto* meterColumn = new QVBoxLayout;
    meterColumn->setContentsMargins(0, 0, 0, 0);
    outputMeter_ = new OutputMeterWidget;
    meterColumn->addWidget(outputMeter_, 1);
    auto* dbfsLabel = new QLabel("dBFS");
    dbfsLabel->setProperty("muted", true);
    meterColumn->addWidget(dbfsLabel, 0, Qt::AlignHCenter);
    scale->addLayout(meterColumn, 1);
    sidebarLayout->addLayout(scale, 1);
    preamp_ = new QLineEdit;
    preamp_->setAlignment(Qt::AlignCenter);
    preamp_->setAccessibleName(u"Preamp 직접 입력"_s);
    sidebarLayout->addWidget(preamp_);
    auto* reset = new QPushButton(u"0 dB"_s);
    reset->setToolTip(u"Preamp를 0 dB로 초기화"_s);
    sidebarLayout->addWidget(reset);
    connect(reset, &QPushButton::clicked, this, [this] { setPreamp(0, false); });
    connect(preampSlider_, &QSlider::valueChanged, this, [this](int value) {
        if (!updating_) setPreamp(value / 10., preampSlider_->isSliderDown());
    });
    connect(preampSlider_, &QSlider::sliderReleased, this, [this] { current().history.endGesture(); });
    connect(preamp_, &QLineEdit::editingFinished, this, [this] {
        if (!preamp_->isModified()) return;
        bool ok{};
        const auto value = preamp_->text().trimmed().toDouble(&ok);
        preamp_->setModified(false);
        if (ok && std::isfinite(value)) setPreamp(value, false);
        else updateTable(selectedRows());
    });
    lowerLayout->addWidget(sidebar);

    connect(table_, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (!updating_) graph_->setSelectedHandle(row);
    });
    connect(table_, &QTableWidget::itemSelectionChanged, this, [this] {
        if (!updating_) updateStudioControls();
    });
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
    connect(QApplication::clipboard(), &QClipboard::dataChanged, this, [this] { copiedFilters_ = {}; });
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
        bool ok{};
        const auto value = item->text().trimmed().toDouble(&ok);
        if (ok) editParameter(item->row(), item->column(), value, false);
        else updateTable(selectedRows());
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
        menu.addAction(u"필터 붙여넣기"_s, this, [this] { tableAction(TableAction::paste); })->setEnabled(!copiedFilters_.isEmpty() || !QApplication::clipboard()->text().isEmpty());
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
    graph_->handleSelected = [this](int row) { selectFilter(row); };
    graph_->pointEdited = [this](int row) { advanced(row); };
    graph_->pointDeleted = [this](int row) { table_->selectRow(row); tableAction(TableAction::remove); };
    graph_->setFocusPolicy(Qt::StrongFocus);

    auto* footerBar = new QWidget;
    footerBar->setObjectName("studioBottomBar");
    auto* footer = new QHBoxLayout(footerBar);
    footer->setContentsMargins(16, 8, 16, 8);
    footer->setSpacing(12);
    auditionStatus_ = new QLabel;
    auditionStatus_->setTextFormat(Qt::PlainText);
    auditionStatus_->setWordWrap(true);
    footer->addWidget(auditionStatus_, 1);
    resume_ = new QPushButton(u"선택한 EQ 듣기"_s);
    resume_->setObjectName("resumeAudition");
    resume_->hide();
    footer->addWidget(resume_);
    connect(resume_, &QPushButton::clicked, this, [this] {
        held_ = false;
        resume_->hide();
        responseTimer_.stop();
        requested_.reset();
        refreshAnalysis();
    });
    auto* commit = commit_ = new QPushButton(ui::glyph(Glyph::save), u"최종 적용"_s);
    commit->setObjectName("primaryAction");
    commit->setMinimumHeight(32);
    commit->setToolTip(u"현재 EQ를 장치에 최종 반영하고 일반 편집기를 갱신합니다"_s);
    footer->addWidget(commit);
    root->addWidget(footerBar);
    connect(commit, &QPushButton::clicked, this, [this] { apply(); });

    session_.add(u"현재 EQ"_s, nodes);
    session_.selected = session_.entries.first().id;
    session_.selectInitial(powered, nodes);
    updateTabs();
}

ComparisonSlot& ComparisonWindow::current() { return *session_.find(session_.selected); }

void ComparisonWindow::setDark(bool dark)
{
    dark_ = dark;
    updateTabs();
}

bool ComparisonWindow::confirmDiscard(const ComparisonSlot& slot)
{
    return !slot.modified() || QMessageBox::question(this, u"EQ 스튜디오"_s,
        u"‘%1’의 저장하지 않은 변경을 버릴까요?"_s.arg(slot.name),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes;
}

bool ComparisonWindow::canClose()
{
    if (!session_.modified() && (!input_ || !input_->document()->isModified())) return true;
    QMessageBox dialog(QMessageBox::Question, u"EQ 스튜디오"_s,
        u"적용하거나 저장하지 않은 변경사항이 있습니다.\n변경사항을 버리고 닫을까요?"_s, QMessageBox::Yes | QMessageBox::No, this);
    dialog.setButtonText(QMessageBox::Yes, u"변경사항 버리기"_s);
    dialog.setButtonText(QMessageBox::No, u"계속 편집"_s);
    dialog.setDefaultButton(QMessageBox::No);
    dialog.setEscapeButton(QMessageBox::No);
    return dialog.exec() == QMessageBox::Yes;
}

void ComparisonWindow::closeEvent(QCloseEvent* event)
{
    if (!canClose()) { event->ignore(); return; }
    responseTimer_.stop();
    outputTimer_.stop();
    output_.stop();
    if (actions_.restore)
    {
        const auto error = actions_.restore();
        if (!error.isEmpty()) QMessageBox::warning(this, u"EQ 복원"_s, error);
    }
    for (auto* panel : panels_) panel->hide();
    event->accept();
}

void ComparisonWindow::updateTabs()
{
    const QSignalBlocker blocker(tabs_);
    while (tabs_->count()) tabs_->removeTab(0);
    tabs_->addTab(u"원본 오디오"_s);
    tabs_->setTabToolTip(0, u"장치의 EQ만 임시로 우회하여 원본 오디오를 청음합니다"_s);
    for (const auto& slot : session_.entries)
    {
        const int index = tabs_->addTab(slot.name);
        tabs_->setTabData(index, slot.id);
        tabs_->setTabToolTip(index, slot.name);
        tabs_->setTabTextColor(index, dark_ ? slot.color.lighter(160) : slot.color);
        if (!session_.original && slot.id == session_.selected) tabs_->setCurrentIndex(index);
    }
    if (session_.original) tabs_->setCurrentIndex(0);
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

void ComparisonWindow::showAtInitialGeometry()
{
    const auto* display = parentWidget() ? parentWidget()->screen() : screen();
    const auto area = display->availableGeometry();
    const QSize desired(qRound(area.width() * .62), qRound(area.height() * .74));
    setMinimumSize(minimumSize().boundedTo(area.size()));
    resize(desired.expandedTo(minimumSize()).boundedTo(area.size()));
    move(area.center() - QPoint(width() / 2, height() / 2));
    showNormal();
    if (auto* split = findChild<QSplitter*>())
    {
        const auto total = split->height();
        const auto graphHeight = qRound(total * .58);
        split->setSizes({graphHeight, total - graphHeight});
    }
    configureAnalysis();
}

#ifdef Q_OS_WIN
void ComparisonWindow::toggleMaximize()
{
    if (isMaximized()) showNormal();
    else showMaximized();
}

void ComparisonWindow::updateMaximizeButton()
{
    if (!maximize_) return;
    const auto label = isMaximized() ? u"복원"_s : u"최대화"_s;
    maximize_->setIcon(glyph(isMaximized() ? Glyph::restore : Glyph::maximize));
    maximize_->setToolTip(label);
    maximize_->setAccessibleName(label);
}

void ComparisonWindow::changeEvent(QEvent* event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange) updateMaximizeButton();
}

bool ComparisonWindow::nativeEvent(const QByteArray& type, void* message, qintptr* result)
{
    if (integratedCaptionEvent(*this, caption_, maximize_, *static_cast<const MSG*>(message), result)) return true;
    return QMainWindow::nativeEvent(type, message, result);
}
#endif

void ComparisonWindow::selectFilter(int row)
{
    if (row < 0 || row >= table_->rowCount()) return;
    table_->selectRow(row);
    table_->scrollToItem(table_->item(row, 0), QAbstractItemView::EnsureVisible);
}

void ComparisonWindow::setPreamp(double gain, bool gesture)
{
    if (session_.original) return;
    auto eq = comparisonEq(current().nodes);
    if (gain == eq.preampGain() && (gain != 0 || eq.preamp.isEmpty())) return;
    eq.preamp = QJsonObject{{"kind", 0}, {"enabled", true}, {"editorParameters", parameterText(gain) + " dB"}};
    setNodes(eq.nodes(), gesture, selectedRows());
}

void ComparisonWindow::updateTable(QList<int> selection)
{
    const QSignalBlocker blocker(table_), sliderBlock(preampSlider_);
    updating_ = true;
    const auto eq = comparisonEq(current().nodes);
    const auto pos = table_->currentIndex();
    table_->setRowCount(eq.filters.size());
    table_->setEnabled(!session_.original);
    preampSlider_->setEnabled(!session_.original);
    preamp_->setEnabled(!session_.original);
    addFilterButton_->setEnabled(!session_.original);
    commit_->setEnabled(!session_.original && static_cast<bool>(actions_.apply));
    for (int row = 0; row < eq.filters.size(); ++row)
    {
        const auto entry = eq.filters.at(row).toObject();
        const auto type = entry.value("type").toInt(5);
        const auto params = entry.value("editorParameters").toString();
        const bool active = entry.value("enabled").toBool(true);
        const bool gain = type >= 5 && (params.isEmpty() || params.contains(" Gain "));
        const auto width = params.contains(" BW Oct ") ? u"BW Oct"_s : params.contains(" Q ") || params.isEmpty() ?
            u"Q"_s : params.section(" Fc ", 0, 0).endsWith(" dB") ? u"Slope"_s : QString{};
        const QStringList cells{QString{}, QString{}, QString::number(row + 1), filterNames.value(type),
            parameterText(entry.value("hz").toDouble()), gain ? parameterText(entry.value("gain").toDouble()) : u"—"_s,
            width.isEmpty() ? u"—"_s : parameterText(entry.value("q").toDouble())};
        for (int column = 0; column < cells.size(); ++column)
        {
            auto* cell = table_->item(row, column);
            const bool created = !cell;
            if (!cell) cell = new QTableWidgetItem;
            cell->setText(cells[column]);
            cell->setForeground(active ? palette().color(QPalette::Text) : palette().color(QPalette::Disabled, QPalette::Text));
            auto flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
            if (column == Grip) { cell->setIcon(glyph(Glyph::grip)); flags |= Qt::ItemIsDragEnabled; }
            if (column == Power)
            {
                cell->setIcon(glyph(Glyph::power));
                cell->setText(active ? u"켬"_s : u"끔"_s);
                cell->setToolTip(active ? u"필터 끄기"_s : u"필터 켜기"_s);
            }
            if (column == Type)
            {
                cell->setIcon(shapeIcon(type, cell->foreground().color()));
                cell->setToolTip(params);
            }
            if (column == Width) cell->setData(Qt::UserRole, width);
            cell->setFlags(flags);
            if (created) table_->setItem(row, column, cell);
            const bool applicable = column == Frequency || (column == Gain && gain) || (column == Width && !width.isEmpty());
            auto* control = static_cast<ComparisonParameter*>(table_->cellWidget(row, column));
            if (!applicable)
            {
                if (control) table_->removeCellWidget(row, column);
                continue;
            }
            if (!control)
            {
                control = new ComparisonParameter;
                table_->setCellWidget(row, column, control);
                control->changed = [this, row, column](double value, bool gesture) { editParameter(row, column, value, gesture); };
                control->dial_.finished = [this] { current().history.endGesture(); };
                control->selected = [this, row, column] {
                    if (updating_ || row >= table_->rowCount()) return;
                    table_->setCurrentCell(row, column, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
                    graph_->setSelectedHandle(row);
                };
                control->dial_.selected = [this, row] {
                    if (!selectedRows().contains(row)) selectFilter(row);
                    graph_->setSelectedHandle(row);
                };
            }
            if (column == Frequency)
                control->configure(u"Frequency (Hz)"_s, entry.value("hz").toDouble(), 20, 20000, true, 1000, 2);
            else if (column == Gain)
                control->configure(u"Gain (dB)"_s, entry.value("gain").toDouble(), -24, 24, false, 0, 2);
            else
            {
                const auto reset = width == "Slope" ? 12. : width == "BW Oct" ? 1. :
                    type == 3 ? 30. : type <= 2 ? std::sqrt(.5) : 1.;
                control->configure(width, entry.value("q").toDouble(), .01, width == "Slope" ? 24. : 60., true, reset, width == "Slope" ? 2 : 3);
            }
            if (control->property("inactiveFilter").toBool() != !active)
            {
                control->setProperty("inactiveFilter", !active);
                control->setStyleSheet(active ? QString{} : QStringLiteral("QLineEdit { color: palette(text); border-style: dashed; }"));
            }
        }
    }
    table_->clearSelection();
    if (pos.isValid() && pos.row() < table_->rowCount())
        table_->selectionModel()->setCurrentIndex(table_->model()->index(pos.row(), pos.column()), QItemSelectionModel::NoUpdate);
    for (const auto row : selection)
        if (row >= 0 && row < table_->rowCount())
            table_->selectionModel()->select(table_->model()->index(row, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
    preamp_->setToolTip(parameterText(eq.preampGain()));
    if (!preamp_->hasFocus() || !preamp_->isModified())
        preamp_->setText(parameterDisplayText(eq.preampGain(), 2));
    preampSlider_->setValue(qRound(eq.preampGain() * 10));
    updating_ = false;
    updateStudioControls();
}

void ComparisonWindow::updateStudioControls()
{
    const bool editable = !session_.original;
    const bool hasSelection = editable && !selectedRows().isEmpty();
    const auto& slot = current();
    if (undoButton_) undoButton_->setEnabled(editable && slot.history.canUndo());
    if (redoButton_) redoButton_->setEnabled(editable && slot.history.canRedo());
    if (detailFilterButton_) detailFilterButton_->setEnabled(hasSelection);
    if (duplicateButton_) duplicateButton_->setEnabled(hasSelection);
    if (removeFilterButton_) removeFilterButton_->setEnabled(hasSelection);
}

void ComparisonWindow::editParameter(int row, int column, double value, bool gesture)
{
    if (session_.original || !std::isfinite(value) || row < 0 || row >= table_->rowCount()) return;
    const auto field = QStringList{"hz", "gain", "q"}.value(column - Frequency);
    if (field.isEmpty() || !table_->cellWidget(row, column)) return;
    const auto mode = table_->item(row, column)->data(Qt::UserRole);
    auto eq = comparisonEq(current().nodes);
    auto rows = selectedRows();
    if (!rows.contains(row)) rows = {row};
    for (const auto selected : rows)
    {
        const auto* cell = table_->item(selected, column);
        if (!table_->cellWidget(selected, column) || !cell || cell->data(Qt::UserRole) != mode) continue;
        const auto next = editComparisonFilter(eq.filters.at(selected).toObject(), field, parameterText(value));
        if (next.isEmpty()) { updateTable(rows); return; }
        eq.filters.replace(selected, next);
    }
    setNodes(eq.nodes(), gesture, rows);
}

void ComparisonWindow::setNodes(const QJsonArray& nodes, bool gesture, QList<int> selection)
{
    if (session_.original) return;
    const auto error = validateComparison(nodes);
    if (!error.isEmpty())
    {
        if (!gesture) QMessageBox::warning(this, u"EQ 스튜디오"_s, error);
        updateTable(selection);
        if (gesture) refreshAnalysis();
        return;
    }
    auto& slot = current();
    if (slot.nodes != nodes)
    {
        slot.history.record(slot.nodes, gesture);
        slot.nodes = nodes;
        tabs_->setTabText(tabs_->currentIndex(), slot.name);
    }
    updateTable(selection);
    if (gesture)
    {
        if (!responseTimer_.isActive()) responseTimer_.start();
    }
    else refreshAnalysis();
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

void ComparisonWindow::keyPressEvent(QKeyEvent* event)
{
    const auto* focus = QApplication::focusWidget();
    if (event->matches(QKeySequence::Paste) && !qobject_cast<const QLineEdit*>(focus) &&
        !qobject_cast<const QPlainTextEdit*>(focus) && !qobject_cast<const QAbstractSpinBox*>(focus))
    {
        tableAction(TableAction::paste);
        return;
    }
    QMainWindow::keyPressEvent(event);
}

void ComparisonWindow::tableAction(TableAction action)
{
    if (action == TableAction::paste && copiedFilters_.isEmpty())
    {
        const auto text = QApplication::clipboard()->text();
        if (text.trimmed().isEmpty()) return;
        const auto parsed = importComparisonText(text);
        const auto error = parsed.errors.isEmpty() ? validateComparison(parsed.nodes) : parsed.errors.mid(0, 4).join(u'\n');
        if (!error.isEmpty())
        {
            QMessageBox::warning(this, u"EQ 붙여넣기"_s, error);
            return;
        }
        if (parsed.nodes.isEmpty()) return;
        if (session_.original)
        {
            if (session_.entries.size() >= 16)
            {
                QMessageBox::warning(this, u"EQ 붙여넣기"_s, u"비교 EQ 탭을 하나 닫은 후 다시 시도하세요."_s);
                return;
            }
            holdAudition();
            session_.add(u"붙여넣은 EQ"_s, {});
            updateTabs();
        }
        auto eq = comparisonEq(current().nodes);
        const auto source = comparisonEq(parsed.nodes);
        if (!source.preamp.isEmpty())
        {
            if (eq.preamp.isEmpty()) eq.preampPosition = eq.filters.size() + source.preampPosition;
            eq.preamp = source.preamp;
        }
        QList<int> added;
        for (const auto& filter : source.filters)
        {
            added.append(int(eq.filters.size()));
            eq.filters.append(filter);
        }
        setNodes(eq.nodes(), false, added);
        return;
    }
    if (session_.original) return;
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
        result.filters = eq.filters;
        result.preamp = eq.preampGain();
        for (const auto& filter : eq.filters)
            if (filter.toObject().value("type").toInt() >= 5)
                result.maxGain = std::max(result.maxGain, std::abs(filter.toObject().value("gain").toDouble()));
        ResponseCalculator calculator;
        calculator.rebuild(eq.filters, 600, false, analysisRate_);
        result.points = calculator.combined();
        result.peak = calculator.valid() ? maximumResponse(result.points, result.preamp) : ResponsePeak{};
        for (auto& point : result.points) point.ry() += result.preamp;
        const auto sample = [&](double hz) {
            result.samples.push_back(calculator.valid() ? calculator.gainAt(hz) + result.preamp : qQNaN());
        };
        const auto upper = std::min(20000., analysisRate_ * .49999);
        for (int i = 0; 20 * std::pow(2.0, i / 24.0) < upper; ++i) sample(20 * std::pow(2.0, i / 24.0));
        sample(upper);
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
    double editableGain = 0, preampRange = 0;
    for (const auto& slot : session_.entries)
    {
        const auto correction = offset(slot);
        const auto& data = *measurements.find(slot.id);
        if (!slot.visible || !data.peak.valid) continue;
        auto points = data.points;
        if (options_.value("matchedResponse").toBool())
            for (auto& point : points) point.ry() += correction;
        const auto color = dark_ ? slot.color.lighter(160) : slot.color;
        curves.append({slot.name, color, std::move(points), !session_.original && slot.id == session_.selected});
        preampRange = std::max(preampRange, std::abs(data.preamp +
            (options_.value("matchedResponse").toBool() ? correction : 0)));
        editableGain = std::max(editableGain, data.maxGain);
    }
    const auto& selected = *measurements.find(session_.selected);
    graph_->setFilters(!session_.original && current().visible ? selected.filters : QJsonArray{});
    graph_->setComparison(std::move(curves), editableGain, preampRange,
        options_.value("difference").toBool(true), options_.value("clippingFill").toBool(true));
    refreshPanels();
    requestAudition();
}

void ComparisonWindow::apply()
{
    if (session_.original || !actions_.apply) return;
    refreshAnalysis();
    const auto id = current().id;
    const auto nodes = comparisonForCommit(current().nodes);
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
    slot->nodes = slot->cleanNodes = nodes;
    slot->cleanName = slot->name;
    held_ = false;
    resume_->hide();
    requested_ = currentAudition();
    updateTabs();
    auditionStatus_->clear();
}
void ComparisonWindow::auditionFinished(const QString& error)
{
    if (!error.isEmpty()) { auditionStatus_->setText(error); return; }
    if (held_) return;
    if (session_.original) auditionStatus_->setText(u"원본 오디오 우회 중 (임시)"_s);
    else if (current().modified()) auditionStatus_->setText(u"임시 청음 중 · 미적용 변경 있음"_s);
    else auditionStatus_->setText(u"임시 청음 중"_s);
}

void ComparisonWindow::stopAuditionForDeviceChange()
{
    const auto result = actions_.restore ? actions_.restore() : QString{};
    actions_.restore = {};
    held_ = false;
    resume_->hide();
    actions_.audition = {};
    actions_.apply = {};
    commit_->setEnabled(false);
    auditionFinished(result.isEmpty() ? u"장치가 변경되어 이전 설정을 복원했습니다. 다시 연결한 뒤 EQ 스튜디오를 새로 열어 주세요."_s : result);
}

AuditionEdit ComparisonWindow::currentAudition() const
{
    if (session_.original) return {{}, 0, false};
    const auto slot = std::find_if(session_.entries.cbegin(), session_.entries.cend(),
        [this](const ComparisonSlot& candidate) { return candidate.id == session_.selected; });
    if (slot == session_.entries.cend()) return {{}, 0, false};
    const auto mode = options_.value("matching").toInt();
    const double gain = mode == 1 ? matches_.value(slot->id).gain : mode == 2 ? slot->manualGain : 0.;
    return {slot->nodes, gain, true};
}

void ComparisonWindow::holdAudition()
{
    if (!actions_.audition || !requested_) return;
    held_ = true;
    responseTimer_.stop();
    resume_->show();
    auditionStatus_->setText(u"이전 소리 유지 중 · 선택한 EQ는 아직 들리지 않습니다."_s);
}

void ComparisonWindow::requestAudition()
{
    if (!actions_.audition || held_) return;
    const auto next = currentAudition();
    if (requested_ && next == *requested_) return;
    requested_ = next;
    auditionStatus_->setText(u"임시 설정 적용 중"_s);
    actions_.audition(next);
}

void ComparisonWindow::configureAnalysis()
{
    const auto mode = qBound(0, options_.value("spectrumMode").toInt(1), 2);
    const bool meter = options_.value("outputMeter").toBool();
    outputTimer_.stop();
    output_.stop();
    outputSequence_ = 0;
    rateMeasured_ = false;
    if (analysisRate_ != 48000)
    {
        analysisRate_ = 48000;
        analysis_.clear();
        graph_->setSampleRate(analysisRate_);
    }
    if (rateBadge_) rateBadge_->setText(u"48 kHz"_s);
    graph_->setAccessibleName(u"EQ 스튜디오 응답, 48 kHz 가정"_s);
    refreshAnalysis();
    graph_->setSpectrum(0, {});
    outputMeter_->showMeasurement({});
    if ((mode || meter) && !renderEndpoint_.isEmpty())
    {
        output_.start(renderEndpoint_, mode, options_.value("fftSize").toInt(8192));
        if (captureStatus_) captureStatus_->setText(u"선택한 출력 장치를 여는 중"_s);
        outputTimer_.start();
    }
    else if (captureStatus_)
        captureStatus_->setText(renderEndpoint_.isEmpty() ? u"출력 장치를 선택하면 루프백을 사용할 수 있습니다."_s : u"출력 분석 꺼짐"_s);
}

void ComparisonWindow::pollAnalysis()
{
    auto reading = output_.latest();
    if (!reading.error.isEmpty())
    {
        if (captureStatus_) captureStatus_->setText(reading.error);
        graph_->setSpectrum(0, {});
        outputMeter_->showMeasurement({});
        outputTimer_.stop();
        output_.stop();
        rateMeasured_ = false;
        if (rateBadge_) rateBadge_->setText(u"48 kHz"_s);
        graph_->setAccessibleName(u"EQ 스튜디오 응답, 48 kHz 가정"_s);
        if (analysisRate_ != 48000)
        {
            analysisRate_ = 48000;
            analysis_.clear();
            graph_->setSampleRate(analysisRate_);
            refreshAnalysis();
        }
        return;
    }
    if (!reading.active || reading.sequence == outputSequence_) return;
    outputSequence_ = reading.sequence;
    if (!rateMeasured_ || reading.rate != analysisRate_)
    {
        rateMeasured_ = true;
        analysisRate_ = reading.rate;
        analysis_.clear();
        graph_->setSampleRate(reading.rate);
        if (rateBadge_) rateBadge_->setText(u"%1 Hz"_s.arg(reading.rate));
        graph_->setAccessibleName(u"EQ 스튜디오 응답, %1 Hz 출력 믹스 기준"_s.arg(reading.rate));
        refreshAnalysis();
    }
    if (captureStatus_)
    {
        QStringList levels;
        for (int i = 0; i < reading.meterChannels; ++i)
            levels.append(QString::number(20 * std::log10(std::max(1e-5f, reading.peaks[i])), 'f', 1));
        const auto label = reading.meterChannels == 2 ? u"L / R"_s : u"채널 최대"_s;
        captureStatus_->setText(u"WASAPI 루프백 · %1 Hz · %2 %3 dBFS"_s.arg(reading.rate).arg(label, levels.join(" / ")));
    }
    graph_->setSpectrum(reading.rate, std::move(reading.spectrum));
    if (options_.value("outputMeter").toBool()) outputMeter_->showMeasurement(std::move(reading));
}

}
