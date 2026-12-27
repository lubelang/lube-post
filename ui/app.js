// ui/app.js - Complete Interactive Controller, WebSocket RPC, Sash Resizer, Multi-Protocol & Hot-Reload Engine
import { ICONS } from "./icons.js";
import {
  esc, tryPrettyJson, PM_PRE_SNIPPETS, PM_TEST_SNIPPETS,
  SAMPLE_CURL_IMPORT, SAMPLE_OPENAPI_IMPORT
} from "./helpers.js";
import {
  badgeForReq, renderSidebarContent, renderCenterTab,
  renderRightDrawer, renderConsoleDrawer, renderModal
} from "./views.js";

const appEl = document.getElementById("app");
const shieldEl = document.getElementById("drag-shield");

const state = {
  version: "0.1.0",
  prefs: { theme: "dark", layout: "vertical", timeoutMs: 30000, verifySsl: true },
  ws: {
    workspaces: [{ id: "ws_default", name: "My Workspace" }],
    activeWorkspaceId: "ws_default",
    collections: [],
    environments: [],
    activeEnvironmentId: "env_local_dev",
    globals: [],
    vault: [],
    history: [],
    cookies: []
  },
  mocks: [],
  rail: "collections",
  showSidebar: true,
  sidebarWidth: 282,
  reqSplitPct: 48,
  rightDrawer: false,
  rightWidth: 350,
  codegenLang: "lube",
  codegenText: "",
  showConsole: false,
  consoleHeight: 225,
  consoleLogs: [],
  expandedConsole: {},
  showTimingPopover: false,
  modal: null,
  importDraft: "",
  importStatus: "",
  quickSearch: "",
  searchableItems: [],
  filterText: "",
  collapsed: {},
  tabs: [],
  activeTabId: ""
};

let wsSock = null;
let nextRpcId = 1;
const pendingRpc = new Map();

function nowClock() {
  const d = new Date();
  return d.toTimeString().slice(0, 8);
}

function deepClone(x) {
  return JSON.parse(JSON.stringify(x));
}

function rpc(method, params = {}) {
  return new Promise((resolve) => {
    const id = nextRpcId++;
    if (wsSock && wsSock.readyState === WebSocket.OPEN) {
      pendingRpc.set(id, resolve);
      wsSock.send(JSON.stringify({ id, method, params }));
    } else {
      fetch("/__lpost/rpc", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ method, params })
      })
        .then((r) => r.json())
        .then(resolve)
        .catch((e) => resolve({ ok: false, error: String(e) }));
    }
  });
}

function findRequestInItems(items, reqId) {
  for (const it of items || []) {
    if (it.kind === "folder") {
      const f = findRequestInItems(it.items, reqId);
      if (f) return f;
    } else if (it.id === reqId) {
      return it;
    }
  }
  return null;
}

function updateRequestInItems(items, updatedReq) {
  for (let i = 0; i < (items || []).length; i++) {
    const it = items[i];
    if (it.kind === "folder") {
      if (updateRequestInItems(it.items, updatedReq)) return true;
    } else if (it.id === updatedReq.id) {
      items[i] = deepClone(updatedReq);
      return true;
    }
  }
  return false;
}

function deleteRequestInItems(items, reqId) {
  for (let i = (items || []).length - 1; i >= 0; i--) {
    const it = items[i];
    if (it.kind === "folder") {
      deleteRequestInItems(it.items, reqId);
    } else if (it.id === reqId) {
      items.splice(i, 1);
      return true;
    }
  }
  return false;
}

function flattenAllRequests() {
  const out = [];
  for (const col of state.ws.collections || []) {
    const walk = (items) => {
      for (const it of items || []) {
        if (it.kind === "folder") walk(it.items);
        else out.push({ colId: col.id, colName: col.name, req: it });
      }
    };
    walk(col.items);
  }
  return out;
}

function getActiveTab() {
  return state.tabs.find((t) => t.id === state.activeTabId) || state.tabs[0] || null;
}

function ensureInitialTabs() {
  if (state.tabs.length > 0) return;
  const all = flattenAllRequests();
  if (all.length > 0) {
    for (const item of all.slice(0, 3)) {
      state.tabs.push({
        id: "tab_" + item.req.id,
        kind: "request",
        collectionId: item.colId,
        req: deepClone(item.req),
        dirty: false,
        subTab: "params",
        scriptTab: "test",
        respTab: "body",
        respBodyMode: "pretty",
        response: null,
        loading: false
      });
    }
    state.activeTabId = state.tabs[0].id;
  } else {
    createNewProtocolTab("http");
  }
}

function openRequestById(colId, reqId) {
  const existing = state.tabs.find((t) => t.kind === "request" && t.req && t.req.id === reqId);
  if (existing) {
    state.activeTabId = existing.id;
    refreshCodegenIfOpen();
    render();
    return existing;
  }
  const col = (state.ws.collections || []).find((c) => c.id === colId) || state.ws.collections[0];
  const found = col ? findRequestInItems(col.items, reqId) : null;
  if (!found) return null;
  const tab = {
    id: "tab_" + found.id + "_" + Date.now(),
    kind: "request",
    collectionId: col.id,
    req: deepClone(found),
    dirty: false,
    subTab: found.protocol === "http" && found.body && found.body.mode === "raw" && found.body.raw ? "body" : "params",
    scriptTab: "test",
    grpcSub: "message",
    respTab: "body",
    respBodyMode: "pretty",
    response: null,
    loading: false,
    wsMessages: [],
    sseEvents: []
  };
  state.tabs.push(tab);
  state.activeTabId = tab.id;
  refreshCodegenIfOpen();
  render();
  return tab;
}

function createNewProtocolTab(protocol = "http") {
  const id = "req_" + Math.random().toString(36).slice(2, 9);
  const colId = (state.ws.collections[0] && state.ws.collections[0].id) || "";
  const defaults = {
    http: { name: "Untitled Request", method: "GET", url: "{{baseUrl}}/health" },
    graphql: {
      name: "New GraphQL Query",
      method: "POST",
      url: "{{baseUrl}}/graphql",
      body: { mode: "graphql", graphql: { query: "query {\n  users {\n    id\n    name\n    role\n  }\n}", variables: "{}" } }
    },
    websocket: { name: "New WebSocket Stream", method: "WS", url: "ws://127.0.0.1:19460/ws", wsDraft: '{\n  "action": "ping"\n}', savedMessages: [] },
    sse: { name: "New SSE Stream", method: "SSE", url: "{{baseUrl}}/sse" },
    grpc: {
      name: "New gRPC Invocation",
      method: "GRPC",
      url: "{{baseUrl}}",
      grpc: {
        service: "lpost.v1.UserService",
        method: "GetUser",
        proto: 'syntax = "proto3";\npackage lpost.v1;\nservice UserService {\n  rpc GetUser (GetUserRequest) returns (UserResponse);\n}\nmessage GetUserRequest { int32 id = 1; }',
        metadata: [],
        message: '{\n  "id": 1\n}'
      }
    }
  };
  const d = defaults[protocol] || defaults.http;
  const req = Object.assign({
    id,
    kind: "request",
    protocol,
    params: [],
    pathVars: [],
    auth: { type: "noauth" },
    headers: [],
    body: { mode: "none", raw: "", rawLang: "json", urlencoded: [], formdata: [], binaryFile: "", graphql: { query: "", variables: "{}" } },
    preRequestScript: "",
    testScript: "",
    settings: { httpVersion: "auto", verifySsl: true, followRedirects: true, maxRedirects: 10 },
    examples: []
  }, d);

  const tab = {
    id: "tab_" + id,
    kind: "request",
    collectionId: colId,
    req,
    dirty: true,
    subTab: "params",
    scriptTab: "test",
    grpcSub: "message",
    respTab: "body",
    respBodyMode: "pretty",
    response: null,
    loading: false,
    wsMessages: [],
    sseEvents: []
  };
  state.tabs.push(tab);
  state.activeTabId = tab.id;
  refreshCodegenIfOpen();
  render();
  return tab;
}

