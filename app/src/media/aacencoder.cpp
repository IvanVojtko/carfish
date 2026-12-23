#include "aacencoder.h"

#include <QMetaObject>

#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <gst/gst.h>

// Plenty for 48 kHz stereo music in a car, and what the stock phone's
// encoder runs at for AAC media audio.
static const int kBitrate = 192000;

AacEncoder::AacEncoder(QObject *parent) : QObject(parent) {}

AacEncoder::~AacEncoder()
{
    stop();
}

bool AacEncoder::available()
{
    GstElementFactory *f = gst_element_factory_find("avenc_aac");
    if (!f)
        return false;
    gst_object_unref(f);
    return true;
}

bool AacEncoder::start(int sampleRate, int channels, QString *error)
{
    stop();
    m_sampleRate = sampleRate;
    m_channels = channels;
    m_samples = 0;
    m_pushFailed = false;
    // appsrc gets the gated PCM chunks from AudioSource; avenc_aac returns one
    // raw AAC frame per buffer (its caps carry the AudioSpecificConfig, which
    // the session builds itself from the rate and channel count). The encoder
    // takes float samples only (F32LE), hence the audioconvert: without it the
    // two never linked and the car got no audio at all.
    const QString desc = QStringLiteral(
        "appsrc name=src is-live=true format=time do-timestamp=false "
        "caps=audio/x-raw,format=S16LE,layout=interleaved,rate=%1,channels=%2 "
        "! audioconvert "
        "! avenc_aac bitrate=%3 "
        "! audio/mpeg,mpegversion=4,stream-format=raw "
        "! appsink name=sink sync=false max-buffers=100 drop=false")
            .arg(sampleRate).arg(channels).arg(kBitrate);
    GError *err = nullptr;
    m_pipeline = gst_parse_launch(desc.toUtf8().constData(), &err);
    // An error with a pipeline is one whose elements could not be linked: it
    // would start, take no audio and give none.
    if (!m_pipeline || err) {
        *error = QStringLiteral("AAC encoder: %1").arg(QString::fromUtf8(err ? err->message : "gst_parse_launch failed"));
        g_clear_error(&err);
        if (m_pipeline)
            gst_object_unref(m_pipeline);
        m_pipeline = nullptr;
        return false;
    }
    m_src = gst_bin_get_by_name(GST_BIN(m_pipeline), "src");
    GstElement *sink = gst_bin_get_by_name(GST_BIN(m_pipeline), "sink");
    GstAppSinkCallbacks cb = {};
    cb.new_sample = [](GstAppSink *s, gpointer self) -> GstFlowReturn {
        return GstFlowReturn(AacEncoder::onNewSample(s, self));
    };
    gst_app_sink_set_callbacks(GST_APP_SINK(sink), &cb, this, nullptr);
    gst_object_unref(sink);
    if (gst_element_set_state(m_pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        *error = QStringLiteral("AAC encoder: cannot start");
        stop();
        return false;
    }
    return true;
}

void AacEncoder::stop()
{
    if (!m_pipeline)
        return;
    gst_element_set_state(m_pipeline, GST_STATE_NULL);
    if (m_src)
        gst_object_unref(m_src);
    m_src = nullptr;
    gst_object_unref(m_pipeline);
    m_pipeline = nullptr;
}

void AacEncoder::push(const QByteArray &pcm)
{
    if (!m_src || pcm.isEmpty() || m_sampleRate <= 0 || m_channels <= 0)
        return;
    const quint64 frames = quint64(pcm.size()) / (2u * quint64(m_channels));
    GstBuffer *buf = gst_buffer_new_allocate(nullptr, gsize(pcm.size()), nullptr);
    gst_buffer_fill(buf, 0, pcm.constData(), gsize(pcm.size()));
    GST_BUFFER_PTS(buf) = gst_util_uint64_scale(m_samples, GST_SECOND, quint64(m_sampleRate));
    GST_BUFFER_DURATION(buf) = gst_util_uint64_scale(frames, GST_SECOND, quint64(m_sampleRate));
    m_samples += frames;
    // push_buffer takes the buffer.
    const GstFlowReturn ret = gst_app_src_push_buffer(GST_APP_SRC(m_src), buf);
    if (ret != GST_FLOW_OK && !m_pushFailed) {
        m_pushFailed = true;
        emit log(tr("media audio: the AAC encoder stopped taking audio (%1)")
                     .arg(QString::fromLatin1(gst_flow_get_name(ret))));
    }
}

int AacEncoder::onNewSample(GstAppSink *sink, void *self)
{
    GstSample *sample = gst_app_sink_pull_sample(sink);
    if (!sample)
        return GST_FLOW_EOS;
    GstBuffer *buf = gst_sample_get_buffer(sample);
    GstMapInfo map;
    if (gst_buffer_map(buf, &map, GST_MAP_READ)) {
        const QByteArray data(reinterpret_cast<const char *>(map.data), int(map.size));
        const quint64 ts = GST_BUFFER_PTS_IS_VALID(buf) ? GST_BUFFER_PTS(buf) / 1000 : 0;
        gst_buffer_unmap(buf, &map);
        QMetaObject::invokeMethod(static_cast<AacEncoder *>(self), "handleFrame", Qt::QueuedConnection,
                                  Q_ARG(QByteArray, data), Q_ARG(quint64, ts));
    }
    gst_sample_unref(sample);
    return GST_FLOW_OK;
}

void AacEncoder::handleFrame(const QByteArray &data, quint64 timestampUs)
{
    if (!m_pipeline || data.isEmpty())
        return; // queued from a pipeline already stopped
    emit frame(data, timestampUs);
}
