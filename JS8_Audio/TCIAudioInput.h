/**
 * @file TCIAudioInput.h
 * @brief Receive TCI audio and deliver mono PCM to the detector.
 */

#ifndef TCI_AUDIO_INPUT_HPP_
#define TCI_AUDIO_INPUT_HPP_

#include "JS8_Audio/AudioDevice.h"
#include "JS8_Network/TCIClient.h"
#include "JS8_Network/TCISession.h"

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>

/**
 * @brief Receive decoded TCI audio on the audio worker thread.
 *
 * Uses the session-owned client on the same thread and writes directly to
 * the detector sink. Suspension survives disconnects; retry and monitoring
 * timers belong to this input and stop when capture stops.
 */
class TCIAudioInput final : public QObject {
  Q_OBJECT

public:
  /** @brief Construct the receive adapter and its timers. */
  explicit TCIAudioInput(QObject *parent = nullptr);
  /** @brief Stop capture before destroying the receive adapter. */
  ~TCIAudioInput() override;

  /** @brief Start mono 48 kHz receive audio for the selected endpoint and sink. */
  Q_SLOT void start(QUrl const &url, int framesPerBuffer,
                    AudioDevice *sink,
                    AudioDevice::Channel channel = AudioDevice::Mono);

  /** @brief Attach the non-owning session before starting capture. */
  Q_SLOT void setSession(TCISession *session);
  /** @brief Set receive attenuation in dB (0 to 45). */
  Q_SLOT void setAttenuation(qreal attenuationDb);
  /** @brief Pause delivery to the detector without closing the shared connection. */
  Q_SLOT void suspend();
  /** @brief Resume receive audio or wait for reconnection. */
  Q_SLOT void resume();
  /** @brief Stop the timers, detach from the client and close the sink. */
  Q_SLOT void stop();

  /** @brief Report a receive audio error. */
  Q_SIGNAL void error(QString message) const;
  /** @brief Report the receive audio state. */
  Q_SIGNAL void status(QString message) const;

private Q_SLOTS:
  void handle_ready();
  void handle_disconnected();
  void handle_rx_audio_frame(QByteArray pcm, int sampleRate);
  void handle_error(QString message);

private:
  void create_client();
  void destroy_client();
  void retry_connection();
  void monitor_rx();

  TCISession *m_session = nullptr;
  TCIClient *m_client = nullptr;

  QPointer<AudioDevice> m_sink;
  qreal m_rxGain = 1.0;
  QUrl m_url;
  QTimer *m_reconnectTimer = nullptr;
  QTimer *m_rxMonitorTimer = nullptr;
  int m_framesPerBuffer = 0;
  QElapsedTimer m_rx_statistics_clock;
  QElapsedTimer m_last_rx_frame;
  qint64 m_rx_frames = 0;
  qint64 m_rx_bytes = 0;
  qint64 m_rx_short_writes = 0;
  bool m_started = false;
  bool m_suspended = false;
  bool m_stopping = false;
};

#endif
