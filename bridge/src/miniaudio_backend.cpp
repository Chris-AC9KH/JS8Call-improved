/**
 * JS8Net
 * Copyright (C) 2026 Chris Olson AC9KH
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNUv3 General Public License as published by
 * the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://gnu.org>.
 */

#include <cstdio>
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_DECODING
#define MA_NO_ENCODING
#include "miniaudio.h"
#include "miniaudio_backend.h"
#include <atomic>
#include <chrono>
#include <cstring>

namespace js8net {
namespace {

ma_format to_ma_format(js8core::SampleType type) {
  return (type == js8core::SampleType::Float32) ? ma_format_f32 : ma_format_s16;
}

size_t bytes_per_sample(js8core::SampleType type) {
  return (type == js8core::SampleType::Float32) ? sizeof(float) : sizeof(int16_t);
}

bool find_device_id(ma_context* ctx, ma_device_type type, const std::string& hint, ma_device_id* out_id) {
  if (hint.empty()) return false;
  ma_device_info *pb = nullptr, *cap = nullptr;
  ma_uint32 pb_cnt = 0, cap_cnt = 0;
  if (ma_context_get_devices(ctx, &pb, &pb_cnt, &cap, &cap_cnt) != MA_SUCCESS) return false;
  const ma_device_info* list = (type == ma_device_type_capture) ? cap : pb;
  const ma_uint32 count = (type == ma_device_type_capture) ? cap_cnt : pb_cnt;
  for (ma_uint32 i = 0; i < count; ++i) {
    if (std::string(list[i].name).find(hint) != std::string::npos) {
      *out_id = list[i].id;
      return true;
    }
  }
  return false;
}

class MiniAudioInput final : public js8core::AudioInput {
public:
  explicit MiniAudioInput(std::string hint) : hint_(std::move(hint)) {}
  ~MiniAudioInput() override { stop(); }

  bool start(js8core::AudioStreamParams const& params,
             js8core::AudioInputHandler on_frames,
             js8core::AudioErrorHandler on_error) override {
    stop();
    params_ = params;
    on_frames_ = std::move(on_frames);
    on_error_ = std::move(on_error);

    if (ma_context_init(nullptr, 0, nullptr, &context_) != MA_SUCCESS) {
      if (on_error_) on_error_("miniaudio: failed to init capture context");
      return false;
    }
    context_init_ = true;

    ma_device_config cfg = ma_device_config_init(ma_device_type_capture);
    cfg.capture.format = to_ma_format(params.format.sample_type);
    cfg.capture.channels = static_cast<ma_uint32>(params.format.channels);
    cfg.sampleRate = static_cast<ma_uint32>(params.format.sample_rate);
    cfg.periodSizeInFrames = params.frames_per_buffer > 0 ? static_cast<ma_uint32>(params.frames_per_buffer) : 4096;
    cfg.dataCallback = &MiniAudioInput::data_callback;
    cfg.pUserData = this;

    ma_device_id chosen{};
    if (find_device_id(&context_, ma_device_type_capture, hint_, &chosen)) cfg.capture.pDeviceID = &chosen;

    if (ma_device_init(&context_, &cfg, &device_) != MA_SUCCESS) {
      if (on_error_) on_error_("miniaudio: failed to init capture device");
      stop();
      return false;
    }
    device_init_ = true;

    if (ma_device_start(&device_) != MA_SUCCESS) {
      if (on_error_) on_error_("miniaudio: failed to start capture device");
      stop();
      return false;
    }
    running_.store(true);
    return true;
  }

