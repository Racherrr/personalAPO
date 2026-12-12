#include "ComparisonWindow.h"
#include "EditorLabels.h"
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QApplication>
#include <QTextDocument>
#include <QTimer>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace ui
{
namespace
{
void button(QHBoxLayout* row, QObject* context, const QString& title, const std::function<void()>& action)
{
    auto* widget = new QPushButton(title);
    row->addWidget(widget);
    QObject::connect(widget, &QPushButton::clicked, context, action);
}
}

void ComparisonWindow::openPanel(Panel panel)
{
    const auto index = static_cast<int>(panel);
    if (!panels_.contains(index))
    {
        auto* dialog = new QDialog(this, Qt::Window);
        dialog->setWindowTitle(QStringList{u"프리셋 관리"_s, u"APO 텍스트 편집"_s, u"응답 분석"_s, u"스튜디오 설정"_s}[index]);
        dialog->resize(panel == Panel::settings ? QSize(510, 580) : QSize(640, 440));
        auto* layout = new QVBoxLayout(dialog);
        layout->setContentsMargins(14, 12, 14, 12);
        layout->setSpacing(8);
        panels_.insert(index, dialog);
        switch (panel)
        {
        case Panel::presets: createPresetPanel(layout); break;
        case Panel::text: createTextPanel(layout); break;
        case Panel::analysis: createAnalysisPanel(layout); break;
        case Panel::settings: createSettingsPanel(layout); break;
        }
    }
    auto* dialog = panels_.value(index);
    if (dialog->isMinimized()) dialog->showNormal();
    else dialog->show();
    refreshPanels();
    dialog->raise();
    dialog->activateWindow();
}

void ComparisonWindow::createPresetPanel(QVBoxLayout* layout)
{
    search_ = new QLineEdit;
    search_->setPlaceholderText(u"저장된 프리셋 검색"_s);
    search_->setAccessibleName(search_->placeholderText());
    layout->addWidget(search_);
    presetList_ = new QListWidget;
    presetList_->setAccessibleName(u"저장된 프리셋"_s);
    layout->addWidget(presetList_, 1);
    connect(search_, &QLineEdit::textChanged, this, [this] { refreshPanels(); });
    connect(presetList_, &QListWidget::itemDoubleClicked, this, [this] { usePreset(false); });
    auto* browse = new QHBoxLayout;
    button(browse, this, u"현재 탭에 불러오기"_s, [this] { usePreset(false); });
    button(browse, this, u"새 비교 EQ 탭에 불러오기"_s, [this] { usePreset(true); });
    layout->addLayout(browse);
    auto* actions = new QHBoxLayout;
    button(actions, this, u"탭 복제"_s, [this] { duplicatePreset(current().id); });
    button(actions, this, u"탭 이름 변경"_s, [this] { renamePreset(current().id); });
    button(actions, this, u"저장"_s, [this] { savePreset(false); });
    button(actions, this, u"다른 이름으로 저장"_s, [this] { savePreset(true); });
    button(actions, this, u"비교 EQ 탭 제거"_s, [this] { removePreset(current().id); });
    layout->addLayout(actions);
}

void ComparisonWindow::usePreset(bool add)
{
    if (!presetList_->currentItem() || (add && session_.entries.size() >= 16)) return;
    const auto name = presetList_->currentItem()->text();
    const auto object = savedPresets_.value(name).toObject();
    const auto nodes = object.value("nodes").toArray();
    const auto error = validateComparison(nodes);
    if (!error.isEmpty()) { QMessageBox::information(this, u"프리셋 불러오기"_s, error); return; }
    if (add) session_.add(name, nodes, name).savedPreset = object;
    else
    {
        auto& slot = current();
        if (!confirmDiscard(slot)) return;
        slot.history.reset();
        slot.history.endGesture();
        slot.nodes = slot.cleanNodes = nodes;
        slot.name = slot.cleanName = slot.savedName = name;
        slot.savedPreset = object;
        session_.original = false;
    }
    updateTabs();
}

void ComparisonWindow::savePreset(bool saveAs)
{
    if (session_.original)
    {
        QMessageBox::information(this, u"프리셋 저장"_s, u"저장할 편집 탭을 선택하세요."_s);
        return;
    }
    auto& slot = current();
    QString name = saveAs || slot.savedName.isEmpty() ? slot.name : slot.savedName;
    saveAs |= slot.savedName.isEmpty();
    if (saveAs)
    {
        bool ok{};
        name = clipName(QInputDialog::getText(this, u"프리셋 저장"_s, u"이름"_s, QLineEdit::Normal, name, &ok).trimmed());
        if (!ok || name.isEmpty()) return;
        if (actions_.presets().contains(name))
        {
            QMessageBox::warning(this, u"프리셋 저장"_s, u"이미 사용 중인 이름입니다."_s);
            return;
        }
    }
    const auto nodes = comparisonForCommit(slot.nodes);
    const auto error = actions_.savePreset(name, nodes, slot.savedPreset, saveAs);
    if (!error.isEmpty()) { QMessageBox::warning(this, u"프리셋 저장"_s, error); return; }
    slot.savedName = name;
    slot.savedPreset = actions_.presets().value(name).toObject();
    slot.name = slot.cleanName = name;
    slot.nodes = slot.cleanNodes = nodes;
    updateTabs();
}

void ComparisonWindow::renamePreset(const QString& id)
{
    auto* slot = session_.find(id);
    if (!slot) return;
    bool ok{};
    auto name = clipName(QInputDialog::getText(this, u"EQ 탭 이름"_s, u"이름"_s, QLineEdit::Normal, slot->name, &ok).trimmed());
    if (ok && !name.isEmpty()) { slot->name = std::move(name); updateTabs(); }
}

void ComparisonWindow::duplicatePreset(const QString& id)
{
    auto* slot = session_.find(id);
    if (!slot || session_.entries.size() >= 16) return;
    auto& duplicate = session_.add(slot->name + u" 복사본"_s, slot->nodes);
    duplicate.cleanName.clear();
    updateTabs();
}

void ComparisonWindow::removePreset(QString id)
{
    auto* slot = session_.find(id);
    if (!slot || session_.entries.size() < 2 || !confirmDiscard(*slot)) return;
    const bool changesSound = !session_.original && (id == session_.selected ||
        (id == session_.reference && options_.value("matching").toInt() == 1));
    if (!session_.remove(id)) return;
    if (changesSound) holdAudition();
    analysis_.remove(id);
    matches_.remove(id);
    updateTabs();
}

void ComparisonWindow::createTextPanel(QVBoxLayout* layout)
{
    textTarget_ = new QLabel;
    textTarget_->setTextFormat(Qt::PlainText);
    layout->addWidget(textTarget_);
    input_ = new QPlainTextEdit;
    input_->setAccessibleName(u"APO 텍스트 입력"_s);
    input_->setPlaceholderText("Preamp: -3.5 dB\nFilter 1: ON LSC Fc 105 Hz Gain -2.1 dB Q 0.70");
    layout->addWidget(input_, 1);
    textStatus_ = new QLabel;
    textStatus_->setWordWrap(true);
    textStatus_->setTextFormat(Qt::PlainText);
    layout->addWidget(textStatus_);
    const auto exportText = [this] {
        return exportPresetText(QJsonObject{{"nodes", current().nodes}}, {});
    };
    const auto readInput = [this] {
        auto parsed = importComparisonText(input_->toPlainText());
        if (parsed.errors.isEmpty())
        {
            const auto error = validateComparison(parsed.nodes);
            if (!error.isEmpty()) parsed.errors.append(error);
        }
        if (parsed.errors.isEmpty())
        {
            const auto eq = comparisonEq(parsed.nodes);
            textStatus_->setText(u"미리보기 · 필터 %1개 · %2"_s.arg(eq.filters.size())
                .arg(eq.preamp.isEmpty() ? u"Preamp 없음"_s : eq.preamp.value("editorParameters").toString()));
        }
        else textStatus_->setText(parsed.errors.mid(0, 8).join(u'\n'));
        return parsed;
    };
    auto* tools = new QHBoxLayout;
    button(tools, this, u"현재 EQ 텍스트"_s, [this, exportText] {
        const auto result = exportText();
        if (!result.error.isEmpty()) { textStatus_->setText(result.error); return; }
        if (!input_->document()->isModified() || QMessageBox::question(this, u"APO 텍스트"_s,
            u"입력한 텍스트를 현재 EQ로 교체할까요?"_s) == QMessageBox::Yes)
        {
            input_->setPlainText(QString::fromUtf8(result.bytes));
            textStatus_->clear();
        }
    });
    button(tools, this, u"EQ 텍스트 복사"_s, [this, exportText] {
        const auto result = exportText();
        if (!result.error.isEmpty()) textStatus_->setText(result.error);
        else QApplication::clipboard()->setText(QString::fromUtf8(result.bytes));
    });
    button(tools, this, u"가져오기 미리보기"_s, [readInput] { readInput(); });
    layout->addLayout(tools);
    auto* actions = new QHBoxLayout;
    button(actions, this, u"현재 EQ 교체"_s, [this, readInput] {
        const auto parsed = readInput();
        if (parsed.errors.isEmpty() && QMessageBox::question(this, u"EQ 교체"_s, u"현재 탭의 EQ를 교체할까요?"_s,
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes)
        {
            setNodes(parsed.nodes);
            input_->document()->setModified(false);
        }
    });
    button(actions, this, u"필터 추가"_s, [this, readInput] {
        const auto parsed = readInput();
        if (!parsed.errors.isEmpty()) return;
        auto target = comparisonEq(current().nodes);
        const auto source = comparisonEq(parsed.nodes);
        if (!source.preamp.isEmpty())
        {
            QMessageBox question(QMessageBox::Question, u"Preamp 처리"_s,
                u"가져온 Preamp를 어떻게 처리할까요?"_s, QMessageBox::Cancel, this);
            auto* keep = question.addButton(u"현재 Preamp 유지"_s, QMessageBox::ActionRole);
            auto* replace = question.addButton(u"가져온 Preamp로 교체"_s, QMessageBox::ActionRole);
            question.exec();
            if (question.clickedButton() == replace)
            {
                target.preamp = source.preamp;
                target.preampPosition = target.filters.size() + source.preampPosition;
            }
            else if (question.clickedButton() != keep) return;
        }
        for (const auto& filter : source.filters) target.filters.append(filter);
        setNodes(target.nodes());
        input_->document()->setModified(false);
    });
    layout->addLayout(actions);
}

void ComparisonWindow::createAnalysisPanel(QVBoxLayout* layout)
{
    analysisText_ = new QPlainTextEdit;
    analysisText_->setReadOnly(true);
    analysisText_->setAccessibleName(u"계산 응답과 음량 일치 추정"_s);
    layout->addWidget(analysisText_, 1);
    auto* note = new QLabel(u"루프백에는 같은 출력 장치의 다른 앱 소리도 포함될 수 있습니다. APO 전후 측정 지점은 미확인입니다."_s);
    note->setWordWrap(true);
    layout->addWidget(note);
    captureStatus_ = new QLabel;
    captureStatus_->setWordWrap(true);
    layout->addWidget(captureStatus_);
    if (!outputTimer_.isActive()) captureStatus_->setText(renderEndpoint_.isEmpty() ?
        u"출력 장치를 선택하면 루프백을 사용할 수 있습니다."_s : u"출력 분석 꺼짐"_s);
}

void ComparisonWindow::createSettingsPanel(QVBoxLayout* layout)
{
    auto* form = new QFormLayout;
    layout->addLayout(form);
    auto* spectrum = new QComboBox;
    spectrum->addItems({u"꺼짐"_s, u"실시간"_s, u"평균"_s});
    spectrum->setCurrentIndex(qBound(0, options_.value("spectrumMode").toInt(1), 2));
    form->addRow(u"출력 스펙트럼"_s, spectrum);
    connect(spectrum, &QComboBox::activated, this, [this](int mode) {
        options_["spectrumMode"] = mode;
        persistOptions();
        configureAnalysis();
    });
    auto* resolution = new QComboBox;
    resolution->addItems({"4096", "8192"});
    resolution->setCurrentIndex(options_.value("fftSize").toInt(8192) == 8192 ? 1 : 0);
    form->addRow(u"FFT 크기"_s, resolution);
    connect(resolution, &QComboBox::activated, this, [this](int row) {
        options_["fftSize"] = row ? 8192 : 4096;
        persistOptions();
        configureAnalysis();
    });
    auto* meter = new QCheckBox(u"출력 레벨 미터"_s);
    meter->setChecked(options_.value("outputMeter").toBool());
    form->addRow(meter);
    connect(meter, &QCheckBox::clicked, this, [this](bool enabled) {
        options_["outputMeter"] = enabled;
        persistOptions();
        configureAnalysis();
    });
    const auto check = [this, form](const QString& key, const QString& title, bool defaultOn = true) {
        auto* field = new QCheckBox(title);
        field->setChecked(options_.value(key).toBool(defaultOn));
        form->addRow(field);
        connect(field, &QCheckBox::clicked, this, [this, key](bool on) {
            options_[key] = on;
            persistOptions();
            refreshAnalysis();
        });
    };
    check("difference", u"두 곡선 사이의 차이 영역"_s);
    check("clippingFill", u"두 곡선의 0 dB 초과 영역"_s);
    check("warning", u"최종 적용 시 클리핑 가능성 확인"_s);
    check("matchedResponse", u"비교 Gain을 반영한 응답 표시"_s, false);
    auto* mode = new QComboBox;
    mode->addItems({u"사용 안 함"_s, u"자동 추정"_s, u"수동 조절"_s});
    mode->setCurrentIndex(options_.value("matching").toInt());
    form->addRow(u"비교 음량"_s, mode);
    connect(mode, &QComboBox::activated, this, [this](int row) {
        options_["matching"] = row;
        persistOptions();
        refreshAnalysis();
    });
    reference_ = new QComboBox;
    form->addRow(u"음량 일치 기준"_s, reference_);
    connect(reference_, &QComboBox::activated, this, [this](int row) {
        session_.reference = reference_->itemData(row).toString();
        refreshAnalysis();
    });
    curveList_ = new QListWidget;
    curveList_->setAccessibleName(u"응답 곡선 표시"_s);
    layout->addWidget(curveList_, 1);
    connect(curveList_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        if (auto* slot = session_.find(item->data(Qt::UserRole).toString()))
        {
            slot->visible = item->checkState() == Qt::Checked;
            QTimer::singleShot(0, this, [this] { refreshAnalysis(); });
        }
    });
    connect(curveList_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        auto* slot = session_.find(item->data(Qt::UserRole).toString());
        if (!slot) return;
        bool ok{};
        const auto value = QInputDialog::getDouble(this, u"임시 비교 Gain"_s, slot->name + " · dB",
            slot->manualGain, -100, 100, 3, &ok);
        if (ok) { slot->manualGain = value; refreshAnalysis(); }
    });
    auto* shortcuts = new QLabel(u"필터 표 · Ctrl+Z 실행 취소 / Ctrl+Y 또는 Ctrl+Shift+Z 다시 실행\n"
        u"Delete 삭제 / Ctrl+C·V 복사·붙여넣기 / Ctrl+D 복제\nAlt+↑·↓ 순서 변경 / 곡선 목록을 두 번 눌러 수동 Gain 편집"_s);
    shortcuts->setWordWrap(true);
    layout->addWidget(shortcuts);
}

