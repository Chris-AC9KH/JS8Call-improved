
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

import argparse
import asyncio
import glob
import json
import logging
from pathlib import Path
from aiohttp import WSMsgType, web
from core_ctypes import Js8Bridge, default_library_path

log = logging.getLogger("js8server")


def list_serial_ports() -> list[str]:
    ports = sorted(glob.glob("/dev/serial/by-id/*"))
    if not ports:
        ports = sorted(glob.glob("/dev/cu.*") + glob.glob("/dev/ttyUSB*") + glob.glob("/dev/ttyACM*"))
    return ["127.0.0.1:4532"] + ports


class Js8NetServer:
    def __init__(self, args: argparse.Namespace):
        self.args = args
        self.config_path = Path(args.config).expanduser()
        self.bridge = Js8Bridge(Path(args.lib) if args.lib else default_library_path())
        self.queue: asyncio.Queue | None = None
        self.clients: set[web.WebSocketResponse] = set()
        self.recent_decodes: list[dict] = []
        self.latest_rig: dict = {"online": False, "rx_frequency": 0, "mode": "UNK", "ptt": False}
        self.max_history = 100
        self.cfg = self._load_config()

    def _load_config(self) -> dict:
        defaults = {
            "callsign": self.args.callsign,
            "grid": self.args.grid,
            "submodes": 0,
            "enable_audio": self.args.audio,
            "audio_in": self.args.audio_in,
            "audio_out": self.args.audio_out,
            "enable_rig": self.args.rig,
            "rig_model": self.args.rig_model,
            "rig_port": self.args.rig_port,
            "rig_baud": self.args.rig_baud,
        }
        if self.config_path.is_file():
            try:
                saved = json.loads(self.config_path.read_text())
                defaults.update(saved)
            except Exception as exc:
                log.warning("Could not read %s: %s", self.config_path, exc)
        return defaults

    def _save_config(self):
        self.config_path.parent.mkdir(parents=True, exist_ok=True)
        self.config_path.write_text(json.dumps(self.cfg, indent=2))

    async def apply_engine_config(self) -> tuple[bool, str]:
        self.bridge.stop()
        loop = asyncio.get_running_loop()
        if self.queue is None:
            self.queue = asyncio.Queue()
        ok = self.bridge.open(
            loop,
            self.queue,
            submodes=int(self.cfg.get("submodes") or 7) if int(self.cfg.get("submodes", 0)) <= 1 else int(self.cfg["submodes"]),
            enable_audio=bool(self.cfg["enable_audio"]),
            audio_in=str(self.cfg["audio_in"]),
            audio_out=str(self.cfg["audio_out"]),
            enable_rig=bool(self.cfg["enable_rig"]),
            rig_model=int(self.cfg["rig_model"]),
            rig_port=str(self.cfg["rig_port"]),
            rig_baud=int(self.cfg["rig_baud"]),
        )
        if not ok or not self.bridge.start():
            return False, "Failed to open audio or Hamlib rig backend"
        self.bridge.set_tx_ready(True)
        log.info("Engine active (audio=%s, rig=%s model=%s port=%s)",
                 self.cfg["enable_audio"], self.cfg["enable_rig"],
                 self.cfg["rig_model"], self.cfg["rig_port"])
        return True, "OK"

    async def start_engine(self, app: web.Application):
        self.queue = asyncio.Queue()
        ok, msg = await self.apply_engine_config()
        if not ok:
            log.error("Initial engine start warning: %s", msg)
        app["broadcaster"] = asyncio.create_task(self._broadcast_loop())

    async def stop_engine(self, app: web.Application):
        task = app.get("broadcaster")
        if task:
            task.cancel()
        self.bridge.stop()

    async def _broadcast_loop(self):
        while True:
            event = await self.queue.get()
            if event.get("type") == "error":
                log.error("[engine:error] %s", event.get("message"))
            elif event.get("type") == "log":
                log.debug("[engine:log] %s", event.get("message"))
            if event.get("type") == "rig_state":
                self.latest_rig = event
            if event.get("type") == "decoded":
                self.recent_decodes.append(event)
                if len(self.recent_decodes) > self.max_history:
                    self.recent_decodes.pop(0)
            if not self.clients:
                continue
            payload = json.dumps(event)
            stale = []
            for ws in self.clients:
                try:
                    await ws.send_str(payload)
                except Exception:
                    stale.append(ws)
            for ws in stale:
                self.clients.discard(ws)

    async def handle_devices(self, _request: web.Request) -> web.Response:
        return web.json_response({
            "audio_in": self.bridge.list_audio_devices(True),
            "audio_out": self.bridge.list_audio_devices(False),
            "rig_models": self.bridge.list_rig_models(),
            "serial_ports": list_serial_ports(),
        })

    async def handle_get_config(self, _request: web.Request) -> web.Response:
        return web.json_response(self.cfg)

    async def handle_post_config(self, request: web.Request) -> web.Response:
        data = await request.json()
        for key in self.cfg:
            if key in data:
                self.cfg[key] = data[key]
        self._save_config()
        ok, msg = await self.apply_engine_config()
        return web.json_response({"ok": ok, "message": msg, "config": self.cfg})

    async def handle_ws(self, request: web.Request) -> web.WebSocketResponse:
        ws = web.WebSocketResponse(heartbeat=20.0)
        await ws.prepare(request)
        self.clients.add(ws)
        await ws.send_str(json.dumps({
            "type": "hello",
            "callsign": self.cfg["callsign"],
            "grid": self.cfg["grid"],
            "submodes": self.cfg["submodes"],
            "history": self.recent_decodes,
            "rig": self.latest_rig,
        }))
        try:
            async for msg in ws:
                if msg.type == WSMsgType.TEXT:
                    await self._handle_client_cmd(ws, msg.data)
        finally:
            self.clients.discard(ws)
        return ws

    async def _handle_client_cmd(self, ws: web.WebSocketResponse, raw: str):
        try:
            cmd = json.loads(raw)
        except json.JSONDecodeError:
            return
        if cmd.get("cmd") == "tx":
            ok = self.bridge.transmit_message(
                text=cmd.get("text", ""),
                my_call=cmd.get("my_call") or self.cfg["callsign"],
                my_grid=cmd.get("my_grid") or self.cfg["grid"],
                selected_call=cmd.get("selected_call", ""),
                submode=int(cmd.get("submode", 0)),
                audio_freq_hz=float(cmd.get("audio_freq_hz", 1500.0)),
            )
            await ws.send_str(json.dumps({"type": "tx_ack", "ok": ok}))
        elif cmd.get("cmd") == "stop_tx":
            self.bridge.stop_transmit()
        elif cmd.get("cmd") == "set_freq":
            self.bridge.set_frequency(int(cmd.get("frequency_hz", 0)))
        elif cmd.get("cmd") == "set_submodes":
            self.bridge.set_submodes(int(cmd.get("submodes", 0)))
        elif cmd.get("cmd") == "tune":
            if cmd.get("on"):
                self.bridge.start_tune(float(cmd.get("audio_freq_hz", 1500.0)), int(cmd.get("submode", 0)))
            else:
                self.bridge.stop_transmit()


