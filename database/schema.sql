CREATE TABLE IF NOT EXISTS readings (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    ts DATETIME DEFAULT CURRENT_TIMESTAMP,
    bin_id TEXT NOT NULL,
    fill_pct REAL NOT NULL,
    lid_state TEXT NOT NULL,
    detected_waste TEXT,
    accepted_type TEXT NOT NULL,
    result TEXT NOT NULL,
    door_count INTEGER DEFAULT 0,
    rejected_count INTEGER DEFAULT 0,
    alert TEXT DEFAULT 'normal'
);

CREATE TABLE IF NOT EXISTS bin_config (
    id INTEGER PRIMARY KEY CHECK (id = 1),
    bin_accepts TEXT NOT NULL DEFAULT 'any',
    updated_at DATETIME DEFAULT CURRENT_TIMESTAMP
);

INSERT OR IGNORE INTO bin_config (id, bin_accepts)
VALUES (1, 'any');