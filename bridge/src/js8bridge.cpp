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

#include "js8bridge.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#include <chrono>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <type_traits>
#include <variant>

#include "hamlib_backend.h"
#include "js8core/engine.hpp"
#include "js8core/protocol/varicode.hpp"
#include "js8core/types.hpp"
#include "miniaudio_backend.h"

struct js8_bridge {
  js8_bridge_callbacks_t callbacks{};
  void* user_data = nullptr;

  std::unique_ptr<js8core::AudioInput> audio_in;
  std::unique_ptr<js8core::AudioOutput> audio_out;
  std::unique_ptr<js8core::RigControl> rig;
  std::unique_ptr<js8core::Js8Engine> engine;
};

namespace {

std::string unpack_js8_frame(std::string const& text, int frame_type) {
  namespace vc = js8core::protocol::varicode;
  auto join_parts = [](std::vector<std::string> const& parts) -> std::string {
    std::string out;
    for (auto const& part : parts) {
      if (part.empty()) continue;
      if (!out.empty()) out += " ";
      out += part;
    }
    return out;
  };

  if (frame_type & 4) {
    return vc::unpack_fast_data_message(text);
  }
  if (auto data = vc::unpack_data_message(text); !data.empty()) {
    return data;
  }
  std::uint8_t kind = 0;
  std::uint8_t bits3 = 0;
  bool alt = false;
  if (auto hb = vc::unpack_heartbeat_message(text, &kind, &alt, &bits3); hb.size() >= 2) {
    return hb[0] + ": @HB HEARTBEAT " + hb[1];
  }
  kind = 0;
  std::uint16_t num = 0;
  bits3 = 0;
  if (auto cmp = vc::unpack_compound_message(text, &kind, &num, &bits3); cmp.size() >= 2) {
    return join_parts(cmp);
  }
  kind = 0;
  if (auto dir = vc::unpack_directed_message(text, &kind); dir.size() >= 2) {
    return join_parts(dir);
  }
  return {};
}

class ObservingRig final : public js8core::RigControl {
public:
  ObservingRig(std::unique_ptr<js8core::RigControl> inner, js8_bridge* owner)
      : inner_(std::move(inner)), owner_(owner) {}

  ~ObservingRig() override { stop(); }

  bool start(js8core::RigStateHandler on_state, js8core::RigErrorHandler on_error) override {
    running_ = true;
    ptt_worker_ = std::thread([this]() { ptt_loop(); });
    return inner_->start(
        [this, cb = std::move(on_state)](js8core::RigState const& st) {
          if (owner_ && owner_->callbacks.on_rig_state) {
            js8_rig_state_t c_st{};
            c_st.online = st.online;
            c_st.rx_frequency = st.rx_frequency;
            c_st.tx_frequency = st.tx_frequency;
            c_st.mode = static_cast<int>(st.mode);
            c_st.ptt = st.ptt;
            owner_->callbacks.on_rig_state(owner_->user_data, &c_st);
          }
          if (cb) cb(st);
        },
        std::move(on_error));
  }

  void stop() override {
    {
      std::lock_guard<std::mutex> lock(mu_);
      running_ = false;
      want_ptt_ = false;
      hw_ptt_ = false;
    }
    cv_.notify_all();
    if (ptt_worker_.joinable()) ptt_worker_.join();
    inner_->stop();
  }

  void apply(js8core::RigState const& desired, unsigned seq) override {
    std::unique_lock<std::mutex> lock(mu_);
    last_desired_ = desired;
    last_seq_ = seq;
    if (desired.ptt != want_ptt_) {
      want_ptt_ = desired.ptt;
      if (!want_ptt_ && hw_ptt_) {
        unkey_at_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
      }
      cv_.notify_all();
    }
    js8core::RigState effective = desired;
    effective.ptt = hw_ptt_;
    lock.unlock();
    inner_->apply(effective, seq);
  }

  void request_status(unsigned seq) override { inner_->request_status(seq); }

