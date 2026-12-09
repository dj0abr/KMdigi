#include "rig_control.hpp"

#include <QCoreApplication>
#include <QLocale>
#include <QNetworkProxy>
#include <QStandardPaths>
#include <QTcpServer>

namespace kmdigi {

QString rigctldProgram(const QString& path)
{
    if (!path.isEmpty()) return path;
#ifdef Q_OS_WIN
    const auto name = QStringLiteral("rigctld.exe");
#else
    const auto name = QStringLiteral("rigctld");
#endif
    const auto bundled = QStandardPaths::findExecutable(name, {QCoreApplication::applicationDirPath()});
    return bundled.isEmpty() ? name : bundled;
}

RigControl::RigControl(QObject* parent)
    : QObject(parent), daemon_(this), socket_(this), connectTimer_(this), replyTimer_(this), pollTimer_(this)
{
    socket_.setProxy(QNetworkProxy::NoProxy);
    connectTimer_.setInterval(100);
    replyTimer_.setSingleShot(true);
    replyTimer_.setInterval(3000);
    pollTimer_.setInterval(2000);

    connect(&connectTimer_, &QTimer::timeout, this, &RigControl::tryConnect);
    connect(&pollTimer_, &QTimer::timeout, this, &RigControl::readRadio);
    connect(&replyTimer_, &QTimer::timeout, this, [this] {
        fail([] { return tr("rigctld antwortet nicht."); });
    });
    connect(&socket_, &QTcpSocket::connected, this, [this] {
        connected_ = true;
        connectTimer_.stop();
        publishReadback();
        sendNext();
        readRadio();
    });
    connect(&socket_, &QTcpSocket::disconnected, this, [this] {
        if (connected_) fail([] { return tr("rigctld-Verbindung getrennt."); });
    });
    connect(&socket_, &QTcpSocket::readyRead, this, &RigControl::readReply);
    connect(&socket_, &QTcpSocket::bytesWritten, this, &RigControl::notifyPttSent);

    daemon_.setStandardOutputFile(QProcess::nullDevice());
    connect(&daemon_, &QProcess::readyReadStandardError, this, [this] {
        const auto output = QString::fromLocal8Bit(daemon_.readAllStandardError()).trimmed();
        if (!output.isEmpty()) daemonError_ = output.right(600);
    });
    connect(&daemon_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            fail([detail = daemon_.errorString()] { return tr("rigctld konnte nicht gestartet werden (%1).").arg(detail); });
        }
    });
    connect(&daemon_, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this, [this] {
        if (restarting_) {
            restarting_ = false;
            start();
        } else if (port_) {
            fail([detail = daemonError_.simplified()] {
                return detail.isEmpty() ? tr("rigctld wurde beendet.")
                                        : tr("rigctld wurde beendet (%1).").arg(detail);
            });
        }
    });
}

RigControl::~RigControl()
{
    disconnectRig();
    daemon_.disconnect(this);
    if (daemon_.state() != QProcess::NotRunning) {
        daemon_.kill();
        daemon_.waitForFinished();
    }
}

void RigControl::configure(const RigSettings& settings)
{
    if (settings == settings_) return;
    settings_ = settings;
    disconnectRig();
    if (daemon_.state() != QProcess::NotRunning) {
        restarting_ = true;
        daemon_.kill();
    } else {
        start();
    }
}

void RigControl::start()
{
    emit statusChanged({});
    if (!settings_.enabled || settings_.model <= 0) return;

    QTcpServer sparePort;
    sparePort.setProxy(QNetworkProxy::NoProxy);
    if (!sparePort.listen(QHostAddress::LocalHost)) {
        fail([] { return tr("Kein TCP-Port für rigctld verfügbar."); });
        return;
    }
    port_ = sparePort.serverPort();
    sparePort.close();
    QStringList args{QStringLiteral("-T"), QStringLiteral("127.0.0.1"),
                     QStringLiteral("-t"), QString::number(port_),
                     QStringLiteral("-m"), QString::number(settings_.model),
                     QStringLiteral("-P"), pttEnabled() ? QStringLiteral("RIG") : QStringLiteral("NONE")};
    if (!settings_.device.isEmpty()) args << QStringLiteral("-r") << settings_.device;
    if (settings_.baud > 0) args << QStringLiteral("-s") << QString::number(settings_.baud);
    daemonError_.clear();
    emit statusChanged([] { return tr("rigctld wird verbunden …"); });
    startup_.start();
    connectTimer_.start();
    daemon_.start(rigctldProgram(settings_.executable), args);
}

