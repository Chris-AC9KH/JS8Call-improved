/**
 * @file TCITransceiver.cpp
 * @brief TCI transceiver implementation
 *
 * This class adapts JS8Call's Transceiver/PollingTransceiver interface to the
 * TCIClient WebSocket CAT client.
 */

#include "TCITransceiver.h"

#include "JS8_Network/TCIClient.h"

#include <QSemaphore>
#include <QtGlobal>
#include <QLoggingCategory>

#include <atomic>
#include <memory>

#include "moc_TCITransceiver.cpp"

Q_DECLARE_LOGGING_CATEGORY(tcitransceiver_js8)

QString const TCITransceiver::transceiver_name_{"TCI"};

TCITransceiver::TCITransceiver(TransceiverFactory::ParameterPack const &params,
                               TCISession *session,
                               QObject *parent)
    : PollingTransceiver{params.poll_interval, parent},
      m_session{session}
{
    m_url = TCISession::serverUrl(params.network_port);
    if (m_url.isEmpty())
        throw error{tr("Invalid TCI server address: %1").arg(params.network_port)};

    if (!m_session) {
        throw error{tr("TCI session is not available.")};
    }

    m_client = m_session->client();

    if (!m_client) {
        throw error{tr("TCI client is not available.")};
    }

    connect(m_client, &TCIClient::frequencyChanged,
            this, &TCITransceiver::handle_frequency_changed);

    connect(m_client, &TCIClient::txFrequencyChanged,
        this, &TCITransceiver::handle_tx_frequency_changed);

    connect(m_client, &TCIClient::splitChanged,
            this, &TCITransceiver::handle_split_changed);

    connect(m_client, &TCIClient::modeChanged,
            this, &TCITransceiver::handle_mode_changed);

    connect(m_client, &TCIClient::pttChanged,
            this, &TCITransceiver::handle_ptt_changed);

    connect(m_client, &TCIClient::ready, this, [this](QUrl const &url) {
        if (url == m_url)
            handle_ready();
    }, Qt::QueuedConnection);

    connect(m_client, &TCIClient::disconnected, this, [this](QUrl const &url) {
        if (url == m_url)
            handle_disconnected();
    }, Qt::QueuedConnection);

    connect(m_client, &TCIClient::error, this, [this](QString const &message, QUrl const &url) {
        if (url == m_url)
            handle_error(message);
    }, Qt::QueuedConnection);
}

int TCITransceiver::do_start()
{
    TRACE_CAT("TCITransceiver", "opening" << m_url);

    if (!m_session) {
        throw error{tr("TCI session is not available.")};
    }

    if (!m_client) {
        m_client = m_session->client();
    }

    if (!m_client) {
        throw error{tr("TCI client is not available.")};
    }

    ready_ = false;
    started_ = false;
    stopping_ = false;
    // A nested event loop can dispatch stop() and delete this transceiver
    // while TransceiverBase::startup() is still on the stack.
    enum class StartupResult { Waiting, Ready, Failed };
    struct StartupWait {
        QSemaphore done;
        std::atomic<StartupResult> result{StartupResult::Waiting};
        QString failure_reason;
    };
    const auto wait = std::make_shared<StartupWait>();

    // The direct callbacks execute on the client thread. They only access
    // shared wait state, which remains valid even if a callback races timeout.
    const auto complete = [wait, url = m_url](StartupResult result, QUrl const &endpoint,
                                               QString const &reason = {}) {
        if (endpoint != url)
            return;

        auto expected = StartupResult::Waiting;
        if (wait->result.compare_exchange_strong(expected, result)) {
            wait->failure_reason = reason;
            wait->done.release();
        }
    };

    const auto ready_connection =
        connect(m_client, &TCIClient::ready, this,
                [complete](QUrl const &url) { complete(StartupResult::Ready, url); },
                Qt::DirectConnection);
    const auto error_connection =
        connect(m_client, &TCIClient::error, this,
                [complete](QString const &message, QUrl const &url) {
                    complete(StartupResult::Failed, url, message);
                },
                Qt::DirectConnection);
    const auto disconnected_connection =
        connect(m_client, &TCIClient::disconnected, this,
                [complete](QUrl const &url) { complete(StartupResult::Failed, url); },
                Qt::DirectConnection);

    m_session->connectToServer(m_url);
    const bool completed = wait->done.tryAcquire(1, 5000);

    disconnect(ready_connection);
    disconnect(error_connection);
    disconnect(disconnected_connection);

    if (!completed || wait->result.load() != StartupResult::Ready ||
        !m_client->isConnected() || !m_client->isReady()) {
        // Read the reason only after the semaphore acquired the result.
        if (completed && !wait->failure_reason.isEmpty())
            throw error{tr("TCI connection failed: %1 (%2)")
                            .arg(m_url.toString(), wait->failure_reason)};

        throw error{
            tr("TCI connection failed or timed out: %1")
                .arg(m_url.toString())
        };
    }

    ready_ = true;
    started_ = true;
    connection_loss_reported_ = false;

    TRACE_CAT("TCITransceiver", "started" << state());

    return 0;
}