bool ComparisonWindow::persistOptions()
{
    if (actions_.saveSettings(options_)) return true;
    QMessageBox::warning(this, u"스튜디오 설정"_s, u"설정을 이번 세션에만 유지합니다."_s);
    return false;
}

void ComparisonWindow::refreshPanels()
{
    if (textTarget_) textTarget_->setText(session_.original ? u"가져오기를 적용할 편집 탭을 선택하세요."_s :
        u"대상 · %1"_s.arg(current().name));
    if (presetList_ && panels_.value(static_cast<int>(Panel::presets))->isVisible())
    {
        const auto previous = presetList_->currentItem() ? presetList_->currentItem()->text() : QString{};
        savedPresets_ = actions_.presets();
        presetList_->clear();
        for (const auto& name : savedPresets_.keys())
            if (name.contains(search_->text(), Qt::CaseInsensitive))
            {
                presetList_->addItem(name);
                if (name == previous) presetList_->setCurrentRow(presetList_->count() - 1);
            }
    }
    if (analysisText_ && panels_.value(static_cast<int>(Panel::analysis))->isVisible())
    {
        const auto n = [](double value) { return QString::number(value, 'f', 3); };
        QString text = u"계산 주파수 응답 · %1 · 20 Hz–%2 Hz\n표시 Gain은 영구 Preamp와 별개입니다.\n"_s
            .arg(rateMeasured_ ? u"%1 Hz 출력 믹스"_s.arg(analysisRate_) : u"48 kHz 가정"_s)
            .arg(static_cast<int>(std::min(20000., analysisRate_ * .49999)));
        for (const auto& slot : session_.entries)
        {
            const auto peak = analysis_.value(slot.id).peak;
            const auto match = matches_.value(slot.id);
            const auto mode = options_.value("matching").toInt();
            const double offset = mode == 1 ? match.gain : mode == 2 ? slot.manualGain : 0;
            text += u"\n%1\n"_s.arg(slot.name);
            if (!peak.valid) { text += u"응답 계산 불가\n"_s; continue; }
            text += u"최대 %1 dB @ %2 Hz · 0 dB 초과 %3 dB\n"_s.arg(n(peak.gain), n(peak.frequency), n(std::max(0., peak.gain)));
            text += u"예상 보정 %1 dB · 집중도 %2%%3\n"_s.arg(n(match.gain), n(match.concentration * 100),
                match.uncertain ? u" · 불확실"_s : QString{});
            text += u"비교 Gain %1 dB · 보정 후 최대 %2 dB · 초과 %3 dB\n"_s.arg(n(offset), n(peak.gain + offset), n(std::max(0., peak.gain + offset)));
        }
        analysisText_->setPlainText(text);
    }
    if (curveList_)
    {
        const QSignalBlocker block(curveList_), referenceBlock(reference_);
        const auto selected = curveList_->currentRow();
        curveList_->clear();
        reference_->clear();
        for (const auto& slot : session_.entries)
        {
            auto* item = new QListWidgetItem(u"%1 · 수동 %2 dB"_s.arg(slot.name).arg(slot.manualGain), curveList_);
            item->setForeground(dark_ ? slot.color.lighter(160) : slot.color);
            item->setData(Qt::UserRole, slot.id);
            item->setCheckState(slot.visible ? Qt::Checked : Qt::Unchecked);
            reference_->addItem(slot.name, slot.id);
        }
        curveList_->setCurrentRow(selected);
        reference_->setCurrentIndex(reference_->findData(session_.reference));
    }
}
}