function openSpecialTab(kind, extra = {}) {
  const existing = state.tabs.find((t) => t.kind === kind && (!extra.envId || t.envId === extra.envId) && (!extra.collectionId || t.collectionId === extra.collectionId));
  if (existing) {
    state.activeTabId = existing.id;
    render();
    return existing;
  }
  const titles = {
    runner: "Collection Runner",
    env: extra.envId === "__globals__" ? "Globals" : (extra.envId === "__vault__" ? "Local Vault" : "Environment"),
    docs: "API Docs",
    mocks: "Mock Servers",
    flows: "Visual Flow"
  };
  const tab = Object.assign({
    id: `tab_${kind}_${Date.now()}`,
    kind,
    title: titles[kind] || kind,
    collectionId: extra.collectionId || (state.ws.collections[0] && state.ws.collections[0].id) || "",
    iterations: 2,
    delayMs: 0,
    dataText: "teamFilter\ncore\nplatform"
  }, extra);
  state.tabs.push(tab);
  state.activeTabId = tab.id;
  render();
  return tab;
}

async function refreshCodegenIfOpen() {
  if (!state.rightDrawer) return;
  const tab = getActiveTab();
  if (!tab || tab.kind !== "request") {
    state.codegenText = "// Select a request tab to generate code.";
    render();
    return;
  }
  const reqCopy = Object.assign({}, tab.req, { collectionId: tab.collectionId });
  const res = await rpc("codegen.generate", { language: state.codegenLang, request: reqCopy });
  if (res && res.ok) {
    state.codegenText = res.code;
    render();
  }
}

async function sendActiveHttpRequest() {
  const tab = getActiveTab();
  if (!tab || tab.kind !== "request") return null;
  tab.loading = true;
  state.showTimingPopover = false;
  render();
  const res = await rpc("http.send", {
    tabId: tab.id,
    collectionId: tab.collectionId,
    request: tab.req
  });
  if (res && res.ok) {
    tab.asyncReqId = res.asyncReqId;
  } else {
    tab.loading = false;
    tab.response = { ok: false, status: 0, error: (res && res.error) || "Send failed" };
    render();
  }
  return res;
}

async function saveActiveRequest() {
  const tab = getActiveTab();
  if (!tab || tab.kind !== "request") return;
  const col = (state.ws.collections || []).find((c) => c.id === tab.collectionId) || state.ws.collections[0];
  if (!col) return;
  if (!updateRequestInItems(col.items, tab.req)) {
    col.items.push(deepClone(tab.req));
  }
  tab.dirty = false;
  await rpc("workspace.save", { collections: state.ws.collections });
  render();
}

function syncPathVarsFromUrl(req) {
  const matches = String(req.url || "").split("/").filter((s) => s.startsWith(":") && s.length > 1 && !/^\d/.test(s.slice(1)));
  const keys = [...new Set(matches.map((s) => s.slice(1).split("?")[0]))];
  const prev = req.pathVars || [];
  req.pathVars = keys.map((k) => {
    const f = prev.find((p) => p.key === k);
    return f ? f : { key: k, value: "1", description: "", enabled: true };
  });
}

function syncNativeTitlebarHitRects() {
  if (!(window.webkit && window.webkit.messageHandlers && window.webkit.messageHandlers.lpost)) return;
  const ctrls = document.querySelectorAll("[data-tb-ctrl]");
  const rects = [];
  ctrls.forEach((el) => {
    const r = el.getBoundingClientRect();
    if (r.width > 0 && r.bottom <= 42) rects.push(`${Math.round(r.left)},${Math.round(r.right)}`);
  });
  const blocked = state.modal ? 1 : 0;
  window.webkit.messageHandlers.lpost.postMessage(`__lpost_tb:1|${blocked}|38|${rects.join(";")}`);
}

export function render() {
  ensureInitialTabs();
  const activeTab = getActiveTab();
  state.activeTab = activeTab;
  document.documentElement.dataset.theme = state.prefs.theme || "dark";

  const envs = state.ws.environments || [];
  const envOpts = [`<option value="none">No Environment</option>`]
    .concat(envs.map((e) => `<option value="${esc(e.id)}" ${e.id === state.ws.activeEnvironmentId ? "selected" : ""}>${esc(e.name)}</option>`))
    .join("");

  const rails = [
    ["collections", "Collections", ICONS.collections],
    ["environments", "Environments", ICONS.environments],
    ["history", "History", ICONS.history],
    ["apis", "APIs", ICONS.apis],
    ["mocks", "Mock Servers", ICONS.mocks],
    ["flows", "Flows", ICONS.flows]
  ];

  const tabsHtml = state.tabs.map((t) => {
    const isAct = t.id === (activeTab && activeTab.id);
    if (t.kind !== "request") {
      return `
        <div class="req-tab ${isAct ? "active" : ""}" data-act="activate-tab" data-tab-id="${esc(t.id)}">
          <span class="tab-title">${esc(t.title || t.kind)}</span>
          <button class="tab-close" data-act="close-tab" data-tab-id="${esc(t.id)}">${ICONS.close}</button>
        </div>
      `;
    }
    const b = badgeForReq(t.req);
    return `
      <div class="req-tab ${isAct ? "active" : ""}" data-act="activate-tab" data-tab-id="${esc(t.id)}">
        <span class="method-badge ${b.cls}">${b.txt}</span>
        <span class="tab-title">${esc(t.req.name || "Untitled")}</span>
        ${t.dirty ? `<span class="dirty-dot"></span>` : ""}
        <button class="tab-close" data-act="close-tab" data-tab-id="${esc(t.id)}">${ICONS.close}</button>
      </div>
    `;
  }).join("");

  appEl.innerHTML = `
    <div class="wb-shell">
      <header class="wb-header">
        <div class="hdr-left" data-tb-ctrl="1">
          <div class="hdr-brand">${ICONS.logo}<span>Lube Post</span></div>
          <button class="hdr-btn" data-act="rail" data-rail="collections">Home</button>
          <button class="hdr-btn" data-act="rail" data-rail="collections">Workspaces ${ICONS.chevDown}</button>
          <button class="hdr-btn hdr-btn-solid" data-act="open-modal" data-modal="new">${ICONS.plus} New</button>
          <button class="hdr-btn hdr-btn-solid" data-act="open-modal" data-modal="import">${ICONS.importIcon} Import</button>
        </div>

        <div class="hdr-search" data-tb-ctrl="1" data-act="open-search">
          <span class="hdr-search-left">${ICONS.search}<span>Search Lube Post</span></span>
          <span class="kbd-pill">⌘K</span>
        </div>

        <div class="hdr-right" data-tb-ctrl="1">
          <div class="hdr-env-picker">
            <select class="hdr-env-select" id="active-env-select" aria-label="Active Environment">${envOpts}</select>
          </div>
          <button class="icon-btn" data-act="open-modal" data-modal="quicklook" title="Environment Quick Look">${ICONS.eye}</button>
          <button class="icon-btn" data-act="toggle-theme" title="Toggle Dark / Light Theme">${state.prefs.theme === "light" ? ICONS.moon : ICONS.sun}</button>
          <button class="icon-btn" data-act="open-modal" data-modal="settings" title="Settings (⌘,)">${ICONS.gear}</button>
        </div>
      </header>

      <div class="wb-body">
        <aside class="wb-rail">
          ${rails.map(([id, lbl, svg]) => `
            <button class="rail-btn ${state.rail === id ? "active" : ""}" data-act="rail" data-rail="${id}">
              ${svg}
              <span>${lbl}</span>
            </button>
          `).join("")}
        </aside>

        ${state.showSidebar ? `
          <aside class="wb-sidebar" style="width:${state.sidebarWidth}px">
            <div class="sb-workspace-bar">
              <span class="sb-ws-title">${ICONS.collections}<span>My Workspace</span></span>
              <div style="display:flex;gap:3px">
                <button class="hdr-btn hdr-btn-solid" style="height:22px;padding:0 7px;font-size:11px" data-act="open-modal" data-modal="new">New</button>
                <button class="hdr-btn hdr-btn-solid" style="height:22px;padding:0 7px;font-size:11px" data-act="open-modal" data-modal="import">Import</button>
              </div>
            </div>
            ${renderSidebarContent(state)}
          </aside>
          <div class="sash-v" id="sash-sidebar"></div>
        ` : ""}

        <div class="wb-center-wrap">
          <div class="tab-strip">
            ${tabsHtml}
            <button class="tab-add-btn" data-act="new-http-tab" title="New HTTP Request (⌘T)">${ICONS.plus}</button>
          </div>

          <div class="wb-editor-row">
            ${renderCenterTab(activeTab, state)}
            ${renderRightDrawer(state)}
            <aside class="right-utility-rail">
              <button class="icon-btn" data-act="open-active-docs" title="API Documentation">${ICONS.docs}</button>
              <button class="icon-btn ${state.rightDrawer ? "active" : ""}" data-act="toggle-codegen" title="Code Snippets (11 Languages)">${ICONS.code}</button>
            </aside>
          </div>

          ${renderConsoleDrawer(state)}
        </div>
      </div>

      <footer class="wb-statusbar">
        <div class="sb-group">
          <button class="sb-item ${state.showSidebar ? "active" : ""}" data-act="toggle-sidebar" title="Toggle Sidebar (⌘\\)">${ICONS.sidebar}</button>
          <span class="sb-item"><span class="online-dot"></span>Online · Lube C99</span>
          <button class="sb-item" data-act="open-search">${ICONS.search} Find and Replace</button>
          <button class="sb-item ${state.showConsole ? "active" : ""}" data-act="toggle-console">${ICONS.console} Console (${state.consoleLogs.length})</button>
        </div>
        <div class="sb-group">
          <button class="sb-item" data-act="open-runner" data-col="">${ICONS.runner} Runner</button>
          <button class="sb-item" data-act="open-modal" data-modal="cookies">${ICONS.cookie} Cookies (${(state.ws.cookies || []).length})</button>
          <button class="sb-item" data-act="open-vault">${ICONS.vault} Vault</button>
          <button class="sb-item ${state.prefs.layout === "horizontal" ? "active" : ""}" data-act="toggle-layout" title="Toggle Two-Pane View">${ICONS.splitPane}</button>
        </div>
      </footer>
    </div>
    ${renderModal(state)}
  `;

  bindDynamicInputs();
  bindSashes();
  requestAnimationFrame(syncNativeTitlebarHitRects);
}

