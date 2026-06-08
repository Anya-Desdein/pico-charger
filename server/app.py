#!/usr/bin/env python3
import logging
import sys

from flask import Flask, request
from waitress import serve

logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s %(message)s",
    datefmt="%H:%M:%S",
    stream=sys.stdout,
)
log = logging.getLogger("charger")

app = Flask(__name__)
fire = 0


@app.after_request
def log_request(response):
    body = response.get_data(as_text=True).strip().replace("\n", "\\n")
    log.info("%s %s %s -> %s", request.remote_addr, request.method, request.path, body)
    return response


@app.get("/")
def get_fire():
    return str(fire)


@app.post("/")
def set_fire():
    global fire
    if request.is_json:
        arg = request.get_json(silent=True)
        value = None if arg is None else arg.get("value")
    else:
        value = request.form.get("value")

    if value is None:
        return "missing value\n", 400

    value = str(value).strip()
    if value not in ("0", "1"):
        return "expected 0 or 1\n", 400

    new_fire = int(value)
    if new_fire != fire:
        log.info("fire %d -> %d", fire, new_fire)
    fire = new_fire
    return str(fire)


HOST = "192.168.100.25"
PORT = 5000

if __name__ == "__main__":
    log.info("listening on http://%s:%d (fire=%d)", HOST, PORT, fire)
    serve(app, host=HOST, port=PORT)
