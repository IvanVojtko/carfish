#pragma once

#include <QByteArray>
#include <QSize>
#include <QString>

#include <functional>
#include <memory>

// The phone's own H.264 encoder, through gecko-camera: the library Sailfish
// OS's browser encodes video calls with. On a phone with an Android base it
// drives the hardware codec (droidmedia); frames go in as plain YUV bytes.
//
// Nothing of it is linked: the library is loaded when first asked for, so a
// phone without it (or without a hardware codec) just says "not available".
// Not every hardware encoder works this way, which is why there is a setting
// to turn it off and VideoSource falls back to the bundled software encoder.
class HwEncoder
{
public:
    // Called on a thread of the codec's, not the caller's.
    using Output = std::function<void(const QByteArray &annexB, quint64 timestampUs, bool keyFrame)>;
    using Failure = std::function<void(const QString &what)>;

    HwEncoder();
    ~HwEncoder();

    // A hardware H.264 encoder is there to be tried. `why` says what is
    // missing when not.
    static bool available(QString *why = nullptr);

    bool start(const QSize &size, int fps, int bitrateKbps, const Output &output, const Failure &failure,
               QString *error);
    void stop();
    bool running() const;

    // One I420 frame (planes of width x height, width/2 x height/2), copied.
    // False = the codec did not take it.
    bool encode(const quint8 *y, const quint8 *u, const quint8 *v, quint64 timestampUs, bool keyFrame);

    // H.264 as the codec gave it -> Annex-B, each key frame with its SPS and
    // PPS in front. Codecs differ: start codes or length prefixes, the
    // parameter sets inside the key frame or as a buffer of their own.
    // `config` keeps the parameter sets between calls. Empty result = nothing
    // to send yet (the buffer held only parameter sets).
    static QByteArray normalise(const QByteArray &data, QByteArray *config, bool *keyFrame);
    // profile_idc of the first SPS in an Annex-B buffer, -1 if there is none.
    static int profileOf(const QByteArray &annexB);

private:
    struct Private;
    std::unique_ptr<Private> d;
};