void TCITransceiver::do_stop()
{
    TRACE_CAT("TCITransceiver", "stopping" << state());

    stopping_ = true;

    if (m_client && m_client->isConnected()) {
        // The shared session's RX stream belongs to TCIAudioInput.
        // Stopping CAT must not interrupt another session consumer.
        m_client->setPtt(false);
    }

    started_ = false;
    ready_ = false;
}

void TCITransceiver::do_frequency(Frequency f, MODE m, bool no_ignore)
{
    Q_UNUSED(no_ignore);

    TRACE_CAT("TCITransceiver", "set frequency" << f << "mode" << m);

    if (!m_client || !m_client->isConnected())
        return;

    m_client->setFrequency(static_cast<qint64>(f));
    update_rx_frequency(f);

    if (UNK != m) {
        m_client->setMode(map_mode(m));
        update_mode(m);
    }
}

void TCITransceiver::do_tx_frequency(Frequency tx, MODE mode, bool no_ignore)
{
    Q_UNUSED(no_ignore);

    TRACE_CAT("TCITransceiver", "set TX frequency" << tx << "mode" << mode);

    if (!m_client || !m_client->isConnected())
        return;

    if (tx) {
        m_client->setTxFrequency(static_cast<qint64>(tx));

        if (UNK != mode) {
            m_client->setMode(map_mode(mode));
            update_mode(mode);
        }

        m_client->setSplit(true);

        update_other_frequency(tx);
        update_split(true);
    } else {
        m_client->setSplit(false);

        update_other_frequency(0);
        update_split(false);
    }
}

void TCITransceiver::do_mode(MODE mode)
{
    TRACE_CAT("TCITransceiver", "set mode" << mode);

    if (!m_client || !m_client->isConnected())
        return;

    m_client->setMode(map_mode(mode));
    update_mode(mode);
}

void TCITransceiver::do_ptt(bool on)
{
    TRACE_CAT("TCITransceiver", "set PTT" << on);

    if (!m_client || !m_client->isConnected())
        return;

    m_client->setPtt(on);

    // Optimistically update local state. The TCI server should also echo or
    // broadcast trx state; if transmit is denied by tci-bridge, the subsequent
    // trx:false update will correct us.
    update_PTT(on);
}

void TCITransceiver::poll()
{
    // PollingTransceiver still needs its timer for state synchronization,
    // but TCI broadcasts state changes. No periodic network queries.
}

void TCITransceiver::handle_ready()
{
    TRACE_CAT("TCITransceiver", "ready");

    if (!started_ || stopping_ || !m_client->isConnected() || !m_client->isReady())
        return;

    // Protocol READY is not equivalent to a successful TransceiverBase
    // startup. Only do_start() may mark this transceiver started.
    ready_ = true;

    m_client->queryFrequency();
    m_client->queryTxFrequency();
    m_client->queryMode();
    m_client->querySplit();
    m_client->queryPtt();
}

void TCITransceiver::handle_frequency_changed(qint64 hz)
{
    TRACE_CAT_POLL("TCITransceiver", "frequency changed" << hz);

    if (hz <= 0)
        return;

    applying_remote_state_ = true;
    update_rx_frequency(static_cast<Frequency>(hz));
    applying_remote_state_ = false;
}

