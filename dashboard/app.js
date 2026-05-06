const state = {
  apiBaseUrl: "http://127.0.0.1:9100",
  nodes: [],
  shards: [],
  rebalancePlan: null,
  logs: [],
  shardSort: "size"
};

function $(id) {
  return document.getElementById(id);
}

function escapeHtml(value) {
  return String(value ?? "")
    .replaceAll("&", "&amp;")
    .replaceAll("<", "&lt;")
    .replaceAll(">", "&gt;")
    .replaceAll('"', "&quot;")
    .replaceAll("'", "&#039;");
}

function formatNumber(value) {
  const number = Number(value || 0);
  return Number.isFinite(number) ? number.toLocaleString() : "0";
}

function formatBytes(value) {
  const bytes = Number(value || 0);
  if (!Number.isFinite(bytes) || bytes <= 0) return "0 B";
  const units = ["B", "KB", "MB", "GB", "TB"];
  let current = bytes;
  let unit = 0;
  while (current >= 1024 && unit < units.length - 1) {
    current /= 1024;
    unit += 1;
  }
  return `${current.toFixed(unit === 0 ? 0 : 1)} ${units[unit]}`;
}

function setApiBaseUrl() {
  state.apiBaseUrl = $("apiBaseUrl").value.trim().replace(/\/+$/, "") || "http://127.0.0.1:9100";
  $("apiBaseUrl").value = state.apiBaseUrl;
}

function addLog(type, message) {
  const now = new Date();
  const timestamp = now.toLocaleTimeString();
  state.logs.unshift({ type, message, timestamp });
  state.logs = state.logs.slice(0, 250);
  renderLogs();
}

async function apiFetch(path, options = {}) {
  setApiBaseUrl();
  const url = `${state.apiBaseUrl}${path}`;
  let response;

  try {
    response = await fetch(url, {
      headers: {
        "Content-Type": "application/json",
        ...(options.headers || {})
      },
      ...options
    });
  } catch (error) {
    throw new Error("Unable to connect to CedarDB coordinator HTTP API.");
  }

  let data = null;
  try {
    data = await response.json();
  } catch (error) {
    throw new Error(`Invalid JSON response from ${path}`);
  }

  if (!response.ok) {
    const message = data?.error || `HTTP ${response.status}`;
    throw new Error(message);
  }

  return data;
}

async function loadHealth() {
  const badge = $("healthBadge");
  try {
    const health = await apiFetch("/api/health");
    badge.textContent = health?.status === "ok" ? "Connected" : "Unknown";
    badge.className = `status-badge ${health?.status === "ok" ? "ok" : "muted"}`;
    addLog("info", "Health check succeeded");
  } catch (error) {
    badge.textContent = "API unreachable";
    badge.className = "status-badge fail";
    addLog("error", error.message);
  }
}

async function loadClusterStatus() {
  try {
    const data = await apiFetch("/api/cluster/status");
    state.nodes = Array.isArray(data.nodes) ? data.nodes : [];
    renderOverview();
    addLog("info", "Loaded cluster status successfully");
  } catch (error) {
    state.nodes = [];
    renderOverview();
    addLog("error", `Cluster status failed: ${error.message}`);
  }
}

async function loadClusterShards() {
  try {
    const data = await apiFetch("/api/cluster/shards");
    state.shards = Array.isArray(data.shards) ? data.shards : [];
    renderShards();
    addLog("info", "Loaded shard metrics successfully");
  } catch (error) {
    state.shards = [];
    renderShards();
    addLog("error", `Shard metrics failed: ${error.message}`);
  }
}

async function loadRebalancePlan() {
  try {
    state.rebalancePlan = await apiFetch("/api/rebalance/plan");
    renderRebalance();
    addLog("info", "Generated rebalance plan successfully");
  } catch (error) {
    state.rebalancePlan = null;
    renderRebalance();
    addLog("error", `Rebalance plan failed: ${error.message}`);
  }
}

