#include "onboard.h"

#include <QJsonArray>

namespace razermap {

namespace {

constexpr uint8_t kButtonClass = 0x02;
constexpr uint8_t kGetAssignment = 0x8c;
constexpr uint8_t kProfileClass = 0x05;
constexpr uint8_t kGetProfileList = 0x81;
constexpr uint8_t kProfileListSize = 0x50;

// 割り当ての引数の並び。読み取りと書き込みで共通。
constexpr int kAssignmentSize = 10;
constexpr int kProfileAt = 0;
constexpr int kButtonAt = 1;
constexpr int kKindAt = 3;
constexpr int kDataSizeAt = 4;
constexpr int kDataAt = 5;
constexpr int kDataLength = 5;

constexpr int kLayerCount = 2;

QString hex(uint8_t value) {
    return QString("%1").arg(value, 2, 16, QLatin1Char('0'));
}

} // namespace

QList<OnboardButton> nagaV3ProOnboardButtons() {
    return {
        {0x01, "LeftClick"},   {0x02, "RightClick"},  {0x03, "ScrollButton"}, {0x04, "Button4"},
        {0x05, "Button5"},     {0x09, "ScrollUp"},    {0x0a, "ScrollDown"},   {0x0b, "DKM_M_01"},
        {0x0c, "DKM_M_02"},    {0x0e, "DKM_SB_01"},   {0x34, "ScrollLeft"},   {0x35, "ScrollRight"},
        {0x39, "DKM_HYPERSHIFT"},
        {0x40, "SPAD_NUM_1"},  {0x41, "SPAD_NUM_2"},  {0x42, "SPAD_NUM_3"},   {0x43, "SPAD_NUM_4"},
        {0x44, "SPAD_NUM_5"},  {0x45, "SPAD_NUM_6"},  {0x46, "SPAD_NUM_7"},   {0x47, "SPAD_NUM_8"},
        {0x48, "SPAD_NUM_9"},  {0x49, "SPAD_NUM_10"}, {0x4a, "SPAD_NUM_11"},  {0x4b, "SPAD_NUM_12"},
        {0x50, "HPAD_NUM_1"},  {0x51, "HPAD_NUM_2"},  {0x52, "HPAD_NUM_3"},   {0x53, "HPAD_NUM_4"},
        {0x54, "HPAD_NUM_5"},  {0x55, "HPAD_NUM_6"},
        {0x6a, "DKM_M_106"},   {0x80, "DKM_SB_210"},
    };
}

QString assignmentKindName(uint8_t kind) {
    switch (static_cast<AssignmentKind>(kind)) {
    case AssignmentKind::Off: return QStringLiteral("off");
    case AssignmentKind::MouseButton: return QStringLiteral("mouse-button");
    case AssignmentKind::Key: return QStringLiteral("key");
    case AssignmentKind::Dpi: return QStringLiteral("dpi");
    case AssignmentKind::Profile: return QStringLiteral("profile");
    case AssignmentKind::HyperShift: return QStringLiteral("hypershift");
    case AssignmentKind::Turbo: return QStringLiteral("turbo");
    case AssignmentKind::ScrollWheelMode: return QStringLiteral("scroll-wheel-mode");
    }
    return hex(kind);
}

RazerCommand profileListQuery(uint8_t transactionId) {
    return {transactionId, kProfileClass, kGetProfileList, kProfileListSize, {}};
}

QList<uint8_t> parseProfileList(const QByteArray &arguments) {
    QList<uint8_t> profiles;
    for (qsizetype i = 1; i < arguments.size(); ++i)
        profiles.append(static_cast<uint8_t>(arguments[i]));
    return profiles;
}

RazerCommand assignmentQuery(uint8_t transactionId, uint8_t profile, uint8_t button, uint8_t layer) {
    QByteArray arguments;
    arguments.append(static_cast<char>(profile));
    arguments.append(static_cast<char>(button));
    arguments.append(static_cast<char>(layer));
    return {transactionId, kButtonClass, kGetAssignment, kAssignmentSize, arguments};
}

bool parseAssignment(const QByteArray &arguments, uint8_t profile, uint8_t button, uint8_t layer,
                     ButtonAssignment *assignment, QString *error) {
    auto byte = [&](int index) { return static_cast<uint8_t>(arguments[index]); };
    if (arguments.size() < kAssignmentSize) {
        *error = QString("assignment too short (%1 bytes)").arg(arguments.size());
        return false;
    }
    if (byte(kProfileAt) != profile || byte(kButtonAt) != button) {
        *error = QString("assignment for another button (profile %1, button %2)")
                     .arg(hex(byte(kProfileAt)), hex(byte(kButtonAt)));
        return false;
    }
    *assignment = {profile, button, layer, byte(kKindAt), byte(kDataSizeAt), arguments.mid(kDataAt, kDataLength)};
    return true;
}

OnboardSnapshot readOnboardAssignments(RazerHid &hid, uint8_t transactionId, const QList<OnboardButton> &buttons) {
    OnboardSnapshot snapshot;
    const RazerReply list = hid.send(profileListQuery(transactionId));
    if (!list.error.isEmpty()) {
        snapshot.error = list.error;
        return snapshot;
    }
    snapshot.profiles = parseProfileList(list.arguments);

    for (uint8_t profile : snapshot.profiles) {
        for (uint8_t layer = 0; layer < kLayerCount; ++layer) {
            for (const OnboardButton &button : buttons) {
                const RazerReply reply = hid.send(assignmentQuery(transactionId, profile, button.id, layer));
                ButtonAssignment assignment;
                QString error = reply.error;
                if (!error.isEmpty() || !parseAssignment(reply.arguments, profile, button.id, layer, &assignment, &error)) {
                    snapshot.error = QString("profile %1, layer %2, button %3: %4")
                                         .arg(profile).arg(layer).arg(hex(button.id), error);
                    return snapshot;
                }
                snapshot.assignments.append(assignment);
            }
        }
    }
    return snapshot;
}

QJsonObject OnboardSnapshot::toJson() const {
    QJsonArray profileIds;
    for (uint8_t profile : profiles)
        profileIds.append(profile);
    QJsonArray rows;
    for (const ButtonAssignment &a : assignments) {
        rows.append(QJsonObject{
            {"profile", a.profile},
            {"button", hex(a.button)},
            {"layer", a.layer},
            {"kind", assignmentKindName(a.kind)},
            {"kindId", hex(a.kind)},
            {"dataSize", a.dataSize},
            {"data", QString::fromLatin1(a.data.toHex(' '))},
        });
    }
    return {{"profiles", profileIds}, {"assignments", rows}};
}

} // namespace razermap
