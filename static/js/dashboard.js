let fillChart;
let wasteChart;

async function loadDashboard() {

    const res = await fetch("/api/data");
    const data = await res.json();

    const readings = data.readings;

    if (!readings.length) {
        showOfflineBanner();
        setSystemStatus(false);
        return;
    }

    const latestTime = new Date(readings[0].ts.replace(" ", "T") + "Z");
    const now = new Date();
    const diffSeconds = (now - latestTime) / 1000;

    if (diffSeconds > 10) {
        showOfflineBanner();
        setSystemStatus(false);
    } else {
        removeOfflineBanner();
        setSystemStatus(true);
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

    try {
        const response = await fetch("/api/config", {
            method: "POST",
            headers: {
                "Content-Type": "application/json"
            },
            body: JSON.stringify({
                bin_accepts: value
            })
        });

        if (!response.ok) {
            throw new Error("Failed to update bin type");
        }

        showToast("Bin type updated successfully", "success");

        loadDashboard();

    } catch (error) {
        showToast("Unable to update bin type", "error");
    }
}

function setSystemStatus(isOnline) {

    const statusEl = document.getElementById("systemStatus");

    if (isOnline) {
        statusEl.innerText = "System Online";
        statusEl.classList.add("online");
        statusEl.classList.remove("offline");
    } else {
        statusEl.innerText = "System Offline";
        statusEl.classList.add("offline");
        statusEl.classList.remove("online");
    }
}

function showOfflineBanner() {

    let banner = document.getElementById("offlineBanner");

    if (!banner) {
        banner = document.createElement("div");

        banner.id = "offlineBanner";
        banner.className = "offline-banner";
        banner.innerText = "⚠ Sensor Offline";

        document.querySelector(".layout").prepend(banner);
    }
}

function removeOfflineBanner() {

    const banner = document.getElementById("offlineBanner");

    if (banner) {
        banner.remove();
    }
}

function initialiseTheme() {

    const savedTheme = localStorage.getItem("theme");
    const toggle = document.getElementById("themeToggle");
    const sun = document.getElementById("sunIcon");
    const moon = document.getElementById("moonIcon");

    function updateIcons(isDark) {
        if (isDark) {
            sun.classList.add("hidden");
            moon.classList.remove("hidden");
        } else {
            sun.classList.remove("hidden");
            moon.classList.add("hidden");
        }
    }

    if (savedTheme === "dark") {
        document.body.classList.add("dark");
        updateIcons(true);
    } else {
        updateIcons(false);
    }

    toggle.addEventListener("click", () => {

        document.body.classList.toggle("dark");

        const isDark = document.body.classList.contains("dark");

        localStorage.setItem("theme", isDark ? "dark" : "light");

        updateIcons(isDark);
    });
}

function showToast(message, type = "success") {

    const existingToast = document.getElementById("toast");

    if (existingToast) {
        existingToast.remove();
    }

    const toast = document.createElement("div");

    toast.id = "toast";
    toast.className = `toast ${type}`;
    toast.innerText = message;

    document.body.appendChild(toast);

    setTimeout(() => {
        toast.remove();
    }, 3000);
}

initialiseTheme();
loadDashboard();
setInterval(loadDashboard, 5000);