void TCITransceiver::handle_tx_frequency_changed(qint64 hz)
{
    TRACE_CAT_POLL("TCITransceiver", "TX frequency changed" << hz);

    if (hz <= 0)
        return;

    applying_remote_state_ = true;
    update_other_frequency(static_cast<Frequency>(hz));
    applying_remote_state_ = false;
}

void TCITransceiver::handle_split_changed(bool enabled)
{
    TRACE_CAT_POLL("TCITransceiver", "split changed" << enabled);

    applying_remote_state_ = true;
    update_split(enabled);
    applying_remote_state_ = false;
}

void TCITransceiver::handle_mode_changed(QString mode)
{
    TRACE_CAT_POLL("TCITransceiver", "mode changed" << mode);

    const MODE mapped = map_mode(mode);

    if (UNK == mapped)
        return;

    applying_remote_state_ = true;
    update_mode(mapped);
    applying_remote_state_ = false;
}

void TCITransceiver::handle_ptt_changed(bool on)
{
    TRACE_CAT_POLL("TCITransceiver", "PTT changed" << on);

    applying_remote_state_ = true;
    update_PTT(on);
    applying_remote_state_ = false;
}

void TCITransceiver::report_connection_loss(QString const &reason)
{
    // Configuration owns the transceiver lifecycle. An established CAT
    // connection must fail through TransceiverBase so Configuration can
    // update the UI, close this instance, and create a new one via its
    // TCI-specific retry timer.
    //
    // A failed *initial* connection is handled by do_start()'s timeout.
    // Socket error and disconnected signals can both arrive for one
    // failure; only report it once.
    if (!started_ || stopping_ || connection_loss_reported_)
        return;

    connection_loss_reported_ = true;
    ready_ = false;
    started_ = false;

    const QString message =
        tr("TCI connection lost: %1 (%2)")
            .arg(m_url.toString(), reason);

    qCWarning(tcitransceiver_js8) << message;

    // Emits Transceiver::failure and shuts down the base transceiver.
    // Configuration will create a fresh instance through the normal startup path.
    offline(message);
}

void TCITransceiver::handle_disconnected()
{
    report_connection_loss(tr("WebSocket disconnected"));
}

void TCITransceiver::handle_error(QString message)
{
    report_connection_loss(message);
}

Transceiver::MODE TCITransceiver::map_mode(QString const &mode) const
{
    const QString m = mode.trimmed().toUpper();

    if (m == "AM")
        return AM;

    if (m == "CW")
        return CW;

    if (m == "CWR" || m == "CW_R")
        return CW_R;

    if (m == "USB")
        return USB;

    if (m == "LSB")
        return LSB;

    if (m == "RTTY" || m == "FSK")
        return FSK;

    if (m == "RTTYR" || m == "FSK_R")
        return FSK_R;

    if (m == "DIGL" || m == "DIG_L" || m == "PKTLSB")
        return DIG_L;

    if (m == "DIGU" || m == "DIG_U" || m == "PKTUSB")
        return DIG_U;

    if (m == "FM")
        return FM;

    if (m == "DIGFM" || m == "DIG_FM" || m == "PKTFM")
        return DIG_FM;

    return UNK;
}

QString TCITransceiver::map_mode(Transceiver::MODE mode) const
{
    switch (mode) {
    case AM:
        return QStringLiteral("am");

    case CW:
        return QStringLiteral("cw");

    case CW_R:
        return QStringLiteral("cwr");

    case USB:
        return QStringLiteral("usb");

    case LSB:
        return QStringLiteral("lsb");

    case FSK:
        return QStringLiteral("rtty");

    case FSK_R:
        return QStringLiteral("rttyr");

    case DIG_L:
        return QStringLiteral("digl");

    case DIG_U:
        return QStringLiteral("digu");

    case FM:
        return QStringLiteral("fm");

    case DIG_FM:
        return QStringLiteral("digfm");

    case UNK:
    default:
        return QStringLiteral("usb");
    }
}

Q_LOGGING_CATEGORY(tcitransceiver_js8, "tcitransceiver.js8", QtWarningMsg)
