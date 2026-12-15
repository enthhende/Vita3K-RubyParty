// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#include <algorithm>
#include <codec/state.h>
#include <cstdlib>
#include <cstring>
#include <vector>

#define DEBUG

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>

#include <libavcodec/codec_internal.h>
}

#include <util/log.h>

// Native state is separate from FFmpeg's mutable input context and guest ABI.
struct AacOutputState {
    uint32_t channels, rate, samples = 0;
    bool valid, ready = false;
    AVChannelLayout input_layout{};
    int input_rate = 0, input_format = -1;
    std::vector<int16_t> pcm;
    std::vector<uint8_t> packet;
    AacOutputState(uint32_t core_rate, uint32_t ch)
        : channels(ch)
        , rate(core_rate <= 96000 ? core_rate * 2 : 0)
        , valid(core_rate > 0 && core_rate <= 96000 && ch > 0 && ch <= 2) {
        if (valid)
            pcm.resize(2048 * channels);
    }
    ~AacOutputState() { av_channel_layout_uninit(&input_layout); }
};

bool aac_sbr_output_enabled() {
    // RubyParty fork: on unless VITA3K_AAC_SBR_OUTPUT=0
    static const bool on = [] { const char *s = std::getenv("VITA3K_AAC_SBR_OUTPUT"); return !s || std::strcmp(s, "0") != 0; }();
    return on;
}

AacDecoderState::AacDecoderState(uint32_t sample_rate, uint32_t channels, bool sbr_output) {
    if (sbr_output)
        output = std::make_unique<AacOutputState>(sample_rate, channels);
    es_size_used = 0;
    codec = avcodec_find_decoder(AV_CODEC_ID_AAC);
    assert(codec);

    context = avcodec_alloc_context3(codec);
    assert(context);

    frame = av_frame_alloc();

    context->codec_type = AVMEDIA_TYPE_AUDIO;
    av_channel_layout_default(&context->ch_layout, channels);
    context->sample_rate = sample_rate;

    int err = avcodec_open2(context, codec, nullptr);
    assert(err == 0);

    if (output) {
        output->valid = output->valid && err >= 0;
        return;
    }
    swr = nullptr;
    int ret = swr_alloc_set_opts2(&swr,
        &context->ch_layout, AV_SAMPLE_FMT_S16, sample_rate,
        &context->ch_layout, AV_SAMPLE_FMT_FLTP, sample_rate,
        0, nullptr);
    assert(ret == 0);

    ret = swr_init(swr);
    assert(ret == 0);
}

AacDecoderState::~AacDecoderState() {
    av_frame_free(&frame);
    swr_free(&swr);
}

uint32_t AacDecoderState::get(DecoderQuery query) {
    switch (query) {
    case DecoderQuery::CHANNELS: return output ? output->channels : context->ch_layout.nb_channels;
    case DecoderQuery::BIT_RATE: return context->bit_rate;
    case DecoderQuery::SAMPLE_RATE: return output ? output->rate : context->sample_rate;
    default:
        return 0;
    }
}

bool AacDecoderState::send(const uint8_t *data, uint32_t size) {
    if (output) {
        output->ready = false;
        output->samples = 0;
        es_size_used = 0;
        av_frame_unref(frame);
        if (!output->valid || !data || !size || size > 1792)
            return false;
        // FFmpeg bit readers require zero padding beyond the bounded ES input.
        output->packet.assign(size + AV_INPUT_BUFFER_PADDING_SIZE, 0);
        std::memcpy(output->packet.data(), data, size);
    }
    AVPacket *packet = av_packet_alloc();
    if (!packet)
        return false;
    packet->data = output ? output->packet.data() : const_cast<uint8_t *>(data);
    packet->size = size;

    if (!output)
        av_frame_unref(frame);

    const FFCodec *ff_codec = ffcodec(codec);
    int got_frame = 0;
    int len = ff_codec->cb.decode(context, frame, &got_frame, packet);
    if (!output)
        assert(got_frame);

    av_packet_free(&packet);
    if (len < 0 || (output && (!got_frame || len > static_cast<int>(size)))) {
        LOG_WARN("Error sending Aac packet: {}.", codec_error_name(len));
        return false;
    }

    es_size_used = static_cast<uint32_t>(len);

    return true;
}