  void tune_frequency(uint64_t hz) {
    std::unique_lock<std::mutex> lock(mu_);
    js8core::RigState next = last_desired_;
    next.rx_frequency = hz;
    next.tx_frequency = hz;
    if (next.mode == js8core::Mode::Unk) next.mode = js8core::Mode::DIG_U;
    next.ptt = hw_ptt_;
    last_desired_ = next;
    unsigned seq = ++last_seq_;
    lock.unlock();
    inner_->apply(next, seq);
  }

private:
  void ptt_loop() {
    std::unique_lock<std::mutex> lock(mu_);
    while (running_) {
      if (want_ptt_ && !hw_ptt_) {
        int ms_until = 0;
        bool active_audio = false;
        if (owner_ && owner_->engine) {
          ms_until = owner_->engine->tx_milliseconds_until_audio();
          active_audio = owner_->engine->is_transmitting_audio();
        }
        if (active_audio || ms_until <= 200) {
          hw_ptt_ = true;
          js8core::RigState st = last_desired_;
          st.ptt = true;
          unsigned seq = ++last_seq_;
          lock.unlock();
          inner_->apply(st, seq);
          lock.lock();
        } else {
          int wait_ms = std::min(50, std::max(5, ms_until - 200));
          cv_.wait_for(lock, std::chrono::milliseconds(wait_ms));
        }
      } else if (!want_ptt_ && hw_ptt_) {
        auto now = std::chrono::steady_clock::now();
        if (now >= unkey_at_) {
          hw_ptt_ = false;
          js8core::RigState st = last_desired_;
          st.ptt = false;
          unsigned seq = ++last_seq_;
          lock.unlock();
          inner_->apply(st, seq);
          lock.lock();
        } else {
          cv_.wait_until(lock, unkey_at_);
        }
      } else {
        cv_.wait(lock);
      }
    }
  }

  std::unique_ptr<js8core::RigControl> inner_;
  js8_bridge* owner_;
  std::mutex mu_;
  std::condition_variable cv_;
  std::thread ptt_worker_;
  bool running_ = false;
  bool want_ptt_ = false;
  bool hw_ptt_ = false;
  std::chrono::steady_clock::time_point unkey_at_{};
  js8core::RigState last_desired_{};
  unsigned last_seq_ = 1;
};

int map_log_level(js8core::LogLevel level) {
  switch (level) {
    case js8core::LogLevel::Trace: return 0;
    case js8core::LogLevel::Debug: return 1;
    case js8core::LogLevel::Info:  return 2;
    case js8core::LogLevel::Warn:  return 3;
    case js8core::LogLevel::Error: return 4;
  }
  return 2;
}

}  // namespace

