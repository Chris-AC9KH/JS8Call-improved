##
# JS8Net
# Copyright (C) 2026 Chris Olson AC9KH
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNUv3 General Public License as published by
# the Free Software Foundation.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://gnu.org>.

import math
import asyncio
import ctypes
import platform
from pathlib import Path
from typing import Optional


class Js8DecodedEvent(ctypes.Structure):
    _fields_ = [
        ("utc", ctypes.c_int),
        ("snr", ctypes.c_int),
        ("xdt", ctypes.c_float),
        ("frequency", ctypes.c_float),
        ("data", ctypes.c_char_p),
        ("type", ctypes.c_int),
        ("quality", ctypes.c_float),
        ("mode", ctypes.c_int),
        ("drift_ms", ctypes.c_int),
        ("capture_drift_ms", ctypes.c_int64),
        ("tracking_used", ctypes.c_bool),
        ("after_tracked_sic", ctypes.c_bool),
    ]


class Js8SpectrumEvent(ctypes.Structure):
    _fields_ = [
        ("bins", ctypes.POINTER(ctypes.c_float)),
        ("bin_count", ctypes.c_size_t),
        ("bin_hz", ctypes.c_float),
        ("power_db", ctypes.c_float),
        ("peak_db", ctypes.c_float),
    ]


class Js8DecodeStarted(ctypes.Structure):
    _fields_ = [("submodes", ctypes.c_int)]


class Js8DecodeFinished(ctypes.Structure):
    _fields_ = [
        ("decoded", ctypes.c_size_t),
        ("tracked_cancellations", ctypes.c_size_t),
        ("optional_work_skipped", ctypes.c_bool),
        ("canceled", ctypes.c_bool),
    ]


class Js8RigState(ctypes.Structure):
    _fields_ = [
        ("online", ctypes.c_bool),
        ("rx_frequency", ctypes.c_uint64),
        ("tx_frequency", ctypes.c_uint64),
        ("mode", ctypes.c_int),
        ("ptt", ctypes.c_bool),
    ]


ON_DECODED_CB = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.POINTER(Js8DecodedEvent))
ON_SPECTRUM_CB = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.POINTER(Js8SpectrumEvent))
ON_DECODE_STARTED_CB = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.POINTER(Js8DecodeStarted))
ON_DECODE_FINISHED_CB = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.POINTER(Js8DecodeFinished))
ON_ERROR_CB = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_char_p)
ON_LOG_CB = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_int, ctypes.c_char_p)
AUDIO_ENUM_CB = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_bool)
ON_RIG_STATE_CB = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.POINTER(Js8RigState))
RIG_ENUM_CB = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_int, ctypes.c_char_p, ctypes.c_char_p)



class Js8BridgeCallbacks(ctypes.Structure):
    _fields_ = [
        ("on_decoded", ON_DECODED_CB),
        ("on_spectrum", ON_SPECTRUM_CB),
        ("on_decode_started", ON_DECODE_STARTED_CB),
        ("on_decode_finished", ON_DECODE_FINISHED_CB),
        ("on_error", ON_ERROR_CB),
        ("on_log", ON_LOG_CB),
        ("on_rig_state", ON_RIG_STATE_CB),
    ]


class Js8BridgeConfig(ctypes.Structure):
    _fields_ = [
        ("sample_rate_hz", ctypes.c_int),
        ("submodes", ctypes.c_int),
        ("tx_output_rate_hz", ctypes.c_int),
        ("tx_output_gain", ctypes.c_float),
        ("tx_output_gain_boost_enabled", ctypes.c_bool),
        ("optional_decode_budget_ms", ctypes.c_int),
        ("enable_audio", ctypes.c_bool),
        ("audio_in_device", ctypes.c_char_p),
        ("audio_out_device", ctypes.c_char_p),
        ("enable_rig", ctypes.c_bool),
        ("rig_model", ctypes.c_int),
        ("rig_port", ctypes.c_char_p),
        ("rig_baud_rate", ctypes.c_int),
        ("rig_poll_interval_ms", ctypes.c_int),
    ]


class Js8TxMessage(ctypes.Structure):
    _fields_ = [
        ("text", ctypes.c_char_p),
        ("my_call", ctypes.c_char_p),
        ("my_grid", ctypes.c_char_p),
        ("selected_call", ctypes.c_char_p),
        ("submode", ctypes.c_int),
        ("audio_frequency_hz", ctypes.c_double),
        ("tx_delay_s", ctypes.c_double),
        ("force_identify", ctypes.c_bool),
        ("force_data", ctypes.c_bool),
    ]


def default_library_path() -> Path:
    ext = ".dylib" if platform.system() == "Darwin" else ".so"
    for base in (Path(__file__).resolve().parent.parent / "build", Path("/usr/lib/js8net")):
        cand = base / f"libjs8bridge{ext}"
        if cand.exists():
            return cand
    return Path("/usr/lib/js8net") / f"libjs8bridge{ext}"


