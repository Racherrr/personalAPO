#include "MainWindow.h"
#include "ResponsePlot.h"
#include <QGraphicsView>
#include "EditorLabels.h"
#include "EditorWidgets.h"
#include "Core/Config/ConfigImport.h"
#include "InlineEditor.h"
#include "NodeHelp.h"
#include "HelpButton.h"
#include "Theme.h"
#include <QApplication>
#include <QStyle>
#include <QClipboard>
#include <QJsonDocument>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolButton>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace ui
{
namespace
{
QJsonArray audioNodes(const QJsonArray& nodes)
{
    QJsonArray audio;
    for (const auto& value : nodes)
        if (value.toObject().value("kind").toInt(-1) != 10 && value.toObject().value("enabled").toBool(true)) audio.append(value);
    return audio;
}
}

void Window::finishComment()
{
    for (auto* widget = QApplication::focusWidget(); widget && widget != this; widget = widget->parentWidget())
        if (auto* note = dynamic_cast<CommentText*>(widget))
        {
            if (isAncestorOf(note)) note->finish();
            break;
        }
}

QJsonObject Window::draft() const { return data_.value("devices").toObject().value(key_).toObject(); }

void Window::updateDraft(const QString& field, const QJsonValue& value)
{
    if (key_.isEmpty()) return;
    auto devices = data_.value("devices").toObject();
    auto entry = draft();
    if (field == "nodes" || field == "preset") entry.remove("bundlePending");
    const bool audioChanged = field == "preset" ||
        (field == "nodes" && audioNodes(entry.value(field).toArray()) != audioNodes(value.toArray()));
    entry[field] = value;
    devices[key_] = entry;
    data_["devices"] = devices;
    if (save() && audioChanged) queueApply();
}

void Window::change(const QJsonArray& next, bool rebuild, bool continuous)
{
    if (key_.isEmpty() || next == nodes_) return;
    const bool gesture = continuous && QApplication::mouseButtons().testFlag(Qt::LeftButton);
    history_.record(nodes_, gesture);
    nodes_ = next;
    updateDraft("nodes", nodes_);
    if (rebuild) rebuildNodes();
    else updateNodeActions();
}

void Window::step(bool forward)
{
    if (key_.isEmpty() || !history_.step(nodes_, forward)) return;
    updateDraft("nodes", nodes_);
    rebuildNodes();
}

void Window::replace(int index, const QJsonObject& node)
{
    auto next = nodes_;
    next.replace(index, node);
    change(next);
}

void Window::moveNode(int from, int insertion)
{
    if (from < 0 || from >= nodes_.size() || insertion < 0 || insertion > nodes_.size()) return;
    auto next = nodes_;
    const auto node = next.takeAt(from);
    next.insert(insertion > from ? insertion - 1 : insertion, node);
    change(next);
}

void Window::pasteNode()
{
    const auto* mime = QApplication::clipboard()->mimeData();
    if (!mime || !writable_ || configurationReserved()) return;
    if (!mime->hasFormat("application/x-personalapo-node"))
    {
        const auto text = mime->text();
        if (text.trimmed().isEmpty()) return;
        const auto parsed = importComparisonText(text);
        if (!parsed.errors.isEmpty()) return reportError(parsed.errors.mid(0, 4).join(u'\n'));
        auto next = nodes_;
        for (const auto& node : parsed.nodes) next.append(node);
        change(next);
        return;
    }
    const auto doc = QJsonDocument::fromJson(mime->data("application/x-personalapo-node"));
    if (!doc.isObject() || !doc.object().contains("kind")) return;
    auto next = nodes_;
    next.append(doc.object());
    change(next);
}

void Window::updateNodeActions()
{
    undo_->setEnabled(history_.canUndo());
    redo_->setEnabled(history_.canRedo());
    nodeCount_->setText(QString::number(nodes_.size()));
    emptyNodes_->setVisible(nodes_.isEmpty());
}

void Window::rebuildNodes()
{
    updateNodeActions();
    auto* panel = static_cast<QVBoxLayout*>(nodePanel_->layout());
    auto* scroll = nodeScroll_->verticalScrollBar();
    const auto position = scroll->value();
    nodeScroll_->setUpdatesEnabled(false);
    auto discard = [panel](int index) {
        auto* item = panel->takeAt(index);
        item->widget()->hide();
        item->widget()->deleteLater();
        delete item;
    };
    while (panel->count() > nodes_.size()) discard(panel->count() - 1);
    for (int i = 0; i < nodes_.size(); ++i)
    {
        if (i < panel->count())
        {
            if (i < renderedNodes_.size() && renderedNodes_.at(i) == nodes_.at(i)) continue;
            discard(i);
        }
        const auto node = nodes_[i].toObject();
        const int kind = node.value("kind").toInt(11);
        auto* card = new QWidget;
        card->setObjectName("node");
        auto* outer = new QVBoxLayout(card);
        outer->setContentsMargins(10, 8, 10, 8);
        outer->setSpacing(8);
        auto* header = new QHBoxLayout;
        auto* handle = new DragHandle(i, nodePanel_);
        header->addWidget(handle);
        if (kind == 10)
        {
            card->setObjectName("commentNode");
            auto* note = new CommentText(node.value("text").toString(), card);
            auto* remove = new QToolButton;
            remove->setIcon(ui::glyph(ui::Glyph::remove));
            remove->setToolTip(u"주석 삭제"_s);
            remove->setAccessibleName(remove->toolTip());
            header->addWidget(note, 1);
            header->addWidget(remove, 0, Qt::AlignTop);
            outer->addLayout(header);
            note->saved = [this, i](const QString& text) {
                if (i >= nodes_.size() || nodes_.at(i).toObject().value("kind").toInt() != 10) return;
                auto next = nodes_;
                auto entry = next.at(i).toObject();
                entry["text"] = text;
                next.replace(i, entry);
                change(next, false);
                if (i < renderedNodes_.size()) renderedNodes_.replace(i, entry);
            };
            connect(remove, &QToolButton::clicked, this, [this, i] {
                auto next = nodes_;
                next.removeAt(i);
                change(next);
            });
            panel->insertWidget(i, card);
            continue;
        }
        auto* enabled = new ui::ToggleSwitch;
        enabled->setProperty("nodeControl", true);
        enabled->setChecked(node.value("enabled").toBool(true));
        card->setProperty("personalApoResponseEnabled", enabled->isChecked());
        enabled->setAccessibleName(u"노드 활성 상태"_s);
        header->addWidget(enabled);
        const auto title = node.value("name").toString(kinds.value(kind, kinds.last()));
        auto* name = new QLabel(title);
        name->setProperty("nodeTitle", true);
        name->setProperty("inactive", !enabled->isChecked());
        connect(enabled, &QCheckBox::toggled, name, [name](bool on) {
            name->setProperty("inactive", !on);
            name->style()->unpolish(name);
            name->style()->polish(name);
        });
        name->setTextFormat(Qt::PlainText);
        name->setToolTip(title);
        name->setMinimumWidth(48);
        header->addWidget(name);
        header->addWidget(new ui::HelpButton(ui::nodeHelp(kind, node.value("pluginFile").toString())));
        header->addStretch();
        auto* value = new QLabel(ui::nodeSummary(node), card);
        value->setTextFormat(Qt::PlainText);
        value->setProperty("muted", true);
        if (kind != 8) header->addWidget(value);
        else value->hide();
        auto* fold = new QToolButton;
        const bool expanded = node.value("expanded").toBool();
        fold->setProperty("nodeControl", true);
        fold->setIcon(ui::glyph(expanded ? ui::Glyph::collapse : ui::Glyph::expand));
        fold->setFocusPolicy(Qt::StrongFocus);
        fold->setAccessibleName(expanded ? u"접기"_s : u"펼치기"_s);
        header->addWidget(fold);
        auto* more = new QToolButton;
        more->setProperty("nodeControl", true);
        more->setIcon(ui::glyph(ui::Glyph::more));
        more->setFocusPolicy(Qt::StrongFocus);
        more->setAccessibleName(u"노드 메뉴"_s);
        more->setPopupMode(QToolButton::InstantPopup);
        auto* menu = new QMenu(more);
        more->setMenu(menu);
        header->addWidget(more);
        outer->addLayout(header);
        connect(fold, &QToolButton::clicked, this, [this, i, node, expanded]() mutable {
            auto updated = nodes_.at(i).toObject();
            updated["expanded"] = !expanded;
            nodes_.replace(i, updated);
            updateDraft("nodes", nodes_);
            rebuildNodes();
        });
        connect(enabled, &QCheckBox::toggled, this, [this, i, card, kind](bool checked) {
            card->setProperty("personalApoResponseEnabled", checked);
            if (kind == 1 || kind == 2)
            {
                for (auto* child : card->findChildren<QWidget*>())
                {
                    if (auto* plot = dynamic_cast<ResponsePlot*>(child)) plot->setResponseEnabled(checked);
                    else if (auto* view = qobject_cast<QGraphicsView*>(child)) view->viewport()->update();
                }
            }
            auto next = nodes_;
            auto updated = next.at(i).toObject();
            updated["enabled"] = checked;
            next.replace(i, updated);
            change(next, false);
            if (i < renderedNodes_.size()) renderedNodes_.replace(i, updated);
        });
        menu->addAction(ui::glyph(ui::Glyph::edit), u"이름 변경"_s, this, [this, i, node, title] {
            bool ok = false;
            const auto name = QInputDialog::getText(this, u"이름 변경"_s, u"노드 이름"_s, QLineEdit::Normal, title, &ok);
            if (!ok || name.trimmed().isEmpty()) return;
            auto updated = nodes_.at(i).toObject();
            updated["name"] = clipName(name);
            replace(i, updated);
        });
        menu->addAction(ui::glyph(ui::Glyph::copy), u"복제"_s, this, [this, i, node] {
            auto next = nodes_;
            next.insert(i + 1, nodes_.at(i));
            change(next);
        });
        menu->addAction(ui::glyph(ui::Glyph::copy), u"복사"_s, this, [this, i] {
            auto* mime = new QMimeData;
            mime->setData("application/x-personalapo-node", QJsonDocument(nodes_.at(i).toObject()).toJson());
            QApplication::clipboard()->setMimeData(mime);
        });
        menu->addAction(ui::glyph(ui::Glyph::up), u"위로 이동"_s, this, [this, i] { moveNode(i, i - 1); });
        menu->addAction(ui::glyph(ui::Glyph::down), u"아래로 이동"_s, this, [this, i] { moveNode(i, i + 2); });
        menu->addAction(ui::glyph(ui::Glyph::remove), u"삭제"_s, this, [this, i] {
            auto next = nodes_;
            next.removeAt(i);
            change(next);
        });
        card->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(card, &QWidget::customContextMenuRequested, menu, [card, menu](const QPoint& position) {
            menu->popup(card->mapToGlobal(position));
        });
        if (expanded) nodeDetails(outer, i, kind, node, value);
        panel->insertWidget(i, card);
    }
    renderedNodes_ = nodes_;
    panel->activate();
    nodeScroll_->widget()->layout()->activate();
    scroll->setValue(position);
    nodeScroll_->setUpdatesEnabled(true);
}
}