function bindDynamicInputs() {
  const tab = getActiveTab();
  const envSel = document.getElementById("active-env-select");
  if (envSel) {
    envSel.onchange = async () => {
      state.ws.activeEnvironmentId = envSel.value;
      await rpc("workspace.save", { activeEnvironmentId: envSel.value });
      refreshCodegenIfOpen();
      render();
    };
  }

  const sbFilter = document.getElementById("sb-filter");
  if (sbFilter) {
    sbFilter.oninput = (e) => {
      const pos = e.target.selectionStart;
      state.filterText = e.target.value;
      render();
      const nf = document.getElementById("sb-filter");
      if (nf) { nf.focus(); nf.setSelectionRange(pos, pos); }
    };
  }

  const cgLang = document.getElementById("codegen-lang-select");
  if (cgLang) {
    cgLang.onchange = () => {
      state.codegenLang = cgLang.value;
      refreshCodegenIfOpen();
    };
  }

  const qSearch = document.getElementById("quick-search-input");
  if (qSearch) {
    qSearch.oninput = (e) => {
      state.quickSearch = e.target.value;
      render();
      const nq = document.getElementById("quick-search-input");
      if (nq) { nq.focus(); nq.setSelectionRange(nq.value.length, nq.value.length); }
    };
  }

  const impArea = document.getElementById("import-raw-textarea");
  if (impArea) {
    impArea.oninput = (e) => { state.importDraft = e.target.value; };
  }

  if (!tab) return;

  if (tab.kind === "runner") {
    const cSel = document.getElementById("runner-col-select");
    if (cSel) cSel.onchange = () => { tab.collectionId = cSel.value; render(); };
    const itIn = document.getElementById("runner-iterations");
    if (itIn) itIn.oninput = () => { tab.iterations = Number(itIn.value || 1); };
    const dlIn = document.getElementById("runner-delay");
    if (dlIn) dlIn.oninput = () => { tab.delayMs = Number(dlIn.value || 0); };
    const dtIn = document.getElementById("runner-data-text");
    if (dtIn) dtIn.oninput = () => { tab.dataText = dtIn.value; };
    return;
  }

  if (tab.kind !== "request") return;
  const req = tab.req;

  const nameIn = document.getElementById("req-name-input");
  if (nameIn) nameIn.onchange = () => { req.name = nameIn.value; tab.dirty = true; render(); };

  const methSel = document.getElementById("req-method-select");
  if (methSel) {
    methSel.onchange = () => {
      req.method = methSel.value;
      tab.dirty = true;
      refreshCodegenIfOpen();
      render();
    };
  }

  const urlIn = document.getElementById("req-url-input");
  if (urlIn) {
    urlIn.oninput = () => {
      const v = urlIn.value;
      if (v.trim().startsWith("curl ")) {
        rpc("import.auto", { content: v.trim(), saveToWorkspace: false }).then((res) => {
          if (res && res.ok && res.kind === "request") {
            Object.assign(req, res.request, { id: req.id });
            tab.dirty = true;
            refreshCodegenIfOpen();
            render();
          }
        });
        return;
      }
      req.url = v;
      syncPathVarsFromUrl(req);
      tab.dirty = true;
    };
    urlIn.onkeydown = (e) => {
      if (e.key === "Enter") sendActiveHttpRequest();
    };
    urlIn.onblur = () => { refreshCodegenIfOpen(); render(); };
  }

  // Key-Value Tables
  document.querySelectorAll("table[data-kv-kind]").forEach((tbl) => {
    const kind = tbl.dataset.kvKind;
    const getTargetArr = () => {
      if (kind === "params") return (req.params = req.params || []);
      if (kind === "pathVars") return (req.pathVars = req.pathVars || []);
      if (kind === "headers") return (req.headers = req.headers || []);
      if (kind === "urlencoded") return (req.body.urlencoded = req.body.urlencoded || []);
      if (kind === "formdata") return (req.body.formdata = req.body.formdata || []);
      if (kind === "grpcMeta") return (req.grpc.metadata = req.grpc.metadata || []);
      return [];
    };
    tbl.querySelectorAll("tr[data-kv-idx]").forEach((tr) => {
      const idx = Number(tr.dataset.kvIdx);
      tr.querySelectorAll("[data-kv-field]").forEach((inp) => {
        const field = inp.dataset.kvField;
        const handler = () => {
          const arr = getTargetArr();
          const wasGhost = idx >= arr.length;
          if (wasGhost) arr.push({ key: "", value: "", description: "", type: "text", filePath: "", enabled: true });
          if (field === "enabled") arr[idx].enabled = inp.checked;
          else arr[idx][field] = inp.value;
          tab.dirty = true;
          if (wasGhost || field === "type" || field === "enabled") render();
          refreshCodegenIfOpen();
        };
        if (inp.tagName === "SELECT" || inp.type === "checkbox") inp.onchange = handler;
        else inp.oninput = handler;
      });
    });
  });

  // Bulk Params
  const bulkArea = document.getElementById("bulk-params-area");
  if (bulkArea) {
    bulkArea.oninput = () => {
      req.params = bulkArea.value.split("\n").filter((l) => l.trim()).map((ln) => {
        let s = ln.trim();
        let enabled = true;
        if (s.startsWith("//")) { enabled = false; s = s.slice(2).trim(); }
        const col = s.indexOf(":");
        return col >= 0
          ? { key: s.slice(0, col).trim(), value: s.slice(col + 1).trim(), description: "", enabled }
          : { key: s, value: "", description: "", enabled };
      });
      tab.dirty = true;
    };
  }

  // Auth controls
  const authSel = document.getElementById("auth-type-select");
  if (authSel) {
    authSel.onchange = () => {
      req.auth = Object.assign({}, req.auth || {}, { type: authSel.value });
      tab.dirty = true;
      refreshCodegenIfOpen();
      render();
    };
  }
  document.querySelectorAll("[data-auth-field]").forEach((el) => {
    const f = el.dataset.authField;
    const fn = () => {
      req.auth = req.auth || { type: "noauth" };
      req.auth[f] = el.value;
      tab.dirty = true;
      refreshCodegenIfOpen();
    };
    if (el.tagName === "SELECT") el.onchange = fn;
    else el.oninput = fn;
  });

  // Body controls
  document.querySelectorAll('input[name="body-mode"]').forEach((rb) => {
    rb.onchange = () => {
      req.body = req.body || {};
      req.body.mode = rb.value;
      tab.dirty = true;
      refreshCodegenIfOpen();
      render();
    };
  });
  const rawLangSel = document.getElementById("raw-lang-select");
  if (rawLangSel) {
    rawLangSel.onchange = () => {
      req.body.rawLang = rawLangSel.value;
      tab.dirty = true;
      render();
    };
  }
  const rawBodyEl = document.getElementById("req-raw-body");
  if (rawBodyEl) {
    rawBodyEl.oninput = () => {
      req.body.raw = rawBodyEl.value;
      tab.dirty = true;
    };
    rawBodyEl.onblur = () => refreshCodegenIfOpen();
  }
  document.querySelectorAll("[data-gql-field]").forEach((el) => {
    el.oninput = () => {
      req.body = req.body || { mode: "graphql" };
      req.body.graphql = req.body.graphql || { query: "", variables: "{}" };
      req.body.graphql[el.dataset.gqlField] = el.value;
      tab.dirty = true;
    };
  });

  // Scripts editor
  const scriptEd = document.getElementById("req-script-editor");
  if (scriptEd) {
    scriptEd.oninput = () => {
      if ((tab.scriptTab || "test") === "pre") req.preRequestScript = scriptEd.value;
      else req.testScript = scriptEd.value;
      tab.dirty = true;
    };
  }

  // Settings controls
  document.querySelectorAll("[data-setting-field]").forEach((el) => {
    const f = el.dataset.settingField;
    el.onchange = () => {
      req.settings = req.settings || {};
      req.settings[f] = el.type === "checkbox" ? el.checked : (el.type === "number" ? Number(el.value) : el.value);
      tab.dirty = true;
    };
  });

  // Response filter
  const respFilter = document.getElementById("resp-filter-input");
  if (respFilter) {
    respFilter.onchange = () => {
      tab.respFilter = respFilter.value;
      render();
    };
  }

  // WebSocket & gRPC editors
  const wsDraft = document.getElementById("ws-draft-input");
  if (wsDraft) wsDraft.oninput = () => { req.wsDraft = wsDraft.value; };
  const grpcSel = document.getElementById("grpc-method-select");
  if (grpcSel) {
    grpcSel.onchange = () => {
      const [svc, m] = grpcSel.value.split("/");
      req.grpc = req.grpc || {};
      req.grpc.service = svc;
      req.grpc.method = m;
      tab.dirty = true;
    };
  }
  const grpcMsg = document.getElementById("grpc-msg-input");
  if (grpcMsg) grpcMsg.oninput = () => { req.grpc.message = grpcMsg.value; tab.dirty = true; };
  const grpcProto = document.getElementById("grpc-proto-input");
  if (grpcProto) grpcProto.oninput = () => { req.grpc.proto = grpcProto.value; tab.dirty = true; };
}

