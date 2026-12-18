/**
 * @file TCIStreamFrame.h
 * @brief Parse and serialize TCI binary stream frames.
 */

#ifndef TCI_STREAM_FRAME_HPP_
#define TCI_STREAM_FRAME_HPP_

#include <QByteArray>
#include <QtGlobal>

/** @brief TCI binary stream header and payload utilities. */
namespace TCIStream
{
/** @brief Stream identifiers carried in a TCI binary header. */
enum StreamType : quint32
{
  IQ_STREAM = 0,
  RX_AUDIO_STREAM = 1,
  TX_AUDIO_STREAM = 2,
  TX_CHRONO = 3,
  LINEOUT_STREAM = 4
};

/** @brief Uncompressed sample encodings carried in a TCI binary header. */
enum SampleType : quint32
{
  INT16 = 0,
  INT24 = 1,
  INT32 = 2,
  FLOAT32 = 3
};

/** @brief Decoded header and payload for a TCI binary message. */
struct StreamFrame
{
  bool valid = false;

  quint32 receiver = 0;
  quint32 sampleRate = 0;
  quint32 sampleType = FLOAT32;
  quint32 codec = 0;
  quint32 crc = 0;
  quint32 sampleCount = 0;
  quint32 streamType = RX_AUDIO_STREAM;
  quint32 channels = 1;

  QByteArray payload;
};

/**
 * @brief Parse the little-endian header and validate audio payload framing.
 * @return The parsed frame; valid is false for malformed or unsupported framing.
 */
StreamFrame parseFrame(QByteArray const &frame);

/**
 * @brief Build a TX audio frame from an already encoded PCM payload.
 * @return The serialized frame with a sample count derived from the payload.
 */
QByteArray makeTxAudioFrame(QByteArray const &pcm,
                            quint32 receiver = 0,
                            quint32 sampleRate = 48000,
                            quint32 sampleType = FLOAT32,
                            quint32 channels = 1);

/**
 * @brief Build a TX audio frame with an explicit scalar sample count.
 * @return The serialized header and payload. The caller supplies consistent format and count.
 */
QByteArray makeTxAudioFrameWithSampleCount(QByteArray const &payload,
                                           quint32 sampleCount,
                                           quint32 receiver = 0,
                                           quint32 sampleRate = 48000,
                                           quint32 sampleType = FLOAT32,
                                           quint32 channels = 1);
}

#endif