async function refreshAll() {
  await loadHealth();
  await Promise.all([loadClusterStatus(), loadClusterShards(), loadRebalancePlan()]);
}

function summaryCard(label, value) {
  return `<article class="summary-card"><div class="label">${escapeHtml(label)}</div><div class="value">${escapeHtml(value)}</div></article>`;
}

function renderOverview() {
  const nodes = state.nodes;
  const totals = nodes.reduce((acc, node) => {
    acc.nodes += 1;
    acc.healthy += node.healthy ? 1 : 0;
    acc.keys += Number(node.keys || 0);
    acc.size += Number(node.size_bytes || 0);
    acc.reads += Number(node.read_ops || 0);
    acc.writes += Number(node.write_ops || 0);
    acc.deletes += Number(node.delete_ops || 0);
    return acc;
  }, { nodes: 0, healthy: 0, keys: 0, size: 0, reads: 0, writes: 0, deletes: 0 });

  $("summaryCards").innerHTML = [
    summaryCard("Total nodes", formatNumber(totals.nodes)),
    summaryCard("Healthy nodes", formatNumber(totals.healthy)),
    summaryCard("Total keys", formatNumber(totals.keys)),
    summaryCard("Total size", formatBytes(totals.size)),
    summaryCard("Reads", formatNumber(totals.reads)),
    summaryCard("Writes", formatNumber(totals.writes)),
    summaryCard("Deletes", formatNumber(totals.deletes))
  ].join("");

  if (nodes.length === 0) {
    $("nodeCards").innerHTML = `<div class="empty-state">No nodes loaded. Check that the coordinator HTTP API is running.</div>`;
    return;
  }

  $("nodeCards").innerHTML = nodes.map(node => `
    <article class="node-card">
      <header>
        <h3>${escapeHtml(node.node_id || "unknown")}</h3>
        <span class="badge ${node.healthy ? "ok" : "fail"}">${node.healthy ? "healthy" : "unhealthy"}</span>
      </header>
      <div class="metric-list">
        <div class="metric"><span class="label">Host</span><strong>${escapeHtml(node.host || "-")}:${escapeHtml(node.port ?? "-")}</strong></div>
        <div class="metric"><span class="label">Keys</span><strong>${formatNumber(node.keys)}</strong></div>
        <div class="metric"><span class="label">Size</span><strong>${formatBytes(node.size_bytes)}</strong></div>
        <div class="metric"><span class="label">Reads</span><strong>${formatNumber(node.read_ops)}</strong></div>
        <div class="metric"><span class="label">Writes</span><strong>${formatNumber(node.write_ops)}</strong></div>
        <div class="metric"><span class="label">Deletes</span><strong>${formatNumber(node.delete_ops)}</strong></div>
      </div>
    </article>
  `).join("");
}

function currentShardRows() {
  const filter = $("nodeFilter").value.trim().toLowerCase();
  const rows = state.shards.filter(shard => {
    if (!filter) return true;
    return String(shard.node_id || "").toLowerCase().includes(filter);
  });

  rows.sort((a, b) => {
    if (state.shardSort === "keys") {
      return Number(b.keys || 0) - Number(a.keys || 0);
    }
    return Number(b.size_bytes || 0) - Number(a.size_bytes || 0);
  });

  return rows;
}

function renderShardDistribution() {
  const groups = new Map();
  for (const shard of state.shards) {
    const nodeId = shard.node_id || "unknown";
    if (!groups.has(nodeId)) groups.set(nodeId, []);
    groups.get(nodeId).push(shard);
  }

  const maxCount = Math.max(1, ...Array.from(groups.values()).map(items => items.length));
  if (groups.size === 0) {
    $("shardDistribution").innerHTML = `<div class="empty-state">No shard metrics loaded.</div>`;
    return;
  }

  $("shardDistribution").innerHTML = Array.from(groups.entries()).map(([nodeId, shards]) => {
    const width = Math.round((shards.length / maxCount) * 100);
    const badges = shards
      .sort((a, b) => Number(a.shard_id || 0) - Number(b.shard_id || 0))
      .map(shard => `<span class="shard-badge">shard ${escapeHtml(shard.shard_id ?? "-")}</span>`)
      .join("");
    return `
      <div class="distribution-group">
        <strong>${escapeHtml(nodeId)}</strong>
        <div class="bar"><span style="--width: ${width}%"></span></div>
        <div class="shard-badges">${badges}</div>
      </div>
    `;
  }).join("");
}

