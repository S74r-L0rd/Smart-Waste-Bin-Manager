let fillChart;
let wasteChart;

async function loadDashboard() {

    const res = await fetch("/api/data");
    const data = await res.json();

    const readings = data.readings;

    if (!readings.length) {
        showOfflineBanner();
        return;
    }

    const latestTime = new Date(readings[0].ts.replace(" ", "T") + "Z");
    const now = new Date();
    const diffSeconds = (now - latestTime) / 1000;
    const statusEl = document.getElementById("systemStatus");

    if (diffSeconds > 10) {
        showOfflineBanner();
        statusEl.innerText = "System Offline";
        statusEl.style.background = "#ef8181";
    } else {
        removeOfflineBanner();
        statusEl.innerText = "System Online";
        statusEl.style.background = "#26df67";
    }

    document.getElementById("fillValue").innerText =
        readings[0].fill_pct + "%";

    const fill = readings[0].fill_pct;

    if (fill >= 90) {
        document.getElementById("fillValue").style.color = "red";
    } else if (fill >= 75) {
        document.getElementById("fillValue").style.color = "orange";
    } else {
        document.getElementById("fillValue").style.color = "";
    }

    document.getElementById("binType").innerText =
        data.config.bin_accepts;

    document.getElementById("rejectCount").innerText =
        readings[0].rejected_count;

    renderEvents(readings.slice(0, 8));
    renderCharts(readings);
}

function renderEvents(events) {

    const table = document.getElementById("eventsTable");

    table.innerHTML = "";

    events.forEach(e => {
        table.innerHTML += `
<tr>
<td>${e.ts}</td>
<td>${e.detected_waste || '-'}</td>
<td>
<span class="badge ${e.result}">
${e.result}
</span>
</td>
</tr>
`;
    });
}

function renderCharts(readings) {

    const latestReadings = readings.slice(0, 10).reverse();

    const fillLabels = latestReadings.map(r => r.ts);
    const fillValues = latestReadings.map(r => r.fill_pct);

    if (fillChart) {
        fillChart.destroy();
    }

    fillChart = new Chart(
        document.getElementById("fillChart"),
        {
            type: "line",
            data: {
                labels: fillLabels,
                datasets: [{
                    label: "Fill Level %",
                    data: fillValues
                }]
            }
        }
    );

    let counts = {
        organic: 0,
        recyclable: 0,
        general: 0
    };

    readings.forEach(r => {
        if (counts[r.detected_waste] !== undefined) {
            counts[r.detected_waste]++;
        }
    });

    if (wasteChart) {
        wasteChart.destroy();
    }

    wasteChart = new Chart(
        document.getElementById("wasteChart"),
        {
            type: "pie",
            data: {
                labels: Object.keys(counts),
                datasets: [{
                    data: Object.values(counts)
                }]
            }
        }
    );
}

async function updateConfig() {

    const value = document.getElementById("binConfig").value;

    await fetch("/api/config", {
        method: "POST",
        headers: {
            "Content-Type": "application/json"
        },
        body: JSON.stringify({
            bin_accepts: value
        })
    });

    alert("Bin type updated!");

    loadDashboard();
}

function showOfflineBanner() {

    let banner = document.getElementById("offlineBanner");

    if (!banner) {
        banner = document.createElement("div");

        banner.id = "offlineBanner";
        banner.innerText = "⚠ Sensor Offline";

        banner.style.background = "#fee2e2";
        banner.style.padding = "12px";
        banner.style.marginBottom = "20px";
        banner.style.borderRadius = "10px";
        banner.style.fontWeight = "600";

        document.querySelector(".layout").prepend(banner);
    }
}

function removeOfflineBanner() {

    const banner = document.getElementById("offlineBanner");

    if (banner) {
        banner.remove();
    }
}

loadDashboard();
setInterval(loadDashboard, 5000);