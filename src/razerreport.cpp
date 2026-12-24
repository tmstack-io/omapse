#include "razerreport.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <linux/hidraw.h>
#include <mutex>
#include <sys/ioctl.h>
#include <unistd.h>

namespace razermap {

namespace {

// レポートの並び。
constexpr int kStatus = 0;
constexpr int kTransactionId = 1;
constexpr int kDataSize = 5;
constexpr int kCommandClass = 6;
constexpr int kCommandId = 7;
constexpr int kArguments = 8;
constexpr int kChecksum = 88;
constexpr int kMaxArguments = kChecksum - kArguments;

constexpr uint8_t kStatusBusy = 0x01;
constexpr uint8_t kStatusSuccessful = 0x02;
constexpr uint8_t kStatusTimeout = 0x04;
constexpr uint8_t kStatusNotSupported = 0x05;

// 応答の用意ができるまで機器は処理中を返す。Synapseと同じく、間を空けて10回まで読み直す。
constexpr int kReadAttempts = 10;
constexpr useconds_t kReadIntervalMicroseconds = 20000;

char checksumOf(const QByteArray &report) {
    char checksum = 0;
    for (int i = 2; i < kChecksum; ++i)
        checksum ^= report[i];
    return checksum;
}

QString systemError(const char *what) {
    return QString("%1: %2").arg(QString::fromLatin1(what), QString::fromLocal8Bit(std::strerror(errno)));
}

} // namespace

QByteArray buildRazerReport(const RazerCommand &command) {
    QByteArray report(kRazerReportSize, '\0');
    report[kTransactionId] = static_cast<char>(command.transactionId);
    report[kDataSize] = static_cast<char>(command.dataSize);
    report[kCommandClass] = static_cast<char>(command.commandClass);
    report[kCommandId] = static_cast<char>(command.commandId);
    report.replace(kArguments, qMin(command.arguments.size(), qsizetype(kMaxArguments)),
                   command.arguments.left(kMaxArguments));
    report[kChecksum] = checksumOf(report);
    return report;
}

RazerReply parseRazerReply(const QByteArray &report, const RazerCommand &command) {
    RazerReply reply;
    auto byte = [&](int index) { return static_cast<uint8_t>(report[index]); };

    if (report.size() != kRazerReportSize) {
        reply.error = QString("unexpected response length %1").arg(report.size());
        return reply;
    }
    if (byte(kTransactionId) != command.transactionId || byte(kCommandClass) != command.commandClass
        || byte(kCommandId) != command.commandId) {
        reply.error = QString("response to another command (%1:%2)")
                          .arg(byte(kCommandClass), 2, 16, QLatin1Char('0'))
                          .arg(byte(kCommandId), 2, 16, QLatin1Char('0'));
        return reply;
    }
    if (report[kChecksum] != checksumOf(report)) {
        reply.error = QStringLiteral("response checksum mismatch");
        return reply;
    }
    if (byte(kStatus) != kStatusSuccessful) {
        // タイムアウトと非対応の応答には送った引数がそのまま入るので、中身は使わない。
        const uint8_t status = byte(kStatus);
        reply.error = status == kStatusTimeout        ? QStringLiteral("the device did not answer")
                      : status == kStatusNotSupported ? QStringLiteral("the device does not support this command")
                      : status == kStatusBusy         ? QStringLiteral("the device is still busy")
                                                      : QString("the device reported status %1").arg(status, 2, 16, QLatin1Char('0'));
        return reply;
    }
    if (byte(kDataSize) > kMaxArguments) {
        reply.error = QString("malformed response (size %1)").arg(byte(kDataSize));
        return reply;
    }
    reply.arguments = report.mid(kArguments, byte(kDataSize));
    return reply;
}

RazerHid::RazerHid(const QString &hidrawPath) {
    m_fd = ::open(hidrawPath.toLocal8Bit().constData(), O_RDWR | O_CLOEXEC);
    if (m_fd < 0)
        m_openError = systemError("open");
}

RazerHid::~RazerHid() {
    if (m_fd >= 0)
        ::close(m_fd);
}

QByteArray RazerHid::exchange(const QByteArray &report, QString *error) {
    if (m_fd < 0) {
        *error = m_openError;
        return {};
    }
    // 送信と受信の間に別のスレッドの命令が挟まると、応答を取り違える。
    static std::mutex exchangeMutex;
    const std::lock_guard<std::mutex> lock(exchangeMutex);

    // hidrawのfeature reportは、先頭にレポート番号（0）を1バイト付ける。
    QByteArray buffer = QByteArray(1, '\0') + report;
    if (::ioctl(m_fd, HIDIOCSFEATURE(buffer.size()), buffer.data()) < 0) {
        *error = systemError("send");
        return {};
    }
    for (int attempt = 0; attempt < kReadAttempts; ++attempt) {
        ::usleep(kReadIntervalMicroseconds);
        buffer.fill('\0');
        if (::ioctl(m_fd, HIDIOCGFEATURE(buffer.size()), buffer.data()) < 0) {
            *error = systemError("receive");
            return {};
        }
        if (static_cast<uint8_t>(buffer[1 + kStatus]) != kStatusBusy)
            break;
    }
    return buffer.mid(1);
}

RazerReply RazerHid::send(const RazerCommand &command) {
    QString error;
    const QByteArray response = exchange(buildRazerReport(command), &error);
    if (response.isEmpty())
        return {{}, error};
    return parseRazerReply(response, command);
}

} // namespace razermap
