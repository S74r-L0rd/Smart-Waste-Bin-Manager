let fillChart;
let wasteChart;

// SQLite stores timestamps as UTC. Append "Z" so the browser treats them as
// UTC, then display in Perth time (AWST, UTC+8, no daylight saving).
function formatTimestamp(ts) {
    const utcDate = new Date(ts.replace(" ", "T") + "Z");
    return new Intl.DateTimeFormat("en-AU", {
        timeZone: "Australia/Perth",
        year:     "numeric",
        month:    "2-digit",
        day:      "2-digit",
        hour:     "2-digit",
        minute:   "2-digit",
        second:   "2-digit"
    }).format(utcDate);
}

function formatShortTime(ts) {
    const utcDate = new Date(ts.replace(" ", "T") + "Z");
    return new Intl.DateTimeFormat("en-AU", {
        timeZone: "Australia/Perth",
        hour:   "2-digit",
        minute: "2-digit",
        second: "2-digit"
    }).format(utcDate);
}

// ── Camera feed ──────────────────────────────────────────────────────────────

async function updateCamera() {
    try {
        const res = await fetch("/api/last_result");
        if (!res.ok) return;
        const data = await res.json();

        // The <img src="/api/stream"> is a live MJPEG feed — no src update needed here.
        // Just update the classification badge and timestamp.
        const badge = document.getElementById("classLabel");
        if (!data.label) {
            badge.textContent = "Classifying…";
            badge.className   = "class-badge pending";
        } else if (data.label === "no_change") {
            badge.textContent = "No change";
            badge.className   = "class-badge no_change";
        } else {
            badge.textContent = data.label;
            badge.className   = "class-badge " + data.label;
        }

        const meta = document.getElementById("classMeta");
        meta.textContent = data.ts ? "Scanned " + formatTimestamp(data.ts) : "No scan yet";

    } catch (_) {}
}

// ── Main dashboard data ──────────────────────────────────────────────────────

async function loadDashboard() {
    try {
        const res  = await fetch("/api/data");
        const data = await res.json();
        const readings = data.readings;

        if (!readings.length) {
            showOfflineBanner();
            setSystemStatus(false);
            return;
        }

        // Online/offline check: ESP32 sends every 1 s; 15 s grace period.
        const latestTime  = new Date(readings[0].ts.replace(" ", "T") + "Z");
        const diffSeconds = (new Date() - latestTime) / 1000;
        if (diffSeconds > 15) {
            showOfflineBanner();
            setSystemStatus(false);
        } else {
            removeOfflineBanner();
            setSystemStatus(true);
        }

        const latest = readings[0];

        // Fill level.
        const fill = latest.fill_pct;
        const fillEl = document.getElementById("fillValue");
        fillEl.textContent = fill + "%";
        fillEl.style.color = fill >= 90 ? "var(--danger)" : fill >= 75 ? "var(--warn)" : "";

        const bar = document.getElementById("fillBar");
        bar.style.width      = fill + "%";
        bar.style.background = fill >= 90 ? "var(--danger)" : fill >= 75 ? "var(--warn)" : "var(--success)";

        // Lid status.
        const lidEl = document.getElementById("lidValue");
        lidEl.textContent = latest.lid_state === "open" ? "Open" : "Closed";
        lidEl.style.color = latest.lid_state === "open" ? "var(--success)" : "";

        // Accepted type — use the server config (immediately reflects a Save click).
        document.getElementById("binType").textContent =
            (data.config.bin_accepts || "any").toUpperCase();

        // Door opens and rejected count.
        document.getElementById("doorCount").textContent  = latest.door_count;
        document.getElementById("rejectCount").textContent = latest.rejected_count;

        // Sync config dropdown to current setting.
        const select = document.getElementById("binConfig");
        const current = data.config.bin_accepts || "any";
        if (select.value !== current) select.value = current;

        renderEvents(readings.slice(0, 10));
        renderCharts(readings);

    } catch (_) {
        setSystemStatus(false);
    }
}

// ── Events table ─────────────────────────────────────────────────────────────

function renderEvents(events) {
    const tbody = document.getElementById("eventsTable");
    tbody.innerHTML = events.map(e => `
        <tr>
            <td>${formatShortTime(e.ts)}</td>
            <td>${e.detected_waste || "—"}</td>
            <td><span class="badge ${e.result}">${e.result}</span></td>
        </tr>
    `).join("");
}