function startSashDrag(e, cursor, onMove) {
  e.preventDefault();
  shieldEl.hidden = false;
  shieldEl.style.cursor = cursor;
  try { shieldEl.setPointerCapture(e.pointerId); } catch (_) {}
  const move = (ev) => onMove(ev);
  const up = (ev) => {
    try { shieldEl.releasePointerCapture(ev.pointerId); } catch (_) {}
    shieldEl.hidden = true;
    shieldEl.removeEventListener("pointermove", move);
    shieldEl.removeEventListener("pointerup", up);
    shieldEl.removeEventListener("pointercancel", up);
  };
  shieldEl.addEventListener("pointermove", move);
  shieldEl.addEventListener("pointerup", up);
  shieldEl.addEventListener("pointercancel", up);
}

function bindSashes() {
  const sbSash = document.getElementById("sash-sidebar");
  if (sbSash) {
    sbSash.onpointerdown = (e) => {
      const startX = e.clientX;
      const startW = state.sidebarWidth;
      startSashDrag(e, "col-resize", (ev) => {
        state.sidebarWidth = Math.max(200, Math.min(520, startW + (ev.clientX - startX)));
        const sb = document.querySelector(".wb-sidebar");
        if (sb) sb.style.width = `${state.sidebarWidth}px`;
      });
    };
  }

  const rightSash = document.getElementById("sash-right");
  if (rightSash) {
    rightSash.onpointerdown = (e) => {
      const startX = e.clientX;
      const startW = state.rightWidth;
      startSashDrag(e, "col-resize", (ev) => {
        state.rightWidth = Math.max(240, Math.min(560, startW - (ev.clientX - startX)));
        const rd = document.querySelector(".right-drawer");
        if (rd) rd.style.width = `${state.rightWidth}px`;
      });
    };
  }

  const conSash = document.getElementById("sash-console");
  if (conSash) {
    conSash.onpointerdown = (e) => {
      const startY = e.clientY;
      const startH = state.consoleHeight;
      startSashDrag(e, "row-resize", (ev) => {
        state.consoleHeight = Math.max(120, Math.min(520, startH - (ev.clientY - startY)));
        const cd = document.querySelector(".console-drawer");
        if (cd) cd.style.height = `${state.consoleHeight}px`;
      });
    };
  }

  const reqSash = document.getElementById("sash-req-split");
  if (reqSash) {
    reqSash.onpointerdown = (e) => {
      const container = document.querySelector(".req-split-container");
      if (!container) return;
      const rect = container.getBoundingClientRect();
      const horiz = state.prefs.layout === "horizontal";
      startSashDrag(e, horiz ? "col-resize" : "row-resize", (ev) => {
        const pct = horiz
          ? ((ev.clientX - rect.left) / rect.width) * 100
          : ((ev.clientY - rect.top) / rect.height) * 100;
        state.reqSplitPct = Math.max(22, Math.min(78, Math.round(pct)));
        const cp = container.querySelector(".req-config-pane");
        if (cp) {
          if (horiz) cp.style.width = `${state.reqSplitPct}%`;
          else cp.style.height = `${state.reqSplitPct}%`;
        }
      });
    };
  }
}

// Capture-phase outside click & Escape dismissal
window.addEventListener("mousedown", (e) => {
  if (state.showTimingPopover && !e.target.closest("[data-keep-popover]")) {
    state.showTimingPopover = false;
    render();
  }
  if (state.modal && e.target.classList.contains("modal-backdrop")) {
    state.modal = null;
    render();
  }
}, true);

