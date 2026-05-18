import base64
import io
import os
import sqlite3
import threading
import time
from pathlib import Path

from dotenv import load_dotenv
load_dotenv()

import numpy as np
from datetime import datetime
from flask import Flask, Response, jsonify, render_template, request
from PIL import Image


try:
    import tflite_runtime.interpreter as tflite
except ImportError:
    import tensorflow.lite as tflite

try:
    from groq import Groq as _GroqLib
except ImportError:
    _GroqLib = None

app = Flask(__name__)

BASE_DIR = Path(__file__).resolve().parent

# --- Groq vision classifiers (two accounts, fallback on rate limit) ---
_GROQ_MODEL   = "meta-llama/llama-4-scout-17b-16e-instruct"
_groq_clients = [
    _GroqLib(api_key=k) for k in [
        os.getenv("GROQ_API_KEY_1", ""),
        os.getenv("GROQ_API_KEY_2", ""),
    ] if k
] if _GroqLib else []

# --- TFLite fallback (used only when GROQ_API_KEY is not set) ---
_interpreter    = tflite.Interpreter(model_path=str(BASE_DIR / "model.tflite"))
_interpreter.allocate_tensors()
_input_details  = _interpreter.get_input_details()
_output_details = _interpreter.get_output_details()
_LABELS = ["general", "organic", "recyclable"]

_lock = threading.Lock()   # tflite.Interpreter is not thread-safe
_last_frame = None

# Last camera frame — served to the dashboard as a live preview.
_image_lock  = threading.Lock()
_last_jpeg   = None
_last_result = {"label": None, "confidence": None, "diff": None, "ts": None, "classifier": None}

# Mean absolute grayscale pixel diff threshold (0–1 scale).
# Frames below this are returned as "no_change" without calling the model.
_CHANGE_THRESHOLD = 0.08

DATABASE_DIR  = BASE_DIR / "database"
DATABASE_PATH = DATABASE_DIR / "smart_bin.db"
SCHEMA_PATH   = DATABASE_DIR / "schema.sql"


def get_db_connection():
    connection = sqlite3.connect(DATABASE_PATH)
    connection.row_factory = sqlite3.Row
    return connection


def initialise_database():
    DATABASE_DIR.mkdir(exist_ok=True)
    with get_db_connection() as connection:
        with open(SCHEMA_PATH, "r", encoding="utf-8") as schema_file:
            connection.executescript(schema_file.read())


def _classify_with_deepseek(jpeg_bytes):
    image_b64 = base64.standard_b64encode(jpeg_bytes).decode("utf-8")
    response = _deepseek_client.chat.completions.create(
        model=_DEEPSEEK_MODEL,
        messages=[{
            "role": "user",
            "content": [
                {
                    "type": "image_url",
                    "image_url": {"url": f"data:image/jpeg;base64,{image_b64}"}
                },
                {
                    "type": "text",
                    "text": (
                        "Classify the waste item in this image. "
                        "Reply with one word only — no punctuation, no explanation:\n"
                        "organic     — food, fruit, vegetables, plant matter, coffee grounds\n"
                        "recyclable  — plastic bottles, cans, glass, paper, cardboard, metal\n"
                        "general     — everything else (wrappers, tissues, non-recyclable items)\n"
                        "no_change   — if no waste item is visible\n"
                    )
                }
            ]
        }],
        max_tokens=10,
    )
    label = response.choices[0].message.content.strip().lower()
    return label if label in {"organic", "recyclable", "general", "no_change"} else "general"


def _classify_with_groq(jpeg_bytes):
    image_b64 = base64.standard_b64encode(jpeg_bytes).decode("utf-8")
    last_err = None
    for client in _groq_clients:
        try:
            response = client.chat.completions.create(
                model=_GROQ_MODEL,
                messages=[
                    {
                        "role": "system",
                        "content": (
                            "You are a waste classifier. Reply with exactly one word: "
                            "organic (food/fruit/vegetables/plants), "
                            "recyclable (plastic/glass/metal/paper/cardboard), "
                            "general (everything else), "
                            "no_change (nothing visible). "
                            "No punctuation, no explanation."
                        )
                    },
                    {
                        "role": "user",
                        "content": [
                            {
                                "type": "image_url",
                                "image_url": {"url": f"data:image/jpeg;base64,{image_b64}"}
                            },
                            {
                                "type": "text",
                                "text": "Classify this waste item."
                            }
                        ]
                    }
                ],
                max_tokens=5,
                temperature=0.0,
            )
            label = response.choices[0].message.content.strip().lower().split()[0].rstrip(".,")
            return label if label in {"organic", "recyclable", "general", "no_change"} else "general"
        except Exception as e:
            print(f"[Groq] {client.api_key[:20]}... failed: {e}")
            last_err = e
    raise last_err


