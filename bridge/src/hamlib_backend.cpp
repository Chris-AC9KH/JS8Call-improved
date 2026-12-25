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

#include "hamlib_backend.h"
#include <hamlib/rig.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <optional>
#include <thread>

namespace js8net {
namespace {

js8core::Mode from_hamlib_mode(rmode_t mode) {
  switch (mode) {
    case RIG_MODE_CW:     return js8core::Mode::CW;
    case RIG_MODE_CWR:    return js8core::Mode::CW_R;
    case RIG_MODE_USB:    return js8core::Mode::USB;
    case RIG_MODE_LSB:    return js8core::Mode::LSB;
    case RIG_MODE_RTTY:   return js8core::Mode::FSK;
    case RIG_MODE_RTTYR:  return js8core::Mode::FSK_R;
    case RIG_MODE_PKTUSB: return js8core::Mode::DIG_U;
    case RIG_MODE_PKTLSB: return js8core::Mode::DIG_L;
    case RIG_MODE_AM:     return js8core::Mode::AM;
    case RIG_MODE_FM:     return js8core::Mode::FM;
    case RIG_MODE_PKTFM:  return js8core::Mode::DIG_FM;
    default:              return js8core::Mode::Unk;
  }
}

rmode_t to_hamlib_mode(js8core::Mode mode) {
  switch (mode) {
    case js8core::Mode::CW:     return RIG_MODE_CW;
    case js8core::Mode::CW_R:   return RIG_MODE_CWR;
    case js8core::Mode::USB:    return RIG_MODE_USB;
    case js8core::Mode::LSB:    return RIG_MODE_LSB;
    case js8core::Mode::FSK:    return RIG_MODE_RTTY;
    case js8core::Mode::FSK_R:  return RIG_MODE_RTTYR;
    case js8core::Mode::DIG_U:  return RIG_MODE_PKTUSB;
    case js8core::Mode::DIG_L:  return RIG_MODE_PKTLSB;
    case js8core::Mode::AM:     return RIG_MODE_AM;
    case js8core::Mode::FM:     return RIG_MODE_FM;
    case js8core::Mode::DIG_FM: return RIG_MODE_PKTFM;
    default:                    return RIG_MODE_NONE;
  }
}

class HamlibRig final : public js8core::RigControl {
public:
  explicit HamlibRig(HamlibConfig cfg) : cfg_(std::move(cfg)) {}
  ~HamlibRig() override { stop(); }

  bool start(js8core::RigStateHandler on_state, js8core::RigErrorHandler on_error) override {
    stop();
    on_state_ = std::move(on_state);
    on_error_ = std::move(on_error);

    rig_set_debug_level(RIG_DEBUG_ERR);
    rig_ = rig_init(cfg_.rig_model);
    if (!rig_) {
      if (on_error_) on_error_("hamlib: rig_init failed");
      return false;
    }

    std::strncpy(rig_->state.rigport.pathname, cfg_.port.c_str(), HAMLIB_FILPATHLEN - 1);
    rig_->state.rigport.pathname[HAMLIB_FILPATHLEN - 1] = '\0';
    if (cfg_.baud_rate > 0) rig_->state.rigport.parm.serial.rate = cfg_.baud_rate;

    const int rc = rig_open(rig_);
    if (rc != RIG_OK) {
      if (on_error_) on_error_(std::string("hamlib: rig_open failed: ") + rigerror(rc));
      rig_cleanup(rig_);
      rig_ = nullptr;
      return false;
    }

    running_.store(true);
    worker_ = std::thread(&HamlibRig::worker_loop, this);
    return true;
  }

  void stop() override {
    running_.store(false);
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
    if (rig_) {
      rig_set_ptt(rig_, RIG_VFO_CURR, RIG_PTT_OFF);
      rig_close(rig_);
      rig_cleanup(rig_);
      rig_ = nullptr;
    }
  }

  void apply(js8core::RigState const& desired, unsigned) override {
    { std::lock_guard<std::mutex> lock(mtx_); pending_apply_ = desired; }
    cv_.notify_one();
  }