window.addEventListener("keydown", (e) => {
  if (e.key === "Escape") {
    if (state.modal || state.showTimingPopover) {
      state.modal = null;
      state.showTimingPopover = false;
      render();
    }
  } else if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === "k") {
    e.preventDefault();
    openQuickSearch();
  } else if ((e.metaKey || e.ctrlKey) && e.key === "Enter") {
    e.preventDefault();
    sendActiveHttpRequest();
  } else if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === "s") {
    e.preventDefault();
    saveActiveRequest();
  } else if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === "t") {
    e.preventDefault();
    createNewProtocolTab("http");
  } else if ((e.metaKey || e.ctrlKey) && e.key === "\\") {
    e.preventDefault();
    state.showSidebar = !state.showSidebar;
    render();
  }
}, true);

function openQuickSearch() {
  const all = flattenAllRequests();
  state.searchableItems = all.map((x) => {
    const b = badgeForReq(x.req);
    return { kind: "req", colId: x.colId, reqId: x.req.id, badge: b.txt, badgeCls: b.cls, label: x.req.name, sub: x.colName };
  }).concat([
    { kind: "special", tabKind: "runner", badge: "RUN", badgeCls: "m-POST", label: "Open Collection Runner", sub: "Automated Suite" },
    { kind: "special", tabKind: "mocks", badge: "MOCK", badgeCls: "m-PUT", label: "Open Local Mock Servers", sub: "127.0.0.1 HTTP Mock" },
    { kind: "special", tabKind: "flows", badge: "FLOW", badgeCls: "m-PATCH", label: "Open Visual API Flows", sub: "Chained Pipeline" }
  ]);
  state.quickSearch = "";
  state.modal = "search";
  render();
  const inp = document.getElementById("quick-search-input");
  if (inp) inp.focus();
}