void RigControl::disconnectRig()
{
    connected_ = false;
    connectTimer_.stop();
    replyTimer_.stop();
    pollTimer_.stop();
    socket_.abort();
    port_ = 0;
    commands_.clear();
    command_.clear();
    value_.clear();
    pendingFrequency_ = 0;
    frequency_ = 0;
    mode_.clear();
}

void RigControl::fail(const UiText& reason)
{
    auto reply = std::exchange(pttReply_, {});
    pendingPtt_.clear();
    pttSent_ = {};
    disconnectRig();
    if (daemon_.state() != QProcess::NotRunning) daemon_.kill();
    emit statusChanged([] { return tr("CAT getrennt"); });
    emit error(reason());
    if (reply) reply(false);
    else if (pttMayBeOn_) emit pttConnectionLost();
}

void RigControl::tryConnect()
{
    if (startup_.elapsed() >= 7000) {
        fail([detail = daemonError_.simplified()] {
            return detail.isEmpty() ? tr("Zeitüberschreitung beim Verbindungsaufbau zu rigctld.")
                                    : tr("Zeitüberschreitung bei rigctld (%1).").arg(detail);
        });
    } else if (daemon_.state() == QProcess::Running && socket_.state() == QAbstractSocket::UnconnectedState) {
        socket_.connectToHost(QHostAddress::LocalHost, port_);
    }
}

void RigControl::tune(qint64 hz, bool qo100)
{
    if (!settings_.enabled || hz <= 0) return;
    if (qo100 && settings_.qo100Hz <= 0) {
        emit error(tr("Für QO-100 die CAT-Frequenz des Funkgeräts im Setup eintragen."));
        return;
    }
    pendingFrequency_ = qo100 ? settings_.qo100Hz : hz;
    if (!port_ && !restarting_) {
        if (daemon_.state() == QProcess::NotRunning) start();
        else restarting_ = true;
    }
    sendNext();
}

void RigControl::setPtt(bool on, PttReply reply, Time latest, std::function<void()> sent)
{
    if (!on && !pttMayBeOn_) {
        reply(true);
        return;
    }
    if (!pttEnabled() || settings_.model <= 0 || pttReply_ || (on && pttMayBeOn_)) {
        reply(false);
        return;
    }

    pendingPtt_ = on ? "+T 1" : "+T 0";
    latestPttOn_ = latest;
    pttReply_ = std::move(reply);
    pttSent_ = std::move(sent);
    if (!port_ && !restarting_) {
        if (daemon_.state() == QProcess::NotRunning) start();
        else restarting_ = true;
    }
    sendNext();
}

void RigControl::cancelPendingPttOn()
{
    if (pendingPtt_ != "+T 1") return;
    pendingPtt_.clear();
    pttSent_ = {};
    auto reply = std::exchange(pttReply_, {});
    reply(false);
    sendNext();
}

void RigControl::abandonPttOnReply()
{
    if (command_ != "+T 1" || !pttReply_) return;
    // Use a fresh connection for PTT OFF so a late ON reply cannot be mistaken for it.
    connected_ = false;
    replyTimer_.stop();
    socket_.abort();
    command_.clear();
    value_.clear();
    pttSent_ = {};
    startup_.restart();
    connectTimer_.start();
    auto reply = std::exchange(pttReply_, {});
    reply(false);
}

void RigControl::readRadio()
{
    if (!connected_ || pttMayBeOn_ || !command_.isEmpty() || !commands_.isEmpty()) return;
    commands_.enqueue("+f");
    commands_.enqueue("+m");
    sendNext();
}