def parse_args() -> argparse.Namespace:
    default_webroot = Path(__file__).resolve().parent.parent / "clients" / "default"
    p = argparse.ArgumentParser(description="JS8Net headless engine + WebSocket/HTTP server")
    p.add_argument("--bind", default="0.0.0.0")
    p.add_argument("--port", type=int, default=8080)
    p.add_argument("--webroot", default=str(default_webroot))
    p.add_argument("--config", default="~/.config/js8net/config.json")
    p.add_argument("--lib", default="")
    p.add_argument("--callsign", default="N0CALL")
    p.add_argument("--grid", default="")
    p.add_argument("--submodes", type=int, default=1)
    p.add_argument("--audio", action="store_true")
    p.add_argument("--audio-in", default="")
    p.add_argument("--audio-out", default="")
    p.add_argument("--rig", action="store_true")
    p.add_argument("--rig-model", type=int, default=2)
    p.add_argument("--rig-port", default="")
    p.add_argument("--rig-baud", type=int, default=38400)
    return p.parse_args()


def main():
    logging.basicConfig(level=logging.INFO, format="%(asctime)s [%(levelname)s] %(message)s")
    args = parse_args()
    webroot = Path(args.webroot).resolve()
    srv = Js8NetServer(args)
    app = web.Application()
    app.on_startup.append(srv.start_engine)
    app.on_cleanup.append(srv.stop_engine)
    app.router.add_get("/ws", srv.handle_ws)
    app.router.add_get("/api/devices", srv.handle_devices)
    app.router.add_get("/api/config", srv.handle_get_config)
    app.router.add_post("/api/config", srv.handle_post_config)
    app.router.add_get("/", lambda _req: web.FileResponse(webroot / "index.html"))
    app.router.add_static("/", path=webroot, show_index=False)
    web.run_app(app, host=args.bind, port=args.port, print=None)


if __name__ == "__main__":
    main()