function renderShards() {
  renderShardDistribution();
  const rows = currentShardRows();
  if (rows.length === 0) {
    $("shardsTableBody").innerHTML = `<tr><td colspan="8" class="empty-state">No shards match the current filter.</td></tr>`;
    return;
  }

  $("shardsTableBody").innerHTML = rows.map(shard => `
    <tr>
      <td>${escapeHtml(shard.node_id || "-")}</td>
      <td>${escapeHtml(shard.shard_id ?? "-")}</td>
      <td><span class="badge ${shard.owner ? "ok" : "muted"}">${shard.owner ? "true" : "false"}</span></td>
      <td>${formatNumber(shard.keys)}</td>
      <td>${formatNumber(shard.size_bytes)} <span class="label">(${formatBytes(shard.size_bytes)})</span></td>
      <td>${formatNumber(shard.read_ops)}</td>
      <td>${formatNumber(shard.write_ops)}</td>
      <td>${formatNumber(shard.delete_ops)}</td>
    </tr>
  `).join("");
}

function renderRebalance() {
  const plan = state.rebalancePlan || {};
  const migrations = Array.isArray(plan.migrations) ? plan.migrations : [];

  $("rebalanceSummary").innerHTML = [
    summaryCard("Current max node size", formatBytes(plan.current_max_node_size_bytes)),
    summaryCard("Target max node size", formatBytes(plan.target_max_node_size_bytes)),
    summaryCard("Total shards", formatNumber(plan.total_shards)),
    summaryCard("Total nodes", formatNumber(plan.total_nodes)),
    summaryCard("Total moved", formatBytes(plan.total_moved_bytes)),
    summaryCard("Balance improvement", `${formatNumber(plan.estimated_balance_improvement_percent)}%`)
  ].join("");

  $("rebalanceMessage").textContent = migrations.length === 0 ? "Cluster already balanced" : "";
  $("migrationsTableBody").innerHTML = migrations.length === 0
    ? `<tr><td colspan="5" class="empty-state">No migrations proposed.</td></tr>`
    : migrations.map(migration => `
      <tr>
        <td>${escapeHtml(migration.shard_id ?? "-")}</td>
        <td>${escapeHtml(migration.from || "-")}</td>
        <td>${escapeHtml(migration.to || "-")}</td>
        <td>${formatNumber(migration.size_bytes)} <span class="label">(${formatBytes(migration.size_bytes)})</span></td>
        <td>${formatNumber(migration.cost)}</td>
      </tr>
    `).join("");
}

async function applyRebalance() {
  if (!window.confirm("Apply the current rebalance plan? CedarDB will migrate shards one at a time.")) {
    return;
  }

  try {
    const result = await apiFetch("/api/rebalance/apply", { method: "POST", body: "{}" });
    $("applyResult").textContent = JSON.stringify(result, null, 2);
    addLog("info", `Rebalance apply ${result.status || "complete"}`);
    await Promise.all([loadClusterStatus(), loadClusterShards(), loadRebalancePlan()]);
  } catch (error) {
    $("applyResult").textContent = error.message;
    addLog("error", `Rebalance apply failed: ${error.message}`);
  }
}

function showKeyResult(result) {
  $("keyResult").textContent = JSON.stringify(result, null, 2);
}

