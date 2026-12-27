// ui/views.js - Complete Pure-SVG Renderers for All Postman Views, Multi-Protocol Tabs, Runner, Mock Server, Docs, Flows & Modals
import { ICONS } from "./icons.js";
import {
  esc, formatBytes, formatMs, tryPrettyJson, filterJsonByPath,
  renderHighlightedCode, buildResolvedVarTable, CODEGEN_LANGUAGES,
  AUTH_TYPES, PM_PRE_SNIPPETS, PM_TEST_SNIPPETS
} from "./helpers.js";

export function badgeForReq(r) {
  const p = String(r.protocol || "http").toLowerCase();
  if (p === "graphql") return { cls: "m-GQL", txt: "GQL" };
  if (p === "websocket") return { cls: "m-WS", txt: "WS" };
  if (p === "sse") return { cls: "m-SSE", txt: "SSE" };
  if (p === "grpc") return { cls: "m-GRPC", txt: "gRPC" };
  const m = String(r.method || "GET").toUpperCase();
  return { cls: `m-${m}`, txt: m === "DELETE" ? "DEL" : (m === "OPTIONS" ? "OPT" : m) };
}

export function renderSidebarContent(state) {
  const ws = state.ws;
  const rail = state.rail;

  if (rail === "collections") {
    const q = (state.filterText || "").toLowerCase();
    const renderItems = (items, colId, depth) =>
      (items || []).map((it) => {
        if (it.kind === "folder") {
          const open = !state.collapsed[it.id];
          return `
            <div class="tree-fld-hdr" data-act="toggle-node" data-id="${esc(it.id)}" style="padding-left:${depth * 14 + 8}px">
              <span>${open ? ICONS.chevDown : ICONS.chevRight}</span>
              <span>${ICONS.folder}</span>
              <span class="tree-label">${esc(it.name)}</span>
              <span class="tree-actions">
                <button class="icon-btn" style="width:20px;height:20px" data-act="new-req-in" data-col="${esc(colId)}" data-fld="${esc(it.id)}" title="Add Request">${ICONS.plus}</button>
              </span>
            </div>
            ${open ? renderItems(it.items || [], colId, depth + 1) : ""}
          `;
        }
        if (q && !String(it.name || "").toLowerCase().includes(q) && !String(it.url || "").toLowerCase().includes(q)) {
          return "";
        }
        const b = badgeForReq(it);
        const isAct = state.activeTab && state.activeTab.req && state.activeTab.req.id === it.id;
        return `
          <div class="tree-req-row ${isAct ? "active" : ""}" data-act="open-req" data-col="${esc(colId)}" data-id="${esc(it.id)}" style="padding-left:${depth * 14 + 16}px">
            <span class="method-badge ${b.cls}">${b.txt}</span>
            <span class="tree-label">${esc(it.name)}</span>
            <span class="tree-actions">
              <button class="icon-btn" style="width:18px;height:18px" data-act="dup-req" data-col="${esc(colId)}" data-id="${esc(it.id)}" title="Duplicate">${ICONS.copy}</button>
              <button class="icon-btn" style="width:18px;height:18px" data-act="del-req" data-col="${esc(colId)}" data-id="${esc(it.id)}" title="Delete">${ICONS.trash}</button>
            </span>
          </div>
        `;
      }).join("");

    return `
      <div class="sb-filter-bar">
        <button class="icon-btn" data-act="new-collection" title="Create New Collection">${ICONS.plus}</button>
        <div class="sb-filter-input-wrap">
          ${ICONS.search}
          <input class="sb-filter-input" id="sb-filter" placeholder="Filter collections..." value="${esc(state.filterText)}"/>
        </div>
      </div>
      <div class="sb-tree">
        ${(ws.collections || []).map((col) => {
          const open = !state.collapsed[col.id];
          return `
            <div class="tree-col-hdr" data-act="toggle-node" data-id="${esc(col.id)}">
              <span>${open ? ICONS.chevDown : ICONS.chevRight}</span>
              <span class="tree-label">${esc(col.name)}</span>
              <span class="tree-actions">
                <button class="icon-btn" style="width:20px;height:20px" data-act="open-docs" data-col="${esc(col.id)}" title="View Documentation">${ICONS.docs}</button>
                <button class="icon-btn" style="width:20px;height:20px" data-act="open-runner" data-col="${esc(col.id)}" title="Run Collection">${ICONS.runner}</button>
                <button class="icon-btn" style="width:20px;height:20px" data-act="export-col" data-col="${esc(col.id)}" title="Export Collection v2.1">${ICONS.exportIcon}</button>
                <button class="icon-btn" style="width:20px;height:20px" data-act="new-req-in" data-col="${esc(col.id)}" data-fld="" title="Add Request">${ICONS.plus}</button>
              </span>
            </div>
            ${open ? renderItems(col.items || [], col.id, 1) : ""}
          `;
        }).join("")}
      </div>
    `;
  }

  if (rail === "environments") {
    return `
      <div class="sb-filter-bar">
        <button class="icon-btn" data-act="new-environment" title="Create Environment">${ICONS.plus}</button>
        <span style="font-weight:600;color:var(--fg-muted)">Environments & Vault</span>
      </div>
      <div class="sb-tree">
        <div class="tree-req-row ${state.activeTab && state.activeTab.envId === "__globals__" ? "active" : ""}" style="padding-left:14px" data-act="open-env" data-id="__globals__">
          ${ICONS.environments}<span class="tree-label">Globals</span>
        </div>
        <div class="tree-req-row ${state.activeTab && state.activeTab.envId === "__vault__" ? "active" : ""}" style="padding-left:14px" data-act="open-env" data-id="__vault__">
          ${ICONS.vault}<span class="tree-label">Local Secret Vault</span>
        </div>
        <div style="height:1px;background:var(--border);margin:6px 10px"></div>
        ${(ws.environments || []).map((e) => `
          <div class="tree-req-row ${state.activeTab && state.activeTab.envId === e.id ? "active" : ""}" style="padding-left:14px" data-act="open-env" data-id="${esc(e.id)}">
            <span style="color:${ws.activeEnvironmentId === e.id ? "var(--ok-green)" : "var(--fg-subtle)"}">${ICONS.check}</span>
            <span class="tree-label">${esc(e.name)}</span>
            <span class="tree-actions">
              <button class="icon-btn" style="width:18px;height:18px" data-act="export-env" data-id="${esc(e.id)}" title="Export Environment">${ICONS.exportIcon}</button>
            </span>
          </div>
        `).join("")}
      </div>
    `;
  }

  if (rail === "history") {
    const hist = ws.history || [];
    return `
      <div class="sb-filter-bar" style="justify-content:space-between">
        <span style="font-weight:600;color:var(--fg-muted)">Recent Requests (${hist.length})</span>
        <button class="hdr-btn" style="height:22px;font-size:11px" data-act="clear-history">Clear</button>
      </div>
      <div class="sb-tree">
        ${hist.length === 0 ? `<div style="padding:18px;color:var(--fg-subtle);text-align:center">No history recorded yet.</div>` :
          hist.map((h, idx) => {
            const b = badgeForReq({ protocol: h.protocol, method: h.method });
            return `
              <div class="tree-req-row" style="padding-left:12px;height:32px" data-act="open-history" data-idx="${idx}">
                <span class="method-badge ${b.cls}">${b.txt}</span>
                <span class="tree-label" title="${esc(h.url)}">${esc(h.url)}</span>
                <span style="font-size:10px;color:${h.status >= 200 && h.status < 400 ? "var(--ok-green)" : "var(--err-red)"}">${h.status || ""}</span>
              </div>
            `;
          }).join("")}
      </div>
    `;
  }

  if (rail === "mocks") {
    const mocks = state.mocks || [];
    return `
      <div class="sb-filter-bar" style="justify-content:space-between">
        <span style="font-weight:600;color:var(--fg-muted)">Local Mock Servers</span>
        <button class="hdr-btn hdr-btn-solid" style="height:22px;font-size:11px" data-act="open-mock-tab">${ICONS.plus} Create</button>
      </div>
      <div class="sb-tree">
        ${mocks.length === 0 ? `<div style="padding:16px;color:var(--fg-subtle)">Spin up an instant local HTTP Mock Server serving your Collection's saved Examples.</div>` :
          mocks.map((m) => `
            <div class="tree-req-row" style="padding-left:12px;height:34px" data-act="open-mock-tab">
              <span class="online-dot"></span>
              <span class="tree-label">${esc(m.name)} (:${m.port})</span>
              <span style="font-size:10px;color:var(--fg-muted)">${m.hits} hits</span>
            </div>
          `).join("")}
      </div>
    `;
  }

  if (rail === "apis") {
    return `
      <div class="sb-filter-bar" style="justify-content:space-between">
        <span style="font-weight:600;color:var(--fg-muted)">API Specifications</span>
        <button class="hdr-btn hdr-btn-solid" style="height:22px;font-size:11px" data-act="open-import-openapi">${ICONS.plus} OpenAPI</button>
      </div>
      <div class="sb-tree" style="padding:12px">
        <div style="padding:10px;border:1px solid var(--border);border-radius:6px;background:var(--bg-elevated);margin-bottom:8px">
          <div style="font-weight:600;margin-bottom:4px">OpenAPI 3.0 / Swagger 2.0</div>
          <div style="font-size:11px;color:var(--fg-muted);margin-bottom:8px">Import JSON schemas into Collections with auto-generated sample payloads.</div>
          <button class="hdr-btn hdr-btn-solid" data-act="open-import-openapi">Import OpenAPI Spec</button>
        </div>
        <div style="padding:10px;border:1px solid var(--border);border-radius:6px;background:var(--bg-elevated)">
          <div style="font-weight:600;margin-bottom:4px">Protobuf (.proto) gRPC</div>
          <div style="font-size:11px;color:var(--fg-muted);margin-bottom:8px">Parse service RPC methods & message schemas natively.</div>
          <button class="hdr-btn hdr-btn-solid" data-act="new-proto-tab" data-proto="grpc">New gRPC Tab</button>
        </div>
      </div>
    `;
  }

  // Flows
  return `
    <div class="sb-filter-bar" style="justify-content:space-between">
      <span style="font-weight:600;color:var(--fg-muted)">API Flows</span>
      <button class="hdr-btn hdr-btn-solid" style="height:22px;font-size:11px" data-act="open-flows-tab">Open Canvas</button>
    </div>
    <div class="sb-tree">
      <div class="tree-req-row active" style="padding-left:14px" data-act="open-flows-tab">
        ${ICONS.flows}<span class="tree-label">User Provisioning & Audit Flow</span>
      </div>
    </div>
  `;
}

function renderKvTable(rows, tableKind, includeFileType = false) {
  const list = Array.isArray(rows) ? rows.slice() : [];
  list.push({ key: "", value: "", description: "", type: "text", filePath: "", enabled: false, _ghost: true });
  return `
    <table class="kv-table" data-kv-kind="${tableKind}">
      <thead>
        <tr>
          <th style="width:32px"></th>
          <th>Key</th>
          ${includeFileType ? `<th style="width:76px">Type</th>` : ""}
          <th>Value</th>
          <th>Description</th>
          <th style="width:32px"></th>
        </tr>
      </thead>
      <tbody>
        ${list.map((r, idx) => `
          <tr data-kv-idx="${idx}">
            <td style="text-align:center">
              ${r._ghost ? "" : `<input type="checkbox" class="kv-chk" data-kv-field="enabled" ${r.enabled !== false ? "checked" : ""}/>`}
            </td>
            <td><input class="kv-input" data-kv-field="key" placeholder="Key" value="${esc(r.key || "")}"/></td>
            ${includeFileType ? `
              <td>
                <select class="kv-input" data-kv-field="type" style="cursor:pointer">
                  <option value="text" ${r.type !== "file" ? "selected" : ""}>Text</option>
                  <option value="file" ${r.type === "file" ? "selected" : ""}>File</option>
                </select>
              </td>
            ` : ""}
            <td>
              ${includeFileType && r.type === "file" ? `
                <div style="display:flex;align-items:center;gap:6px">
                  <button class="hdr-btn hdr-btn-solid" style="height:22px;font-size:11px" data-act="pick-form-file" data-idx="${idx}">Select File</button>
                  <span class="mono" style="font-size:11px;color:var(--fg-muted);overflow:hidden;text-overflow:ellipsis">${esc(r.filePath || "No file chosen")}</span>
                </div>
              ` : `<input class="kv-input" data-kv-field="value" placeholder="Value" value="${esc(r.value || "")}"/>`}
            </td>
            <td><input class="kv-input" data-kv-field="description" placeholder="Description" value="${esc(r.description || "")}"/></td>
            <td style="text-align:center">
              ${r._ghost ? "" : `<button class="icon-btn" style="width:20px;height:20px" data-act="del-kv-row" data-kind="${tableKind}" data-idx="${idx}">${ICONS.trash}</button>`}
            </td>
          </tr>
        `).join("")}
      </tbody>
    </table>
  `;
}

function renderAuthPane(req) {
  const auth = req.auth || { type: "inherit" };
  const t = (auth.type || "inherit").toLowerCase();
  const typeOpts = AUTH_TYPES.map((a) => `<option value="${a.id}" ${a.id === t ? "selected" : ""}>${esc(a.label)}</option>`).join("");

  let fieldsHtml = `<div style="color:var(--fg-muted);padding:12px 0">This request does not use any authorization, or inherits credentials from its parent Collection.</div>`;
  if (t === "bearer") {
    fieldsHtml = `
      <div class="form-row"><span class="form-label">Token</span><input class="form-input mono" data-auth-field="token" placeholder="Bearer token or {{bearerToken}}" value="${esc(auth.token || "")}"/></div>
    `;
  } else if (t === "apikey") {
    fieldsHtml = `
      <div class="form-row"><span class="form-label">Key</span><input class="form-input mono" data-auth-field="key" placeholder="X-API-Key" value="${esc(auth.key || "X-API-Key")}"/></div>
      <div class="form-row"><span class="form-label">Value</span><input class="form-input mono" data-auth-field="value" placeholder="{{apiKey}}" value="${esc(auth.value || "")}"/></div>
      <div class="form-row"><span class="form-label">Add to</span>
        <select class="form-select" data-auth-field="in">
          <option value="header" ${auth.in !== "query" ? "selected" : ""}>Header</option>
          <option value="query" ${auth.in === "query" ? "selected" : ""}>Query Params</option>
        </select>
      </div>
    `;
  } else if (t === "basic" || t === "digest" || t === "ntlm") {
    fieldsHtml = `
      <div class="form-row"><span class="form-label">Username</span><input class="form-input mono" data-auth-field="username" value="${esc(auth.username || "")}"/></div>
      <div class="form-row"><span class="form-label">Password</span><input class="form-input mono" type="password" data-auth-field="password" value="${esc(auth.password || "")}"/></div>
    `;
  } else if (t === "jwt") {
    fieldsHtml = `
      <div class="form-row"><span class="form-label">Algorithm</span><input class="form-input mono" value="HS256 (HMAC-SHA256)" disabled/></div>
      <div class="form-row"><span class="form-label">Secret</span><input class="form-input mono" data-auth-field="secret" placeholder="{{vault:masterSecret}}" value="${esc(auth.secret || "")}"/></div>
      <div class="form-row"><span class="form-label">Header Prefix</span><input class="form-input mono" data-auth-field="headerPrefix" value="${esc(auth.headerPrefix || "Bearer")}"/></div>
      <div style="margin-top:8px">
        <div class="form-label" style="margin-bottom:5px">JWT Payload (JSON)</div>
        <textarea class="code-textarea" style="height:92px;min-height:92px" data-auth-field="payload">${esc(auth.payload || '{\n  "sub": "lpost-desktop",\n  "role": "admin"\n}')}</textarea>
      </div>
    `;
  } else if (t === "oauth2") {
    fieldsHtml = `
      <div class="form-row"><span class="form-label">Current Token</span><input class="form-input mono" data-auth-field="accessToken" placeholder="Access Token" value="${esc(auth.accessToken || "")}"/></div>
      <div class="form-row"><span class="form-label">Header Prefix</span><input class="form-input mono" data-auth-field="headerPrefix" value="${esc(auth.headerPrefix || "Bearer")}"/></div>
      <div style="height:1px;background:var(--border);margin:10px 0"></div>
      <div style="font-weight:600;margin-bottom:8px;color:var(--fg)">Configure New Token</div>
      <div class="form-row"><span class="form-label">Grant Type</span>
        <select class="form-select" data-auth-field="grantType">
          <option value="client_credentials" ${auth.grantType === "client_credentials" ? "selected" : ""}>Client Credentials</option>
          <option value="password" ${auth.grantType === "password" ? "selected" : ""}>Password Credentials</option>
          <option value="refresh_token" ${auth.grantType === "refresh_token" ? "selected" : ""}>Refresh Token</option>
        </select>
      </div>
      <div class="form-row"><span class="form-label">Access Token URL</span><input class="form-input mono" data-auth-field="accessTokenUrl" placeholder="{{baseUrl}}/oauth/token" value="${esc(auth.accessTokenUrl || "{{baseUrl}}/oauth/token")}"/></div>
      <div class="form-row"><span class="form-label">Client ID</span><input class="form-input mono" data-auth-field="clientId" value="${esc(auth.clientId || "lpost_client")}"/></div>
      <div class="form-row"><span class="form-label">Client Secret</span><input class="form-input mono" type="password" data-auth-field="clientSecret" value="${esc(auth.clientSecret || "lpost_secret")}"/></div>
      <div class="form-row"><span class="form-label">Scope</span><input class="form-input mono" data-auth-field="scope" value="${esc(auth.scope || "api:read api:write")}"/></div>
      <button class="btn-send" style="height:30px;border-radius:5px;font-size:11.5px" data-act="oauth2-fetch-token">Get New Access Token</button>
    `;
  } else if (t === "oauth1") {
    fieldsHtml = `
      <div class="form-row"><span class="form-label">Consumer Key</span><input class="form-input mono" data-auth-field="consumerKey" value="${esc(auth.consumerKey || "")}"/></div>
      <div class="form-row"><span class="form-label">Consumer Secret</span><input class="form-input mono" data-auth-field="consumerSecret" value="${esc(auth.consumerSecret || "")}"/></div>
      <div class="form-row"><span class="form-label">Access Token</span><input class="form-input mono" data-auth-field="token" value="${esc(auth.token || "")}"/></div>
      <div class="form-row"><span class="form-label">Token Secret</span><input class="form-input mono" data-auth-field="tokenSecret" value="${esc(auth.tokenSecret || "")}"/></div>
    `;
  } else if (t === "awsv4") {
    fieldsHtml = `
      <div class="form-row"><span class="form-label">AccessKey</span><input class="form-input mono" data-auth-field="accessKey" value="${esc(auth.accessKey || "")}"/></div>
      <div class="form-row"><span class="form-label">SecretKey</span><input class="form-input mono" type="password" data-auth-field="secretKey" value="${esc(auth.secretKey || "")}"/></div>
      <div class="form-row"><span class="form-label">AWS Region</span><input class="form-input mono" data-auth-field="region" value="${esc(auth.region || "us-east-1")}"/></div>
      <div class="form-row"><span class="form-label">Service Name</span><input class="form-input mono" data-auth-field="service" value="${esc(auth.service || "execute-api")}"/></div>
      <div class="form-row"><span class="form-label">Session Token</span><input class="form-input mono" data-auth-field="sessionToken" value="${esc(auth.sessionToken || "")}"/></div>
    `;
  } else if (t === "hawk") {
    fieldsHtml = `
      <div class="form-row"><span class="form-label">Hawk Auth ID</span><input class="form-input mono" data-auth-field="authId" value="${esc(auth.authId || "")}"/></div>
      <div class="form-row"><span class="form-label">Hawk Auth Key</span><input class="form-input mono" data-auth-field="authKey" value="${esc(auth.authKey || "")}"/></div>
    `;
  }

  return `
    <div class="auth-layout">
      <div class="auth-left">
        <div class="form-label" style="margin-bottom:6px">Auth Type</div>
        <select class="form-select" id="auth-type-select">${typeOpts}</select>
        <p style="margin-top:10px;font-size:11px;color:var(--fg-subtle);line-height:1.45">
          The authorization header or query parameter will be automatically generated and signed when you send the request.
        </p>
      </div>
      <div>${fieldsHtml}</div>
    </div>
  `;
}

function renderBodyPane(req) {
  const b = req.body || { mode: "none", raw: "", rawLang: "json", urlencoded: [], formdata: [], binaryFile: "", graphql: { query: "", variables: "{}" } };
  const mode = b.mode || "none";
  const modes = [
    ["none", "none"],
    ["formdata", "form-data"],
    ["urlencoded", "x-www-form-urlencoded"],
    ["raw", "raw"],
    ["binary", "binary"],
    ["graphql", "GraphQL"]
  ];

  let editorHtml = `<div style="padding:24px;text-align:center;color:var(--fg-subtle)">This request does not have a body</div>`;
  if (mode === "raw") {
    editorHtml = `<textarea class="code-textarea" id="req-raw-body" placeholder="Enter raw request body...">${esc(b.raw || "")}</textarea>`;
  } else if (mode === "urlencoded") {
    editorHtml = renderKvTable(b.urlencoded || [], "urlencoded", false);
  } else if (mode === "formdata") {
    editorHtml = renderKvTable(b.formdata || [], "formdata", true);
  } else if (mode === "binary") {
    editorHtml = `
      <div style="display:flex;align-items:center;gap:10px;padding:12px;border:1px dashed var(--border-strong);border-radius:6px">
        <button class="hdr-btn hdr-btn-solid" data-act="pick-binary-file">Select Binary File...</button>
        <span class="mono" style="color:var(--fg-muted)">${esc(b.binaryFile || "No file selected")}</span>
      </div>
    `;
  } else if (mode === "graphql") {
    const gq = b.graphql || { query: "", variables: "{}" };
    editorHtml = `
      <div style="display:grid;grid-template-columns:1.5fr 1fr;gap:10px;height:185px">
        <div style="display:flex;flex-direction:column;gap:4px">
          <span class="form-label">QUERY</span>
          <textarea class="code-textarea" data-gql-field="query">${esc(gq.query || "")}</textarea>
        </div>
        <div style="display:flex;flex-direction:column;gap:4px">
          <span class="form-label">GRAPHQL VARIABLES</span>
          <textarea class="code-textarea" data-gql-field="variables">${esc(gq.variables || "{}")}</textarea>
        </div>
      </div>
    `;
  }

  return `
    <div class="body-mode-bar">
      <div class="radio-group">
        ${modes.map(([id, lbl]) => `
          <label class="radio-lbl ${mode === id ? "active" : ""}">
            <input type="radio" name="body-mode" value="${id}" ${mode === id ? "checked" : ""}/>
            <span>${lbl}</span>
          </label>
        `).join("")}
      </div>
      ${mode === "raw" ? `
        <div style="display:flex;align-items:center;gap:8px">
          <select class="form-select" id="raw-lang-select" style="height:24px;width:105px;color:var(--send-blue);font-weight:600">
            ${["json", "text", "javascript", "html", "xml"].map((l) => `<option value="${l}" ${(b.rawLang || "json") === l ? "selected" : ""}>${l.toUpperCase()}</option>`).join("")}
          </select>
          <button class="hdr-btn hdr-btn-solid" style="height:24px;font-size:11px" data-act="beautify-body">Beautify</button>
        </div>
      ` : ""}
    </div>
    ${editorHtml}
  `;
}

function renderScriptsPane(tab) {
  const req = tab.req;
  const phase = tab.scriptTab || "test";
  const snippets = phase === "pre" ? PM_PRE_SNIPPETS : PM_TEST_SNIPPETS;
  const val = phase === "pre" ? (req.preRequestScript || "") : (req.testScript || "");
  return `
    <div class="scripts-layout">
      <div class="scripts-nav">
        <button class="scripts-nav-btn ${phase === "pre" ? "active" : ""}" data-act="set-script-tab" data-phase="pre">
          <span>Pre-request</span>
          ${(req.preRequestScript || "").trim() ? `<span class="subtab-dot"></span>` : ""}
        </button>
        <button class="scripts-nav-btn ${phase === "test" ? "active" : ""}" data-act="set-script-tab" data-phase="test">
          <span>Post-response</span>
          ${(req.testScript || "").trim() ? `<span class="subtab-dot"></span>` : ""}
        </button>
      </div>
      <div>
        <textarea class="code-textarea" id="req-script-editor" placeholder="// Write Postman pm.* JavaScript (executed natively via JavaScriptCore)...">${esc(val)}</textarea>
      </div>
      <div class="snippets-rail">
        <div style="font-weight:600;font-size:11px;color:var(--fg-muted);margin-bottom:6px">SNIPPETS</div>
        ${snippets.map((s, idx) => `<button class="snippet-link" data-act="insert-snippet" data-phase="${phase}" data-idx="${idx}">${esc(s.label)}</button>`).join("")}
      </div>
    </div>
  `;
}

function renderSettingsPane(req) {
  const s = req.settings || { httpVersion: "auto", verifySsl: true, followRedirects: true, maxRedirects: 10, useCookieJar: true };
  return `
    <div style="max-width:560px">
      <div class="form-row">
        <span class="form-label">HTTP Version</span>
        <select class="form-select" data-setting-field="httpVersion">
          <option value="auto" ${s.httpVersion === "auto" ? "selected" : ""}>Auto (HTTP/2 + HTTP/1.1)</option>
          <option value="1.1" ${s.httpVersion === "1.1" ? "selected" : ""}>HTTP/1.1</option>
          <option value="2" ${s.httpVersion === "2" ? "selected" : ""}>HTTP/2</option>
        </select>
      </div>
      <div class="form-row">
        <span class="form-label">SSL Verification</span>
        <label style="display:flex;align-items:center;gap:8px;cursor:pointer">
          <input type="checkbox" class="kv-chk" data-setting-field="verifySsl" ${s.verifySsl !== false ? "checked" : ""}/>
          <span>Verify SSL peer & host certificates</span>
        </label>
      </div>
      <div class="form-row">
        <span class="form-label">Follow Redirects</span>
        <label style="display:flex;align-items:center;gap:8px;cursor:pointer">
          <input type="checkbox" class="kv-chk" data-setting-field="followRedirects" ${s.followRedirects !== false ? "checked" : ""}/>
          <span>Automatically follow HTTP 3xx redirects</span>
        </label>
      </div>
      <div class="form-row">
        <span class="form-label">Cookie Jar</span>
        <label style="display:flex;align-items:center;gap:8px;cursor:pointer">
          <input type="checkbox" class="kv-chk" data-setting-field="useCookieJar" ${s.useCookieJar !== false ? "checked" : ""}/>
          <span>Send & store cookies in Workspace Cookie Jar</span>
        </label>
      </div>
      <div class="form-row">
        <span class="form-label">Max Redirects</span>
        <input type="number" class="form-input mono" style="width:110px" data-setting-field="maxRedirects" value="${Number(s.maxRedirects || 10)}"/>
      </div>
    </div>
  `;
}

function renderVisualizerContent(resp) {
  let chartHtml = "";
  try {
    const parsed = JSON.parse(resp.body || "{}");
    if (Array.isArray(parsed.benchmarks) && parsed.benchmarks.length > 0) {
      const maxSz = Math.max(...parsed.benchmarks.map((b) => Number(b.sizeMb || 1)));
      chartHtml = `
        <div class="vis-bars">
          <div style="font-weight:600;font-size:12px;margin-bottom:4px">Desktop Bundle Size Comparison (Lower is Better)</div>
          ${parsed.benchmarks.map((b, i) => {
            const pct = Math.max(2, Math.min(100, (Number(b.sizeMb) / maxSz) * 100));
            const color = i === 0 ? "var(--ok-green)" : (i === 3 ? "var(--accent)" : "var(--send-blue)");
            return `
              <div class="vis-bar-row">
                <span style="font-weight:${i === 0 ? "700" : "500"}">${esc(b.client)}</span>
                <div class="vis-bar-track"><div class="vis-bar-fill" style="width:${pct}%;background:${color}"></div></div>
                <span class="mono" style="text-align:right">${b.sizeMb} MB</span>
              </div>
            `;
          }).join("")}
        </div>
      `;
    }
  } catch (_) {}

  const vis = resp.visualizer;
  if (!vis && !chartHtml) {
    return `
      <div class="empty-state">
        <h3>No Visualizer Template Set</h3>
        <p>Call <code class="mono">pm.visualizer.set(template, data)</code> in your Post-response script to render live tables and charts here.</p>
      </div>
    `;
  }
  return `
    <div class="vis-container">
      ${chartHtml}
      ${vis && vis.html ? vis.html : ""}
    </div>
  `;
}

export function renderResponsePane(tab, state) {
  const resp = tab.response;
  if (tab.loading) {
    return `
      <div class="resp-pane">
        <div class="empty-state">
          ${ICONS.emptyRocket}
          <h3>Sending Request...</h3>
          <p>Executing native libcurl transfer & JavaScriptCore scripts</p>
          <button class="hdr-btn hdr-btn-solid" data-act="cancel-http">Cancel Request</button>
        </div>
      </div>
    `;
  }
  if (!resp) {
    return `
      <div class="resp-pane">
        <div class="resp-header-bar">
          <span style="font-weight:600;color:var(--fg-muted)">Response</span>
        </div>
        <div class="empty-state">
          ${ICONS.emptyRocket}
          <h3>Click Send to get a response</h3>
          <p>Inspect JSON, HTML, Visualizer charts, Chai test assertions, cookies, and microsecond DNS/TCP/TLS/TTFB timings.</p>
        </div>
      </div>
    `;
  }

  const code = Number(resp.status || 0);
  const stCls = code >= 200 && code < 300 ? "status-2xx" : (code >= 300 && code < 400 ? "status-3xx" : "status-err");
  const timings = resp.timings || {};
  const sizes = resp.sizes || {};
  const totalBytes = Number(sizes.headerBytes || 0) + Number(sizes.bodyBytes || 0);
  const tests = Array.isArray(resp.tests) ? resp.tests : [];
  const passedCnt = tests.filter((t) => t.passed).length;
  const rtab = tab.respTab || "body";
  const rmode = tab.respBodyMode || "pretty";

  let timingPopover = "";
  if (state.showTimingPopover) {
    const tot = Math.max(0.01, Number(timings.totalMs || 1));
    const phases = [
      ["DNS Lookup", timings.dnsMs || 0, "#38bdf8"],
      ["TCP Handshake", timings.tcpMs || 0, "#a78bfa"],
      ["TLS Handshake", timings.tlsMs || 0, "#f472b6"],
      ["Waiting (TTFB)", timings.ttfbMs || 0, "#22c55e"],
      ["Content Download", timings.downloadMs || 0, "#fbbf24"]
    ];
    timingPopover = `
      <div class="timing-popover" data-keep-popover="1">
        <div class="timing-title">
          <span>Response Time Breakdown</span>
          <span class="mono" style="color:var(--ok-green)">${formatMs(timings.totalMs)}</span>
        </div>
        ${phases.map(([lbl, val, col]) => `
          <div class="timing-row">
            <span style="color:var(--fg-muted)">${lbl}</span>
            <div class="timing-track"><div class="timing-bar" style="width:${Math.min(100, (Number(val) / tot) * 100)}%;background:${col}"></div></div>
            <span class="mono" style="text-align:right">${formatMs(val)}</span>
          </div>
        `).join("")}
        <div style="margin-top:8px;padding-top:8px;border-top:1px solid var(--border);font-size:11px;color:var(--fg-muted);display:flex;justify-content:space-between">
          <span>${esc(resp.httpVersion || "HTTP/1.1")} · ${esc(resp.remoteIp || "127.0.0.1")}:${resp.remotePort || ""}</span>
          <span>Body: ${formatBytes(sizes.bodyBytes)} / Hdr: ${formatBytes(sizes.headerBytes)}</span>
        </div>
      </div>
    `;
  }

  let bodyArea = "";
  if (rtab === "body") {
    if (!resp.ok && code === 0) {
      bodyArea = `<div class="empty-state"><h3 style="color:var(--err-red)">Could not send request</h3><p>${esc(resp.error || "Connection refused")}</p></div>`;
    } else if (rmode === "visualize") {
      bodyArea = renderVisualizerContent(resp);
    } else if (rmode === "preview") {
      const ct = String(resp.contentType || "").toLowerCase();
      if (ct.startsWith("image/") && resp.bodyBase64) {
        bodyArea = `<div style="padding:20px;text-align:center"><img src="data:${esc(ct)};base64,${resp.bodyBase64}" style="max-width:100%;max-height:420px;border-radius:6px"/></div>`;
      } else {
        bodyArea = `<iframe sandbox="" srcdoc="${esc(resp.body || "")}" style="width:100%;height:100%;border:none;background:#fff"></iframe>`;
      }
    } else if (rmode === "raw") {
      bodyArea = `<pre class="code-content wrap" style="padding:12px 14px">${esc(resp.body || "")}</pre>`;
    } else {
      const pretty = tryPrettyJson(resp.body || "");
      const filtered = filterJsonByPath(pretty.text, tab.respFilter || "");
      bodyArea = renderHighlightedCode(filtered, pretty.isJson, tab.wrapResp);
    }
  } else if (rtab === "headers") {
    bodyArea = `
      <div style="padding:10px 14px">
        <table class="kv-table">
          <thead><tr><th style="width:240px">Key</th><th>Value</th></tr></thead>
          <tbody>
            ${(resp.headers || []).map((h) => `<tr><td class="mono">${esc(h.key)}</td><td class="mono" style="user-select:text">${esc(h.value)}</td></tr>`).join("")}
          </tbody>
        </table>
      </div>
    `;
  } else if (rtab === "cookies") {
    const scs = resp.setCookies || [];
    bodyArea = scs.length === 0
      ? `<div class="empty-state"><p>No Set-Cookie headers returned by this response.</p></div>`
      : `<div style="padding:10px 14px"><table class="kv-table"><thead><tr><th>Raw Set-Cookie Header</th></tr></thead><tbody>${scs.map((c) => `<tr><td class="mono">${esc(c)}</td></tr>`).join("")}</tbody></table></div>`;
  } else if (rtab === "tests") {
    bodyArea = tests.length === 0
      ? `<div class="empty-state"><h3>No tests for this request</h3><p>Add <code class="mono">pm.test("...", () => ...)</code> assertions in the Scripts tab.</p></div>`
      : `
        <div class="test-list">
          ${tests.map((t) => `
            <div class="test-row">
              <div>
                <span class="test-badge ${t.passed ? "test-pass" : "test-fail"}">${t.passed ? "PASS" : "FAIL"}</span>
                <span style="font-weight:500">${esc(t.name)}</span>
                ${t.error ? `<div class="mono" style="margin-top:4px;color:var(--err-red);font-size:11px">${esc(t.error)}</div>` : ""}
              </div>
              <span class="mono" style="font-size:11px;color:var(--fg-subtle)">${t.durationMs || 0} ms</span>
            </div>
          `).join("")}
        </div>
      `;
  }

  return `
    <div class="resp-pane">
      <div class="resp-header-bar">
        <div class="subtab-list">
          <button class="subtab-btn ${rtab === "body" ? "active" : ""}" data-act="set-resp-tab" data-tab="body">Body</button>
          <button class="subtab-btn ${rtab === "cookies" ? "active" : ""}" data-act="set-resp-tab" data-tab="cookies">Cookies ${(resp.setCookies || []).length ? `<span class="subtab-count">(${resp.setCookies.length})</span>` : ""}</button>
          <button class="subtab-btn ${rtab === "headers" ? "active" : ""}" data-act="set-resp-tab" data-tab="headers">Headers <span class="subtab-count">(${(resp.headers || []).length})</span></button>
          <button class="subtab-btn ${rtab === "tests" ? "active" : ""}" data-act="set-resp-tab" data-tab="tests">
            Test Results
            ${tests.length ? `<span class="subtab-count" style="color:${passedCnt === tests.length ? "var(--ok-green)" : "var(--err-red)"}">(${passedCnt}/${tests.length})</span>` : ""}
          </button>
        </div>

        <div class="resp-meta-pills">
          ${code > 0 ? `<span class="status-pill ${stCls}">${code} ${esc(resp.statusText || "")}</span>` : `<span class="status-pill status-err">ERROR</span>`}
          <span class="meta-stat ${state.showTimingPopover ? "active" : ""}" data-act="toggle-timing-popover" data-keep-popover="1">Time: <strong>${formatMs(timings.totalMs)}</strong> ${ICONS.chevDown}</span>
          <span class="meta-stat">Size: <strong>${formatBytes(totalBytes)}</strong></span>
          <button class="hdr-btn hdr-btn-solid" style="height:23px;font-size:11px" data-act="save-as-example">${ICONS.save} Save as Example</button>
          ${timingPopover}
        </div>
      </div>

      ${rtab === "body" ? `
        <div class="resp-toolbar">
          <div class="seg-pills">
            <button class="seg-btn ${rmode === "pretty" ? "active" : ""}" data-act="set-resp-mode" data-mode="pretty">Pretty</button>
            <button class="seg-btn ${rmode === "raw" ? "active" : ""}" data-act="set-resp-mode" data-mode="raw">Raw</button>
            <button class="seg-btn ${rmode === "preview" ? "active" : ""}" data-act="set-resp-mode" data-mode="preview">Preview</button>
            <button class="seg-btn ${rmode === "visualize" ? "active" : ""}" data-act="set-resp-mode" data-mode="visualize">Visualize ${resp.visualizer ? "●" : ""}</button>
          </div>
          <div style="display:flex;align-items:center;gap:6px">
            <input class="form-input mono" id="resp-filter-input" style="height:24px;width:190px;font-size:11px" placeholder="Filter or $.benchmarks[0]..." value="${esc(tab.respFilter || "")}"/>
            <button class="icon-btn ${tab.wrapResp ? "active" : ""}" data-act="toggle-resp-wrap" title="Wrap Lines">↵</button>
            <button class="icon-btn" data-act="copy-resp-body" title="Copy Response Body">${ICONS.copy}</button>
          </div>
        </div>
      ` : ""}

      <div class="resp-body-scroll">${bodyArea}</div>
    </div>
  `;
}

export function renderCenterTab(tab, state) {
  if (!tab) return `<div class="empty-state">${ICONS.emptyRocket}<h3>No active tab</h3></div>`;

  // Special non-request tabs: Runner, Environment Editor, Docs, Mock Server, Flows
  if (tab.kind === "runner") return renderRunnerTab(tab, state);
  if (tab.kind === "env") return renderEnvEditorTab(tab, state);
  if (tab.kind === "docs") return renderDocsTab(tab, state);
  if (tab.kind === "mocks") return renderMocksTab(tab, state);
  if (tab.kind === "flows") return renderFlowsTab(tab, state);

  const req = tab.req;
  const proto = String(req.protocol || "http").toLowerCase();
  const activeCol = (state.ws.collections || []).find((c) => c.id === tab.collectionId) || state.ws.collections[0];
  const varMap = buildResolvedVarTable(state.ws, activeCol);

  // Check first {{variable}} in URL for instant preview pill
  let varChipHtml = "";
  const vm = String(req.url || "").match(/\{\{\s*([^}]+?)\s*\}\}/);
  if (vm && vm[1]) {
    const k = vm[1].trim();
    const hit = varMap[k];
    varChipHtml = hit
      ? `<span class="var-preview-chip" title="Scope: ${esc(hit.scope)}">{{${esc(k)}}} = ${esc(hit.secret ? "••••••••" : hit.value)}</span>`
      : `<span class="var-preview-chip" style="color:var(--err-red)">{{${esc(k)}}} unresolved</span>`;
  }

  if (proto === "websocket") return renderWebSocketTab(tab, state, varChipHtml);
  if (proto === "sse") return renderSseTab(tab, state, varChipHtml);
  if (proto === "grpc") return renderGrpcTab(tab, state, varChipHtml);
  if (proto === "graphql") return renderGraphqlTab(tab, state, varChipHtml);

  // Standard HTTP / REST Workbench
  const sub = tab.subTab || "params";
  const pCnt = (req.params || []).filter((p) => p.enabled !== false && p.key).length;
  const hCnt = (req.headers || []).filter((h) => h.enabled !== false && h.key).length;
  const hasScripts = Boolean((req.preRequestScript || "").trim() || (req.testScript || "").trim());
  const isTwoPane = state.prefs.layout === "horizontal";

  let subContent = "";
  if (sub === "params") {
    subContent = `
      <div class="section-label-row">
        <span>Query Params</span>
        <button class="hdr-btn" style="height:22px;font-size:11px" data-act="toggle-bulk-params">${tab.bulkParams ? "Key-Value Edit" : "Bulk Edit"}</button>
      </div>
      ${tab.bulkParams
        ? `<textarea class="code-textarea" id="bulk-params-area" style="height:125px">${esc((req.params || []).filter((p) => p.key).map((p) => `${p.enabled === false ? "//" : ""}${p.key}:${p.value || ""}`).join("\n"))}</textarea>`
        : renderKvTable(req.params || [], "params", false)}
      ${(req.pathVars && req.pathVars.length > 0) ? `
        <div class="section-label-row" style="margin-top:14px"><span>Path Variables (:param)</span></div>
        ${renderKvTable(req.pathVars, "pathVars", false)}
      ` : ""}
    `;
  } else if (sub === "auth") {
    subContent = renderAuthPane(req);
  } else if (sub === "headers") {
    subContent = `
      <div class="section-label-row"><span>Request Headers</span></div>
      ${renderKvTable(req.headers || [], "headers", false)}
    `;
  } else if (sub === "body") {
    subContent = renderBodyPane(req);
  } else if (sub === "scripts") {
    subContent = renderScriptsPane(tab);
  } else if (sub === "settings") {
    subContent = renderSettingsPane(req);
  }

  const methods = ["GET", "POST", "PUT", "PATCH", "DELETE", "HEAD", "OPTIONS"];
  const curM = String(req.method || "GET").toUpperCase();
  const paneStyle = isTwoPane ? `width:${state.reqSplitPct}%` : `height:${state.reqSplitPct}%`;

  return `
    <div class="req-workbench">
      <div class="req-breadcrumb-bar">
        <div class="crumb-trail">
          <span>${esc(activeCol ? activeCol.name : "Scratchpad")}</span>
          <span>/</span>
          <input class="crumb-name-input" id="req-name-input" value="${esc(req.name || "Untitled Request")}"/>
        </div>
        <div class="crumb-actions">
          <button class="hdr-btn hdr-btn-solid" data-act="save-req">${ICONS.save} Save</button>
          <button class="hdr-btn" data-act="load-first-example">Examples (${(req.examples || []).length})</button>
        </div>
      </div>

      <div class="url-composer-bar">
        <div class="url-input-group">
          <select class="method-select m-${curM}" id="req-method-select">
            ${methods.map((m) => `<option value="${m}" ${m === curM ? "selected" : ""}>${m}</option>`).join("")}
          </select>
          <input class="url-text-input" id="req-url-input" placeholder="Enter URL or paste cURL command..." value="${esc(req.url || "")}"/>
          ${varChipHtml}
        </div>
        <div class="send-btn-group">
          ${tab.loading
            ? `<button class="btn-send btn-send-cancel" data-act="cancel-http">Cancel</button>`
            : `<button class="btn-send" data-act="send-http">${ICONS.send} Send</button>`}
          <button class="btn-send-drop" data-act="send-http" title="Send Request (⌘↵)">${ICONS.chevDown}</button>
        </div>
      </div>

      <div class="req-split-container ${isTwoPane ? "two-pane" : ""}">
        <div class="req-config-pane" style="${paneStyle}">
          <div class="subtab-bar">
            <div class="subtab-list">
              <button class="subtab-btn ${sub === "params" ? "active" : ""}" data-act="set-subtab" data-sub="params">Params ${pCnt ? `<span class="subtab-count">(${pCnt})</span>` : ""}</button>
              <button class="subtab-btn ${sub === "auth" ? "active" : ""}" data-act="set-subtab" data-sub="auth">Authorization</button>
              <button class="subtab-btn ${sub === "headers" ? "active" : ""}" data-act="set-subtab" data-sub="headers">Headers ${hCnt ? `<span class="subtab-count">(${hCnt})</span>` : ""}</button>
              <button class="subtab-btn ${sub === "body" ? "active" : ""}" data-act="set-subtab" data-sub="body">Body ${req.body && req.body.mode !== "none" ? `<span class="subtab-dot"></span>` : ""}</button>
              <button class="subtab-btn ${sub === "scripts" ? "active" : ""}" data-act="set-subtab" data-sub="scripts">Scripts ${hasScripts ? `<span class="subtab-dot"></span>` : ""}</button>
              <button class="subtab-btn ${sub === "settings" ? "active" : ""}" data-act="set-subtab" data-sub="settings">Settings</button>
            </div>
            <button class="hdr-btn" style="font-size:11px;color:var(--send-blue)" data-act="open-modal" data-modal="cookies">Cookies (${(state.ws.cookies || []).length})</button>
          </div>
          <div class="config-body">${subContent}</div>
        </div>

        <div class="${isTwoPane ? "sash-v" : "sash-h"}" id="sash-req-split"></div>
        ${renderResponsePane(tab, state)}
      </div>
    </div>
  `;
}

function renderGraphqlTab(tab, state, varChipHtml) {
  const req = tab.req;
  const gq = (req.body && req.body.graphql) || { query: "", variables: "{}" };
  const schema = tab.gqlSchema;
  const objTypes = schema
    ? (schema.types || []).filter((t) => !String(t.name || "").startsWith("__") && Array.isArray(t.fields) && t.fields.length > 0)
    : [];

  return `
    <div class="req-workbench">
      <div class="req-breadcrumb-bar">
        <div class="crumb-trail">
          ${ICONS.graphql}<span>GraphQL</span><span>/</span>
          <input class="crumb-name-input" id="req-name-input" value="${esc(req.name)}"/>
        </div>
        <div class="crumb-actions">
          <button class="hdr-btn hdr-btn-solid" data-act="gql-introspect">Fetch Schema (Introspect)</button>
          <button class="hdr-btn hdr-btn-solid" data-act="save-req">${ICONS.save} Save</button>
        </div>
      </div>
      <div class="url-composer-bar">
        <div class="url-input-group">
          <span class="method-select m-GQL" style="display:inline-flex;align-items:center;justify-content:center">GQL</span>
          <input class="url-text-input" id="req-url-input" value="${esc(req.url || "")}"/>
          ${varChipHtml}
        </div>
        <button class="btn-send" style="height:36px;border-radius:6px" data-act="send-http">${ICONS.send} Query</button>
      </div>
      <div class="req-split-container">
        <div class="req-config-pane" style="height:${state.reqSplitPct}%">
          <div class="config-body" style="padding:8px 14px">
            <div class="gql-grid">
              <div class="gql-box">
                <div class="gql-box-hdr">
                  <span>SCHEMA EXPLORER</span>
                  <button class="hdr-btn" style="height:20px;font-size:10px;color:var(--send-blue)" data-act="gql-introspect">Refresh</button>
                </div>
                <div style="flex:1;overflow-y:auto;padding:8px;font-size:11.5px">
                  ${!schema ? `<div style="color:var(--fg-subtle);padding:8px">Click <strong>Fetch Schema</strong> to introspect live types, queries, and mutations.</div>` :
                    objTypes.map((ot) => `
                      <div style="margin-bottom:8px">
                        <div style="font-weight:700;color:var(--accent)">${esc(ot.name)}</div>
                        ${(ot.fields || []).map((f) => `
                          <div style="padding:2px 0 2px 10px;color:var(--fg-muted);cursor:pointer" data-act="gql-insert-field" data-field="${esc(f.name)}">
                            • <span class="mono" style="color:var(--fg)">${esc(f.name)}</span>
                          </div>
                        `).join("")}
                      </div>
                    `).join("")}
                </div>
              </div>
              <div class="gql-box">
                <div class="gql-box-hdr"><span>QUERY</span></div>
                <textarea class="code-textarea" style="border:none;border-radius:0" data-gql-field="query">${esc(gq.query || "")}</textarea>
              </div>
              <div class="gql-box">
                <div class="gql-box-hdr"><span>GRAPHQL VARIABLES</span></div>
                <textarea class="code-textarea" style="border:none;border-radius:0" data-gql-field="variables">${esc(gq.variables || "{}")}</textarea>
              </div>
            </div>
          </div>
        </div>
        <div class="sash-h" id="sash-req-split"></div>
        ${renderResponsePane(tab, state)}
      </div>
    </div>
  `;
}

function renderWebSocketTab(tab, state, varChipHtml) {
  const req = tab.req;
  const connected = Boolean(tab.wsId && tab.wsConnected);
  const msgs = tab.wsMessages || [];
  return `
    <div class="req-workbench">
      <div class="req-breadcrumb-bar">
        <div class="crumb-trail">${ICONS.websocket}<span>WebSocket (RFC-6455)</span><span>/</span><input class="crumb-name-input" id="req-name-input" value="${esc(req.name)}"/></div>
        <div class="crumb-actions">
          ${connected ? `<span class="status-pill status-2xx">● CONNECTED</span>` : `<span class="status-pill" style="background:var(--bg-elevated);color:var(--fg-muted)">DISCONNECTED</span>`}
          <button class="hdr-btn hdr-btn-solid" data-act="save-req">${ICONS.save} Save</button>
        </div>
      </div>
      <div class="url-composer-bar">
        <div class="url-input-group">
          <span class="method-select m-WS" style="display:inline-flex;align-items:center;justify-content:center">WS</span>
          <input class="url-text-input" id="req-url-input" placeholder="ws:// or wss://" value="${esc(req.url || "")}"/>
          ${varChipHtml}
        </div>
        ${connected
          ? `<button class="btn-send" style="height:36px;border-radius:6px;background:var(--err-red)" data-act="ws-disconnect">Disconnect</button>`
          : `<button class="btn-send" style="height:36px;border-radius:6px" data-act="ws-connect">Connect</button>`}
      </div>
      <div class="req-split-container">
        <div class="req-config-pane" style="height:44%">
          <div class="subtab-bar">
            <div class="subtab-list"><span class="subtab-btn active">Message Composer</span></div>
            <div style="display:flex;gap:6px">
              ${(req.savedMessages || []).map((sm, idx) => `<button class="hdr-btn hdr-btn-solid" style="height:22px;font-size:11px" data-act="ws-load-saved" data-idx="${idx}">${esc(sm.name)}</button>`).join("")}
              <button class="btn-send" style="height:24px;padding:0 12px;border-radius:4px;font-size:11.5px" data-act="ws-send" ${connected ? "" : "disabled"}>Send Frame</button>
            </div>
          </div>
          <div class="config-body">
            <textarea class="code-textarea" id="ws-draft-input" style="height:120px;min-height:100px" placeholder="Compose JSON or text WebSocket message...">${esc(req.wsDraft || "")}</textarea>
          </div>
        </div>
        <div class="resp-pane">
          <div class="resp-header-bar">
            <span style="font-weight:600">Messages (${msgs.length})</span>
            <button class="hdr-btn" style="height:22px;font-size:11px" data-act="ws-clear">Clear Messages</button>
          </div>
          <div class="resp-body-scroll">
            ${msgs.length === 0 ? `<div class="empty-state"><p>Connect to a WebSocket endpoint and send messages to inspect bidirectional frames in real time.</p></div>` :
              msgs.map((m) => `
                <div class="stream-msg-row">
                  <span class="dir-badge ${m.dir === "out" ? "dir-out" : (m.dir === "in" ? "dir-in" : "dir-sys")}">${m.dir === "out" ? "↑ SENT" : (m.dir === "in" ? "↓ RECV" : "● INFO")}</span>
                  <span style="flex:1;white-space:pre-wrap;word-break:break-all;user-select:text">${esc(m.data)}</span>
                  <span style="color:var(--fg-subtle);font-size:10.5px">${esc(m.time)}</span>
                </div>
              `).join("")}
          </div>
        </div>
      </div>
    </div>
  `;
}

function renderSseTab(tab, state, varChipHtml) {
  const req = tab.req;
  const active = Boolean(tab.sseId && tab.sseConnected);
  const evs = tab.sseEvents || [];
  return `
    <div class="req-workbench">
      <div class="req-breadcrumb-bar">
        <div class="crumb-trail">${ICONS.sse}<span>Server-Sent Events (SSE)</span><span>/</span><input class="crumb-name-input" id="req-name-input" value="${esc(req.name)}"/></div>
        <div class="crumb-actions">
          ${active ? `<span class="status-pill status-2xx">● STREAMING</span>` : ""}
          <button class="hdr-btn hdr-btn-solid" data-act="save-req">${ICONS.save} Save</button>
        </div>
      </div>
      <div class="url-composer-bar">
        <div class="url-input-group">
          <span class="method-select m-SSE" style="display:inline-flex;align-items:center;justify-content:center">SSE</span>
          <input class="url-text-input" id="req-url-input" value="${esc(req.url || "")}"/>
          ${varChipHtml}
        </div>
        ${active
          ? `<button class="btn-send" style="height:36px;border-radius:6px;background:var(--err-red)" data-act="sse-disconnect">Disconnect</button>`
          : `<button class="btn-send" style="height:36px;border-radius:6px" data-act="sse-connect">Connect Stream</button>`}
      </div>
      <div class="resp-pane">
        <div class="resp-header-bar">
          <span style="font-weight:600">Event Stream (${evs.length} events)</span>
          <button class="hdr-btn" style="height:22px;font-size:11px" data-act="sse-clear">Clear Stream</button>
        </div>
        <div class="resp-body-scroll">
          ${evs.length === 0 ? `<div class="empty-state"><p>Click Connect Stream to subscribe to live text/event-stream events.</p></div>` :
            evs.map((e) => `
              <div class="stream-msg-row">
                <span class="dir-badge dir-in">${esc(e.eventType || "message")}</span>
                ${e.eventId ? `<span style="color:var(--fg-subtle)">#${esc(e.eventId)}</span>` : ""}
                <span style="flex:1;white-space:pre-wrap;user-select:text">${esc(e.data)}</span>
                <span style="color:var(--fg-subtle);font-size:10.5px">${esc(e.time)}</span>
              </div>
            `).join("")}
        </div>
      </div>
    </div>
  `;
}

function renderGrpcTab(tab, state, varChipHtml) {
  const req = tab.req;
  const g = req.grpc || { service: "lpost.v1.UserService", method: "GetUser", proto: "", metadata: [], message: "{\n  \"id\": 1\n}" };
  const parsed = tab.parsedProto;
  const gsub = tab.grpcSub || "message";

  let methodOpts = `<option value="${esc(g.service)}/${esc(g.method)}">${esc(g.service)} / ${esc(g.method)}</option>`;
  if (parsed && Array.isArray(parsed.services) && parsed.services.length > 0) {
    methodOpts = parsed.services.flatMap((svc) =>
      (svc.methods || []).map((m) => {
        const val = `${svc.fullName}/${m.name}`;
        const sel = svc.fullName === g.service && m.name === g.method ? "selected" : "";
        return `<option value="${esc(val)}" ${sel}>${esc(svc.fullName)} / ${esc(m.name)} (${m.streaming})</option>`;
      })
    ).join("");
  }

  return `
    <div class="req-workbench">
      <div class="req-breadcrumb-bar">
        <div class="crumb-trail">${ICONS.grpc}<span>gRPC (Protobuf / Connect)</span><span>/</span><input class="crumb-name-input" id="req-name-input" value="${esc(req.name)}"/></div>
        <div class="crumb-actions">
          <button class="hdr-btn hdr-btn-solid" data-act="grpc-parse-proto">Parse .proto Schema</button>
          <button class="hdr-btn hdr-btn-solid" data-act="save-req">${ICONS.save} Save</button>
        </div>
      </div>
      <div class="url-composer-bar">
        <div class="url-input-group" style="flex:0.9">
          <span class="method-select m-GRPC" style="display:inline-flex;align-items:center;justify-content:center">gRPC</span>
          <input class="url-text-input" id="req-url-input" placeholder="Server URL" value="${esc(req.url || "")}"/>
          ${varChipHtml}
        </div>
        <select class="form-select mono" id="grpc-method-select" style="flex:1;height:36px">${methodOpts}</select>
        <button class="btn-send" style="height:36px;border-radius:6px" data-act="send-http">${ICONS.send} Invoke</button>
      </div>
      <div class="req-split-container">
        <div class="req-config-pane" style="height:${state.reqSplitPct}%">
          <div class="subtab-bar">
            <div class="subtab-list">
              <button class="subtab-btn ${gsub === "message" ? "active" : ""}" data-act="set-grpc-sub" data-sub="message">Message (JSON)</button>
              <button class="subtab-btn ${gsub === "metadata" ? "active" : ""}" data-act="set-grpc-sub" data-sub="metadata">Metadata</button>
              <button class="subtab-btn ${gsub === "proto" ? "active" : ""}" data-act="set-grpc-sub" data-sub="proto">Service Definition (.proto)</button>
            </div>
          </div>
          <div class="config-body">
            ${gsub === "message" ? `<textarea class="code-textarea" id="grpc-msg-input">${esc(g.message || "{}")}</textarea>` : ""}
            ${gsub === "metadata" ? renderKvTable(g.metadata || [], "grpcMeta", false) : ""}
            ${gsub === "proto" ? `<textarea class="code-textarea" id="grpc-proto-input">${esc(g.proto || "")}</textarea>` : ""}
          </div>
        </div>
        <div class="sash-h" id="sash-req-split"></div>
        ${renderResponsePane(tab, state)}
      </div>
    </div>
  `;
}

function renderRunnerTab(tab, state) {
  const cols = state.ws.collections || [];
  const selCol = cols.find((c) => c.id === tab.collectionId) || cols[0] || { id: "", name: "None", items: [] };
  const summary = tab.runSummary;

  return `
    <div class="req-workbench">
      <div class="req-breadcrumb-bar">
        <div class="crumb-trail">${ICONS.runner}<span style="font-weight:600;color:var(--fg)">Collection Runner</span></div>
      </div>
      <div class="runner-grid">
        <div class="runner-cfg">
          <div class="form-label" style="margin-bottom:5px">Target Collection</div>
          <select class="form-select" id="runner-col-select" style="margin-bottom:12px">
            ${cols.map((c) => `<option value="${esc(c.id)}" ${c.id === selCol.id ? "selected" : ""}>${esc(c.name)}</option>`).join("")}
          </select>

          <div class="form-label" style="margin-bottom:5px">Iterations</div>
          <input type="number" class="form-input mono" id="runner-iterations" min="1" max="100" value="${tab.iterations || 2}" style="margin-bottom:12px"/>

          <div class="form-label" style="margin-bottom:5px">Delay Between Requests (ms)</div>
          <input type="number" class="form-input mono" id="runner-delay" min="0" value="${tab.delayMs || 0}" style="margin-bottom:12px"/>

          <div class="form-label" style="margin-bottom:5px">Data-Driven Input (CSV or JSON Array)</div>
          <textarea class="code-textarea" id="runner-data-text" style="height:95px;min-height:95px;margin-bottom:12px" placeholder='teamFilter,role\ncore,Systems\nplatform,Compiler'>${esc(tab.dataText || "")}</textarea>

          <button class="btn-send" style="width:100%;height:36px;justify-content:center;border-radius:6px" data-act="execute-runner">
            ${ICONS.runner} ${tab.running ? "Running Suite..." : `Run ${esc(selCol.name)}`}
          </button>
        </div>

        <div class="runner-results">
          ${!summary ? `
            <div class="empty-state">
              ${ICONS.emptyRocket}
              <h3>Ready to execute automated API test suite</h3>
              <p>Runs all HTTP, GraphQL, and gRPC requests across iterations with data-file variables, <code class="mono">pm.test</code> Chai assertions, and <code class="mono">pm.execution.setNextRequest</code> branching.</p>
            </div>
          ` : `
            <div style="display:flex;align-items:center;justify-content:space-between;margin-bottom:12px">
              <div>
                <h2 style="font-size:15px">${esc(summary.collectionName)} — Run Summary</h2>
                <span style="font-size:11.5px;color:var(--fg-muted)">Completed ${summary.iterations} iteration(s) across ${summary.totalRequests} requests in ${formatMs(summary.totalDurationMs)}</span>
              </div>
              <span class="status-pill ${summary.allPassed ? "status-2xx" : "status-err"}">${summary.allPassed ? "ALL TESTS PASSED" : `${summary.failedTests} FAILED`}</span>
            </div>

            <div class="stat-cards">
              <div class="stat-card"><div class="form-label">Iterations</div><div class="stat-card-val">${summary.iterations}</div></div>
              <div class="stat-card"><div class="form-label">Requests</div><div class="stat-card-val">${summary.totalRequests}</div></div>
              <div class="stat-card"><div class="form-label">Passed Assertions</div><div class="stat-card-val" style="color:var(--ok-green)">${summary.passedTests}</div></div>
              <div class="stat-card"><div class="form-label">Failed Assertions</div><div class="stat-card-val" style="color:${summary.failedTests ? "var(--err-red)" : "var(--fg-muted)"}">${summary.failedTests}</div></div>
            </div>

            ${(summary.results || []).map((it) => `
              <div style="margin-bottom:14px">
                <div style="font-weight:700;font-size:12px;margin-bottom:6px;color:var(--accent)">Iteration #${it.iteration}</div>
                ${(it.steps || []).map((st) => {
                  const b = badgeForReq({ method: st.method });
                  return `
                    <div class="test-row" style="flex-direction:column;align-items:stretch;gap:6px;margin-bottom:6px">
                      <div style="display:flex;align-items:center;justify-content:space-between">
                        <div style="display:flex;align-items:center;gap:8px">
                          <span class="method-badge ${b.cls}">${b.txt}</span>
                          <span style="font-weight:600">${esc(st.requestName)}</span>
                          <span class="mono" style="font-size:11px;color:var(--fg-subtle)">${esc(st.url)}</span>
                        </div>
                        <div style="display:flex;align-items:center;gap:8px">
                          <span class="status-pill ${st.status >= 200 && st.status < 400 ? "status-2xx" : "status-err"}">${st.status} ${esc(st.statusText)}</span>
                          <span class="mono" style="font-size:11px;color:var(--fg-muted)">${formatMs(st.durationMs)} · ${formatBytes(st.sizeBytes)}</span>
                        </div>
                      </div>
                      ${(st.tests || []).map((t) => `
                        <div style="padding-left:42px;font-size:11.5px">
                          <span class="test-badge ${t.passed ? "test-pass" : "test-fail"}">${t.passed ? "PASS" : "FAIL"}</span>
                          <span>${esc(t.name)}</span>
                        </div>
                      `).join("")}
                    </div>
                  `;
                }).join("")}
              </div>
            `).join("")}
          `}
        </div>
      </div>
    </div>
  `;
}

function renderEnvEditorTab(tab, state) {
  const ws = state.ws;
  let title = "Environment";
  let rows = [];
  if (tab.envId === "__globals__") {
    title = "Globals (Workspace-wide Variables)";
    rows = ws.globals || [];
  } else if (tab.envId === "__vault__") {
    title = "Local Secret Vault ({{vault:key}})";
    rows = (ws.vault || []).map((v) => ({ key: v.key, initial: "••••••••", value: v.value, type: "secret", enabled: v.enabled !== false }));
  } else {
    const env = (ws.environments || []).find((e) => e.id === tab.envId);
    title = env ? env.name : "Environment";
    rows = env ? (env.values || []) : [];
  }
  const displayRows = rows.concat([{ key: "", type: "default", initial: "", value: "", enabled: false, _ghost: true }]);

  return `
    <div class="req-workbench">
      <div class="req-breadcrumb-bar">
        <div class="crumb-trail">${tab.envId === "__vault__" ? ICONS.vault : ICONS.environments}<span style="font-weight:700;color:var(--fg)">${esc(title)}</span></div>
        <div class="crumb-actions">
          <button class="hdr-btn hdr-btn-solid" data-act="save-env-editor">${ICONS.save} Save Variables</button>
        </div>
      </div>
      <div class="config-body" style="padding:16px">
        <table class="kv-table" id="env-editor-table" data-env-id="${esc(tab.envId)}">
          <thead>
            <tr>
              <th style="width:34px"></th>
              <th>Variable</th>
              <th style="width:110px">Type</th>
              <th>Initial Value</th>
              <th>Current Value</th>
            </tr>
          </thead>
          <tbody>
            ${displayRows.map((r, idx) => `
              <tr data-env-row="${idx}">
                <td style="text-align:center">${r._ghost ? "" : `<input type="checkbox" class="kv-chk" data-ef="enabled" ${r.enabled !== false ? "checked" : ""}/>`}</td>
                <td><input class="kv-input" data-ef="key" placeholder="Add new variable" value="${esc(r.key || "")}"/></td>
                <td>
                  <select class="kv-input" data-ef="type">
                    <option value="default" ${r.type !== "secret" ? "selected" : ""}>default</option>
                    <option value="secret" ${r.type === "secret" ? "selected" : ""}>secret</option>
                  </select>
                </td>
                <td><input class="kv-input" data-ef="initial" type="${r.type === "secret" ? "password" : "text"}" placeholder="Initial value" value="${esc(r.initial || r.value || "")}"/></td>
                <td><input class="kv-input" data-ef="value" type="${r.type === "secret" ? "password" : "text"}" placeholder="Current value" value="${esc(r.value || "")}"/></td>
              </tr>
            `).join("")}
          </tbody>
        </table>
      </div>
    </div>
  `;
}

function renderMocksTab(tab, state) {
  const cols = state.ws.collections || [];
  const mocks = state.mocks || [];
  return `
    <div class="req-workbench">
      <div class="req-breadcrumb-bar">
        <div class="crumb-trail">${ICONS.mocks}<span style="font-weight:700;color:var(--fg)">Built-in Local HTTP Mock Servers</span></div>
      </div>
      <div class="runner-grid">
        <div class="runner-cfg">
          <div style="font-weight:600;margin-bottom:10px">Start New Local Mock Server</div>
          <div class="form-label" style="margin-bottom:5px">Mock Server Name</div>
          <input class="form-input" id="mock-name-input" value="Lube API Mock" style="margin-bottom:10px"/>
          <div class="form-label" style="margin-bottom:5px">Collection to Serve</div>
          <select class="form-select" id="mock-col-select" style="margin-bottom:10px">
            ${cols.map((c) => `<option value="${esc(c.id)}">${esc(c.name)}</option>`).join("")}
          </select>
          <div class="form-label" style="margin-bottom:5px">Local TCP Port (0 = auto)</div>
          <input type="number" class="form-input mono" id="mock-port-input" value="19470" style="margin-bottom:14px"/>
          <button class="btn-send" style="width:100%;height:34px;justify-content:center;border-radius:6px" data-act="start-mock-server">
            Start Mock Server
          </button>
        </div>
        <div class="runner-results">
          ${mocks.length === 0 ? `<div class="empty-state">${ICONS.mocks}<h3>No Mock Servers Running</h3><p>Start a mock server on the left to bind a real local HTTP server responding with your Collection's saved Examples.</p></div>` :
            mocks.map((m) => `
              <div style="padding:14px;border:1px solid var(--border);border-radius:8px;background:var(--bg-elevated);margin-bottom:14px">
                <div style="display:flex;align-items:center;justify-content:space-between;margin-bottom:10px">
                  <div>
                    <span class="status-pill status-2xx">● LISTENING</span>
                    <strong style="font-size:13.5px;margin-left:8px">${esc(m.name)}</strong>
                    <span class="mono" style="margin-left:10px;color:var(--send-blue)">${esc(m.url)}</span>
                  </div>
                  <div style="display:flex;gap:6px">
                    <button class="hdr-btn hdr-btn-solid" data-act="test-mock-hit" data-url="${esc(m.url)}">Send Test Hit</button>
                    <button class="hdr-btn hdr-btn-solid" data-act="copy-text" data-text="${esc(m.url)}">${ICONS.copy} Copy URL</button>
                    <button class="hdr-btn" style="color:var(--err-red)" data-act="stop-mock-server" data-id="${esc(m.id)}">Stop</button>
                  </div>
                </div>
                <div style="font-size:11.5px;color:var(--fg-muted);margin-bottom:8px">Collection: <strong>${esc(m.collectionName)}</strong> · Total Requests Served: <strong>${m.hits}</strong></div>
                <table class="kv-table">
                  <thead><tr><th style="width:80px">Method</th><th>Path</th><th style="width:90px">Status</th><th>Matched Request</th></tr></thead>
                  <tbody>
                    ${(m.logs || []).length === 0 ? `<tr><td colspan="4" style="color:var(--fg-subtle);text-align:center">Waiting for incoming requests...</td></tr>` :
                      (m.logs || []).map((l) => `
                        <tr>
                          <td><span class="method-badge m-${esc(l.method)}">${esc(l.method)}</span></td>
                          <td class="mono">${esc(l.path)}</td>
                          <td class="mono" style="color:${l.status < 400 ? "var(--ok-green)" : "var(--err-red)"}">${l.status}</td>
                          <td>${esc(l.matchedRequest || "Auto")}</td>
                        </tr>
                      `).join("")}
                  </tbody>
                </table>
              </div>
            `).join("")}
        </div>
      </div>
    </div>
  `;
}

function renderDocsTab(tab, state) {
  const col = (state.ws.collections || []).find((c) => c.id === tab.collectionId) || state.ws.collections[0];
  if (!col) return `<div class="empty-state"><p>No collection found.</p></div>`;

  const renderDocItems = (items) =>
    (items || []).map((it) => {
      if (it.kind === "folder") {
        return `
          <div style="margin:18px 0 10px;padding-bottom:6px;border-bottom:1px solid var(--border)">
            <h3 style="font-size:14px">${esc(it.name)}</h3>
            ${it.description ? `<p style="color:var(--fg-muted);margin-top:3px">${esc(it.description)}</p>` : ""}
          </div>
          ${renderDocItems(it.items || [])}
        `;
      }
      const b = badgeForReq(it);
      return `
        <div style="padding:14px;border:1px solid var(--border);border-radius:8px;background:var(--bg-elevated);margin-bottom:12px">
          <div style="display:flex;align-items:center;justify-content:space-between;margin-bottom:8px">
            <div style="display:flex;align-items:center;gap:8px">
              <span class="method-badge ${b.cls}">${b.txt}</span>
              <strong style="font-size:13px">${esc(it.name)}</strong>
            </div>
            <button class="hdr-btn hdr-btn-solid" style="height:23px;font-size:11px" data-act="open-req" data-col="${esc(col.id)}" data-id="${esc(it.id)}">Open in Builder</button>
          </div>
          <div class="mono" style="padding:7px 10px;background:var(--bg-panel);border:1px solid var(--border);border-radius:5px;margin-bottom:8px;user-select:text">${esc(it.method || "GET")} ${esc(it.url || "")}</div>
          ${(it.body && it.body.mode === "raw" && it.body.raw) ? `<pre class="mono" style="padding:8px 10px;background:var(--bg-panel);border-radius:5px;font-size:11px;overflow-x:auto">${esc(it.body.raw)}</pre>` : ""}
        </div>
      `;
    }).join("");

  return `
    <div class="req-workbench">
      <div class="req-breadcrumb-bar">
        <div class="crumb-trail">${ICONS.docs}<span style="font-weight:700;color:var(--fg)">API Documentation — ${esc(col.name)}</span></div>
        <div class="crumb-actions">
          <button class="hdr-btn hdr-btn-solid" data-act="copy-docs-md" data-col="${esc(col.id)}">${ICONS.copy} Copy Markdown</button>
        </div>
      </div>
      <div class="config-body" style="padding:20px 28px;max-width:960px">
        <h1 style="font-size:20px;margin-bottom:6px">${esc(col.name)}</h1>
        <p style="color:var(--fg-muted);line-height:1.5;margin-bottom:16px">${esc(col.description || "")}</p>
        ${renderDocItems(col.items || [])}
      </div>
    </div>
  `;
}

function renderFlowsTab(tab, state) {
  const f = tab.flowResult;
  return `
    <div class="req-workbench">
      <div class="req-breadcrumb-bar">
        <div class="crumb-trail">${ICONS.flows}<span style="font-weight:700;color:var(--fg)">Visual API Flow — User Provisioning & Telemetry Pipeline</span></div>
        <div class="crumb-actions">
          <button class="btn-send" style="height:28px;padding:0 14px;border-radius:5px;font-size:11.5px" data-act="run-visual-flow">${ICONS.runner} Run Flow</button>
        </div>
      </div>
      <div class="flows-canvas">
        <div class="flow-nodes-row">
          <div class="flow-node">
            <div class="flow-node-hdr"><span>1. Start Trigger</span><span class="status-pill status-2xx">READY</span></div>
            <div class="flow-node-body">Injects <code class="mono">{{baseUrl}}</code> &amp; trace GUID into pipeline context.</div>
          </div>
          <div class="flow-edge"></div>
          <div class="flow-node">
            <div class="flow-node-hdr"><span>2. POST /v1/users</span>${f ? `<span class="status-pill status-2xx">${f.step1Status} · ${formatMs(f.step1Ms)}</span>` : ""}</div>
            <div class="flow-node-body">Creates new engineer record and extracts <code class="mono">user.id</code>.</div>
          </div>
          <div class="flow-edge"></div>
          <div class="flow-node">
            <div class="flow-node-hdr"><span>3. GET /v1/users/:id</span>${f ? `<span class="status-pill status-2xx">${f.step2Status} · ${formatMs(f.step2Ms)}</span>` : ""}</div>
            <div class="flow-node-body">Verifies persisted record &amp; latency SLA (&lt; 50 ms).</div>
          </div>
          <div class="flow-edge"></div>
          <div class="flow-node">
            <div class="flow-node-hdr"><span>4. GraphQL /graphql</span>${f ? `<span class="status-pill status-2xx">${f.step3Status} · ${formatMs(f.step3Ms)}</span>` : ""}</div>
            <div class="flow-node-body">Queries aggregate team count (${f ? `<strong>${f.totalUsers} users</strong>` : "pending"}).</div>
          </div>
        </div>
        ${f ? `
          <div style="margin-top:22px;padding:14px;background:var(--bg-elevated);border:1px solid var(--border);border-radius:8px;max-width:780px">
            <div style="font-weight:700;margin-bottom:6px;color:var(--ok-green)">✓ Flow Executed Cleanly in ${formatMs(f.totalMs)}</div>
            <pre class="mono" style="font-size:11.5px;color:var(--fg-muted);white-space:pre-wrap">${esc(JSON.stringify(f.output, null, 2))}</pre>
          </div>
        ` : ""}
      </div>
    </div>
  `;
}

export function renderRightDrawer(state) {
  if (!state.rightDrawer) return "";
  return `
    <div class="sash-v" id="sash-right"></div>
    <aside class="right-drawer" style="width:${state.rightWidth}px">
      <div class="right-drawer-hdr">
        <span style="display:inline-flex;align-items:center;gap:6px">${ICONS.code}<span>Code snippet</span></span>
        <button class="icon-btn" data-act="close-right-drawer">${ICONS.close}</button>
      </div>
      <div style="padding:10px 12px;border-bottom:1px solid var(--border);display:flex;gap:6px">
        <select class="form-select" id="codegen-lang-select" style="flex:1">
          ${CODEGEN_LANGUAGES.map((l) => `<option value="${l.id}" ${state.codegenLang === l.id ? "selected" : ""}>${esc(l.label)}</option>`).join("")}
        </select>
        <button class="hdr-btn hdr-btn-solid" data-act="copy-codegen" title="Copy Code">${ICONS.copy}</button>
      </div>
      <div class="resp-body-scroll">
        ${renderHighlightedCode(state.codegenText || "// Generating snippet...", false, true)}
      </div>
    </aside>
  `;
}

export function renderConsoleDrawer(state) {
  if (!state.showConsole) return "";
  const items = state.consoleLogs || [];
  return `
    <div class="sash-h" id="sash-console"></div>
    <section class="console-drawer" style="height:${state.consoleHeight}px">
      <div class="console-hdr">
        <span style="display:inline-flex;align-items:center;gap:6px">${ICONS.console}<span>Postman Console (${items.length})</span></span>
        <div style="display:flex;gap:6px">
          <button class="hdr-btn" style="height:22px;font-size:11px" data-act="clear-console">Clear</button>
          <button class="icon-btn" style="width:22px;height:22px" data-act="toggle-console">${ICONS.close}</button>
        </div>
      </div>
      <div class="console-list">
        ${items.length === 0 ? `<div style="padding:16px;color:var(--fg-subtle)">Network wire headers, TLS handshake details, and console.log() script outputs appear here.</div>` :
          items.map((it, idx) => {
            if (it.kind === "http") {
              const open = Boolean(state.expandedConsole[idx]);
              return `
                <div class="console-entry">
                  <div class="console-entry-head" data-act="toggle-console-row" data-idx="${idx}">
                    <span>${open ? ICONS.chevDown : ICONS.chevRight}</span>
                    <span style="color:var(--fg-subtle)">${esc(it.time)}</span>
                    <span class="method-badge m-${esc(it.method)}">${esc(it.method)}</span>
                    <span style="flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap">${esc(it.url)}</span>
                    <span class="status-pill ${it.status >= 200 && it.status < 400 ? "status-2xx" : "status-err"}">${it.status}</span>
                    <span style="color:var(--fg-muted)">${formatMs(it.durationMs)}</span>
                  </div>
                  ${open ? `
                    <div class="console-wire-box"><strong>Network &amp; TLS:</strong> ${esc(it.tlsInfo || `${it.httpVersion || "HTTP/1.1"} -> ${it.remoteIp || "127.0.0.1"}:${it.remotePort || ""}`)}
<strong>--- Raw Request Headers ---</strong>
${esc((it.rawRequestHeaders || "").trim())}
<strong>--- Raw Response Headers ---</strong>
${esc((it.rawResponseHeaders || "").trim())}</div>
                  ` : ""}
                </div>
              `;
            }
            const col = it.level === "error" ? "var(--err-red)" : (it.level === "warn" ? "var(--warn-amber)" : "var(--fg)");
            return `
              <div class="console-entry">
                <div class="console-entry-head">
                  <span style="color:var(--fg-subtle)">${esc(it.time)}</span>
                  <span style="text-transform:uppercase;font-size:10px;color:${col}">[${esc(it.level || "log")}]</span>
                  <span style="color:${col};user-select:text">${esc(it.message)}</span>
                </div>
              </div>
            `;
          }).join("")}
      </div>
    </section>
  `;
}

export function renderModal(state) {
  const m = state.modal;
  if (!m) return "";

  if (m === "new") {
    const blocks = [
      ["http", "HTTP", "Debug REST & HTTP/2 APIs with all 11 auth modes", ICONS.send],
      ["graphql", "GraphQL", "Query GraphQL APIs with live schema introspection", ICONS.graphql],
      ["grpc", "gRPC", "Parse .proto definitions & invoke RPC services", ICONS.grpc],
      ["websocket", "WebSocket", "Real-time bidirectional ws:// & wss:// streams", ICONS.websocket],
      ["sse", "SSE Stream", "Subscribe to real-time text/event-stream endpoints", ICONS.sse],
      ["collection", "Collection", "Organize requests, variables, auth & test suites", ICONS.collections],
      ["environment", "Environment", "Switch variables across Local, Staging & Prod", ICONS.environments],
      ["mock", "Mock Server", "Spin up a live local HTTP server from Examples", ICONS.mocks],
      ["flow", "API Flow", "Chain multi-step visual request pipelines", ICONS.flows]
    ];
    return `
      <div class="modal-backdrop">
        <div class="modal-card" data-modal-card="1">
          <div class="modal-hdr"><span>Create New</span><button class="icon-btn" data-act="close-modal">${ICONS.close}</button></div>
          <div class="modal-body">
            <div class="new-blocks-grid">
              ${blocks.map(([id, title, desc, svg]) => `
                <button class="new-block-card" data-act="create-new-block" data-block="${id}">
                  <div style="margin-top:2px">${svg}</div>
                  <div>
                    <div style="font-weight:600;margin-bottom:3px;color:var(--fg)">${title}</div>
                    <div style="font-size:11px;color:var(--fg-muted);line-height:1.35">${desc}</div>
                  </div>
                </button>
              `).join("")}
            </div>
          </div>
        </div>
      </div>
    `;
  }

  if (m === "import") {
    return `
      <div class="modal-backdrop">
        <div class="modal-card" data-modal-card="1">
          <div class="modal-hdr">
            <span>Import — cURL, Postman Collection v2.1, Environment, OpenAPI 3.0, HAR</span>
            <button class="icon-btn" data-act="close-modal">${ICONS.close}</button>
          </div>
          <div class="modal-body">
            <div style="display:flex;align-items:center;justify-content:space-between;margin-bottom:10px;gap:8px">
              <div style="display:flex;gap:6px">
                <button class="hdr-btn hdr-btn-solid" data-act="import-pick-file">${ICONS.importIcon} Choose File...</button>
                <button class="hdr-btn hdr-btn-solid" data-act="fill-sample-curl">Load Sample cURL</button>
                <button class="hdr-btn hdr-btn-solid" data-act="fill-sample-openapi">Load Sample OpenAPI 3.0</button>
              </div>
              <button class="btn-send" style="height:30px;padding:0 16px;border-radius:5px" data-act="run-import-text">Import Now</button>
            </div>
            <textarea class="code-textarea" id="import-raw-textarea" style="height:260px" placeholder="Paste raw cURL command, OpenAPI 3.0 JSON, Postman Collection v2.1 JSON, Environment JSON, or HAR...">${esc(state.importDraft || "")}</textarea>
            ${state.importStatus ? `<div style="margin-top:8px;font-size:11.5px;color:var(--ok-green)">${esc(state.importStatus)}</div>` : ""}
          </div>
        </div>
      </div>
    `;
  }

  if (m === "search") {
    const items = state.searchableItems || [];
    const q = (state.quickSearch || "").toLowerCase();
    const filtered = items.filter((it) => !q || it.label.toLowerCase().includes(q) || (it.sub || "").toLowerCase().includes(q)).slice(0, 14);
    return `
      <div class="modal-backdrop">
        <div class="modal-card" data-modal-card="1" style="width:540px">
          <div class="modal-hdr">
            <input class="form-input" id="quick-search-input" placeholder="Jump to any request, collection, runner, mock server..." value="${esc(state.quickSearch || "")}" style="border:none;background:transparent;font-size:13px"/>
            <button class="icon-btn" data-act="close-modal">${ICONS.close}</button>
          </div>
          <div class="modal-body" style="padding:8px">
            ${filtered.map((it, idx) => `
              <div class="tree-req-row" style="padding-left:10px;border-radius:5px;height:32px" data-act="quick-jump" data-idx="${idx}">
                <span class="method-badge ${it.badgeCls || "m-GET"}">${esc(it.badge || "GO")}</span>
                <span class="tree-label">${esc(it.label)}</span>
                <span class="mono" style="font-size:10.5px;color:var(--fg-subtle)">${esc(it.sub || "")}</span>
              </div>
            `).join("")}
          </div>
        </div>
      </div>
    `;
  }

  if (m === "cookies") {
    const jar = state.ws.cookies || [];
    return `
      <div class="modal-backdrop">
        <div class="modal-card" data-modal-card="1">
          <div class="modal-hdr"><span>Manage Cookies (${jar.length})</span><button class="icon-btn" data-act="close-modal">${ICONS.close}</button></div>
          <div class="modal-body">
            ${jar.length === 0 ? `<div style="padding:18px;text-align:center;color:var(--fg-subtle)">Cookie Jar is empty. Responses returning Set-Cookie headers populate automatically.</div>` : `
              <table class="kv-table">
                <thead><tr><th>Domain</th><th>Name</th><th>Value</th><th>Flags</th><th style="width:36px"></th></tr></thead>
                <tbody>
                  ${jar.map((c, idx) => `
                    <tr>
                      <td class="mono">${esc(c.domain)}</td>
                      <td class="mono">${esc(c.name)}</td>
                      <td class="mono">${esc(c.value)}</td>
                      <td style="font-size:11px;color:var(--fg-muted)">${c.httpOnly ? "HttpOnly " : ""}${c.secure ? "Secure" : ""}</td>
                      <td><button class="icon-btn" data-act="del-cookie" data-idx="${idx}">${ICONS.trash}</button></td>
                    </tr>
                  `).join("")}
                </tbody>
              </table>
            `}
          </div>
        </div>
      </div>
    `;
  }

  if (m === "quicklook") {
    const env = (state.ws.environments || []).find((e) => e.id === state.ws.activeEnvironmentId);
    return `
      <div class="modal-backdrop">
        <div class="modal-card" data-modal-card="1" style="width:520px">
          <div class="modal-hdr"><span>Environment Quick Look — ${esc(env ? env.name : "No Environment")}</span><button class="icon-btn" data-act="close-modal">${ICONS.close}</button></div>
          <div class="modal-body">
            <div style="font-weight:600;margin-bottom:6px">Active Environment Variables</div>
            <table class="kv-table" style="margin-bottom:14px">
              <thead><tr><th>Variable</th><th>Current Value</th></tr></thead>
              <tbody>
                ${(env ? env.values || [] : []).map((v) => `<tr><td class="mono">{{${esc(v.key)}}}</td><td class="mono">${esc(v.type === "secret" ? "••••••••" : v.value)}</td></tr>`).join("") || `<tr><td colspan="2" style="color:var(--fg-subtle)">None</td></tr>`}
              </tbody>
            </table>
            <div style="font-weight:600;margin-bottom:6px">Globals &amp; Vault</div>
            <table class="kv-table">
              <thead><tr><th>Variable</th><th>Current Value</th></tr></thead>
              <tbody>
                ${(state.ws.globals || []).map((v) => `<tr><td class="mono">{{${esc(v.key)}}}</td><td class="mono">${esc(v.value)}</td></tr>`).join("")}
                ${(state.ws.vault || []).map((v) => `<tr><td class="mono">{{vault:${esc(v.key)}}}</td><td class="mono">••••••••</td></tr>`).join("")}
              </tbody>
            </table>
          </div>
        </div>
      </div>
    `;
  }

  // Settings modal
  const p = state.prefs;
  return `
    <div class="modal-backdrop">
      <div class="modal-card" data-modal-card="1" style="width:540px">
        <div class="modal-hdr"><span>Lube Post Settings</span><button class="icon-btn" data-act="close-modal">${ICONS.close}</button></div>
        <div class="modal-body">
          <div class="form-row"><span class="form-label">Theme</span>
            <select class="form-select" id="pref-theme">
              <option value="dark" ${p.theme !== "light" ? "selected" : ""}>Postman Dark</option>
              <option value="light" ${p.theme === "light" ? "selected" : ""}>Postman Light</option>
            </select>
          </div>
          <div class="form-row"><span class="form-label">Pane Layout</span>
            <select class="form-select" id="pref-layout">
              <option value="vertical" ${p.layout !== "horizontal" ? "selected" : ""}>Single-pane (Stacked)</option>
              <option value="horizontal" ${p.layout === "horizontal" ? "selected" : ""}>Two-pane (Side-by-Side)</option>
            </select>
          </div>
          <div class="form-row"><span class="form-label">Request Timeout (ms)</span><input type="number" class="form-input mono" id="pref-timeout" value="${p.timeoutMs || 30000}"/></div>
          <div class="form-row"><span class="form-label">SSL Verification</span><input type="checkbox" class="kv-chk" id="pref-ssl" ${p.verifySsl !== false ? "checked" : ""}/></div>
          <div class="form-row"><span class="form-label">HTTP Proxy URL</span><input class="form-input mono" id="pref-proxy" placeholder="http://127.0.0.1:8080" value="${esc(p.proxyUrl || "")}"/></div>
          <div style="display:flex;justify-content:flex-end;margin-top:12px">
            <button class="btn-send" style="height:32px;padding:0 16px;border-radius:5px" data-act="save-prefs-modal">Save Settings</button>
          </div>
        </div>
      </div>
    </div>
  `;
}
