#pragma once
#include <QJsonArray>
#include <QList>

namespace ui
{
class NodeHistory
{
public:
    bool gestureActive() const { return gesture_; }
    bool canUndo() const { return !undo_.isEmpty(); }
    bool canRedo() const { return !redo_.isEmpty(); }
    void endGesture() { gesture_ = false; }

    void reset()
    {
        undo_.clear();
        redo_.clear();
    }

    void record(const QJsonArray& previous, bool gesture)
    {
        if (!gesture || !gesture_)
        {
            if (undo_.size() == 50) undo_.removeFirst();
            undo_.append(previous);
        }
        gesture_ = gesture;
        redo_.clear();
    }

    bool step(QJsonArray& current, bool forward)
    {
        auto& from = forward ? redo_ : undo_;
        auto& to = forward ? undo_ : redo_;
        if (from.isEmpty()) return false;
        to.append(current);
        current = from.takeLast();
        return true;
    }

private:
    QList<QJsonArray> undo_, redo_;
    bool gesture_{};
};
}
