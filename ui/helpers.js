// ui/helpers.js - Syntax Highlighting, Formatting, Variable Resolution & pm.* Snippet Library
export function esc(s) {
  return String(s == null ? "" : s)
    .replace(/&/g, "&amp;")
    .replace(/</g, "&lt;")
    .replace(/>/g, "&gt;")
    .replace(/"/g, "&quot;");
}

export function formatBytes(n) {
  const b = Number(n || 0);
  if (b < 1024) return `${b} B`;
  if (b < 1024 * 1024) return `${(b / 1024).toFixed(2)} KB`;
  return `${(b / (1024 * 1024)).toFixed(2)} MB`;
}

export function formatMs(ms) {
  const v = Number(ms || 0);
  if (v < 1) return `${v.toFixed(2)} ms`;
  if (v < 1000) return `${v.toFixed(1)} ms`;
  return `${(v / 1000).toFixed(2)} s`;
}

export function tryPrettyJson(raw) {
  const s = String(raw == null ? "" : raw);
  const t = s.trim();
  if (!t.startsWith("{") && !t.startsWith("[")) return { isJson: false, text: s };
  try {
    return { isJson: true, text: JSON.stringify(JSON.parse(t), null, 2) };
  } catch (_) {
    return { isJson: false, text: s };
  }
}

export function filterJsonByPath(rawText, filterExpr) {
  const expr = String(filterExpr || "").trim();
  if (!expr) return rawText;
  if (expr.startsWith("$.")) {
    try {
      const obj = JSON.parse(rawText);
      const parts = expr.slice(2).split(".");
      let cur = obj;
      for (const p of parts) {
        if (cur == null) break;
        const m = p.match(/^([^\[\]]+)\[(\d+)\]$/);
        if (m) cur = cur[m[1]] ? cur[m[1]][Number(m[2])] : undefined;
        else cur = cur[p];
      }
      return cur === undefined ? "// No match for " + expr : JSON.stringify(cur, null, 2);
    } catch (_) {}
  }
  const q = expr.toLowerCase();
  return String(rawText)
    .split("\n")
    .filter((ln) => ln.toLowerCase().includes(q))
    .join("\n");
}

export function renderHighlightedCode(rawText, isJsonHint = true, wrap = false) {
  const s = String(rawText == null ? "" : rawText);
  const lines = s.split("\n");
  const maxLines = Math.min(lines.length, 3000);
  const gutter = [];
  for (let i = 1; i <= maxLines; i++) gutter.push(i);

  let html = esc(lines.slice(0, maxLines).join("\n"));
  if (isJsonHint) {
    html = html.replace(
      /(&quot;(?:\\.|[^&]|&(?!quot;))*&quot;)(\s*:)?|\b(true|false|null)\b|(-?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?)/g,
      (match, strLit, colon, kw, num) => {
        if (strLit) {
          if (colon) return `<span class="syn-k">${strLit}</span>${colon}`;
          return `<span class="syn-s">${strLit}</span>`;
        }
        if (kw) return `<span class="syn-b">${kw}</span>`;
        if (num) return `<span class="syn-n">${num}</span>`;
        return match;
      }
    );
  }
  return `
    <div class="code-view">
      <div class="code-gutter">${gutter.join("<br/>")}</div>
      <div class="code-content ${wrap ? "wrap" : ""}">${html}</div>
    </div>
  `;
}

export function buildResolvedVarTable(ws, activeCol) {
  const map = {};
  for (const g of ws.globals || []) {
    if (g.enabled !== false && g.key) map[g.key] = { value: g.value, scope: "Global" };
  }
  if (activeCol && Array.isArray(activeCol.variables)) {
    for (const c of activeCol.variables) {
      if (c.enabled !== false && c.key) map[c.key] = { value: c.value, scope: "Collection" };
    }
  }
  const env = (ws.environments || []).find((e) => e.id === ws.activeEnvironmentId);
  if (env && Array.isArray(env.values)) {
    for (const v of env.values) {
      if (v.enabled !== false && v.key) map[v.key] = { value: v.value, scope: env.name, secret: v.type === "secret" };
    }
  }
  for (const vt of ws.vault || []) {
    if (vt.enabled !== false && vt.key) map[`vault:${vt.key}`] = { value: vt.value, scope: "Vault", secret: true };
  }
  return map;
}

export const CODEGEN_LANGUAGES = [
  { id: "lube", label: "Lube — Native http_request" },
  { id: "curl", label: "cURL" },
  { id: "javascript_fetch", label: "JavaScript — Fetch" },
  { id: "nodejs_axios", label: "NodeJs — Axios" },
  { id: "python_requests", label: "Python — Requests" },
  { id: "go_native", label: "Go — Native net/http" },
  { id: "rust_reqwest", label: "Rust — Reqwest" },
  { id: "c_libcurl", label: "C — libcurl" },
  { id: "swift_urlsession", label: "Swift — URLSession" },
  { id: "php_curl", label: "PHP — cURL" },
  { id: "shell_httpie", label: "Shell — HTTPie" }
];

export const AUTH_TYPES = [
  { id: "inherit", label: "Inherit auth from parent" },
  { id: "noauth", label: "No Auth" },
  { id: "apikey", label: "API Key" },
  { id: "bearer", label: "Bearer Token" },
  { id: "jwt", label: "JWT Bearer (HS256)" },
  { id: "basic", label: "Basic Auth" },
  { id: "digest", label: "Digest Auth" },
  { id: "oauth1", label: "OAuth 1.0" },
  { id: "oauth2", label: "OAuth 2.0" },
  { id: "hawk", label: "Hawk Authentication" },
  { id: "awsv4", label: "AWS Signature v4" },
  { id: "ntlm", label: "NTLM Authentication" }
];

export const PM_PRE_SNIPPETS = [
  { label: "Get environment variable", code: `const base = pm.environment.get("baseUrl");\nconsole.log("baseUrl =", base);` },
  { label: "Set environment variable", code: `pm.environment.set("requestNonce", pm.variables.replaceIn("{{$guid}}"));` },
  { label: "Add dynamic request header", code: `pm.request.headers.upsert({ key: "X-Request-Timestamp", value: String(Date.now()) });` },
  { label: "HMAC-SHA256 sign payload", code: `const sig = CryptoJS.HmacSHA256(pm.request.body || "", "secret_key").toString();\npm.request.headers.upsert({ key: "X-Signature", value: sig });` },
  { label: "Send pre-flight request", code: `pm.sendRequest(pm.variables.replaceIn("{{baseUrl}}/health"), (err, res) => {\n  console.log("Preflight status:", res && res.code);\n});` }
];

export const PM_TEST_SNIPPETS = [
  { label: "Status code: Code is 200", code: `pm.test("Status code is 200", () => {\n  pm.response.to.have.status(200);\n});` },
  { label: "Response body: JSON value check", code: `pm.test("JSON ok field is true", () => {\n  const jsonData = pm.response.json();\n  pm.expect(jsonData.ok).to.eql(true);\n});` },
  { label: "Response headers: Content-Type check", code: `pm.test("Content-Type is present", () => {\n  pm.response.to.have.header("Content-Type");\n});` },
  { label: "Response time is less than 200ms", code: `pm.test("Response time is less than 200ms", () => {\n  pm.expect(pm.response.responseTime).to.be.below(200);\n});` },
  { label: "Visualizer: Render HTML table", code: `const tpl = \`<div class="vis-card"><h3>Visualizer Table</h3><pre>{{service}}</pre></div>\`;\npm.visualizer.set(tpl, pm.response.json());` }
];

export const SAMPLE_CURL_IMPORT = `curl --location --request POST 'http://127.0.0.1:19460/v1/users?source=curl_import' \\
  --header 'Content-Type: application/json' \\
  --header 'Authorization: Bearer lp_curl_token_2026' \\
  --data-raw '{
    "name": "Dennis Ritchie",
    "role": "C Creator",
    "latencyMs": 0.42,
    "active": true
  }'`;

export const SAMPLE_OPENAPI_IMPORT = JSON.stringify({
  openapi: "3.0.3",
  info: {
    title: "Lube Cloud Platform API (OpenAPI 3.0)",
    version: "1.2.0",
    description: "Imported OpenAPI 3.0 specification demonstrating tag grouping, path parameters, schema-generated request bodies, and response examples."
  },
  servers: [{ url: "http://127.0.0.1:19460" }],
  paths: {
    "/v1/users": {
      get: {
        tags: ["Users"],
        summary: "List Platform Users",
        parameters: [{ name: "role", in: "query", required: true, description: "Filter by role" }],
        responses: { "200": { description: "OK" } }
      },
      post: {
        tags: ["Users"],
        summary: "Provision Platform User",
        requestBody: {
          content: {
            "application/json": {
              schema: {
                type: "object",
                properties: {
                  name: { type: "string", example: "Barbara Liskov" },
                  role: { type: "string", example: "Distributed Systems" },
                  active: { type: "boolean", example: true }
                }
              }
            }
          }
        },
        responses: { "201": { description: "Created" } }
      }
    },
    "/v1/users/{id}": {
      get: {
        tags: ["Users"],
        summary: "Get User by ID",
        parameters: [{ name: "id", in: "path", required: true, description: "Numeric user ID" }],
        responses: { "200": { description: "OK" } }
      }
    }
  }
}, null, 2);
