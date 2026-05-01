let fillChart;
let wasteChart;

async function loadDashboard() {

    const res = await fetch("/api/data");
    const data = await res.json();

    const readings = data.readings;

    if (!readings.length) {
        return;
    }

    document.getElementById(
        "fillValue"
    ).innerText =
        readings[0].fill_pct + "%";

    document.getElementById(
        "binType"
    ).innerText =
        data.config.bin_accepts;

    document.getElementById(
        "rejectCount"
    ).innerText =
        readings[0].rejected_count;

    renderEvents(readings.slice(0, 8));
    renderCharts(readings);

}

function renderEvents(events) {

    const table =
        document.getElementById(
            "eventsTable"
        );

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

    const fillLabels =
        readings.slice(0, 10).map(r => r.ts);

    const fillValues =
        readings.slice(0, 10).map(
            r => r.fill_pct
        );

    new Chart(
        document.getElementById(
            "fillChart"
        ),
        {
            type: "line",
            data: {
                labels: fillLabels,
                datasets: [{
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
        if (counts[r.detected_waste] !==
            undefined) {
            counts[r.detected_waste]++;
        }
    });

    new Chart(
        document.getElementById(
            "wasteChart"
        ),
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

async function updateConfig(){

    const value =
        document.getElementById("binConfig").value;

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

loadDashboard();
setInterval(loadDashboard, 5000);