bool AacDecoderState::receive(uint8_t *data, DecoderSize *size) {
    if (output) {
        if (data)
            return receive_bounded(data, 2048 * output->channels * sizeof(int16_t), size);
        if (size)
            size->samples = 0;
        if (!prepare_sbr_output())
            return false;
        if (size)
            size->samples = output->samples;
        return true;
    }
    assert(frame->format == AV_SAMPLE_FMT_FLTP);

    if (data) {
        int ret = swr_convert(swr, &data, frame->nb_samples, const_cast<const uint8_t **>(frame->extended_data), frame->nb_samples);
        assert(ret >= 0);
    }

    if (size) {
        size->samples = frame->nb_samples;
    }

    return true;
}

uint32_t AacDecoderState::get_es_size() {
    return es_size_used;
}

bool AacDecoderState::has_sbr_output_contract() const { return output != nullptr; }

bool AacDecoderState::prepare_sbr_output() {
    if (!output || !output->valid)
        return false;
    if (output->ready)
        return true;
    if (!frame || frame->sample_rate <= 0 || frame->sample_rate > 192000 || frame->nb_samples <= 0 || frame->nb_samples > 2048
        || frame->ch_layout.nb_channels <= 0 || frame->ch_layout.nb_channels > 2 || !av_channel_layout_check(&frame->ch_layout)
        || av_get_bytes_per_sample(static_cast<AVSampleFormat>(frame->format)) <= 0 || !frame->extended_data || !frame->extended_data[0]
        || (av_sample_fmt_is_planar(static_cast<AVSampleFormat>(frame->format)) && frame->ch_layout.nb_channels == 2 && !frame->extended_data[1])) {
        return false;
    }
    const bool changed = !swr || output->input_rate != frame->sample_rate || output->input_format != frame->format
        || av_channel_layout_compare(&output->input_layout, &frame->ch_layout) != 0;
    if (changed) {
        // Never silently discard delayed PCM when the input format changes.
        if (swr && swr_get_delay(swr, output->input_rate) != 0)
            return false;
        swr_free(&swr);
        AVChannelLayout layout{};
        av_channel_layout_default(&layout, output->channels);
        int ret = swr_alloc_set_opts2(&swr, &layout, AV_SAMPLE_FMT_S16, output->rate,
            &frame->ch_layout, static_cast<AVSampleFormat>(frame->format), frame->sample_rate, 0, nullptr);
        av_channel_layout_uninit(&layout);
        if (ret < 0 || swr_init(swr) < 0) {
            swr_free(&swr);
            return false;
        }
        av_channel_layout_uninit(&output->input_layout);
        if (av_channel_layout_copy(&output->input_layout, &frame->ch_layout) < 0) {
            swr_free(&swr);
            return false;
        }
        output->input_rate = frame->sample_rate;
        output->input_format = frame->format;
    }
    const int64_t needed = av_rescale_rnd(swr_get_delay(swr, frame->sample_rate) + frame->nb_samples,
        output->rate, frame->sample_rate, AV_ROUND_UP);
    if (needed <= 0 || needed > 2048) {
        return false;
    }
    uint8_t *destination = reinterpret_cast<uint8_t *>(output->pcm.data());
    const int converted = swr_convert(swr, &destination, 2048, const_cast<const uint8_t **>(frame->extended_data), frame->nb_samples);
    if (converted < 0 || converted > 2048)
        return false;
    output->samples = converted;
    output->ready = true;
    return true;
}

bool AacDecoderState::receive_bounded(uint8_t *data, uint32_t capacity, DecoderSize *size) {
    if (size)
        size->samples = 0;
    if (!prepare_sbr_output())
        return false;
    const uint64_t bytes = static_cast<uint64_t>(output->samples) * output->channels * sizeof(int16_t);
    if (bytes > capacity || (bytes && !data)) {
        return false;
    }
    if (bytes)
        std::memcpy(data, output->pcm.data(), static_cast<size_t>(bytes));
    if (size)
        size->samples = output->samples;
    return true;
}

void AacDecoderState::flush() {
    if (!output) {
        DecoderState::flush();
        return;
    }
    std::lock_guard<std::mutex> lock(codec_mutex);
    if (context)
        avcodec_flush_buffers(context);
    av_frame_unref(frame);
    swr_free(&swr);
    av_channel_layout_uninit(&output->input_layout);
    output->input_rate = 0;
    output->input_format = -1;
    output->ready = false;
    output->samples = 0;
    es_size_used = 0;
}
