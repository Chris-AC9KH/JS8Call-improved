/**
 * @file TCISession.cpp
 * @brief Shared TCI connection and endpoint selection for CAT and audio.
 */

#include "TCISession.h"

#include <QMetaObject>
#include <QThread>

TCISession::TCISession(QObject *parent)
    : QObject(parent),
      m_client(new TCIClient(this))
{
}

QUrl TCISession::serverUrl(QString const &endpoint)
{
    const QString input = endpoint.trimmed();
    if (input.isEmpty())
        return QUrl{QStringLiteral("ws://127.0.0.1:40001")};

    const auto schemeEnd = input.indexOf(QStringLiteral("://"));
    const bool explicitScheme = schemeEnd >= 0;
    const QString authority = input.mid(explicitScheme ? schemeEnd + 3 : 0)
        .section(QLatin1Char('/'), 0, 0).section(QLatin1Char('?'), 0, 0);
    if (authority.endsWith(QLatin1Char(':')))
        return {};

    QUrl url{explicitScheme ? input : QStringLiteral("ws://") + input,
             QUrl::StrictMode};
    if (!url.isValid() || url.host().isEmpty() ||
        (url.scheme() != QStringLiteral("ws") && url.scheme() != QStringLiteral("wss")) ||
        url.hasFragment() || !url.userInfo().isEmpty() ||
        url.port() == 0)
        return {};

    if (!explicitScheme) {
        if (!url.path().isEmpty() || url.hasQuery())
            return {};
        if (url.port() == -1)
            url.setPort(40001);
    }

    return url;
}

void TCISession::connectToServer(QUrl const &url)
{
  if (QThread::currentThread() != thread()) {
    QMetaObject::invokeMethod(
        this,
        [this, url]() {
            connectToServer(url);
        },
        Qt::QueuedConnection);
    return;
  }

  if (url.isEmpty() || !url.isValid())
    return;

  if (m_url == url && m_client && (m_client->isConnected() || m_client->isConnecting())) {
    m_client->emitReadyIfReady();
    return;
  }

  m_url = url;

  m_client->connectToServer(url);
}

void TCISession::ensureConnection(QUrl const &url)
{
    Q_ASSERT(QThread::currentThread() == thread());
    if (m_url.isEmpty() || m_url == url)
        connectToServer(url);
}

void TCISession::disconnectFromServer()
{
  if (QThread::currentThread() != thread()) {
    QMetaObject::invokeMethod(
        this,
        [this]() {
            disconnectFromServer();
        },
        Qt::QueuedConnection);
    return;
  }

  if (!m_client)
    return;

  m_url.clear();
  m_client->disconnectFromServer();
}
