/**
 * @file TciAudioPcm.h
 * @brief Convert between TCI wire samples and JS8Call mono PCM.
 */

#pragma once

#include "TCIStreamFrame.h"

#include <QByteArray>
#include <QtGlobal>

/**
 * @brief Convert between TCI wire samples and 48 kHz mono int16 PCM.
 *
 * Does not resample; the caller must verify the sample rate. TCI Stream.length
 * counts scalar samples across all channels.
 */
namespace TciAudioPcm
{
/**
 * @brief Determine the width of an uncompressed TCI sample.
 * @return Bytes per scalar sample, or zero for an unsupported type.
 */
int bytesPerSample(quint32 sampleType);

/**
 * @brief Decode mono or interleaved stereo to little-endian mono int16 PCM.
 * Stereo channels are averaged before conversion.
 * @return Decoded PCM, or an empty array for unsupported or malformed input.
 */
QByteArray decodeToMonoInt16(TCIStream::StreamFrame const &frame);

/**
 * @brief Encode little-endian mono int16 PCM to the requested wire format.
 * Stereo output duplicates the mono sample into both channels. When supplied,
 * sampleCount receives the total scalar values across channels.
 * @return Encoded PCM, or an empty array for unsupported or malformed input.
 */
QByteArray encodeFromMonoInt16(QByteArray const &monoInt16,
                               quint32 sampleType,
                               quint32 channels,
                               quint32 *sampleCount = nullptr);
}
