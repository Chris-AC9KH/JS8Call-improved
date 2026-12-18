/**
 * @file TCITransceiver.h
 * @brief Adapt the JS8Call transceiver interface to TCI CAT control.
 */

#ifndef TCI_TRANSCEIVER_HPP_
#define TCI_TRANSCEIVER_HPP_

#include "JS8_Network/TCISession.h"

#include "PollingTransceiver.h"
#include "TransceiverFactory.h"

#include <QScopedPointer>
#include <QString>
#include <QUrl>

class TCIClient;
class TCISession;


/**
 * @brief Implement CAT control using the shared TCI session.
 *
 * Runs on the rig worker while the session and WebSocket live on the audio
 * worker. Startup waits for protocol readiness without running a nested
 * rig event loop. Configuration owns retries and transceiver replacement.
 */
class TCITransceiver final : public PollingTransceiver {
  Q_OBJECT

public:
  /** @brief Name used to select this backend in rig settings. */
  static QString const transceiver_name_;

  /** @brief Construct the CAT adapter with the configured endpoint and shared session. */
  explicit TCITransceiver(TransceiverFactory::ParameterPack const &,
                          TCISession *session,
                          QObject *parent = nullptr);

private:
  int do_start() override;
  void do_stop() override;

  void do_frequency(Frequency, MODE, bool no_ignore) override;
  void do_tx_frequency(Frequency, MODE, bool no_ignore) override;
  void do_mode(MODE) override;
  void do_ptt(bool) override;

  void poll() override;

  Transceiver::MODE map_mode(QString const &) const;
  QString map_mode(Transceiver::MODE) const;

  void handle_ready();
  void handle_frequency_changed(qint64);
  void handle_tx_frequency_changed(qint64);
  void handle_split_changed(bool);
  void handle_mode_changed(QString);
  void handle_ptt_changed(bool);
  void handle_disconnected();
  void handle_error(QString);

private:
  void report_connection_loss(QString const &reason);

  TCISession *m_session = nullptr;
  TCIClient *m_client = nullptr;
  QUrl m_url;

  bool started_ = false;
  bool ready_ = false;
  bool connection_loss_reported_ = false;
  bool applying_remote_state_ = false;

  bool stopping_ = false;
};

#endif
