#include "EditorLabels.h"
#include <QLabel>

using namespace Qt::StringLiterals;

namespace ui
{
const QStringList kinds{u"Preamp"_s, u"Parametric EQ"_s, u"Graphic EQ"_s, u"Filter"_s,
    u"채널 선택"_s, u"채널 복사 및 믹싱"_s, u"Delay"_s, u"임펄스 응답 (컨볼루션)"_s, u"VST 플러그인"_s,
    u"Include"_s, u"주석"_s, u"사용자 정의 APO 명령어"_s};
QLabel* heading(const QString& text)
{
    auto* label = new QLabel(text);
    label->setProperty("heading", true);
    return label;
}


QString clipName(const QString& name)
{
    return name.left(150);
}
}
