import sqlite3
from pathlib import Path

from flask import Flask, jsonify, render_template, request

app = Flask(__name__)

BASE_DIR = Path(__file__).resolve().parent
DATABASE_DIR = BASE_DIR / "database"
DATABASE_PATH = DATABASE_DIR / "smart_bin.db"
SCHEMA_PATH = DATABASE_DIR / "schema.sql"


def get_db_connection():
    connection = sqlite3.connect(DATABASE_PATH)
    connection.row_factory = sqlite3.Row
    return connection


def initialise_database():
    DATABASE_DIR.mkdir(exist_ok=True)

    with get_db_connection() as connection:
        with open(SCHEMA_PATH, "r", encoding="utf-8") as schema_file:
            connection.executescript(schema_file.read())


@app.route("/")
def dashboard():
    return render_template("dashboard.html")


@app.route("/api/ingest", methods=["POST"])
def ingest_telemetry():
    payload = request.get_json(silent=True)

    if not payload:
        return jsonify({"error": "Invalid or missing JSON payload"}), 400

    required_fields = [
        "bin_id",
        "fill_pct",
        "lid_state",
        "accepted_type",
        "result",
    ]

    missing_fields = [
        field for field in required_fields if field not in payload
    ]

    if missing_fields:
        return jsonify({
            "error": "Missing required fields",
            "missing_fields": missing_fields
        }), 400

    with get_db_connection() as connection:
        config = connection.execute(
            "SELECT bin_accepts FROM bin_config WHERE id = 1"
        ).fetchone()

        bin_accepts = config["bin_accepts"] if config else "any"

        connection.execute(
            """
            INSERT INTO readings (
                bin_id,
                fill_pct,
                lid_state,
                detected_waste,
                accepted_type,
                result,
                door_count,
                rejected_count,
                alert
            )
            VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)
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

    return jsonify({
        "message": "Telemetry received",
        "bin_accepts": bin_accepts
    }), 201

@app.route("/api/data", methods=["GET"])
def get_dashboard_data():
    with get_db_connection() as connection:
        readings = connection.execute(
            """
            SELECT
                id,
                ts,
                bin_id,
                fill_pct,
                lid_state,
                detected_waste,
                accepted_type,
                result,
                door_count,
                rejected_count,
                alert
            FROM readings
            ORDER BY ts DESC
            LIMIT 100
            """
        ).fetchall()

        config = connection.execute(
            "SELECT bin_accepts FROM bin_config WHERE id = 1"
        ).fetchone()

    return jsonify({
        "config": {
            "bin_accepts": config["bin_accepts"] if config else "any"
        },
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
            "updated_at": config["updated_at"] if config else None
        })

    payload = request.get_json(silent=True)

    if not payload or "bin_accepts" not in payload:
        return jsonify({"error": "bin_accepts is required"}), 400

    bin_accepts = payload["bin_accepts"].lower()

    if bin_accepts not in valid_types:
        return jsonify({
            "error": "Invalid bin_accepts value",
            "valid_types": sorted(valid_types)
        }), 400

    with get_db_connection() as connection:
        connection.execute(
            """
            UPDATE bin_config
            SET bin_accepts = ?,
                updated_at = CURRENT_TIMESTAMP
            WHERE id = 1
            """,
            (bin_accepts,),
        )

    return jsonify({
        "message": "Bin configuration updated",
        "bin_accepts": bin_accepts
    })

if __name__ == "__main__":
    initialise_database()
    app.run(debug=True, host="0.0.0.0", port=8000)