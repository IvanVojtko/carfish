#pragma once

#include <QByteArray>
#include <QVector>
#include <QtEndian>

// Opens and closes a stream of interleaved S16LE PCM without a click. Closed
// it is silence. Opening fades the audio in; closing lets the last sample die
// away, never using the audio of the closed side: that may be the microphone.
class PcmEdge
{
public:
    static constexpr int kFadeInMs = 30;
    static constexpr int kFadeOutMs = 5;

    void reset() { m_open = false; m_in = 0; m_last.clear(); }

    void apply(QByteArray &pcm, bool open, int sampleRate, int channels)
    {
        if (sampleRate <= 0 || channels <= 0)
            return;
        const int frames = pcm.size() / (2 * channels);
        uchar *p = reinterpret_cast<uchar *>(pcm.data());
        if (!open) {
            const int out = m_open ? qMin(frames, sampleRate * kFadeOutMs / 1000) : 0;
            for (int i = 0; i < frames; ++i)
                for (int c = 0; c < channels; ++c, p += 2)
                    qToLittleEndian<qint16>(i < out ? qint16(m_last.at(c) * (out - 1 - i) / out) : qint16(0), p);
            m_open = false;
            return;
        }
        if (!m_open) {
            m_open = true;
            m_in = 0;
            m_last.fill(0, channels);
        }
        const int in = sampleRate * kFadeInMs / 1000;
        for (int i = 0; i < frames && m_in < in; ++i, ++m_in)
            for (int c = 0; c < channels; ++c, p += 2)
                qToLittleEndian<qint16>(qint16(qFromLittleEndian<qint16>(p) * m_in / in), p);
        if (frames > 0) {
            p = reinterpret_cast<uchar *>(pcm.data()) + (frames - 1) * 2 * channels;
            for (int c = 0; c < channels; ++c)
                m_last[c] = qFromLittleEndian<qint16>(p + 2 * c);
        }
    }

private:
    bool m_open = false;
    int m_in = 0;          // frames faded in so far
    QVector<int> m_last;   // the last frame let through
};
