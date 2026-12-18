/**
 * @file TciProtocolHandler.h
 * @brief Track TCI server capabilities and derive transmit audio policy.
 */

#pragma once

#include "TCIStreamFrame.h"

#include <QMetaType>
#include <QString>
#include <QStringList>

/** @brief Server identity and advertised protocol version. */
struct TciServerInfo
{
    QString programName;
    QString protocolVersion;
    QString device;
};

/** @brief Audio format observations with flags indicating which values were received. */
struct TciObservedAudio
{
    bool sampleTypeSeen = false;
    bool channelsSeen = false;
    bool samplesSeen = false;
    bool sampleRateSeen = false;

    TCIStream::SampleType sampleType = TCIStream::INT16;
    int channels = 1;
    int samplesPerFrame = 512;
    int sampleRate = 48000;
};

/** @brief Capabilities observed from server text commands and binary frames. */
struct TciCapabilities
{
    bool readySeen = false;
    bool startSeen = false;
    bool receiveOnlySeen = false;
    bool receiveOnly = false;

    bool txEnableSeen = false;
    bool txEnabled = false;

    bool txChronoSeen = false;

    TciObservedAudio textAudio;
    TciObservedAudio rxAudio;
    TciObservedAudio txChronoAudio;
};

/** @brief Protocol families with different transmit audio conventions. */
enum class TciProtocolGeneration
{
    LegacyV1,  // protocol version < 1.10
    V2,        // protocol version >= 1.10 through 2.x
    Unknown
};

/** @brief Transmit pacing, wire format and sample-count convention. */
struct TciTxAudioPolicy
{
    /** @brief Source of transmit audio pacing. */
    enum class Timing
    {
        ClientPaced,
        ChronoDriven
    };

    /** @brief Interpretation of the sample count in an audio request. */
    enum class SampleCountMeaning
    {
        FramesPerChannel,
        TotalSampleValues,
        Unknown
    };

    Timing timing = Timing::ClientPaced;
    int sampleRate = 48000;
    int channels = 1;
    TCIStream::SampleType sampleType = TCIStream::INT16;
    int samplesPerFrame = 512;

    SampleCountMeaning sampleCountMeaning =
        SampleCountMeaning::FramesPerChannel;
};

Q_DECLARE_METATYPE(TciTxAudioPolicy)

/** @brief Interpret protocol-specific capabilities and determine transmit audio policy. */
class TciProtocolHandler
{
public:
    /** @brief Destroy a protocol handler. */
    virtual ~TciProtocolHandler() = default;

    /**
     * @brief Identify the protocol family handled by this implementation.
     * @return The supported generation.
     */
    virtual TciProtocolGeneration generation() const = 0;

    /** @brief Update server identity and capabilities from a parsed text command. */
    virtual void handleTextCommand(QString const &name,
                                   QStringList const &args,
                                   TciServerInfo &serverInfo,
                                   TciCapabilities &capabilities) = 0;

    /** @brief Update observed capabilities from a binary stream frame. */
    virtual void handleBinaryFrame(TCIStream::StreamFrame const &frame,
                                   TciCapabilities &capabilities) = 0;

    /**
     * @brief Derive transmit timing and format from the observed server state.
     * @return The policy to use for transmit audio.
     */
    virtual TciTxAudioPolicy deriveTxAudioPolicy(TciServerInfo const &serverInfo,
                                                 TciCapabilities const &capabilities) const = 0;
};

/** @brief Handle legacy TCI protocol versions before 1.10. */
class TciProtocolLegacyV1Handler final : public TciProtocolHandler
{
public:
    TciProtocolGeneration generation() const override
    {
        return TciProtocolGeneration::LegacyV1;
    }

    void handleTextCommand(QString const &name,
                           QStringList const &args,
                           TciServerInfo &serverInfo,
                           TciCapabilities &capabilities) override;

    void handleBinaryFrame(TCIStream::StreamFrame const &frame,
                           TciCapabilities &capabilities) override;

    TciTxAudioPolicy deriveTxAudioPolicy(TciServerInfo const &serverInfo,
                                         TciCapabilities const &capabilities) const override;
};

/** @brief Handle TCI protocol versions 1.10 through 2.x. */
class TciProtocolV2Handler final : public TciProtocolHandler
{
public:
    TciProtocolGeneration generation() const override
    {
        return TciProtocolGeneration::V2;
    }

    void handleTextCommand(QString const &name,
                           QStringList const &args,
                           TciServerInfo &serverInfo,
                           TciCapabilities &capabilities) override;

    void handleBinaryFrame(TCIStream::StreamFrame const &frame,
                           TciCapabilities &capabilities) override;

    TciTxAudioPolicy deriveTxAudioPolicy(TciServerInfo const &serverInfo,
                                         TciCapabilities const &capabilities) const override;
};

/** @brief Use conservative client-paced audio for an unknown protocol generation. */
class TciProtocolUnknownHandler final : public TciProtocolHandler
{
public:
    TciProtocolGeneration generation() const override
    {
        return TciProtocolGeneration::Unknown;
    }

    void handleTextCommand(QString const &name,
                           QStringList const &args,
                           TciServerInfo &serverInfo,
                           TciCapabilities &capabilities) override;

    void handleBinaryFrame(TCIStream::StreamFrame const &frame,
                           TciCapabilities &capabilities) override;

    TciTxAudioPolicy deriveTxAudioPolicy(TciServerInfo const &serverInfo,
                                         TciCapabilities const &capabilities) const override;
};

/**
 * @brief Format the sample encoding for diagnostics.
 * @return A human-readable name.
 */
QString tciSampleTypeName(quint32 sampleType);
/**
 * @brief Format the stream type for diagnostics.
 * @return A human-readable name.
 */
QString tciStreamTypeName(quint32 streamType);
/**
 * @brief Format the protocol generation for diagnostics.
 * @return A human-readable name.
 */
QString tciGenerationName(TciProtocolGeneration generation);
/**
 * @brief Format the pacing mode for diagnostics.
 * @return A human-readable name.
 */
QString tciTxTimingName(TciTxAudioPolicy::Timing timing);
/**
 * @brief Format the sample-count interpretation for diagnostics.
 * @return A human-readable name.
 */
QString tciSampleCountMeaningName(TciTxAudioPolicy::SampleCountMeaning meaning);