extern "C" {

void js8_enumerate_audio_devices(bool capture,
                                 js8_audio_device_enum_cb cb,
                                 void* user_data) {
  if (!cb) return;
  auto list = capture ? js8net::list_capture_devices() : js8net::list_playback_devices();
  for (auto const& dev : list) {
    cb(user_data, dev.id.c_str(), dev.name.c_str(), dev.is_default);
  }
}

void js8_enumerate_rig_models(js8_rig_model_enum_cb cb, void* user_data) {
  if (!cb) return;
  auto list = js8net::list_rig_models();
  for (auto const& r : list) {
    cb(user_data, r.id, r.mfg.c_str(), r.model.c_str());
  }
}

js8_bridge_config_t js8_default_config(void) {
  js8core::EngineConfig def{};
  js8_bridge_config_t out{};
  out.sample_rate_hz = 48000;
  out.submodes = def.submodes;
  out.tx_output_rate_hz = def.tx_output_rate_hz;
  out.tx_output_gain = def.tx_output_gain;
  out.tx_output_gain_boost_enabled = def.tx_output_gain_boost_enabled;
  out.optional_decode_budget_ms = def.optional_decode_budget_ms;

  out.enable_audio = false;
  out.audio_in_device = "";
  out.audio_out_device = "";

  out.enable_rig = false;
  out.rig_model = 2;  // Hamlib NET rigctl (rigctld)
  out.rig_port = "127.0.0.1:4532";
  out.rig_baud_rate = 38400;
  out.rig_poll_interval_ms = 500;
  return out;
}

js8_bridge_t* js8_bridge_create(const js8_bridge_config_t* config,
                                const js8_bridge_callbacks_t* callbacks,
                                void* user_data) {
  auto bridge = std::make_unique<js8_bridge>();
  if (callbacks) {
    bridge->callbacks = *callbacks;
  }
  bridge->user_data = user_data;

  js8_bridge_config_t eff = config ? *config : js8_default_config();

  js8core::EngineConfig cfg{};
  cfg.sample_rate_hz = eff.sample_rate_hz > 0 ? eff.sample_rate_hz : 12000;
  cfg.submodes = eff.submodes;
  cfg.tx_output_rate_hz = eff.tx_output_rate_hz > 0 ? eff.tx_output_rate_hz : 48000;
  cfg.tx_output_gain = eff.tx_output_gain > 0.0f ? eff.tx_output_gain : 1.0f;
  cfg.tx_output_gain_boost_enabled = eff.tx_output_gain_boost_enabled;
  cfg.optional_decode_budget_ms = eff.optional_decode_budget_ms;

  js8_bridge* raw = bridge.get();

  js8core::EngineCallbacks eng_cb{};
  eng_cb.on_event = [raw](js8core::events::Variant const& ev) {
    std::visit([raw](auto const& item) {
      using T = std::decay_t<decltype(item)>;
      if constexpr (std::is_same_v<T, js8core::events::Decoded>) {
        if (raw->callbacks.on_decoded) {
          js8_decoded_event_t c_ev{};
          c_ev.utc = item.utc;
          c_ev.snr = item.snr;
          c_ev.xdt = item.xdt;
          c_ev.frequency = item.frequency;
          std::string unpacked = unpack_js8_frame(item.data, item.type);
          if (unpacked.empty()) return;
          c_ev.data = unpacked.c_str();
          c_ev.type = item.type;
          c_ev.quality = item.quality;
          c_ev.mode = item.mode;
          c_ev.drift_ms = item.drift_ms;
          c_ev.capture_drift_ms = item.capture_drift_ms;
          c_ev.tracking_used = item.tracking_used;
          c_ev.after_tracked_sic = item.after_tracked_sic;
          raw->callbacks.on_decoded(raw->user_data, &c_ev);
        }
      } else if constexpr (std::is_same_v<T, js8core::events::Spectrum>) {
        if (raw->callbacks.on_spectrum) {
          js8_spectrum_event_t c_ev{};
          c_ev.bins = item.bins.empty() ? nullptr : item.bins.data();
          c_ev.bin_count = item.bins.size();
          c_ev.bin_hz = item.bin_hz;
          c_ev.power_db = item.power_db;
          c_ev.peak_db = item.peak_db;
          raw->callbacks.on_spectrum(raw->user_data, &c_ev);
        }
      } else if constexpr (std::is_same_v<T, js8core::events::DecodeStarted>) {
        if (raw->callbacks.on_decode_started) {
          js8_decode_started_t c_ev{item.submodes};
          raw->callbacks.on_decode_started(raw->user_data, &c_ev);
        }
      } else if constexpr (std::is_same_v<T, js8core::events::DecodeFinished>) {
        if (raw->callbacks.on_decode_finished) {
          js8_decode_finished_t c_ev{};
          c_ev.decoded = item.decoded;
          c_ev.tracked_cancellations = item.tracked_cancellations;
          c_ev.optional_work_skipped = item.optional_work_skipped;
          c_ev.canceled = item.canceled;
          raw->callbacks.on_decode_finished(raw->user_data, &c_ev);
        }
      }
    }, ev);
  };

  eng_cb.on_error = [raw](std::string_view message) {
    if (raw->callbacks.on_error) {
      std::string msg(message);
      raw->callbacks.on_error(raw->user_data, msg.c_str());
    }
  };

  eng_cb.on_log = [raw](js8core::LogLevel level, std::string_view message) {
    if (raw->callbacks.on_log) {
      std::string msg(message);
      raw->callbacks.on_log(raw->user_data, map_log_level(level), msg.c_str());
    }
  };

  js8core::EngineDependencies deps{};

  if (eff.enable_audio) {
    std::string in_hint = eff.audio_in_device ? eff.audio_in_device : "";
    std::string out_hint = eff.audio_out_device ? eff.audio_out_device : "";
    bridge->audio_in = js8net::make_miniaudio_input(std::move(in_hint));
    bridge->audio_out = js8net::make_miniaudio_output(std::move(out_hint));
    deps.audio_in = bridge->audio_in.get();
    deps.audio_out = bridge->audio_out.get();
  }

  if (eff.enable_rig) {
    js8net::HamlibConfig rcfg{};
    rcfg.rig_model = eff.rig_model > 0 ? eff.rig_model : 2;
    rcfg.port = (eff.rig_port && eff.rig_port[0] != '\0') ? eff.rig_port : "127.0.0.1:4532";
    rcfg.baud_rate = eff.rig_baud_rate > 0 ? eff.rig_baud_rate : 38400;
    rcfg.poll_interval_ms = eff.rig_poll_interval_ms > 0 ? eff.rig_poll_interval_ms : 500;
    bridge->rig = std::make_unique<ObservingRig>(js8net::make_hamlib_rig(std::move(rcfg)), raw);
    deps.rig = bridge->rig.get();
  }

  bridge->engine = js8core::make_engine(cfg, std::move(eng_cb), deps);
  if (!bridge->engine) {
    return nullptr;
  }

  return bridge.release();
}

void js8_bridge_destroy(js8_bridge_t* bridge) {
  if (!bridge) return;
  if (bridge->engine) {
    bridge->engine->stop();
  }
  delete bridge;
}

bool js8_bridge_start(js8_bridge_t* bridge) {
  return bridge && bridge->engine && bridge->engine->start();
}

void js8_bridge_stop(js8_bridge_t* bridge) {
  if (bridge && bridge->engine) {
    bridge->engine->stop();
  }
}

bool js8_bridge_submit_capture_s16(js8_bridge_t* bridge,
                                   const int16_t* samples,
                                   size_t frame_count,
                                   int sample_rate_hz,
                                   int channels,
                                   int64_t captured_at_ns) {
  if (!bridge || !bridge->engine || !samples || frame_count == 0 || channels <= 0) {
    return false;
  }

  const size_t total_samples = frame_count * static_cast<size_t>(channels);
  const size_t total_bytes = total_samples * sizeof(int16_t);

  js8core::AudioInputBuffer buf{};
  buf.data = std::span<const std::byte>(
      reinterpret_cast<const std::byte*>(samples), total_bytes);
  buf.format.sample_rate = sample_rate_hz;
  buf.format.channels = channels;
  buf.format.sample_type = js8core::SampleType::Int16;
  buf.captured_at = js8core::SteadyTimePoint(
      std::chrono::duration_cast<js8core::SteadyDuration>(
          std::chrono::nanoseconds(captured_at_ns)));

  return bridge->engine->submit_capture(buf);
}

bool js8_bridge_transmit_message(js8_bridge_t* bridge, const js8_tx_message_t* req) {
  if (!bridge || !bridge->engine || !req) return false;

  js8core::TxMessageRequest tx{};
  if (req->text) tx.text = req->text;
  if (req->my_call) tx.my_call = req->my_call;
  if (req->my_grid) tx.my_grid = req->my_grid;
  if (req->selected_call) tx.selected_call = req->selected_call;
  tx.submode = req->submode;
  tx.audio_frequency_hz = req->audio_frequency_hz;
  tx.tx_delay_s = req->tx_delay_s;
  tx.force_identify = req->force_identify;
  tx.force_data = req->force_data;

  return bridge->engine->transmit_message(tx);
}

bool js8_bridge_start_tune(js8_bridge_t* bridge, double audio_frequency_hz, int submode, double tx_delay_s) {
  return bridge && bridge->engine &&
         bridge->engine->start_tune(audio_frequency_hz, submode, tx_delay_s);
}

void js8_bridge_stop_transmit(js8_bridge_t* bridge) {
  if (bridge && bridge->engine) {
    bridge->engine->stop_transmit();
  }
}

bool js8_bridge_is_transmitting(const js8_bridge_t* bridge) {
  return bridge && bridge->engine && bridge->engine->is_transmitting();
}

void js8_bridge_set_tx_ready(js8_bridge_t* bridge, bool ready) {
  if (bridge && bridge->engine) {
    bridge->engine->set_tx_ready(ready);
  }
}

void js8_bridge_set_submodes(js8_bridge_t* bridge, int submodes) {
  if (bridge && bridge->engine) {
    bridge->engine->set_submodes(submodes);
  }
}

void js8_bridge_set_frequency(js8_bridge_t* bridge, uint64_t frequency_hz) {
  if (!bridge || !bridge->rig || frequency_hz == 0) return;
  if (auto* obs = dynamic_cast<ObservingRig*>(bridge->rig.get())) {
    obs->tune_frequency(frequency_hz);
  }
}

void js8_bridge_set_time_drift_ms(js8_bridge_t* bridge, int64_t drift_ms) {
  if (bridge && bridge->engine) {
    bridge->engine->set_time_drift_ms(drift_ms);
  }
}

int64_t js8_bridge_time_drift_ms(const js8_bridge_t* bridge) {
  return (bridge && bridge->engine) ? bridge->engine->time_drift_ms() : 0;
}

}  // extern "C"