async function putKey(event) {
  event.preventDefault();
  const key = $("putKey").value.trim();
  const value = $("putValue").value;
  if (!key || !value) {
    addLog("error", "PUT requires key and value");
    return;
  }

  try {
    const result = await apiFetch("/api/kv/put", {
      method: "POST",
      body: JSON.stringify({ key, value })
    });
    showKeyResult(result);
    addLog("info", `PUT ${key} -> ${result.status || "ok"} shard=${result.shard ?? "-"} node=${result.node || "-"}`);
    await Promise.all([loadClusterStatus(), loadClusterShards()]);
  } catch (error) {
    showKeyResult({ error: error.message });
    addLog("error", `PUT ${key} failed: ${error.message}`);
  }
}

async function getKey(event) {
  event.preventDefault();
  const key = $("getKey").value.trim();
  if (!key) {
    addLog("error", "GET requires a key");
    return;
  }

  try {
    const result = await apiFetch(`/api/kv/get?key=${encodeURIComponent(key)}`);
    showKeyResult(result);
    const suffix = result.found ? `value=${result.value}` : "not found";
    addLog("info", `GET ${key} -> ${suffix} shard=${result.shard ?? "-"} node=${result.node || "-"}`);
  } catch (error) {
    showKeyResult({ error: error.message });
    addLog("error", `GET ${key} failed: ${error.message}`);
  }
}

async function deleteKey(event) {
  event.preventDefault();
  const key = $("deleteKey").value.trim();
  if (!key) {
    addLog("error", "DELETE requires a key");
    return;
  }

  try {
    const result = await apiFetch("/api/kv/delete", {
      method: "POST",
      body: JSON.stringify({ key })
    });
    showKeyResult(result);
    addLog("info", `DELETE ${key} -> ${result.status || "ok"} shard=${result.shard ?? "-"} node=${result.node || "-"}`);
    await Promise.all([loadClusterStatus(), loadClusterShards()]);
  } catch (error) {
    showKeyResult({ error: error.message });
    addLog("error", `DELETE ${key} failed: ${error.message}`);
  }
}

function renderLogs() {
  const panel = $("logPanel");
  if (state.logs.length === 0) {
    panel.innerHTML = `<div class="log-line">No actions yet.</div>`;
    return;
  }

  panel.innerHTML = state.logs.map(log => (
    `<div class="log-line ${log.type === "error" ? "error" : ""}">[${escapeHtml(log.timestamp)}] ${escapeHtml(log.message)}</div>`
  )).join("");
}

function bindTabs() {
  document.querySelectorAll(".tab").forEach(button => {
    button.addEventListener("click", () => {
      document.querySelectorAll(".tab").forEach(tab => tab.classList.remove("active"));
      document.querySelectorAll(".panel").forEach(panel => panel.classList.remove("active"));
      button.classList.add("active");
      $(button.dataset.tab).classList.add("active");
    });
  });
}

function bindActions() {
  $("refreshButton").addEventListener("click", refreshAll);
  document.querySelector('[data-action="refresh-overview"]').addEventListener("click", loadClusterStatus);
  document.querySelector('[data-action="refresh-shards"]').addEventListener("click", loadClusterShards);
  $("generatePlanButton").addEventListener("click", loadRebalancePlan);
  $("applyRebalanceButton").addEventListener("click", applyRebalance);
  $("clearLogsButton").addEventListener("click", () => {
    state.logs = [];
    renderLogs();
  });
  $("nodeFilter").addEventListener("input", renderShards);
  $("clearShardFilter").addEventListener("click", () => {
    $("nodeFilter").value = "";
    renderShards();
  });
  document.querySelectorAll("[data-sort]").forEach(button => {
    button.addEventListener("click", () => {
      state.shardSort = button.dataset.sort;
      renderShards();
    });
  });
  $("putForm").addEventListener("submit", putKey);
  $("getForm").addEventListener("submit", getKey);
  $("deleteForm").addEventListener("submit", deleteKey);
}

function init() {
  bindTabs();
  bindActions();
  renderOverview();
  renderShards();
  renderRebalance();
  renderLogs();
  refreshAll();
}

document.addEventListener("DOMContentLoaded", init);
