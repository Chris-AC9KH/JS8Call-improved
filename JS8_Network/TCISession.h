/**
 * @file TCISession.h
 * @brief Shared TCI connection and endpoint selection for CAT and audio.
 */

#pragma once

#include "TCIClient.h"

#include <QObject>
#include <QString>
#include <QUrl>

/**
 * @brief Own the shared TCI client and arbitrate endpoint selection.
 *
 * The session and its client live on the audio worker thread. CAT selects
 * the endpoint; audio may connect only to that endpoint or when none is
 * selected. The session must outlive all consumers.
 */
class TCISession final : public QObject
{
  Q_OBJECT

public:
  /** @brief Create a session and its child client. */
  explicit TCISession(QObject *parent = nullptr);

  /**
   * @brief Access the session-owned client.
   * @return A non-owning pointer valid for the session lifetime.
   */
  TCIClient *client() const { return m_client; }

  /**
   * @brief Normalize a hostname, IP address or explicit WebSocket URL.
   * Bare hosts default to port 40001; blank input selects the local server.
   * @return The normalized URL, or an empty URL for invalid input.
   */
  static QUrl serverUrl(QString const &endpoint);

  /** @brief Select the CAT endpoint and connect on the session thread. */
  Q_SLOT void connectToServer(QUrl const &url);
  /** @brief Connect on the session thread if no endpoint is selected or it matches. */
  void ensureConnection(QUrl const &url);
  /** @brief Clear the selected endpoint and close the client on the session thread. */
  Q_SLOT void disconnectFromServer();

  /**
   * @brief Read the selected URL on the session thread.
   * @return The selected endpoint, or an empty URL if none is selected.
   */
  QUrl url() const { return m_url; }

private:
  TCIClient *m_client = nullptr;
  QUrl m_url;
};
