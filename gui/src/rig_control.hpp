#pragma once

#include "language.hpp"
#include "settings.hpp"

#include <QElapsedTimer>
#include <QProcess>
#include <QQueue>
#include <QTcpSocket>
#include <QTimer>

#include <chrono>

namespace kmdigi {

QString rigctldProgram(const QString& path);

class RigControl final : public QObject {
    Q_OBJECT

public:
    using PttReply = std::function<void(bool)>;
    using Time = std::chrono::system_clock::time_point;

    explicit RigControl(QObject* parent);
    ~RigControl() override;

    void configure(const RigSettings& settings);
    void tune(qint64 hz, bool qo100);
    bool pttEnabled() const { return settings_.enabled && settings_.catPtt; }
    bool pttMayBeOn() const { return pttMayBeOn_; }
    void setPtt(bool on, PttReply reply, Time latest = {}, std::function<void()> sent = {});
    void cancelPendingPttOn();
    void abandonPttOnReply();

signals:
    void statusChanged(const kmdigi::UiText& text);
    void error(const QString& message);
    void pttConnectionLost();

private:
    void start();
    void disconnectRig();
    void fail(const UiText& reason);
    void tryConnect();
    void readRadio();
    void sendNext();
    void notifyPttSent();
    void readReply();
    void finishReply(int code);
    void publishReadback();

    RigSettings settings_;
    QProcess daemon_;
    QTcpSocket socket_;
    QTimer connectTimer_;
    QTimer replyTimer_;
    QTimer pollTimer_;
    QElapsedTimer startup_;
    quint16 port_ = 0;
    bool restarting_ = false;
    bool connected_ = false;
    QString daemonError_;
    qint64 pendingFrequency_ = 0;
    QQueue<QByteArray> commands_;
    QByteArray command_;
    QByteArray pendingPtt_;
    PttReply pttReply_;
    std::function<void()> pttSent_;
    Time latestPttOn_{};
    bool pttMayBeOn_ = false;
    QByteArray value_;
    qint64 frequency_ = 0;
    QString mode_;
};

} // namespace kmdigi
