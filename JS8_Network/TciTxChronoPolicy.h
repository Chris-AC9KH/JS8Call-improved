/**
 * @file TciTxChronoPolicy.h
 * @brief Validate server-paced transmit audio requests.
 */

#pragma once

#include "TciProtocolHandler.h"

/** @brief Validate TX_CHRONO requests before changing pacing or consuming audio. */
namespace TciTxChronoPolicy
{
/**
 * @brief Check whether a transmit request can be accepted in the current stream state.
 * @return True if the stream and source are ready for transmission.
 */
inline bool canAccept(bool stopping, bool started, bool suspended,
                      bool txAudioStarted, bool connected, bool ready,
                      bool sourceReadable)
{
    return !stopping && started && !suspended && txAudioStarted &&
           connected && ready && sourceReadable;
}

/**
 * @brief Validate the request format and convert its count to mono source samples.
 * @return The number of samples to read, or zero for an unusable request.
 */
inline int monoSamplesRequested(const TciTxAudioPolicy &policy)
{
    if (policy.timing != TciTxAudioPolicy::Timing::ChronoDriven ||
        policy.sampleRate != 48000 ||
        (policy.channels != 1 && policy.channels != 2) ||
        policy.samplesPerFrame <= 0 ||
        policy.samplesPerFrame > 96000)
        return 0;

    switch (policy.sampleType) {
    case TCIStream::INT16:
    case TCIStream::INT24:
    case TCIStream::INT32:
    case TCIStream::FLOAT32:
        break;
    default:
        return 0;
    }

    switch (policy.sampleCountMeaning) {
    case TciTxAudioPolicy::SampleCountMeaning::TotalSampleValues:
        if (policy.samplesPerFrame % policy.channels != 0)
            return 0;
        return policy.samplesPerFrame / policy.channels;
    case TciTxAudioPolicy::SampleCountMeaning::FramesPerChannel:
        // Retained only for legacy servers that explicitly use this policy.
        return policy.samplesPerFrame;
    default:
        return 0;
    }
}
}
