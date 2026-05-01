import requests
import random
import time

URL = "http://localhost:8000/api/ingest"

waste_types = ["organic", "recyclable", "general"]

while True:
    payload = {
        "bin_id": "BIN_001",
        "fill_pct": random.randint(10, 95),
        "lid_state": random.choice(["open", "closed"]),
        "detected_waste": random.choice(waste_types),
        "accepted_type": "recyclable",
        "result": random.choice(["accepted", "rejected"]),
        "door_count": random.randint(1, 50),
        "rejected_count": random.randint(0, 10),
        "alert": random.choice(["normal", "FULL"])
    }

    try:
        response = requests.post(URL, json=payload)

        print("Status code:", response.status_code)
        print("Response text:", response.text)

        if response.headers.get("Content-Type", "").startswith("application/json"):
            print("Response JSON:", response.json())

        print("Sent:", payload)
        print("-" * 50)

    except Exception as e:
        print("Error:", e)

    time.sleep(2)