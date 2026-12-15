// Synthetic AAC output-contract regressions; GPL-2.0-or-later, like Vita3K.
#include <algorithm>
#include <codec/state.h>
#include <cstring>
#include <gtest/gtest.h>
#include <vector>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
}
static bool set_frame(AacDecoderState &d, int rate, int channels, int samples, float left = 0.25f, float right = -0.25f) {
    av_frame_unref(d.frame);
    d.frame->format = AV_SAMPLE_FMT_FLTP;
    d.frame->sample_rate = rate;
    d.frame->nb_samples = samples;
    av_channel_layout_default(&d.frame->ch_layout, channels);
    if (av_frame_get_buffer(d.frame, 0) < 0)
        return false;
    for (int ch = 0; ch < channels; ++ch)
        std::fill_n(reinterpret_cast<float *>(d.frame->extended_data[ch]), samples, ch ? right : left);
    av_channel_layout_uninit(&d.context->ch_layout);
    if (av_channel_layout_copy(&d.context->ch_layout, &d.frame->ch_layout) < 0)
        return false;
    d.context->sample_rate = rate;
    return true;
}
static bool untouched(const std::vector<uint8_t> &data, size_t start = 0) {
    return std::all_of(data.begin() + start, data.end(), [](uint8_t b) { return b == 0xa5; });
}
TEST(AacSbr, StereoFrameDownmixesBothChannelsAndReports4096) {
    AacDecoderState d(24000, 1, true);
    ASSERT_TRUE(set_frame(d, 48000, 2, 2048));
    std::vector<uint8_t> pcm(8192 + 64, 0xa5);
    DecoderSize size{};
    ASSERT_TRUE(d.receive_bounded(pcm.data(), 4096, &size));
    EXPECT_EQ(size.samples, 2048);
    EXPECT_EQ(d.get(DecoderQuery::CHANNELS), 1);
    EXPECT_EQ(d.get(DecoderQuery::SAMPLE_RATE), 48000);
    EXPECT_EQ(size.samples * d.get(DecoderQuery::CHANNELS) * 2, 4096);
    // Equal opposite channels cancel: this rejects the old left-plane-only copy.
    EXPECT_TRUE(std::all_of(pcm.begin(), pcm.begin() + 4096, [](uint8_t b) { return b == 0; }));
    EXPECT_TRUE(untouched(pcm, 4096));
}
TEST(AacSbr, CapacityFailureWritesNothingAndRetryCopiesCachedPcm) {
    AacDecoderState d(24000, 1, true);
    ASSERT_TRUE(set_frame(d, 48000, 2, 2048));
    std::vector<uint8_t> pcm(8192 + 64, 0xa5);
    DecoderSize size{};
    size.samples = 123;
    EXPECT_FALSE(d.receive_bounded(pcm.data(), 4095, &size));
    EXPECT_EQ(size.samples, 0);
    EXPECT_TRUE(untouched(pcm));
    ASSERT_TRUE(d.receive_bounded(pcm.data(), 4096, &size));
    EXPECT_EQ(size.samples, 2048);
    EXPECT_FALSE(untouched(pcm));
    EXPECT_TRUE(untouched(pcm, 4096));
    EXPECT_FALSE(d.receive_bounded(nullptr, 4096, &size));
    EXPECT_EQ(size.samples, 0);
}
TEST(AacSbr, StereoCallerRemainsStereoWithin8192) {
    AacDecoderState d(24000, 2, true);
    ASSERT_TRUE(set_frame(d, 48000, 2, 2048, 0.25f, 0.125f));
    std::vector<uint8_t> pcm(8192 + 64, 0xa5);
    DecoderSize size{};
    ASSERT_TRUE(d.receive_bounded(pcm.data(), 8192, &size));
    EXPECT_EQ(size.samples * d.get(DecoderQuery::CHANNELS) * 2, 8192);
    EXPECT_EQ(d.get(DecoderQuery::CHANNELS), 2);
    EXPECT_TRUE(untouched(pcm, 8192));
    int16_t l = 0, r = 0;
    std::memcpy(&l, pcm.data(), 2);
    std::memcpy(&r, pcm.data() + 2, 2);
    EXPECT_NEAR(l, 8192, 1);
    EXPECT_NEAR(r, 4096, 1);
}
TEST(AacSbr, RateConversionReportsConvertedCountAndPreservesTail) {
    AacDecoderState d(24000, 1, true);
    ASSERT_TRUE(set_frame(d, 44100, 1, 1024));
    std::vector<uint8_t> pcm(4096 + 64, 0xa5);
    DecoderSize size{};
    ASSERT_TRUE(d.receive_bounded(pcm.data(), 4096, &size));
    EXPECT_GT(size.samples, 1024);
    EXPECT_LE(size.samples, 1115);
    EXPECT_TRUE(untouched(pcm, size.samples * 2));
    EXPECT_EQ(d.get(DecoderQuery::SAMPLE_RATE), 48000);
}
TEST(AacSbr, FrameLayoutChangeReconfiguresInputAndInvalidSendClearsOldFrame) {
    AacDecoderState d(24000, 1, true);
    ASSERT_TRUE(set_frame(d, 48000, 1, 2048));
    std::vector<uint8_t> pcm(4096 + 64, 0xa5);
    DecoderSize size{};
    ASSERT_TRUE(d.receive_bounded(pcm.data(), 4096, &size));
    EXPECT_FALSE(d.send(nullptr, 0));
    pcm.assign(pcm.size(), 0xa5);
    EXPECT_FALSE(d.receive_bounded(pcm.data(), 4096, &size));
    EXPECT_TRUE(untouched(pcm));
    ASSERT_TRUE(set_frame(d, 48000, 2, 2048));
    ASSERT_TRUE(d.receive_bounded(pcm.data(), 4096, &size));
    EXPECT_TRUE(std::all_of(pcm.begin(), pcm.begin() + 4096, [](uint8_t b) { return b == 0; }));
    EXPECT_TRUE(untouched(pcm, 4096));
}
TEST(AacSbr, UnexpectedSampleExpansionFailsBeforeGuestCopy) {
    AacDecoderState d(24000, 1, true);
    ASSERT_TRUE(set_frame(d, 24000, 1, 2048));
    std::vector<uint8_t> pcm(8192 + 64, 0xa5);
    DecoderSize size{};
    EXPECT_FALSE(d.receive_bounded(pcm.data(), 8192, &size));
    EXPECT_EQ(size.samples, 0);
    EXPECT_TRUE(untouched(pcm));
}
TEST(AacSbr, FlushInvalidatesCachedOutputAndAllowsNextFrame) {
    AacDecoderState d(24000, 1, true);
    ASSERT_TRUE(set_frame(d, 48000, 2, 2048));
    std::vector<uint8_t> pcm(4096 + 64, 0xa5);
    DecoderSize size{};
    ASSERT_TRUE(d.receive_bounded(pcm.data(), 4096, &size));
    d.flush();
    pcm.assign(pcm.size(), 0xa5);
    EXPECT_FALSE(d.receive_bounded(pcm.data(), 4096, &size));
    EXPECT_TRUE(untouched(pcm));
    ASSERT_TRUE(set_frame(d, 48000, 2, 2048));
    ASSERT_TRUE(d.receive_bounded(pcm.data(), 4096, &size));
    EXPECT_EQ(size.samples, 2048);
}
TEST(AacSbr, InvalidCoreRateOrChannelsRejectWithoutCopy) {
    for (auto [rate, ch] : std::vector<std::pair<uint32_t, uint32_t>>{ { 96001, 1 }, { 24000, 3 }, { 0, 1 } }) {
        AacDecoderState d(rate, ch, true);
        std::vector<uint8_t> pcm(4096, 0xa5);
        DecoderSize size{};
        EXPECT_FALSE(d.receive_bounded(pcm.data(), 4096, &size));
        EXPECT_TRUE(untouched(pcm));
    }
}
TEST(AacSbr, NonSbrLcConsumerKeepsExistingPathAndQueryContract) {
    AacDecoderState d(48000, 2);
    EXPECT_FALSE(d.has_sbr_output_contract());
    ASSERT_TRUE(set_frame(d, 48000, 2, 1024, 0.25f, 0.125f));
    std::vector<uint8_t> pcm(4096 + 64, 0xa5);
    DecoderSize size{};
    ASSERT_TRUE(d.receive(pcm.data(), &size));
    EXPECT_EQ(size.samples, 1024);
    EXPECT_EQ(d.get(DecoderQuery::CHANNELS), 2);
    EXPECT_EQ(d.get(DecoderQuery::SAMPLE_RATE), 48000);
    EXPECT_TRUE(untouched(pcm, 4096));
}
TEST(AacSbr, NativePacketDecodeProducesBoundedOutputAndInvalidPacketRejects) {
    // Generated constant mono AAC-LC at 24kHz; tests the real packet callback.
    // Raw SHA-256 0beca0d8f2fa34d8170c25d42b098baa802ce55a00e4289675abb7f2d3da9c64.
    const uint8_t packet[] = { 0xde, 0x02, 0x00, 0x4c, 0x61, 0x76, 0x63, 0x36, 0x32, 0x2e, 0x32, 0x38, 0x2e, 0x31, 0x30, 0x32, 0x00, 0x02, 0x88, 0x6c, 0x58, 0xa9, 0x6d, 0xbd, 0x12, 0x07, 0x42, 0xd6, 0x5d, 0xf3, 0x37, 0xca, 0x7e, 0xb9, 0xef, 0x7f, 0x1e, 0xe9, 0x0f, 0x3c, 0xd5, 0xd5, 0xd5, 0xd2, 0xea, 0xea, 0x11, 0xec, 0x80, 0x4e, 0xba, 0xff, 0x39, 0xf9, 0xfe, 0xc8, 0xda, 0xf1, 0x1b, 0x5e, 0x23, 0x6b, 0xda, 0x1b, 0xb4, 0x6e, 0xd0, 0xd9, 0x80, 0xc0, 0x0c, 0x00, 0xc0, 0x9f, 0x9c, 0x9f, 0x9c, 0x6e, 0xd1, 0xbb, 0x48, 0x58, 0x58, 0x58, 0x5f, 0x2f, 0x8f, 0x97, 0xc6, 0x16, 0x16, 0x16, 0x16, 0x16, 0x16, 0x16, 0x16, 0x16, 0x16, 0x16, 0x16, 0x17, 0x2c, 0xf2, 0xcf, 0x2c, 0xe1, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x43, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x38 };
    AacDecoderState d(24000, 1, true);
    ASSERT_TRUE(d.send(packet, sizeof(packet)));
    EXPECT_GT(d.get_es_size(), 0);
    EXPECT_LE(d.get_es_size(), sizeof(packet));
    std::vector<uint8_t> pcm(4096 + 64, 0xa5);
    DecoderSize size{};
    ASSERT_TRUE(d.receive_bounded(pcm.data(), 4096, &size));
    EXPECT_GT(size.samples, 0);
    EXPECT_LE(size.samples, 2048);
    EXPECT_EQ(d.get(DecoderQuery::CHANNELS), 1);
    EXPECT_EQ(d.get(DecoderQuery::SAMPLE_RATE), 48000);
    EXPECT_TRUE(untouched(pcm, size.samples * 2));
    const uint8_t invalid[16] = { 0xff, 0xff, 0xff, 0xff };
    EXPECT_FALSE(d.send(invalid, sizeof(invalid)));
    pcm.assign(pcm.size(), 0xa5);
    EXPECT_FALSE(d.receive_bounded(pcm.data(), 4096, &size));
    EXPECT_TRUE(untouched(pcm));
}
int main(int argc, char **argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
