#pragma once
#include <QString>

namespace ui
{
inline QString nodeHelp(int kind, const QString& plugin = {})
{
    const char* entries[]{
        "전체 음량을 조절합니다. 기본값 0 dB는 원래 음량입니다. 값을 낮추면 작아지고 높이면 커집니다. EQ에서 저음을 3 dB 높였다면 프리앰프를 −3 dB로 낮춰 소리가 찢어질 가능성을 줄여 보세요.",
        "여러 필터를 조합해 원하는 음역을 조절합니다. 필터를 추가하기 전에는 소리가 그대로입니다. 주파수는 조절할 음역, 게인은 높낮이, Q는 범위입니다. 100 Hz를 +3 dB, Q 1로 시작하면 저음을 넓게 강조할 수 있습니다. Q가 높을수록 범위는 좁아집니다.",
        "그래프 왼쪽은 저음, 오른쪽은 고음입니다. 기본 설정에선 소리가 그대로입니다. 예를 들어 4 kHz를 −2 dB로 낮춰 날카로운 소리를 줄여 보세요. 15개, 31개 또는 원하는 개수의 지점을 편집할 수 있습니다.",
        "필터 하나로 특정 음역을 조절합니다. 기본 노드에는 필터가 없습니다. 로우패스의 주파수를 5 kHz로 설정하면 그보다 높은 음이 줄어듭니다. 피킹 필터는 지정한 주파수 주변만 높이거나 낮춥니다.",
        "이후 노드가 적용될 채널을 고릅니다. 기본값인 빈 선택은 전체 채널을 뜻합니다. 왼쪽 스피커만 보정하려면 L을 선택하고 EQ를 추가하세요. 그 다음 다시 전체 채널을 선택하면 이후 노드는 양쪽에 적용됩니다.",
        "입력 채널을 섞어 다른 채널로 보냅니다. 빈 표는 소리를 바꾸지 않습니다. L 행에서 L과 R을 각각 0.5로 지정하면 두 채널을 평균 내어 L로 보냅니다. 계수를 크게 더하면 소리가 찢어질 수 있습니다.",
        "소리를 지정한 시간만큼 늦춥니다. 기본값 0 ms는 지연을 추가하지 않습니다. 한 스피커가 약 34 cm 가까우면 그 채널에 약 1 ms를 더해 도착 시간을 맞춰 보세요. 샘플 단위도 입력할 수 있습니다.",
        "측정한 스피커 응답이나 공간의 잔향을 담은 파일을 적용합니다. 기본 파일은 없습니다. 예를 들어 신뢰하는 스피커 보정 WAV를 선택합니다. 파일 교체에는 재계산이 필요하며 오디오 엔진에서도 읽을 수 있는 로컬 파일이어야 합니다.",
        "외부 VST2 플러그인으로 잡음 제거, 음량 조절, 잔향, 음정 보정 효과를 추가합니다. 기본 플러그인은 없습니다. 설정과 기본값은 플러그인마다 다릅니다. 보호된 VSTPlugins 폴더의 VST2 x64 DLL을 선택하세요. 설정 열기를 누르면 제조사 창이 열리고, 전용 창이 없으면 일반 파라미터를 편집할 수 있습니다.",
        "다른 APO 설정 파일의 경로를 초안에 기록합니다. 기본 참조는 없습니다. 예를 들어 별도로 보관한 EQ 설정의 위치를 남깁니다. 다른 장치나 채널에 영향을 줄 수 있어 자동 적용에서 이 파일을 실행하지 않습니다.",
        "설정에 메모를 남깁니다. 기본값은 빈 메모이며 재생에는 영향이 없습니다. 예를 들어 ‘밤에 듣기 위해 저음을 줄임’처럼 변경 이유를 적어 둘 수 있습니다.",
        "원본 APO 명령이나 표현식을 초안에 보존합니다. 기본값은 빈 텍스트입니다. 예를 들어 수동으로 쓰던 Stage 명령을 기록할 수 있습니다. 활성 상태에서 지원하지 않는 명령이 있으면 적용을 중단하고 기존 설정을 유지합니다."
    };
    auto result = QString::fromUtf8(entries[kind >= 0 && kind < 12 ? kind : 11]);
    if (kind != 8 || plugin.isEmpty()) return result;
    const auto name = plugin.section('/', -1).toLower();
    QString detail;
    if (name == "loudmax64.dll")
        detail = QStringLiteral("LoudMax는 전체 음량을 조절하고 지나치게 큰 피크를 제한합니다. Threshold는 제한과 음량 조절의 기준이고 Output은 출력 상한입니다. ISP는 샘플 사이의 피크도 감지합니다.");
    else if (name == "rnnoise_mono.dll")
        detail = QStringLiteral("RNNoise는 음성을 중심으로 배경 잡음을 줄입니다. 음성 판정과 유지 옵션에 따라 조용한 말이나 끝음이 잘릴 수 있으니 실제 녹음으로 확인하세요.");
    else if (name == "atkexpander x64.dll")
        detail = QStringLiteral("ATKExpander는 기준보다 작은 소리를 더 줄입니다. Threshold는 동작 기준, Attack과 Release는 반응 시간, Slope와 Softness는 감쇠 강도와 전환의 부드러움을 조절합니다.");
    else if (name == "reverbsolo.dll")
        detail = QStringLiteral("ReverbSolo는 방에서 울리는 듯한 잔향을 더합니다. 큰 손잡이는 짧고 밝은 잔향부터 길고 어두운 잔향까지 조절하며, Wet/Dry는 효과와 원음의 비율입니다.");
    else if (name == "gsnap.dll")
        detail = QStringLiteral("GSnap은 목소리의 음정을 보정합니다. Min/Max Freq는 감지할 범위, Speed는 음정 감지 속도, Correction Amount는 보정 강도를 조절합니다. 선택 음이나 MIDI로 목표 음을 정할 수 있습니다.");
    return detail.isEmpty() ? result : result + QStringLiteral("\n\n") + detail;
}
}
