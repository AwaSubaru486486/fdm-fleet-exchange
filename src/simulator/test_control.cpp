#include "simulator.h"

#include <cstdlib>

namespace fdm::simulator {

void Simulator::acceptTestClient()
{
    while (test_server_.hasPendingConnections()) {
        QTcpSocket *client = test_server_.nextPendingConnection();
        // 最大 DATA 帧转十六进制后每字节占两字符，另留命令和换行的空间。
        const qint64 limit = 2 * common::kMaxDataFrameBytes + 64;
        client->setReadBufferSize(limit);
        connect(client, &QTcpSocket::disconnected, client, &QObject::deleteLater);
        // 测试连接由服务器持有。connection 的上下文用 client，销毁后不再回调。
        connect(client, &QTcpSocket::readyRead, client, [this, client, limit] {
            while (client->canReadLine() && phase_ == Phase::Running) {
                const QByteArray line = client->readLine().simplified();
                client->write(testCommand(line) + '\n');
            }
            if (client->bytesAvailable() >= limit || client->bytesToWrite() > limit) {
                client->abort();
            }
        });
    }
}

QByteArray Simulator::testCommand(const QByteArray &line)
{
    const auto words = line.split(' ');
    bool ok = false;
    if (words.size() == 3 && words[0] == "SILENCE") {
        const auto id = words[1].toUInt(&ok);
        if (ok && (words[2] == "0" || words[2] == "1")) {
            advance();
            if (fleet_.setSilent(id, words[2] == "1", outbox_)) {
                return "OK";
            }
        }
    } else if (words.size() == 2 && words[0] == "DROP_ACK") {
        const auto id = words[1].toULongLong(&ok);
        if (ok && id != 0) {
            drop_ack_ = id;
            return "OK";
        }
    } else if (words.size() == 3 && words[0] == "BREAK_CHANNEL") {
        const int ms = words[2].toInt(&ok);
        const bool ctrl = words[1] == "ctrl" || words[1] == "both";
        const bool data = words[1] == "data" || words[1] == "both";
        if (ok && ms >= 0 && (ctrl || data)) {
            if (ctrl) {
                ctrl_.breakFor(ms);
            }
            if (data) {
                data_.breakFor(ms);
            }
            return "OK";
        }
    } else if (words.size() == 3 && words[0] == "REPLAY_SAMPLE") {
        const auto deviceId = words[1].toUInt(&ok);
        if (!ok || !data_.ready()) {
            return "ERR";
        }
        const auto seq = words[2].toULongLong(&ok);
        common::TypedMessage message;
        // 复用本代 DATA 的发帧入口，采样序号不变，通道序号正常递增。
        if (ok && outbox_.replaySample(deviceId, seq, message) && data_.send(message)) {
            return "OK";
        }
    } else if (words.size() == 3 && words[0] == "SEND_RAW") {
        const QByteArray raw = QByteArray::fromHex(words[2]);
        if (raw.toHex() != words[2].toLower()) {
            return "ERR";
        }
        if ((words[1] == "ctrl" && ctrl_.sendRaw(raw))
            || (words[1] == "data" && data_.sendRaw(raw))) {
            return "OK";
        }
    } else if (line == "CRASH_NOW") {
        std::_Exit(70);
    }
    return "ERR";
}

} // namespace fdm::simulator