// Unified Click Delegation
appEl.addEventListener("click", async (e) => {
  const btn = e.target.closest("[data-act]");
  if (!btn) return;
  const act = btn.dataset.act;
  const tab = getActiveTab();

  if (act === "rail") {
    state.rail = btn.dataset.rail;
    state.showSidebar = true;
    render();
  } else if (act === "toggle-sidebar") {
    state.showSidebar = !state.showSidebar;
    render();
  } else if (act === "toggle-node") {
    e.stopPropagation();
    const id = btn.dataset.id;
    state.collapsed[id] = !state.collapsed[id];
    render();
  } else if (act === "open-req") {
    e.stopPropagation();
    openRequestById(btn.dataset.col, btn.dataset.id);
  } else if (act === "activate-tab") {
    state.activeTabId = btn.dataset.tabId;
    refreshCodegenIfOpen();
    render();
  } else if (act === "close-tab") {
    e.stopPropagation();
    const tid = btn.dataset.tabId;
    state.tabs = state.tabs.filter((t) => t.id !== tid);
    if (state.activeTabId === tid) {
      state.activeTabId = state.tabs.length ? state.tabs[state.tabs.length - 1].id : "";
    }
    render();
  } else if (act === "new-http-tab") {
    createNewProtocolTab("http");
  } else if (act === "new-proto-tab") {
    createNewProtocolTab(btn.dataset.proto || "grpc");
  } else if (act === "set-subtab" && tab && tab.kind === "request") {
    tab.subTab = btn.dataset.sub;
    render();
  } else if (act === "set-script-tab" && tab && tab.kind === "request") {
    tab.scriptTab = btn.dataset.phase;
    render();
  } else if (act === "insert-snippet" && tab && tab.kind === "request") {
    const phase = btn.dataset.phase;
    const list = phase === "pre" ? PM_PRE_SNIPPETS : PM_TEST_SNIPPETS;
    const snip = list[Number(btn.dataset.idx)];
    if (snip) {
      if (phase === "pre") tab.req.preRequestScript = ((tab.req.preRequestScript || "") + "\n" + snip.code).trim();
      else tab.req.testScript = ((tab.req.testScript || "") + "\n" + snip.code).trim();
      tab.dirty = true;
      render();
    }
  } else if (act === "beautify-body" && tab && tab.kind === "request") {
    const p = tryPrettyJson(tab.req.body && tab.req.body.raw);
    if (p.isJson) {
      tab.req.body.raw = p.text;
      render();
    }
  } else if (act === "toggle-bulk-params" && tab && tab.kind === "request") {
    tab.bulkParams = !tab.bulkParams;
    render();
  } else if (act === "del-kv-row" && tab && tab.kind === "request") {
    const kind = btn.dataset.kind;
    const idx = Number(btn.dataset.idx);
    const map = {
      params: tab.req.params,
      pathVars: tab.req.pathVars,
      headers: tab.req.headers,
      urlencoded: tab.req.body && tab.req.body.urlencoded,
      formdata: tab.req.body && tab.req.body.formdata,
      grpcMeta: tab.req.grpc && tab.req.grpc.metadata
    };
    if (Array.isArray(map[kind])) {
      map[kind].splice(idx, 1);
      tab.dirty = true;
      render();
    }
  } else if (act === "pick-form-file" && tab && tab.kind === "request") {
    const res = await rpc("dialog.pickFile", { title: "Choose Form-Data File" });
    if (res && res.ok && res.path) {
      const idx = Number(btn.dataset.idx);
      tab.req.body.formdata[idx] = Object.assign(tab.req.body.formdata[idx] || {}, { type: "file", filePath: res.path, enabled: true });
      render();
    }
  } else if (act === "pick-binary-file" && tab && tab.kind === "request") {
    const res = await rpc("dialog.pickFile", { title: "Choose Binary Body File" });
    if (res && res.ok && res.path) {
      tab.req.body.binaryFile = res.path;
      render();
    }
  } else if (act === "send-http") {
    await sendActiveHttpRequest();
  } else if (act === "cancel-http" && tab) {
    await rpc("http.cancel", { asyncReqId: tab.asyncReqId || 0 });
    tab.loading = false;
    render();
  } else if (act === "save-req") {
    await saveActiveRequest();
  } else if (act === "save-as-example" && tab && tab.response) {
    tab.req.examples = tab.req.examples || [];
    tab.req.examples.push({
      id: "ex_" + Date.now(),
      name: `${tab.response.status} ${tab.response.statusText || "Example"}`,
      status: tab.response.status,
      statusText: tab.response.statusText || "OK",
      headers: tab.response.headers || [],
      body: tab.response.body || ""
    });
    await saveActiveRequest();
  } else if (act === "load-first-example" && tab && tab.req.examples && tab.req.examples.length) {
    const ex = tab.req.examples[0];
    tab.response = {
      ok: true,
      status: ex.status,
      statusText: ex.statusText,
      headers: ex.headers,
      body: ex.body,
      timings: { totalMs: 0 },
      sizes: { bodyBytes: (ex.body || "").length, headerBytes: 64 }
    };
    render();
  } else if (act === "set-resp-tab" && tab) {
    tab.respTab = btn.dataset.tab;
    render();
  } else if (act === "set-resp-mode" && tab) {
    tab.respBodyMode = btn.dataset.mode;
    render();
  } else if (act === "toggle-resp-wrap" && tab) {
    tab.wrapResp = !tab.wrapResp;
    render();
  } else if (act === "copy-resp-body" && tab && tab.response) {
    await rpc("clipboard.set", { text: tab.response.body || "" });
  } else if (act === "toggle-timing-popover") {
    state.showTimingPopover = !state.showTimingPopover;
    render();
  } else if (act === "oauth2-fetch-token" && tab && tab.kind === "request") {
    const res = await rpc("oauth2.fetchToken", tab.req.auth || {});
    if (res && res.ok && res.accessToken) {
      tab.req.auth.accessToken = res.accessToken;
      tab.dirty = true;
      render();
    }
  } else if (act === "gql-introspect" && tab && tab.kind === "request") {
    const res = await rpc("graphql.introspect", { request: tab.req });
    if (res && res.ok) {
      tab.gqlSchema = res.schema;
      render();
    }
  } else if (act === "gql-insert-field" && tab && tab.kind === "request") {
    const f = btn.dataset.field;
    const gq = (tab.req.body.graphql = tab.req.body.graphql || { query: "", variables: "{}" });
    gq.query = gq.query ? gq.query.replace(/\}\s*$/, `  ${f}\n}`) : `query {\n  ${f}\n}`;
    render();
  } else if (act === "ws-connect" && tab && tab.kind === "request") {
    const res = await rpc("ws.connect", {
      collectionId: tab.collectionId,
      url: tab.req.url,
      params: tab.req.params,
      headers: tab.req.headers,
      auth: tab.req.auth
    });
    if (res && res.ok) {
      tab.wsId = res.wsId;
      tab.wsConnected = true;
      tab.wsMessages = tab.wsMessages || [];
      tab.wsMessages.unshift({ dir: "sys", data: `Connecting to ${res.url}...`, time: nowClock() });
      render();
    }
  } else if (act === "ws-send" && tab && tab.wsId) {
    const res = await rpc("ws.send", { wsId: tab.wsId, message: tab.req.wsDraft || "" });
    if (res && res.ok) {
      tab.wsMessages.unshift({ dir: "out", data: res.sent, time: nowClock() });
      render();
    }
  } else if (act === "ws-load-saved" && tab) {
    const sm = (tab.req.savedMessages || [])[Number(btn.dataset.idx)];
    if (sm) { tab.req.wsDraft = sm.body; render(); }
  } else if (act === "ws-disconnect" && tab && tab.wsId) {
    await rpc("ws.close", { wsId: tab.wsId });
    tab.wsConnected = false;
    render();
  } else if (act === "ws-clear" && tab) {
    tab.wsMessages = [];
    render();
  } else if (act === "sse-connect" && tab && tab.kind === "request") {
    tab.sseEvents = [];
    const res = await rpc("sse.connect", {
      collectionId: tab.collectionId,
      url: tab.req.url,
      params: tab.req.params,
      headers: tab.req.headers,
      auth: tab.req.auth
    });
    if (res && res.ok) {
      tab.sseId = res.sseId;
      tab.sseConnected = true;
      render();
    }
  } else if (act === "sse-disconnect" && tab && tab.sseId) {
    await rpc("sse.close", { sseId: tab.sseId });
    tab.sseConnected = false;
    render();
  } else if (act === "sse-clear" && tab) {
    tab.sseEvents = [];
    render();
  } else if (act === "set-grpc-sub" && tab) {
    tab.grpcSub = btn.dataset.sub;
    render();
  } else if (act === "grpc-parse-proto" && tab && tab.req.grpc) {
    const res = await rpc("grpc.parseProto", { proto: tab.req.grpc.proto || "" });
    if (res && res.ok) {
      tab.parsedProto = res;
      render();
    }
  } else if (act === "toggle-codegen") {
    state.rightDrawer = !state.rightDrawer;
    if (state.rightDrawer) await refreshCodegenIfOpen();
    else render();
  } else if (act === "close-right-drawer") {
    state.rightDrawer = false;
    render();
  } else if (act === "copy-codegen") {
    await rpc("clipboard.set", { text: state.codegenText || "" });
  } else if (act === "toggle-console") {
    state.showConsole = !state.showConsole;
    render();
  } else if (act === "clear-console") {
    state.consoleLogs = [];
    render();
  } else if (act === "toggle-console-row") {
    const idx = Number(btn.dataset.idx);
    state.expandedConsole[idx] = !state.expandedConsole[idx];
    render();
  } else if (act === "toggle-theme") {
    const next = state.prefs.theme === "light" ? "dark" : "light";
    state.prefs.theme = next;
    await rpc("prefs.save", { theme: next });
    render();
  } else if (act === "toggle-layout") {
    const next = state.prefs.layout === "horizontal" ? "vertical" : "horizontal";
    state.prefs.layout = next;
    await rpc("prefs.save", { layout: next });
    render();
  } else if (act === "open-runner") {
    e.stopPropagation();
    openSpecialTab("runner", { collectionId: btn.dataset.col || (state.ws.collections[0] && state.ws.collections[0].id) });
  } else if (act === "execute-runner" && tab && tab.kind === "runner") {
    tab.running = true;
    render();
    const res = await rpc("runner.run", {
      collectionId: tab.collectionId,
      iterations: tab.iterations || 1,
      delayMs: tab.delayMs || 0,
      dataText: tab.dataText || ""
    });
    tab.running = false;
    if (res && res.ok) {
      tab.runSummary = res;
      if (res.ws) state.ws = res.ws;
    }
    render();
  } else if (act === "open-env") {
    openSpecialTab("env", { envId: btn.dataset.id });
  } else if (act === "open-vault") {
    state.rail = "environments";
    openSpecialTab("env", { envId: "__vault__" });
  } else if (act === "save-env-editor") {
    const tbl = document.getElementById("env-editor-table");
    if (tbl) {
      const eid = tbl.dataset.envId;
      const rows = [];
      tbl.querySelectorAll("tr[data-env-row]").forEach((tr) => {
        const k = tr.querySelector('[data-ef="key"]').value.trim();
        if (!k) return;
        const chk = tr.querySelector('[data-ef="enabled"]');
        rows.push({
          key: k,
          type: tr.querySelector('[data-ef="type"]').value,
          initial: tr.querySelector('[data-ef="initial"]').value,
          value: tr.querySelector('[data-ef="value"]').value,
          enabled: chk ? chk.checked : true
        });
      });
      if (eid === "__globals__") state.ws.globals = rows;
      else if (eid === "__vault__") state.ws.vault = rows.map((r) => ({ key: r.key, value: r.value, enabled: r.enabled }));
      else {
        const env = (state.ws.environments || []).find((x) => x.id === eid);
        if (env) env.values = rows;
      }
      await rpc("workspace.save", state.ws);
      render();
    }
  } else if (act === "open-docs") {
    e.stopPropagation();
    openSpecialTab("docs", { collectionId: btn.dataset.col });
  } else if (act === "open-active-docs") {
    const cid = (tab && tab.collectionId) || (state.ws.collections[0] && state.ws.collections[0].id);
    openSpecialTab("docs", { collectionId: cid });
  } else if (act === "copy-docs-md") {
    const res = await rpc("docs.markdown", { collectionId: btn.dataset.col });
    if (res && res.ok) await rpc("clipboard.set", { text: res.markdown });
  } else if (act === "open-mock-tab") {
    state.rail = "mocks";
    openSpecialTab("mocks");
  } else if (act === "start-mock-server") {
    const name = document.getElementById("mock-name-input").value;
    const collectionId = document.getElementById("mock-col-select").value;
    const port = Number(document.getElementById("mock-port-input").value || 0);
    const res = await rpc("mock.start", { name, collectionId, port });
    if (res && res.ok) {
      const list = await rpc("mock.list");
      if (list && list.ok) state.mocks = list.mocks;
      render();
    }
  } else if (act === "test-mock-hit") {
    const u = btn.dataset.url;
    await rpc("http.sendSync", { request: { method: "GET", url: `${u}/health`, protocol: "http", headers: [], body: { mode: "none" } } });
    const list = await rpc("mock.list");
    if (list && list.ok) state.mocks = list.mocks;
    render();
  } else if (act === "stop-mock-server") {
    await rpc("mock.stop", { mockId: btn.dataset.id });
    const list = await rpc("mock.list");
    if (list && list.ok) state.mocks = list.mocks;
    render();
  } else if (act === "open-flows-tab") {
    state.rail = "flows";
    openSpecialTab("flows");
  } else if (act === "run-visual-flow" && tab && tab.kind === "flows") {
    const t0 = performance.now();
    const r1 = await rpc("http.sendSync", {
      request: {
        method: "POST",
        protocol: "http",
        url: "{{baseUrl}}/v1/users",
        headers: [{ key: "Content-Type", value: "application/json", enabled: true }],
        body: { mode: "raw", rawLang: "json", raw: JSON.stringify({ name: "Flow Provisioned Engineer", role: "Pipeline Lead" }) }
      }
    });
    const created = JSON.parse((r1.response && r1.response.body) || "{}").user || { id: 1 };
    const r2 = await rpc("http.sendSync", {
      request: { method: "GET", protocol: "http", url: `{{baseUrl}}/v1/users/${created.id}`, headers: [], body: { mode: "none" } }
    });
    const r3 = await rpc("http.sendSync", {
      request: {
        method: "POST",
        protocol: "graphql",
        url: "{{baseUrl}}/graphql",
        body: { mode: "graphql", graphql: { query: "query { users { id name } }", variables: "{}" } }
      }
    });
    const gData = JSON.parse((r3.response && r3.response.body) || "{}");
    tab.flowResult = {
      step1Status: r1.response.status,
      step1Ms: r1.response.timings.totalMs,
      step2Status: r2.response.status,
      step2Ms: r2.response.timings.totalMs,
      step3Status: r3.response.status,
      step3Ms: r3.response.timings.totalMs,
      totalUsers: ((gData.data && gData.data.users) || []).length,
      totalMs: performance.now() - t0,
      output: { provisionedUser: JSON.parse(r2.response.body || "{}").user, totalTeamCount: ((gData.data && gData.data.users) || []).length }
    };
    if (r3.ws) state.ws = r3.ws;
    render();
  } else if (act === "open-modal") {
    state.modal = btn.dataset.modal;
    state.importStatus = "";
    render();
  } else if (act === "open-import-openapi") {
    state.importDraft = SAMPLE_OPENAPI_IMPORT;
    state.importStatus = "";
    state.modal = "import";
    render();
  } else if (act === "close-modal") {
    state.modal = null;
    render();
  } else if (act === "open-search") {
    openQuickSearch();
  } else if (act === "quick-jump") {
    const q = (state.quickSearch || "").toLowerCase();
    const filtered = (state.searchableItems || []).filter((it) => !q || it.label.toLowerCase().includes(q) || (it.sub || "").toLowerCase().includes(q));
    const hit = filtered[Number(btn.dataset.idx)];
    state.modal = null;
    if (hit) {
      if (hit.kind === "req") openRequestById(hit.colId, hit.reqId);
      else openSpecialTab(hit.tabKind);
    } else render();
  } else if (act === "create-new-block") {
    const blk = btn.dataset.block;
    state.modal = null;
    if (["http", "graphql", "grpc", "websocket", "sse"].includes(blk)) createNewProtocolTab(blk);
    else if (blk === "collection") {
      const nc = { id: "col_" + Date.now(), name: "New API Collection", description: "", auth: { type: "noauth" }, variables: [], items: [] };
      state.ws.collections.push(nc);
      await rpc("workspace.save", { collections: state.ws.collections });
      render();
    } else if (blk === "environment") {
      const ne = { id: "env_" + Date.now(), name: "Staging Environment", values: [{ key: "baseUrl", initial: "http://127.0.0.1:19460", value: "http://127.0.0.1:19460", type: "default", enabled: true }] };
      state.ws.environments.push(ne);
      await rpc("workspace.save", { environments: state.ws.environments });
      openSpecialTab("env", { envId: ne.id });
    } else if (blk === "mock") openSpecialTab("mocks");
    else if (blk === "flow") openSpecialTab("flows");
  } else if (act === "fill-sample-curl") {
    state.importDraft = SAMPLE_CURL_IMPORT;
    render();
  } else if (act === "fill-sample-openapi") {
    state.importDraft = SAMPLE_OPENAPI_IMPORT;
    render();
  } else if (act === "import-pick-file") {
    const res = await rpc("import.file", {});
    if (res && res.ok) {
      const init = await rpc("workspace.get");
      if (init && init.ws) state.ws = init.ws;
      state.modal = null;
      render();
    }
  } else if (act === "run-import-text") {
    const res = await rpc("import.auto", { content: state.importDraft, saveToWorkspace: true });
    if (res && res.ok) {
      if (res.kind === "request") {
        state.modal = null;
        const tid = "tab_" + res.request.id;
        state.tabs.push({
          id: tid,
          kind: "request",
          collectionId: (state.ws.collections[0] && state.ws.collections[0].id) || "",
          req: res.request,
          dirty: true,
          subTab: res.request.body && res.request.body.mode !== "none" ? "body" : "params",
          respTab: "body",
          respBodyMode: "pretty"
        });
        state.activeTabId = tid;
      } else {
        const init = await rpc("workspace.get");
        if (init && init.ws) state.ws = init.ws;
        state.modal = null;
      }
      render();
    } else {
      state.importStatus = (res && res.error) || "Import failed";
      render();
    }
  } else if (act === "new-collection") {
    const nc = { id: "col_" + Date.now(), name: "New Collection", description: "", auth: { type: "noauth" }, variables: [], items: [] };
    state.ws.collections.push(nc);
    await rpc("workspace.save", { collections: state.ws.collections });
    render();
  } else if (act === "new-environment") {
    const ne = { id: "env_" + Date.now(), name: "New Environment", values: [] };
    state.ws.environments.push(ne);
    await rpc("workspace.save", { environments: state.ws.environments });
    openSpecialTab("env", { envId: ne.id });
  } else if (act === "new-req-in") {
    e.stopPropagation();
    const col = (state.ws.collections || []).find((c) => c.id === btn.dataset.col);
    if (col) {
      const nr = {
        id: "req_" + Date.now(),
        kind: "request",
        protocol: "http",
        name: "New Request",
        method: "GET",
        url: "{{baseUrl}}/health",
        params: [],
        pathVars: [],
        auth: { type: "inherit" },
        headers: [],
        body: { mode: "none", raw: "", rawLang: "json", urlencoded: [], formdata: [] },
        preRequestScript: "",
        testScript: "",
        examples: []
      };
      if (btn.dataset.fld) {
        const fld = (col.items || []).find((x) => x.id === btn.dataset.fld);
        if (fld) fld.items.push(nr);
        else col.items.push(nr);
      } else col.items.push(nr);
      await rpc("workspace.save", { collections: state.ws.collections });
      openRequestById(col.id, nr.id);
    }
  } else if (act === "dup-req") {
    e.stopPropagation();
    const col = (state.ws.collections || []).find((c) => c.id === btn.dataset.col);
    const orig = col ? findRequestInItems(col.items, btn.dataset.id) : null;
    if (col && orig) {
      const copy = deepClone(orig);
      copy.id = "req_" + Date.now();
      copy.name = orig.name + " Copy";
      col.items.push(copy);
      await rpc("workspace.save", { collections: state.ws.collections });
      render();
    }
  } else if (act === "del-req") {
    e.stopPropagation();
    const col = (state.ws.collections || []).find((c) => c.id === btn.dataset.col);
    if (col) {
      deleteRequestInItems(col.items, btn.dataset.id);
      await rpc("workspace.save", { collections: state.ws.collections });
      render();
    }
  } else if (act === "export-col") {
    e.stopPropagation();
    await rpc("export.collection", { collectionId: btn.dataset.col, saveDialog: true });
  } else if (act === "export-env") {
    e.stopPropagation();
    await rpc("export.environment", { environmentId: btn.dataset.id, saveDialog: true });
  } else if (act === "clear-history") {
    state.ws.history = [];
    await rpc("workspace.save", { history: [] });
    render();
  } else if (act === "open-history") {
    const h = (state.ws.history || [])[Number(btn.dataset.idx)];
    if (h && h.requestSnapshot) {
      const snap = deepClone(h.requestSnapshot);
      const tid = "tab_hist_" + Date.now();
      state.tabs.push({ id: tid, kind: "request", collectionId: "", req: snap, dirty: false, subTab: "params", respTab: "body", respBodyMode: "pretty" });
      state.activeTabId = tid;
      render();
    }
  } else if (act === "del-cookie") {
    state.ws.cookies.splice(Number(btn.dataset.idx), 1);
    await rpc("workspace.save", { cookies: state.ws.cookies });
    render();
  } else if (act === "copy-text") {
    await rpc("clipboard.set", { text: btn.dataset.text || "" });
  } else if (act === "save-prefs-modal") {
    const nextPrefs = {
      theme: document.getElementById("pref-theme").value,
      layout: document.getElementById("pref-layout").value,
      timeoutMs: Number(document.getElementById("pref-timeout").value || 30000),
      verifySsl: document.getElementById("pref-ssl").checked,
      proxyUrl: document.getElementById("pref-proxy").value.trim(),
      proxyEnabled: Boolean(document.getElementById("pref-proxy").value.trim())
    };
    Object.assign(state.prefs, nextPrefs);
    state.modal = null;
    await rpc("prefs.save", nextPrefs);
    render();
  }
});

