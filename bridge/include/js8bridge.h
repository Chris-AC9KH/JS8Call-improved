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

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
  #define JS8_API __declspec(dllexport)
#else
  #define JS8_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct js8_bridge js8_bridge_t;

typedef struct {
  int utc;
  int snr;
  float xdt;
  float frequency;
  const char* data;
  int type;
  float quality;
  int mode;
  int drift_ms;
  int64_t capture_drift_ms;
  bool tracking_used;
  bool after_tracked_sic;
} js8_decoded_event_t;

typedef struct {
  const float* bins;
  size_t bin_count;
  float bin_hz;
  float power_db;
  float peak_db;
} js8_spectrum_event_t;

typedef struct {
  int submodes;
} js8_decode_started_t;

typedef struct {
  size_t decoded;
  size_t tracked_cancellations;
  bool optional_work_skipped;
  bool canceled;
} js8_decode_finished_t;

typedef struct {
  bool online;
  uint64_t rx_frequency;
  uint64_t tx_frequency;
  int mode;
  bool ptt;
} js8_rig_state_t;

typedef struct {
  void (*on_decoded)(void* user_data, const js8_decoded_event_t* ev);
  void (*on_spectrum)(void* user_data, const js8_spectrum_event_t* ev);
  void (*on_decode_started)(void* user_data, const js8_decode_started_t* ev);
  void (*on_decode_finished)(void* user_data, const js8_decode_finished_t* ev);
  void (*on_error)(void* user_data, const char* message);
  void (*on_log)(void* user_data, int level, const char* message);
  void (*on_rig_state)(void* user_data, const js8_rig_state_t* state);
} js8_bridge_callbacks_t;

typedef struct {
  int sample_rate_hz;
  int submodes;
  int tx_output_rate_hz;
  float tx_output_gain;
  bool tx_output_gain_boost_enabled;
  int optional_decode_budget_ms;

  /* Hardware Audio I/O (miniaudio) */
  bool enable_audio;
  const char* audio_in_device;
  const char* audio_out_device;

  /* Hardware Rig Control (Hamlib) */
  bool enable_rig;
  int rig_model;          /* e.g. 2 = rigctld (NET), 3073 = IC-7300, etc. */
  const char* rig_port;   /* e.g. "127.0.0.1:4532" or "/dev/cu.usbserial-..." */
  int rig_baud_rate;
  int rig_poll_interval_ms;
} js8_bridge_config_t;

typedef struct {
  const char* text;
  const char* my_call;
  const char* my_grid;
  const char* selected_call;
  int submode;
  double audio_frequency_hz;
  double tx_delay_s;
  bool force_identify;
  bool force_data;
} js8_tx_message_t;

typedef void (*js8_audio_device_enum_cb)(void* user_data,
                                         const char* id,
                                         const char* name,
                                         bool is_default);

JS8_API void js8_enumerate_audio_devices(bool capture,
                                         js8_audio_device_enum_cb cb,
                                         void* user_data);

typedef void (*js8_rig_model_enum_cb)(void* user_data,
                                      int model_id,
                                      const char* mfg,
                                      const char* model_name);

JS8_API void js8_enumerate_rig_models(js8_rig_model_enum_cb cb, void* user_data);

JS8_API js8_bridge_config_t js8_default_config(void);

JS8_API js8_bridge_t* js8_bridge_create(const js8_bridge_config_t* config,
                                        const js8_bridge_callbacks_t* callbacks,
                                        void* user_data);
JS8_API void js8_bridge_destroy(js8_bridge_t* bridge);

JS8_API bool js8_bridge_start(js8_bridge_t* bridge);
void JS8_API js8_bridge_stop(js8_bridge_t* bridge);

JS8_API bool js8_bridge_submit_capture_s16(js8_bridge_t* bridge,
                                           const int16_t* samples,
                                           size_t frame_count,
                                           int sample_rate_hz,
                                           int channels,
                                           int64_t captured_at_ns);

JS8_API bool js8_bridge_transmit_message(js8_bridge_t* bridge, const js8_tx_message_t* req);
JS8_API bool js8_bridge_start_tune(js8_bridge_t* bridge, double audio_frequency_hz, int submode, double tx_delay_s);
JS8_API void js8_bridge_stop_transmit(js8_bridge_t* bridge);

JS8_API bool js8_bridge_is_transmitting(const js8_bridge_t* bridge);
JS8_API void js8_bridge_set_tx_ready(js8_bridge_t* bridge, bool ready);
JS8_API void js8_bridge_set_submodes(js8_bridge_t* bridge, int submodes);
JS8_API void js8_bridge_set_frequency(js8_bridge_t* bridge, uint64_t frequency_hz);
JS8_API void js8_bridge_set_time_drift_ms(js8_bridge_t* bridge, int64_t drift_ms);
JS8_API int64_t js8_bridge_time_drift_ms(const js8_bridge_t* bridge);

#ifdef __cplusplus
}
#endif