class Js8Bridge:
    def __init__(self, lib_path: Optional[Path] = None):
        path = Path(lib_path) if lib_path else default_library_path()
        self.lib = ctypes.CDLL(str(path))
        self._bind_signatures()
        self._handle: Optional[ctypes.c_void_p] = None
        self._callbacks: Optional[Js8BridgeCallbacks] = None
        self._keepalive_strings: list[bytes] = []

    def _bind_signatures(self):
        L = self.lib
        L.js8_enumerate_audio_devices.argtypes = [ctypes.c_bool, AUDIO_ENUM_CB, ctypes.c_void_p]
        L.js8_enumerate_audio_devices.restype = None
        L.js8_enumerate_rig_models.argtypes = [RIG_ENUM_CB, ctypes.c_void_p]
        L.js8_enumerate_rig_models.restype = None
        L.js8_default_config.argtypes = []
        L.js8_default_config.restype = Js8BridgeConfig
        L.js8_bridge_create.argtypes = [
            ctypes.POINTER(Js8BridgeConfig),
            ctypes.POINTER(Js8BridgeCallbacks),
            ctypes.c_void_p,
        ]
        L.js8_bridge_create.restype = ctypes.c_void_p
        L.js8_bridge_destroy.argtypes = [ctypes.c_void_p]
        L.js8_bridge_destroy.restype = None
        L.js8_bridge_start.argtypes = [ctypes.c_void_p]
        L.js8_bridge_start.restype = ctypes.c_bool
        L.js8_bridge_stop.argtypes = [ctypes.c_void_p]
        L.js8_bridge_stop.restype = None
        L.js8_bridge_transmit_message.argtypes = [ctypes.c_void_p, ctypes.POINTER(Js8TxMessage)]
        L.js8_bridge_transmit_message.restype = ctypes.c_bool
        L.js8_bridge_start_tune.argtypes = [ctypes.c_void_p, ctypes.c_double, ctypes.c_int, ctypes.c_double]
        L.js8_bridge_start_tune.restype = ctypes.c_bool
        L.js8_bridge_stop_transmit.argtypes = [ctypes.c_void_p]
        L.js8_bridge_stop_transmit.restype = None
        L.js8_bridge_is_transmitting.argtypes = [ctypes.c_void_p]
        L.js8_bridge_is_transmitting.restype = ctypes.c_bool
        L.js8_bridge_set_tx_ready.argtypes = [ctypes.c_void_p, ctypes.c_bool]
        L.js8_bridge_set_tx_ready.restype = None
        L.js8_bridge_set_submodes.argtypes = [ctypes.c_void_p, ctypes.c_int]
        L.js8_bridge_set_submodes.restype = None
        L.js8_bridge_set_frequency.argtypes = [ctypes.c_void_p, ctypes.c_uint64]
        L.js8_bridge_set_frequency.restype = None

    def list_rig_models(self) -> list[dict]:
        models = []
        @RIG_ENUM_CB
        def _on_rig(_user, mid, mfg, model):
            models.append({"id": int(mid), "mfg": mfg.decode("utf-8", "replace"), "model": model.decode("utf-8", "replace")})
        self.lib.js8_enumerate_rig_models(_on_rig, None)
        return models

    def list_audio_devices(self, capture: bool = True) -> list[dict]:
        devices = []

        @AUDIO_ENUM_CB
        def _on_dev(_user, dev_id, name, is_default):
            devices.append({
                "id": dev_id.decode("utf-8", errors="replace"),
                "name": name.decode("utf-8", errors="replace"),
                "default": bool(is_default),
            })

        self.lib.js8_enumerate_audio_devices(capture, _on_dev, None)
        return devices

    def open(
        self,
        loop: asyncio.AbstractEventLoop,
        event_queue: asyncio.Queue,
        *,
        submodes: int = 0,
        enable_audio: bool = False,
        audio_in: str = "",
        audio_out: str = "",
        enable_rig: bool = False,
        rig_model: int = 2,
        rig_port: str = "127.0.0.1:4532",
        rig_baud: int = 38400,
    ) -> bool:
        cfg = self.lib.js8_default_config()
        cfg.submodes = submodes
        cfg.enable_audio = enable_audio
        cfg.enable_rig = enable_rig
        cfg.rig_model = rig_model
        cfg.rig_baud_rate = rig_baud

        b_in = audio_in.encode("utf-8")
        b_out = audio_out.encode("utf-8")
        b_port = rig_port.encode("utf-8")
        self._keepalive_strings = [b_in, b_out, b_port]
        cfg.audio_in_device = b_in
        cfg.audio_out_device = b_out
        cfg.rig_port = b_port

        def emit(item: dict):
            loop.call_soon_threadsafe(event_queue.put_nowait, item)

        @ON_DECODED_CB
        def _on_decoded(_user, ev_ptr):
            ev = ev_ptr.contents
            emit({
                "type": "decoded",
                "utc": ev.utc,
                "snr": ev.snr,
                "xdt": round(ev.xdt, 3),
                "frequency": round(ev.frequency, 1),
                "data": ev.data.decode("utf-8", errors="replace") if ev.data else "",
                "frame_type": ev.type,
                "quality": round(ev.quality, 3),
                "mode": ev.mode,
                "drift_ms": ev.drift_ms,
                "tracking_used": bool(ev.tracking_used),
            })

        @ON_SPECTRUM_CB
        def _on_spectrum(_user, ev_ptr):
            ev = ev_ptr.contents
            bins = [round(10.0 * math.log10(max(float(ev.bins[i]), 1e-12)), 1) for i in range(ev.bin_count)] if ev.bins and ev.bin_count else []
            emit({
                "type": "spectrum",
                "bin_hz": round(ev.bin_hz, 3),
                "power_db": round(ev.power_db, 1),
                "peak_db": round(ev.peak_db, 1),
                "bins": bins,
            })

        @ON_DECODE_STARTED_CB
        def _on_started(_user, ev_ptr):
            emit({"type": "decode_started", "submodes": ev_ptr.contents.submodes})

        @ON_DECODE_FINISHED_CB
        def _on_finished(_user, ev_ptr):
            ev = ev_ptr.contents
            emit({"type": "decode_finished", "decoded": ev.decoded, "canceled": bool(ev.canceled)})

        @ON_ERROR_CB
        def _on_error(_user, msg):
            emit({"type": "error", "message": msg.decode("utf-8", errors="replace") if msg else ""})

        @ON_LOG_CB
        def _on_log(_user, level, msg):
            emit({"type": "log", "level": level, "message": msg.decode("utf-8", errors="replace") if msg else ""})

        MODES = ["UNK", "CW", "CW-R", "USB", "LSB", "FSK", "FSK-R", "DIG-U", "DIG-L", "AM", "FM", "DIG-FM"]

        @ON_RIG_STATE_CB
        def _on_rig_state(_user, st_ptr):
            st = st_ptr.contents
            m_name = MODES[st.mode] if 0 <= st.mode < len(MODES) else "UNK"
            emit({
                "type": "rig_state",
                "online": bool(st.online),
                "rx_frequency": int(st.rx_frequency),
                "tx_frequency": int(st.tx_frequency),
                "mode": m_name,
                "ptt": bool(st.ptt),
            })

        self._callbacks = Js8BridgeCallbacks(
            on_decoded=_on_decoded,
            on_spectrum=_on_spectrum,
            on_decode_started=_on_started,
            on_decode_finished=_on_finished,
            on_error=_on_error,
            on_log=_on_log,
            on_rig_state=_on_rig_state,
        )

        self._handle = self.lib.js8_bridge_create(ctypes.byref(cfg), ctypes.byref(self._callbacks), None)
        return bool(self._handle)

    def start(self) -> bool:
        return bool(self._handle and self.lib.js8_bridge_start(self._handle))

    def stop(self):
        if self._handle:
            self.lib.js8_bridge_stop(self._handle)
            self.lib.js8_bridge_destroy(self._handle)
            self._handle = None

    def set_tx_ready(self, ready: bool):
        if self._handle:
            self.lib.js8_bridge_set_tx_ready(self._handle, ready)

    def transmit_message(
        self,
        *,
        text: str,
        my_call: str,
        my_grid: str = "",
        selected_call: str = "",
        submode: int = 0,
        audio_freq_hz: float = 1500.0,
        tx_delay_s: float = 0.0,
    ) -> bool:
        if not self._handle:
            return False
        msg = Js8TxMessage(
            text=text.encode("utf-8"),
            my_call=my_call.encode("utf-8"),
            my_grid=my_grid.encode("utf-8"),
            selected_call=selected_call.encode("utf-8"),
            submode=submode,
            audio_frequency_hz=audio_freq_hz,
            tx_delay_s=tx_delay_s,
            force_identify=False,
            force_data=False,
        )
        return bool(self.lib.js8_bridge_transmit_message(self._handle, ctypes.byref(msg)))

    def stop_transmit(self):
        if self._handle:
            self.lib.js8_bridge_stop_transmit(self._handle)

    def set_frequency(self, frequency_hz: int):
        if self._handle and frequency_hz > 0:
            self.lib.js8_bridge_set_frequency(self._handle, int(frequency_hz))

    def set_submodes(self, submodes: int):
        if self._handle:
            self.lib.js8_bridge_set_submodes(self._handle, int(submodes))

    def start_tune(self, audio_freq_hz: float = 1500.0, submode: int = 0) -> bool:
        return bool(self._handle and self.lib.js8_bridge_start_tune(self._handle, audio_freq_hz, submode, 0.0))
