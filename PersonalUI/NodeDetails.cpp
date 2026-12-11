#include "MainWindow.h"
#include "Core/Config/ApoConfig.h"
#include "EditorWidgets.h"
#include "InlineEditor.h"
#include "ResponsePlot.h"
#include "Core/Config/TrustedVst.h"
#include "Theme.h"
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QTableWidget>
#include <QTextEdit>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>

using namespace Qt::StringLiterals;

namespace ui
{
namespace
{
const QStringList filterNames{u"Low-pass filter"_s, u"High-pass filter"_s, u"Band-pass filter"_s,
    u"Notch filter"_s, u"All-pass filter"_s, u"Peaking filter"_s, u"Low-shelf filter"_s, u"High-shelf filter"_s};

QDoubleSpinBox* number(double lo, double hi, double value, const QString& suffix = {})
{
    auto* spin = new QDoubleSpinBox;
    spin->setRange(lo, hi);
    spin->setValue(value);
    spin->setSuffix(suffix);
    return spin;
}
}

void Window::vstDetails(QVBoxLayout* layout, int index, const QJsonObject& node)
{
    const auto plugin = node.value("pluginFile").toString();
    const auto path = ui::trustedPluginPath(plugin);
    auto* select = new QPushButton(ui::glyph(ui::Glyph::folder), u"파일 선택"_s);
    select->setToolTip(path.isEmpty() ? plugin : QDir::toNativeSeparators(path));
    connect(select, &QPushButton::clicked, this, [this, index] {
        const auto root = ui::protectedVstRoot();
        if (root.isEmpty()) { QMessageBox::warning(this, "personalAPO", u"개발용 APO 설치를 확인하세요."_s); return; }
        const auto chosen = QFileDialog::getOpenFileName(this, u"VST2 x64 DLL 선택"_s, root, "VST2 (*.dll)");
        if (chosen.isEmpty()) return;
        const auto file = QDir(root).relativeFilePath(chosen);
        if (ui::trustedPluginPath(file).isEmpty())
        {
            QMessageBox::warning(this, "personalAPO", u"보호된 VSTPlugins 폴더의 x64 DLL을 선택하세요."_s);
            return;
        }
        auto updated = nodes_.at(index).toObject();
        if (updated.value("pluginFile").toString() != file) updated.remove("pluginState");
        updated["pluginFile"] = file;
        updated["name"] = QFileInfo(file).completeBaseName();
        replace(index, updated);
    });
    const auto store = [this, index, plugin](const QString& state) {
        if (index >= nodes_.size() || !ui::validPluginState(state)) return;
        auto next = nodes_;
        auto updated = next.at(index).toObject();
        if (updated.value("pluginFile").toString() != plugin) return;
        updated["pluginState"] = state;
        next.replace(index, updated);
        change(next, false, true);
    };
    if (!path.isEmpty() && ui::validPluginState(node.value("pluginState").toString()))
    {
        if (auto* editor = ui::inlineVst(path, node.value("pluginState").toString(), store))
            layout->addWidget(editor, 0, Qt::AlignLeft);
    }
    else
    {
        auto* settings = new QPushButton(ui::glyph(ui::Glyph::settings), u"플러그인 설정 열기"_s);
        settings->setObjectName("vstSettings");
        settings->setEnabled(!plugin.isEmpty());
        layout->addWidget(settings, 0, Qt::AlignLeft);
        connect(settings, &QPushButton::clicked, this, [this, plugin, path] {
            QMessageBox::warning(this, "personalAPO", path.isEmpty()
                ? u"보호 경로에서 호환되는 VST2 x64 DLL을 찾지 못했습니다: %1"_s.arg(plugin)
                : u"저장된 VST 파라미터 또는 ChunkData 형식이 유효하지 않습니다."_s);
        });
    }
    auto* row = new QHBoxLayout;
    const auto shownPath = QDir::toNativeSeparators(path.isEmpty() ? plugin : path);
    class ElidePath final : public QLabel
    {
    public:
        using QLabel::QLabel;
    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter painter(this);
            painter.setPen(palette().color(foregroundRole()));
            painter.drawText(contentsRect(), Qt::AlignVCenter,
                fontMetrics().elidedText(text(), Qt::ElideMiddle, contentsRect().width()));
        }
    };
    // Keep the path's full text for accessibility while painting only what fits.
    auto* pathLabel = new ElidePath(shownPath.isEmpty() ? u"선택한 파일 없음"_s : shownPath);
    pathLabel->setObjectName("vstPath");
    pathLabel->setTextFormat(Qt::PlainText);
    pathLabel->setToolTip(shownPath);
    pathLabel->setAccessibleName(shownPath);
    pathLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    row->addWidget(pathLabel, 1);
    row->addWidget(select);
    layout->addLayout(row);
}