def _classify_with_tflite(frame_rgb_float):
    arr = np.expand_dims(frame_rgb_float, axis=0)
    inp = _input_details[0]
    if inp["dtype"] == np.int8:
        scale, zero_point = inp["quantization"]
        arr = np.clip(np.round(arr / scale + zero_point), -128, 127).astype(np.int8)
    with _lock:
        _interpreter.set_tensor(inp["index"], arr)
        _interpreter.invoke()
        out = _interpreter.get_tensor(_output_details[0]["index"])[0].copy()
    if _output_details[0]["dtype"] == np.int8:
        scale, zero_point = _output_details[0]["quantization"]
        out = (out.astype(np.float32) - zero_point) * scale
    label      = _LABELS[int(np.argmax(out))]
    confidence = float(np.max(out))
    scores     = {_LABELS[i]: round(float(out[i]), 4) for i in range(len(_LABELS))}
    return label, confidence, scores


@app.route("/")
def dashboard():
    return render_template("dashboard.html")


@app.route("/api/ingest", methods=["POST"])
def ingest_telemetry():
    payload = request.get_json(silent=True)

    if not payload:
        return jsonify({"error": "Invalid or missing JSON payload"}), 400

    required_fields = ["bin_id", "fill_pct", "lid_state", "accepted_type", "result"]
    missing_fields  = [f for f in required_fields if f not in payload]

    if missing_fields:
        return jsonify({"error": "Missing required fields", "missing_fields": missing_fields}), 400

    with get_db_connection() as connection:
        config = connection.execute(
            "SELECT bin_accepts FROM bin_config WHERE id = 1"
        ).fetchone()
        bin_accepts = config["bin_accepts"] if config else "any"

        connection.execute(
            """
            INSERT INTO readings (
                bin_id, fill_pct, lid_state, detected_waste,
                accepted_type, result, door_count, rejected_count, alert
            ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)
            """,
            (
                payload["bin_id"],
                payload["fill_pct"],
                payload["lid_state"],
                payload.get("detected_waste"),
                payload["accepted_type"],
                payload["result"],
                payload.get("door_count", 0),
                payload.get("rejected_count", 0),
                payload.get("alert", "normal"),
            ),
        )

    return jsonify({"message": "Telemetry received", "bin_accepts": bin_accepts}), 201


@app.route("/api/data", methods=["GET"])
def get_dashboard_data():
    with get_db_connection() as connection:
        readings = connection.execute(
            """
            SELECT id, ts, bin_id, fill_pct, lid_state, detected_waste,
                   accepted_type, result, door_count, rejected_count, alert
            FROM readings
            ORDER BY ts DESC
            LIMIT 100
            """
        ).fetchall()
        config = connection.execute(
            "SELECT bin_accepts FROM bin_config WHERE id = 1"
        ).fetchone()

    return jsonify({
        "config":   {"bin_accepts": config["bin_accepts"] if config else "any"},
        "readings": [dict(row) for row in readings]
    })


@app.route("/api/config", methods=["GET", "POST"])
def manage_bin_config():
    valid_types = {"organic", "recyclable", "general", "any"}

    if request.method == "GET":
        with get_db_connection() as connection:
            config = connection.execute(
                "SELECT bin_accepts, updated_at FROM bin_config WHERE id = 1"
            ).fetchone()
        return jsonify({
            "bin_accepts": config["bin_accepts"] if config else "any",
            "updated_at":  config["updated_at"]  if config else None
        })

    payload = request.get_json(silent=True)
    if not payload or "bin_accepts" not in payload:
        return jsonify({"error": "bin_accepts is required"}), 400

    bin_accepts = payload["bin_accepts"].lower()
    if bin_accepts not in valid_types:
        return jsonify({"error": "Invalid bin_accepts value", "valid_types": sorted(valid_types)}), 400

    with get_db_connection() as connection:
        connection.execute(
            "UPDATE bin_config SET bin_accepts = ?, updated_at = CURRENT_TIMESTAMP WHERE id = 1",
            (bin_accepts,),
        )

    return jsonify({"message": "Bin configuration updated", "bin_accepts": bin_accepts})


