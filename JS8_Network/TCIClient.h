/**
 * @file TCIClient.h
 * @brief WebSocket transport, CAT commands and audio streams for TCI.
 */

#pragma once

#include "TciProtocolHandler.h"

#include <QObject>
#include <QUrl>
#include <QWebSocket>

#include <atomic>
#include <memory>

/**
 * @brief Single TCI WebSocket client for CAT and audio.
 *
 * The session owns this client. Socket, protocol state and audio processing
 * belong to the client thread. Connection status getters are atomic; methods
 * that send commands marshal them to the client thread. URL and statistics
 * getters must be called on that thread.
 */
class TCIClient final : public QObject
{
  Q_OBJECT

public:
  /** @brief Construct a client owned by the supplied QObject parent. */
  explicit TCIClient(QObject *parent = nullptr);

  /** @brief Open or reuse the connection to the specified WebSocket URL. */
  void connectToServer(const QUrl &url);
  /** @brief Close the active WebSocket connection. */
  void disconnectFromServer();

  /**
   * @brief Check transport connectivity from any thread.
   * @return True if the WebSocket is connected.
   */
  bool isConnected() const;
  /**
   * @brief Check protocol readiness from any thread.
   * @return True if the server sent READY.
   */
  bool isReady() const;

  /** @brief Set the receive VFO frequency in Hz. */
  void setFrequency(qint64 hz);
  /** @brief Request the receive VFO frequency. */
  void queryFrequency();

  /** @brief Set the transmit VFO frequency in Hz. */
  void setTxFrequency(qint64 hz);
  /** @brief Request the transmit VFO frequency. */
  void queryTxFrequency();

  /** @brief Enable or disable split operation. */
  void setSplit(bool enabled);
  /** @brief Request the split state. */
  void querySplit();

  /** @brief Set the TCI modulation mode. */
  void setMode(const QString &mode);
  /** @brief Request the modulation mode. */
  void queryMode();

  /** @brief Request transmit or receive operation. */
  void setPtt(bool enabled);
  /** @brief Request the current transmit state. */
  void queryPtt();

  /** @brief Configure the requested wire audio format, channels and sample rate. */
  void configureAudio(int sampleRate = 48000,
                    int channels = 1,
                    int samplesPerFrame = 512);

  /** @brief Request delivery of audio from receiver zero. */
  void startRxAudio();
  /** @brief Request that receiver zero stop sending audio. */
  void stopRxAudio();

  /** @brief Receive diagnostics for the current connection, on the client thread. */
  struct RxStatistics {
    quint64 binaryMessages = 0;
    quint64 invalidMessages = 0;
    quint64 audioFrames = 0;
    quint64 decodedFrames = 0;
    quint64 decodedBytes = 0;
  };

  /**
   * @brief Return receive counters; call only on the client thread.
   * @return Counters since the current connection began.
   */
  RxStatistics rxStatistics() const;

  /**
   * @brief Check whether the server has confirmed it is not transmitting.
   * @return True only for a known receive state; call on the client thread.
   */
  bool isRxIdle() const;

  /** @brief Encode and send a mono int16 PCM block using the supplied transmit policy. */
  void sendTxAudio(QByteArray const &monoInt16Pcm,
                 TciTxAudioPolicy const &policy);

  /** @brief Send mono int16 PCM using the client-paced transmit policy. */
  void sendTxAudioMonoInt16(QByteArray const &pcm);

  /**
   * @brief Check whether an open attempt is pending from any thread.
   * @return True while connecting.
   */
  bool isConnecting() const { return connecting_; }
  /**
   * @brief Return the current URL; call only on the client thread.
   * @return The most recently requested endpoint.
   */
  QUrl connectionUrl() const { return url_; }

  /** @brief Notify consumers of the current endpoint if protocol READY was received. */
  Q_SLOT void emitReadyIfReady();

signals:
  /** @brief Emitted when the WebSocket transport connects. */
  void connected();
  /** @brief Emitted when the specified endpoint disconnects. */
  void disconnected(QUrl const &url);
  /** @brief Emitted when the specified endpoint is protocol-ready. */
  void ready(QUrl const &url);
  /** @brief Emitted on a socket error with its associated endpoint. */
  void error(QString message, QUrl const &url);
  /** @brief Emitted when a different endpoint is selected. */
  void endpointChanged(QUrl const &url);

  /** @brief Report the receive VFO frequency in Hz. */
  void frequencyChanged(qint64 hz);
  /** @brief Report the transmit VFO frequency in Hz. */
  void txFrequencyChanged(qint64 hz);
  /** @brief Report the server split state. */
  void splitChanged(bool enabled);
  /** @brief Report the server modulation mode. */
  void modeChanged(QString mode);
  /** @brief Report the server transmit state. */
  void pttChanged(bool enabled);
  /** @brief Report a server-paced transmit request and its audio policy. */
  void txChronoRequested(TciTxAudioPolicy policy);

  /** @brief Deliver decoded mono int16 PCM at the reported sample rate. */
  void rxAudioFrame(QByteArray monoInt16Pcm, int sampleRate);

private slots:
  void onConnected();
  void onDisconnected();
  void onTextMessageReceived(const QString &message);
  void onBinaryMessageReceived(QByteArray const &message);
  void onErrorOccurred(QAbstractSocket::SocketError error);

private:
  void createSocket();
  void destroySocket();

  void sendText(QString const &message);
  bool canSend() const;
  void parseTextMessage(const QString &message);

  static QString commandName(const QString &message);
  static QStringList commandArgs(const QString &message);
  static QString semicolon(QString message);

private:
  void resetProtocolState();
  void ensureProtocolHandler();
  void selectProtocolHandler();
  void logServerInfo() const;
  void logCapabilities() const;
  void logTxPolicy();
  void logBinaryFrame(QString const &direction,
                      TCIStream::StreamFrame const &frame,
                      qsizetype messageBytes) const;

  QWebSocket *socket_ = nullptr;

  std::atomic_bool connected_{false};
  std::atomic_bool ready_{false};

  int audio_sample_rate_ = 48000;
  int audio_channels_ = 1;
  int audio_samples_per_frame_ = 512;

  TciServerInfo server_info_;
  TciCapabilities capabilities_;
  std::unique_ptr<TciProtocolHandler> protocol_handler_;
  TciProtocolGeneration protocol_generation_ = TciProtocolGeneration::Unknown;

  QUrl url_;
  std::atomic_bool connecting_{false};

  bool rx_format_logged_ = false;
  bool chrono_format_logged_ = false;
  bool server_info_logged_ = false;
  bool policy_logged_ = false;
  bool push_policy_logged_ = false;
  bool tx_frame_logged_ = false;
  RxStatistics rx_statistics_;
  bool ptt_state_seen_ = false;
  bool ptt_state_ = false;
};