function handleServerPush(msg) {
  if (msg.type === "init") {
    state.version = msg.version || "0.1.0";
    state.prefs = Object.assign(state.prefs, msg.prefs || {});
    if (msg.ws) state.ws = msg.ws;
    if (msg.mocks) state.mocks = msg.mocks;
    render();
  } else if (msg.type === "http_response") {
    if (msg.ws) state.ws = msg.ws;
    const tab = state.tabs.find((t) => t.id === msg.tabId) || getActiveTab();
    const r = msg.response || {};
    if (tab) {
      tab.loading = false;
      tab.response = r;
    }
    for (const lg of r.logs || []) {
      state.consoleLogs.unshift({ kind: "log", level: lg.level, message: lg.message, time: nowClock() });
    }
    state.consoleLogs.unshift({
      kind: "http",
      time: nowClock(),
      method: (r.sentRequest && r.sentRequest.method) || "GET",
      url: r.effectiveUrl || (r.sentRequest && r.sentRequest.url) || "",
      status: r.status || 0,
      durationMs: (r.timings && r.timings.totalMs) || 0,
      httpVersion: r.httpVersion,
      remoteIp: r.remoteIp,
      remotePort: r.remotePort,
      tlsInfo: r.tlsInfo,
      rawRequestHeaders: r.rawRequestHeaders,
      rawResponseHeaders: r.rawResponseHeaders
    });
    render();
  } else if (msg.type === "ws_event") {
    const ev = msg.event;
    const tab = state.tabs.find((t) => t.wsId === ev.wsId);
    if (tab) {
      tab.wsMessages = tab.wsMessages || [];
      if (ev.type === "open") {
        tab.wsConnected = true;
        tab.wsMessages.unshift({ dir: "sys", data: "WebSocket handshake complete (101 Switching Protocols)", time: nowClock() });
      } else if (ev.type === "message") {
        tab.wsMessages.unshift({ dir: "in", data: ev.data, time: nowClock() });
      } else if (ev.type === "close" || ev.type === "error") {
        tab.wsConnected = false;
        tab.wsMessages.unshift({ dir: "sys", data: `${ev.type.toUpperCase()}: ${ev.data}`, time: nowClock() });
      }
      render();
    }
  } else if (msg.type === "sse_event") {
    const ev = msg.event;
    const tab = state.tabs.find((t) => t.sseId === ev.sseId);
    if (tab) {
      tab.sseEvents = tab.sseEvents || [];
      if (ev.type === "event") {
        tab.sseEvents.unshift({ eventType: ev.eventType, eventId: ev.eventId, data: ev.data, time: nowClock() });
      } else if (ev.type === "close" || ev.type === "error") {
        tab.sseConnected = false;
      }
      render();
    }
  } else if (msg.type === "mock_hit") {
    const m = state.mocks.find((x) => x.id === msg.mockId);
    if (m) {
      m.hits = msg.hits;
      m.logs = [msg.hit].concat((m.logs || []).slice(0, 49));
      render();
    }
  } else if (msg.type === "command") {
    const cmd = msg.command;
    if (cmd === "file.newModal") { state.modal = "new"; render(); }
    else if (cmd === "file.import") { state.modal = "import"; render(); }
    else if (cmd === "tab.newHttp") createNewProtocolTab("http");
    else if (cmd === "tab.newGraphql") createNewProtocolTab("graphql");
    else if (cmd === "tab.newWebsocket") createNewProtocolTab("websocket");
    else if (cmd === "tab.newSse") createNewProtocolTab("sse");
    else if (cmd === "tab.newGrpc") createNewProtocolTab("grpc");
    else if (cmd === "req.send") sendActiveHttpRequest();
    else if (cmd === "req.save") saveActiveRequest();
    else if (cmd === "view.search") openQuickSearch();
    else if (cmd === "view.toggleSidebar") { state.showSidebar = !state.showSidebar; render(); }
    else if (cmd === "view.toggleLayout") {
      state.prefs.layout = state.prefs.layout === "horizontal" ? "vertical" : "horizontal";
      rpc("prefs.save", { layout: state.prefs.layout });
      render();
    }
    else if (cmd === "view.toggleCodegen") {
      state.rightDrawer = !state.rightDrawer;
      if (state.rightDrawer) refreshCodegenIfOpen();
      else render();
    }
    else if (cmd === "view.toggleConsole") { state.showConsole = !state.showConsole; render(); }
    else if (cmd === "view.runner") openSpecialTab("runner");
    else if (cmd === "view.cookies") { state.modal = "cookies"; render(); }
    else if (cmd === "view.vault") openSpecialTab("env", { envId: "__vault__" });
    else if (cmd === "view.docs") openSpecialTab("docs");
    else if (cmd === "view.toggleTheme") {
      state.prefs.theme = state.prefs.theme === "light" ? "dark" : "light";
      rpc("prefs.save", { theme: state.prefs.theme });
      render();
    }
    else if (cmd === "app.settings") { state.modal = "settings"; render(); }
  } else if (msg.type === "hot_reload") {
    if (msg.target === "css") {
      const link = document.getElementById("lpost-css");
      if (link) link.href = `/app.css?t=${Date.now()}`;
    } else {
      location.reload();
    }
  }
}

function connectWs() {
  const proto = location.protocol === "https:" ? "wss:" : "ws:";
  wsSock = new WebSocket(`${proto}//${location.host}/ws`);
  wsSock.onmessage = (ev) => {
    try {
      const msg = JSON.parse(ev.data);
      if (msg.id && pendingRpc.has(msg.id)) {
        const resFn = pendingRpc.get(msg.id);
        pendingRpc.delete(msg.id);
        resFn(msg.result);
      } else {
        handleServerPush(msg);
      }
    } catch (_) {}
  };
  wsSock.onclose = () => setTimeout(connectWs, 400);
}

// Automation & Live Feature Verification Bridge
window.__LPOST = {
  state,
  render,
  rpc,
  openRequestById,
  createNewProtocolTab,
  openSpecialTab,
  sendActiveHttpRequest,
  refreshCodegenIfOpen,
  SAMPLE_CURL_IMPORT,
  SAMPLE_OPENAPI_IMPORT
};

connectWs();
window.addEventListener("resize", syncNativeTitlebarHitRects);