@app.route("/api/classify", methods=["POST"])
def classify_image():
    global _last_frame

    jpeg_bytes = request.data
    if not jpeg_bytes:
        return jsonify({"error": "No image data received"}), 400

    try:
        img        = Image.open(io.BytesIO(jpeg_bytes)).convert("RGB").resize((96, 96))
        frame      = np.array(img, dtype=np.float32) / 255.0
        frame_gray = np.mean(frame, axis=2)

        with get_db_connection() as connection:
            config = connection.execute(
                "SELECT bin_accepts FROM bin_config WHERE id = 1"
            ).fetchone()
        bin_accepts = config["bin_accepts"] if config else "any"

        # Change detection — skip classification if the scene hasn't changed.
        diff    = None
        changed = True
        with _lock:
            if _last_frame is not None:
                diff = round(float(np.mean(np.abs(frame_gray - _last_frame))), 4)
                if diff < _CHANGE_THRESHOLD:
                    changed = False
            if changed:
                _last_frame = frame_gray.copy()

        if not changed:
            return jsonify({"label": "no_change", "diff": diff})

        # Store JPEG for dashboard preview.
        with _image_lock:
            _last_jpeg = jpeg_bytes

        # Classify with Groq (primary), TFLite fallback.
        if _groq_clients:
            label      = _classify_with_groq(jpeg_bytes)
            confidence = 1.0
            classifier = "groq"
        else:
            label, confidence, _ = _classify_with_tflite(frame)
            classifier = "tflite"

        ts = datetime.utcnow().strftime("%Y-%m-%d %H:%M:%S")
        with _image_lock:
            _last_result.update({
                "label":      label,
                "confidence": round(confidence, 4),
                "ts":         ts,
                "classifier": classifier,
            })

        return jsonify({
            "label":       label,
            "confidence":  round(confidence, 4),
            "diff":        diff,
            "bin_accepts": bin_accepts,
            "classifier":  classifier,
        })

    except Exception as e:
        print(f"[classify error] {e}")
        return jsonify({"error": str(e)}), 500


@app.route("/api/frame", methods=["POST"])
def receive_frame():
    """Stores a preview JPEG from the ESP32 without running classification."""
    global _last_jpeg
    jpeg = request.data
    if jpeg:
        with _image_lock:
            _last_jpeg = jpeg
    return "", 204


def _mjpeg_frames():
    """Generator that pushes the latest JPEG frame to the browser as MJPEG."""
    last_sent = None
    while True:
        with _image_lock:
            frame = _last_jpeg
        if frame is not None and frame is not last_sent:
            last_sent = frame
            yield (
                b"--frame\r\n"
                b"Content-Type: image/jpeg\r\n\r\n" +
                frame +
                b"\r\n"
            )
        time.sleep(0.05)   # check for new frames at up to 20 fps


@app.route("/api/stream")
def mjpeg_stream():
    """Live MJPEG feed — point an <img> tag here."""
    return Response(
        _mjpeg_frames(),
        mimetype="multipart/x-mixed-replace; boundary=frame",
        headers={"Cache-Control": "no-store"},
    )


@app.route("/api/last_image")
def last_image():
    with _image_lock:
        data = _last_jpeg
    if data is None:
        return "", 204
    return Response(data, mimetype="image/jpeg",
                    headers={"Cache-Control": "no-store, no-cache"})


@app.route("/api/last_result")
def last_result_endpoint():
    with _image_lock:
        result = dict(_last_result)
    return jsonify(result)


if __name__ == "__main__":
    classifier = "Groq" if _groq_clients else "TFLite"
    print(f"Classifier: {classifier}")
    initialise_database()
    # host="0.0.0.0" makes Flask reachable from the ESP32 on the same network.
    # Timestamps stored in UTC; dashboard displays in Perth time (AWST, UTC+8).
    app.run(debug=True, use_reloader=False, host="0.0.0.0", port=8000)