  void request_status(unsigned) override {
    { std::lock_guard<std::mutex> lock(mtx_); status_requested_ = true; }
    cv_.notify_one();
  }

private:
  void worker_loop() {
    poll_and_emit();
    while (running_.load()) {
      std::optional<js8core::RigState> to_apply;
      {
        std::unique_lock<std::mutex> lock(mtx_);
        cv_.wait_for(lock, std::chrono::milliseconds(cfg_.poll_interval_ms), [this] {
          return !running_.load() || pending_apply_.has_value() || status_requested_;
        });
        if (!running_.load()) break;
        to_apply = std::move(pending_apply_);
        pending_apply_.reset();
        status_requested_ = false;
      }
      if (to_apply) apply_now(*to_apply);
      poll_and_emit();
    }
  }

  void apply_now(const js8core::RigState& desired) {
    if (!rig_) return;
    if (desired.rx_frequency > 0 && desired.rx_frequency != last_state_.rx_frequency)
      rig_set_freq(rig_, RIG_VFO_CURR, static_cast<freq_t>(desired.rx_frequency));
    if (desired.mode != js8core::Mode::Unk && desired.mode != last_state_.mode) {
      rmode_t m = to_hamlib_mode(desired.mode);
      if (m != RIG_MODE_NONE) rig_set_mode(rig_, RIG_VFO_CURR, m, RIG_PASSBAND_NOCHANGE);
    }
    if (desired.ptt != last_state_.ptt)
      rig_set_ptt(rig_, RIG_VFO_CURR, desired.ptt ? RIG_PTT_ON : RIG_PTT_OFF);
  }

  void poll_and_emit() {
    if (!rig_) return;
    js8core::RigState st{};
    st.online = true;
    freq_t freq = 0;
    if (rig_get_freq(rig_, RIG_VFO_CURR, &freq) == RIG_OK) {
      st.rx_frequency = st.tx_frequency = static_cast<js8core::FrequencyHz>(freq);
    } else {
      st.online = false;
    }
    rmode_t mode = RIG_MODE_NONE;
    pbwidth_t width = 0;
    if (rig_get_mode(rig_, RIG_VFO_CURR, &mode, &width) == RIG_OK) st.mode = from_hamlib_mode(mode);
    ptt_t ptt = RIG_PTT_OFF;
    if (rig_get_ptt(rig_, RIG_VFO_CURR, &ptt) == RIG_OK) st.ptt = (ptt != RIG_PTT_OFF);
    last_state_ = st;
    if (on_state_) on_state_(st);
  }

  HamlibConfig cfg_;
  RIG* rig_ = nullptr;
  js8core::RigStateHandler on_state_;
  js8core::RigErrorHandler on_error_;
  js8core::RigState last_state_{};
  std::mutex mtx_;
  std::condition_variable cv_;
  std::optional<js8core::RigState> pending_apply_;
  bool status_requested_ = false;
  std::atomic<bool> running_{false};
  std::thread worker_;
};

}  // namespace

std::unique_ptr<js8core::RigControl> make_hamlib_rig(HamlibConfig config) {
  return std::make_unique<HamlibRig>(std::move(config));
}

}  // namespace js8net

#include <algorithm>
#include <vector>

namespace js8net {
namespace {
int collect_rig_cb(const struct rig_caps* caps, rig_ptr_t data) {
  if (!caps || !data) return 0;
  auto* out = static_cast<std::vector<SimpleRigModel>*>(data);
  out->push_back(SimpleRigModel{
      .id = static_cast<int>(caps->rig_model),
      .mfg = caps->mfg_name ? caps->mfg_name : "",
      .model = caps->model_name ? caps->model_name : "",
  });
  return 1;
}
}  // namespace

std::vector<SimpleRigModel> list_rig_models() {
  std::vector<SimpleRigModel> out;
  rig_set_debug_level(RIG_DEBUG_NONE);
  rig_load_all_backends();
  rig_list_foreach(&collect_rig_cb, &out);
  std::sort(out.begin(), out.end(), [](const SimpleRigModel& a, const SimpleRigModel& b) {
    if (a.mfg != b.mfg) return a.mfg < b.mfg;
    return a.model < b.model;
  });
  return out;
}
}  // namespace js8net