// ── Charts ───────────────────────────────────────────────────────────────────

const WASTE_COLORS = {
    organic:    "#16a34a",   // green
    recyclable: "#ca8a04",   // yellow
    general:    "#dc2626",   // red
};

function renderCharts(readings) {
    const latest10 = readings.slice(0, 20).reverse();

    // Fill trend.
    if (fillChart) fillChart.destroy();
    fillChart = new Chart(document.getElementById("fillChart"), {
        type: "line",
        data: {
            labels:   latest10.map(r => formatShortTime(r.ts)),
            datasets: [{
                label:           "Fill %",
                data:            latest10.map(r => r.fill_pct),
                borderColor:     "#3b82f6",
                backgroundColor: "rgba(59,130,246,0.1)",
                borderWidth:     2,
                tension:         0.4,
                fill:            true,
                pointRadius:     3,
            }]
        },
        options: {
            responsive: true,
            maintainAspectRatio: false,
            plugins: { legend: { display: false } },
            scales: {
                y: { min: 0, max: 100, ticks: { callback: v => v + "%" } },
                x: { ticks: { maxTicksLimit: 6 } }
            }
        }
    });

    // Waste distribution pie.
    const counts = { organic: 0, recyclable: 0, general: 0 };
    readings.forEach(r => {
        if (counts[r.detected_waste] !== undefined) counts[r.detected_waste]++;
    });

    if (wasteChart) wasteChart.destroy();
    wasteChart = new Chart(document.getElementById("wasteChart"), {
        type: "doughnut",
        data: {
            labels:   Object.keys(counts),
            datasets: [{
                data:            Object.values(counts),
                backgroundColor: Object.keys(counts).map(k => WASTE_COLORS[k]),
                borderWidth:     2,
            }]
        },
        options: {
            responsive: true,
            maintainAspectRatio: false,
            plugins: {
                legend: { position: "bottom" }
            }
        }
    });
}

// ── Config ───────────────────────────────────────────────────────────────────

async function updateConfig() {
    const value = document.getElementById("binConfig").value;
    try {
        const res = await fetch("/api/config", {
            method:  "POST",
            headers: { "Content-Type": "application/json" },
            body:    JSON.stringify({ bin_accepts: value })
        });
        if (!res.ok) throw new Error();
        showToast("Bin type updated", "success");
        loadDashboard();
    } catch (_) {
        showToast("Could not update bin type", "error");
    }
}

// ── Status helpers ────────────────────────────────────────────────────────────

function setSystemStatus(isOnline) {
    const el = document.getElementById("systemStatus");
    el.textContent = isOnline ? "System Online" : "System Offline";
    el.className   = "status-pill " + (isOnline ? "online" : "offline");
}

function showOfflineBanner() {
    if (document.getElementById("offlineBanner")) return;
    const banner = document.createElement("div");
    banner.id        = "offlineBanner";
    banner.className = "offline-banner";
    banner.textContent = "⚠ Sensor offline — no data in the last 15 seconds";
    document.querySelector(".layout").prepend(banner);
}

function removeOfflineBanner() {
    document.getElementById("offlineBanner")?.remove();
}

// ── Toast ─────────────────────────────────────────────────────────────────────

function showToast(message, type = "success") {
    document.getElementById("toast")?.remove();
    const toast      = document.createElement("div");
    toast.id         = "toast";
    toast.className  = `toast ${type}`;
    toast.textContent = message;
    document.body.appendChild(toast);
    setTimeout(() => toast.remove(), 3000);
}

// ── Theme ─────────────────────────────────────────────────────────────────────

function initialiseTheme() {
    const toggle = document.getElementById("themeToggle");
    const sun    = document.getElementById("sunIcon");
    const moon   = document.getElementById("moonIcon");

    function apply(isDark) {
        document.body.classList.toggle("dark", isDark);
        sun.classList.toggle("hidden", isDark);
        moon.classList.toggle("hidden", !isDark);
    }

    apply(localStorage.getItem("theme") === "dark");

    toggle.addEventListener("click", () => {
        const isDark = !document.body.classList.contains("dark");
        apply(isDark);
        localStorage.setItem("theme", isDark ? "dark" : "light");
    });
}

// ── Boot ──────────────────────────────────────────────────────────────────────

initialiseTheme();
loadDashboard();
updateCamera();

setInterval(loadDashboard, 5000);
setInterval(updateCamera, 500);