void RigControl::sendNext()
{
    if (!connected_ || !command_.isEmpty()) return;
    const bool awaitingReadback = !commands_.isEmpty() &&
        (commands_.head() == "+f" || commands_.head() == "+m");
    if (!pttMayBeOn_ && pendingFrequency_ > 0 && (commands_.isEmpty() || awaitingReadback)) {
        commands_.clear();
        commands_.enqueue("+F " + QByteArray::number(pendingFrequency_));
        commands_.enqueue(settings_.dataMode ? "+M PKTUSB 0" : "+M USB 0");
        commands_.enqueue("+f");
        commands_.enqueue("+m");
        pendingFrequency_ = 0;
    }
    // Finish a requested frequency/mode change before keying. Readback can wait until RX.
    if (pendingPtt_ == "+T 0" ||
        (!pendingPtt_.isEmpty() &&
         (commands_.isEmpty() || commands_.head() == "+f" || commands_.head() == "+m"))) {
        if (pendingPtt_ == "+T 1" && latestPttOn_ != Time{} &&
            std::chrono::system_clock::now() >= latestPttOn_) {
            cancelPendingPttOn();
            return;
        }
        command_ = std::exchange(pendingPtt_, {});
        if (command_ == "+T 1") pttMayBeOn_ = true;
    } else if (pttMayBeOn_) {
        return;
    } else if (!commands_.isEmpty()) {
        command_ = commands_.dequeue();
    } else {
        pollTimer_.start();
        return;
    }
    value_.clear();
    pollTimer_.stop();
    replyTimer_.start();
    if (socket_.write(command_ + '\n') < 0) {
        fail([] { return tr("rigctld-Verbindung getrennt."); });
    } else if (command_ == "+T 1") {
        socket_.flush();
        notifyPttSent();
    }
}

void RigControl::notifyPttSent()
{
    if (command_ == "+T 1" && pttSent_ && !socket_.bytesToWrite()) {
        replyTimer_.stop();
        auto sent = std::exchange(pttSent_, {});
        sent();
    }
}

void RigControl::readReply()
{
    while (connected_ && socket_.canReadLine()) {
        const auto line = socket_.readLine().trimmed();
        if (line.startsWith("RPRT ") && !command_.isEmpty()) {
            bool valid = false;
            const auto code = line.mid(5).toInt(&valid);
            if (!valid) {
                fail([] { return tr("Ungültige Antwort von rigctld."); });
                return;
            }
            finishReply(code);
        } else if (command_ == "+f" && line.startsWith("Frequency: ")) {
            value_ = line.mid(11);
        } else if (command_ == "+m" && line.startsWith("Mode: ")) {
            value_ = line.mid(6);
        }
    }
}

void RigControl::finishReply(int code)
{
    replyTimer_.stop();
    if (code == 0) notifyPttSent();
    const auto command = std::exchange(command_, {});
    if (command.startsWith("+T ")) {
        const bool on = command == "+T 1";
        if (!on && code == 0) pttMayBeOn_ = false;
        if (code != 0) {
            emit error(on ? tr("CAT-PTT konnte nicht eingeschaltet werden (Hamlib %1).").arg(code)
                          : tr("CAT-PTT konnte nicht ausgeschaltet werden (Hamlib %1).").arg(code));
        }
        pttSent_ = {};
        auto reply = std::exchange(pttReply_, {});
        reply(code == 0);
    } else if (command == "+f") {
        frequency_ = code == 0 ? value_.toLongLong() : 0;
    } else if (command == "+m") {
        mode_ = code == 0 ? QString::fromLatin1(value_) : QString{};
        publishReadback();
    } else if (code != 0) {
        emit error(command.startsWith("+F") ? tr("CAT-Frequenz konnte nicht gesetzt werden (Hamlib %1).").arg(code)
                                            : tr("CAT-Betriebsart konnte nicht gesetzt werden (Hamlib %1).").arg(code));
        if (command.startsWith("+F")) commands_.removeOne(settings_.dataMode ? "+M PKTUSB 0" : "+M USB 0");
        cancelPendingPttOn();
    }
    sendNext();
}

void RigControl::publishReadback()
{
    emit statusChanged([hz = frequency_, mode = mode_] {
        const auto frequency = hz > 0 ? tr("%1 Hz").arg(QLocale().toString(hz)) : QStringLiteral("–");
        return tr("CAT: %1 · %2").arg(frequency, mode.isEmpty() ? QStringLiteral("–") : mode);
    });
}

} // namespace kmdigi