void Window::nodeDetails(QVBoxLayout* layout, int index, int kind, const QJsonObject& node, QLabel* summary)
{
    if (auto* editor = ui::inlineEditor(node, ui::installedConfigPath(),
        [this, index, summary, owner = layout->parentWidget()](const QJsonObject& edited) {
            if (owner->isHidden() || index >= nodes_.size()) return;
            auto next = nodes_;
            auto latest = next.at(index).toObject();
            latest["editorParameters"] = edited.value("editorParameters");
            if (latest.contains("text")) latest["legacyText"] = latest.take("text");
            next.replace(index, latest);
            change(next, false, true);
            summary->setText(ui::nodeSummary(latest));
        }))
    {
        layout->addWidget(editor);
        return;
    }
    if (kind == 8) vstDetails(layout, index, node);
    else if (kind == 4)
    {
        auto* button = new QPushButton(u"대상 채널 선택"_s);
        layout->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, index, node] {
            QDialog dialog(this);
            dialog.setWindowTitle(u"채널 선택"_s);
            auto* rows = new QVBoxLayout(&dialog);
            rows->addWidget(new QLabel(u"선택 항목이 없으면 전체 채널을 사용합니다."_s));
            QList<QCheckBox*> options;
            for (const auto& name : ui::standardChannels())
            {
                auto* item = new ui::KeyboardCheckBox(name);
                item->setChecked(node.value("channels").toArray().contains(QJsonValue(name)));
                rows->addWidget(item);
                options.push_back(item);
            }
            auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
            rows->addWidget(buttons);
            connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
            connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
            if (dialog.exec() != QDialog::Accepted) return;
            QJsonArray channels;
            for (auto* option : options)
                if (option->isChecked()) channels.append(option->text());
            auto updated = node;
            updated["channels"] = channels;
            if (updated.contains("text")) updated["legacyText"] = updated.take("text");
            replace(index, updated);
        });
    }
    else if (kind == 5)
    {
        layout->addWidget(new QLabel(u"행은 대상, 열은 입력입니다. 모두 0인 행은 변경하지 않습니다."_s));
        const auto& channels = ui::standardChannels();
        const int count = static_cast<int>(channels.size());
        auto* matrix = new QTableWidget(count, count);
        matrix->setHorizontalHeaderLabels(channels);
        matrix->setVerticalHeaderLabels(channels);
        matrix->horizontalHeader()->setMinimumSectionSize(44);
        matrix->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        matrix->setMinimumHeight(220);
        layout->addWidget(matrix);
        const auto current = node.value("matrix").toObject();
        for (int row = 0; row < count; ++row)
            for (int column = 0; column < count; ++column)
            {
                const auto target = channels.at(row);
                const auto source = channels.at(column);
                const auto value = current.value(target).toObject().value(source).toDouble();
                auto* coefficient = number(-100, 100, value);
                coefficient->setDecimals(6);
                coefficient->setValue(value);
                coefficient->setSingleStep(0.01);
                coefficient->setKeyboardTracking(true);
                matrix->setCellWidget(row, column, coefficient);
                connect(coefficient, &QDoubleSpinBox::valueChanged, this, [this, index, target, source](double gain) {
                    auto next = nodes_;
                    auto updated = next.at(index).toObject();
                    auto routing = updated.value("matrix").toObject();
                    auto inputs = routing.value(target).toObject();
                    if (gain != 0) inputs[source] = gain;
                    else inputs.remove(source);
                    if (inputs.isEmpty()) routing.remove(target);
                    else routing[target] = inputs;
                    updated.remove("importedCopy");
                    updated["matrix"] = routing;
                    if (updated.contains("text")) updated["legacyText"] = updated.take("text");
                    next.replace(index, updated);
                    change(next, false, true);
                });
            }
    }
    else if ((kind == 1 || kind == 3) && !node.contains("text"))
    {
        const auto filters = node.value("filters").toArray();
        const auto editList = [this, index](auto edit, bool rebuild = true, bool continuous = false) {
            auto next = nodes_;
            auto latest = next.at(index).toObject();
            auto filters = latest.value("filters").toArray();
            edit(filters);
            latest["filters"] = filters;
            next.replace(index, latest);
            change(next, rebuild, continuous);
        };
        ResponsePlot* plot = nullptr;
        if (kind == 1)
        {
            plot = new ResponsePlot(filters, layout->parentWidget());
            plot->setResponseEnabled(node.value("enabled").toBool(true));
            plot->pointDeleted = [editList](int row) {
                editList([&](QJsonArray& next) { if (row >= 0 && row < next.size()) next.removeAt(row); });
            };
            layout->addWidget(plot);
        }
        QList<QWidget*> editors;
        const auto add = [editList](int type, double hz, double gain) {
            editList([&](QJsonArray& next) {
                next.append(ui::newFilter(type, hz, gain));
            });
        };
        if (kind == 1 || filters.isEmpty())
        {
            const auto chooseType = [this, add](double hz, double gain) {
                QMenu menu(this);
                for (int type = 0; type < filterNames.size(); ++type)
                    menu.addAction(filterNames[type], this, [add, type, hz, gain] { add(type, hz, gain); });
                menu.exec(QCursor::pos());
            };
            if (plot) plot->pointAdded = chooseType;
            auto* addFilter = new QPushButton(ui::glyph(ui::Glyph::add), u"필터 추가"_s);
            connect(addFilter, &QPushButton::clicked, this, [chooseType] { chooseType(1000, 0); });
            layout->addWidget(addFilter, 0, Qt::AlignLeft);
        }
        auto* filterPanel = new NodePanel;
        auto* filterRows = new QVBoxLayout(filterPanel);
        filterRows->setContentsMargins(0, 0, 0, 0);
        filterRows->setSpacing(5);
        layout->addWidget(filterPanel);
        filterPanel->moved = [editList, count = filters.size()](int from, int to) {
            if (from < 0 || from >= count || to < 0 || to > count || from == to || from + 1 == to) return;
            editList([&](QJsonArray& next) { next.insert(to > from ? to - 1 : to, next.takeAt(from)); });
        };
        for (int row = 0; row < filters.size(); ++row)
        {
            const auto filter = filters.at(row).toObject();
            auto* filterCard = new QWidget;
            filterCard->setObjectName("filterCard");
            auto* filterLayout = new QVBoxLayout(filterCard);
            filterLayout->setContentsMargins(8, 5, 8, 7);
            filterLayout->setSpacing(4);
            auto* actions = new QHBoxLayout;
            auto* enabled = new ui::ToggleSwitch;
            const auto type = filter.value("type").toInt(5);
            enabled->setAccessibleName(filterNames.value(type) + u" 활성화"_s);
            enabled->setChecked(filter.value("enabled").toBool(true));
            actions->addWidget(enabled);
            actions->addWidget(new QLabel(filterNames.value(type)));
            connect(enabled, &QCheckBox::clicked, this, [editList, row, plot](bool on) {
                editList([&](QJsonArray& next) {
                    auto entry = next.at(row).toObject();
                    entry["enabled"] = on;
                    next.replace(row, entry);
                    if (plot) plot->setFilters(next);
                }, false);
            });
            actions->addStretch();
            auto* remove = new QToolButton;
            remove->setIcon(ui::glyph(ui::Glyph::remove));
            remove->setToolTip(u"필터 삭제"_s);
            remove->setAccessibleName(remove->toolTip());
            actions->addWidget(remove);
            connect(remove, &QToolButton::clicked, this, [editList, row] {
                editList([&](QJsonArray& next) { next.removeAt(row); });
            });
            if (kind == 1) actions->addWidget(new DragHandle(row, filterPanel));
            filterLayout->addLayout(actions);
            auto* editor = ui::inlineFilter(filter, [editList, row, plot, owner = layout->parentWidget()](const QJsonObject& edited) {
                if (owner->isHidden()) return;
                editList([&](QJsonArray& next) {
                    auto merged = next.at(row).toObject();
                    for (auto field = edited.begin(); field != edited.end(); ++field)
                        if (field.key() != "enabled") merged[field.key()] = field.value();
                    next.replace(row, merged);
                    if (plot) plot->setFilters(next);
                }, false, true);
            });
            filterLayout->addWidget(editor);
            filterRows->addWidget(filterCard);
            editors.append(editor);
        }
        if (plot) plot->pointMoved = [editors](int row, double hz, double gain) {
            if (row < 0 || row >= editors.size()) return;
            auto* editor = editors.at(row);
            editor->findChild<QDoubleSpinBox*>("freqSpinBox")->setValue(hz);
            auto* gainControl = editor->findChild<QDoubleSpinBox*>("gainSpinBox");
            if (gainControl->isEnabled() && !gainControl->isHidden()) gainControl->setValue(gain);
        };
    }
    else
    {
        if (kind == 7 || kind == 8 || kind == 9)
        {
            auto* selectFile = new QPushButton(kind == 7 ? u"임펄스 응답 파일 선택"_s : u"참조 파일 선택 (초안)"_s);
            layout->addWidget(selectFile);
            connect(selectFile, &QPushButton::clicked, this, [this, index, node, kind] {
                const auto path = QFileDialog::getOpenFileName(this, u"참조 파일"_s, {},
                    kind == 7 ? "Impulse (*.wav *.flac)" : kind == 8 ? "VST (*.dll)" : "APO (*.txt)");
                if (path.isEmpty()) return;
                auto updated = node;
                const QString command = kind == 7 ? "Convolution: " : kind == 8 ? "VSTPlugin: Library " : "Include: ";
                updated["referencePath"] = path;
                updated["text"] = command + path;
                replace(index, updated);
            });
        }
        if (kind == 9)
        {
            auto* fileEdit = new QPushButton(u"Include 복사본 편집"_s);
            layout->addWidget(fileEdit);
            connect(fileEdit, &QPushButton::clicked, this, [this, index, node] {
                auto content = node.value("includeDraft").toString();
                if (!node.contains("includeDraft"))
                {
                    QFile file(node.value("referencePath").toString());
                    if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024)
                    {
                        QMessageBox::warning(this, "personalAPO", u"먼저 읽을 수 있는 설정 파일을 선택하세요."_s);
                        return;
                    }
                    content = QString::fromUtf8(file.readAll());
                }
                bool ok = false;
                const auto draft = QInputDialog::getMultiLineText(this, u"Include 초안"_s,
                    u"원본 파일은 변경되지 않습니다."_s, content, &ok);
                if (!ok) return;
                auto updated = node;
                updated["includeDraft"] = draft;
                replace(index, updated);
            });
        }
        auto* edit = new QPushButton(kind >= 10 ? u"텍스트 편집"_s : u"APO 명령어 텍스트 편집 (초안)"_s);
        layout->addWidget(edit);
        connect(edit, &QPushButton::clicked, this, [this, index, node] {
            bool ok = false;
            const auto command = QInputDialog::getMultiLineText(this, u"APO 텍스트"_s, u"명령어 또는 주석"_s,
                node.value("text").toString(), &ok);
            if (!ok) return;
            auto updated = node;
            updated["text"] = command;
            replace(index, updated);
        });
    }
}
}