  void stop() override {
    running_.store(false);
    if (device_init_) { ma_device_uninit(&device_); device_init_ = false; }
    if (context_init_) { ma_context_uninit(&context_); context_init_ = false; }
  }

private:
  static void data_callback(ma_device* dev, void*, const void* input, ma_uint32 frame_count) {
    auto* self = static_cast<MiniAudioInput*>(dev->pUserData);
    if (!self || !self->running_.load() || !input || !self->on_frames_) return;
    const auto now = js8core::SteadyClock::now();
    const int rate = self->params_.format.sample_rate > 0 ? self->params_.format.sample_rate : 12000;
    const auto dur = std::chrono::nanoseconds((static_cast<int64_t>(frame_count) * 1'000'000'000LL) / rate);
    const size_t bytes = frame_count * self->params_.format.channels * bytes_per_sample(self->params_.format.sample_type);

    js8core::AudioInputBuffer buf{};
    buf.data = std::span<const std::byte>(reinterpret_cast<const std::byte*>(input), bytes);
    buf.format = self->params_.format;
    buf.captured_at = now - std::chrono::duration_cast<js8core::SteadyDuration>(dur);
    self->on_frames_(buf);
  }

  std::string hint_;
  js8core::AudioStreamParams params_{};
  js8core::AudioInputHandler on_frames_;
  js8core::AudioErrorHandler on_error_;
  ma_context context_{};
  ma_device device_{};
  bool context_init_ = false, device_init_ = false;
  std::atomic<bool> running_{false};
};

class MiniAudioOutput final : public js8core::AudioOutput {
public:
  explicit MiniAudioOutput(std::string hint) : hint_(std::move(hint)) {}
  ~MiniAudioOutput() override { stop(); }

  bool start(js8core::AudioStreamParams const& params,
             js8core::AudioOutputFill fill,
             js8core::AudioErrorHandler on_error) override {
    stop();
    params_ = params;
    fill_ = std::move(fill);
    on_error_ = std::move(on_error);

    if (ma_context_init(nullptr, 0, nullptr, &context_) != MA_SUCCESS) {
      if (on_error_) on_error_("miniaudio: failed to init playback context");
      return false;
    }
    context_init_ = true;

    ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format = to_ma_format(params.format.sample_type);
    cfg.playback.channels = static_cast<ma_uint32>(params.format.channels);
    cfg.sampleRate = static_cast<ma_uint32>(params.format.sample_rate);
    cfg.periodSizeInFrames = params.frames_per_buffer > 0 ? static_cast<ma_uint32>(params.frames_per_buffer) : 4096;
    cfg.dataCallback = &MiniAudioOutput::data_callback;
    cfg.pUserData = this;

    ma_device_id chosen{};
    if (find_device_id(&context_, ma_device_type_playback, hint_, &chosen)) cfg.playback.pDeviceID = &chosen;

    if (ma_device_init(&context_, &cfg, &device_) != MA_SUCCESS) {
      if (on_error_) on_error_("miniaudio: failed to init playback device");
      stop();
      return false;
    }
    device_init_ = true;

    if (ma_device_start(&device_) != MA_SUCCESS) {
      if (on_error_) on_error_("miniaudio: failed to start playback device");
      stop();
      return false;
    }
    running_.store(true);
    return true;
  }

  void stop() override {
    running_.store(false);
    if (device_init_) { ma_device_uninit(&device_); device_init_ = false; }
    if (context_init_) { ma_context_uninit(&context_); context_init_ = false; }
  }

private:
  static void data_callback(ma_device* dev, void* output, const void*, ma_uint32 frame_count) {
    auto* self = static_cast<MiniAudioOutput*>(dev->pUserData);
    if (!output) return;
    const size_t bytes = frame_count * self->params_.format.channels * bytes_per_sample(self->params_.format.sample_type);
    std::memset(output, 0, bytes);
    if (!self || !self->running_.load() || !self->fill_) return;

    js8core::AudioOutputBuffer buf{};
    buf.data = std::span<std::byte>(reinterpret_cast<std::byte*>(output), bytes);
    buf.format = self->params_.format;
    buf.playback_at = js8core::SteadyClock::now();
    self->fill_(buf);
  }

  std::string hint_;
  js8core::AudioStreamParams params_{};
  js8core::AudioOutputFill fill_;
  js8core::AudioErrorHandler on_error_;
  ma_context context_{};
  ma_device device_{};
  bool context_init_ = false, device_init_ = false;
  std::atomic<bool> running_{false};
};

std::vector<SimpleAudioDevice> enum_devs(bool capture) {
  std::vector<SimpleAudioDevice> out;
  ma_context ctx{};
  if (ma_context_init(nullptr, 0, nullptr, &ctx) != MA_SUCCESS) return out;
  ma_device_info *pb = nullptr, *cap = nullptr;
  ma_uint32 pb_cnt = 0, cap_cnt = 0;
  if (ma_context_get_devices(&ctx, &pb, &pb_cnt, &cap, &cap_cnt) == MA_SUCCESS) {
    const auto* list = capture ? cap : pb;
    const auto count = capture ? cap_cnt : pb_cnt;
    for (ma_uint32 i = 0; i < count; ++i) {
      out.push_back({std::to_string(i), list[i].name, list[i].isDefault != 0});
    }
  }
  ma_context_uninit(&ctx);
  return out;
}

}  // namespace

std::vector<SimpleAudioDevice> list_capture_devices() { return enum_devs(true); }
std::vector<SimpleAudioDevice> list_playback_devices() { return enum_devs(false); }
std::unique_ptr<js8core::AudioInput> make_miniaudio_input(std::string hint) { return std::make_unique<MiniAudioInput>(std::move(hint)); }
std::unique_ptr<js8core::AudioOutput> make_miniaudio_output(std::string hint) { return std::make_unique<MiniAudioOutput>(std::move(hint)); }

}  // namespace js8net
