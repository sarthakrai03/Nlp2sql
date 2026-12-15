(() => {
  const $ = (s) => document.querySelector(s);
  const el = (tag, cls, text) => {
    const n = document.createElement(tag);
    if (cls) n.className = cls;
    if (text !== undefined) n.textContent = text;
    return n;
  };
  const PIPELINE_STEPS = ["Tokenization", "Normalization", "Synonym mapping", "Stopword removal", "Generalization",
    "Intent recognition", "Entity extraction", "SQL generation", "Query validation", "Execution"];
  const SAMPLE_CHIPS = [
    "show students with marks greater than 80 in computer department",
    "top 5 students by marks",
    "average salary by department",
    "count students per department",
    "employees with salary between 30000 and 70000",
    "students from pune or mumbai",
    "highest paid employee",
    "names and cgpa of students older than 20",
    "courses with credits more than 3"
  ];
  const EXAMPLE_DATA = "Student_Name\tTotal_Marks\tCGPA\tCity\tBranch\nAarav Shah\t88\t8.9\tPune\tCSE\nRiya Patil\t92\t9.4\tMumbai\tIT\nKabir Rao\t67\t7.1\tPune\tCSE\nDiya Mehta\t75\t8.0\tNagpur\tMech\nNeil Joshi\t59\t6.8\tPune\tIT\nIsha Kulkarni\t81\t8.5\tNashik\tCSE\nYash Deshmukh\t95\t9.6\tMumbai\tCSE\nMeera Singh\t49\t6.2\tDelhi\tCivil";

  const state = { mode: "sample", pipelineOn: false, stages: null, schema: null, lastSql: "" };
  try { state.pipelineOn = localStorage.getItem("nl2sql.pipeline") === "1"; } catch (e) { /* storage blocked */ }

  async function api(path, body) {
    const opt = body ? { method: "POST", headers: { "Content-Type": "application/x-www-form-urlencoded" }, body: new URLSearchParams(body) } : {};
    const r = await fetch(path, opt);
    return r.json();
  }

  // ---------- SQL highlighting (DOM nodes only, no innerHTML) ----------
  const SQL_RE = /('(?:[^']|'')*')|\b(SELECT|FROM|WHERE|AND|OR|NOT|IN|BETWEEN|LIKE|JOIN|ON|GROUP BY|ORDER BY|LIMIT|AS|DESC|ASC|DISTINCT|COUNT|SUM|AVG|MAX|MIN)\b|\b(\d+(?:\.\d+)?)\b/g;
  function highlight(sql, pretty) {
    const text = pretty ? sql.replace(/ (FROM|JOIN|WHERE|GROUP BY|ORDER BY|LIMIT) /g, "\n$1 ") : sql;
    const frag = document.createDocumentFragment();
    let last = 0, m;
    SQL_RE.lastIndex = 0;
    while ((m = SQL_RE.exec(text))) {
      if (m.index > last) frag.append(text.slice(last, m.index));
      frag.append(el("span", m[1] ? "str" : m[2] ? "kw" : "num", m[0]));
      last = m.index + m[0].length;
    }
    frag.append(text.slice(last));
    return frag;
  }

  // ---------- schema sidebar ----------
  function renderSchema(s) {
    const box = $("#schema");
    box.replaceChildren();
    if (!s.loaded || !s.tables.length) {
      box.append(el("p", "empty", "No table yet. Paste or upload data in the Your table panel."));
      return;
    }
    s.tables.forEach((t, i) => {
      const d = el("details");
      d.open = true;
      d.append(el("summary", "", t.name));
      const ul = el("ul");
      t.columns.forEach((c) => {
        const li = el("li");
        const left = el("span", "", c.name);
        if (c.pk) left.append(el("span", "pk", "key"));
        li.append(left, el("span", "ty", (c.type || "").toLowerCase()));
        ul.append(li);
      });
      d.append(ul);
      box.append(d);
    });
    if (s.fks.length) {
      const rel = el("div", "rel");
      rel.append(el("h3", "", "Relations"));
      s.fks.forEach((f) => rel.append(el("div", "", f)));
      box.append(rel);
    }
  }

  function buildChips() {
    const box = $("#chips");
    box.replaceChildren();
    let list = SAMPLE_CHIPS;
    if (state.mode === "user") {
      list = [];
      const t = state.schema && state.schema.tables[0];
      if (t) {
        const num = t.columns.find((c) => /INT|REAL/i.test(c.type) && !/(^id$|_id$)/i.test(c.name));
        const txt = t.columns.find((c) => /TEXT/i.test(c.type));
        const nice = (n) => n.replace(/_/g, " ").toLowerCase();
        if (num) list.push("top 5 by " + nice(num.name), "highest " + nice(num.name), "average " + nice(num.name));
        if (txt) list.push("count per " + nice(txt.name));
        list.push("how many records");
      }
    }
    list.forEach((q) => {
      const b = el("button", "chip", q);
      b.type = "button";
      b.addEventListener("click", () => { $("#q").value = q; run(); });
      box.append(b);
    });
  }

  async function refreshSchema() {
    state.schema = await api("/api/schema?mode=" + state.mode);
    renderSchema(state.schema);
    buildChips();
  }

  // ---------- pipeline panel ----------
  function renderPipeline() {
    const box = $("#pipe");
    const btn = $("#pipeBtn");
    btn.textContent = state.pipelineOn ? "Hide pipeline" : "Show pipeline";
    btn.setAttribute("aria-pressed", state.pipelineOn ? "true" : "false");
    box.replaceChildren();
    if (!state.pipelineOn) {
      const off = el("div", "pipe-off");
      off.append(el("p", "", "The pipeline is hidden. Turn it on to see how each step changes your sentence on the way to SQL."));
      const ol = el("ol");
      PIPELINE_STEPS.forEach((s) => ol.append(el("li", "", s)));
      off.append(ol);
      box.append(off);
      return;
    }
    if (!state.stages) { box.append(el("p", "empty", "Run a query to see every step.")); return; }
    const ol = el("ol", "stages");
    state.stages.forEach((s, i) => {
      const li = el("li", "stage");
      li.style.setProperty("--i", i);
      const head = el("div", "sh");
      head.append(el("span", "dot", String(i + 1)), el("span", "st", s.title));
      li.append(head, el("p", "hint", s.hint));
      if (s.tokens) {
        const w = el("div", "toks");
        s.tokens.forEach((t) => w.append(el("span", "tok", t)));
        if (!s.tokens.length) w.append(el("span", "hint", "nothing left"));
        li.append(w);
      }
      s.lines.forEach((l) => {
        if (l.k === "sql") { const pre = el("pre", "mini"); pre.append(highlight(l.v, true)); li.append(pre); return; }
        const r = el("div", "ln");
        r.append(el("span", "k k-" + l.k, l.k), el("span", "v", l.v));
        li.append(r);
      });
      s.checks.forEach((c) => {
        const r = el("div", "chk " + (c.ok ? "ok" : "bad"));
        r.append(el("span", "ico", c.ok ? "\u2713" : "\u2717"), el("span", "", c.name + (c.detail ? " (" + c.detail + ")" : "")));
        li.append(r);
      });
      ol.append(li);
    });
    box.append(ol);
  }

  // ---------- SQL + result panels ----------
  function showSql(sql, alts, notes, err) {
    const box = $("#sqlBox");
    box.replaceChildren();
    state.lastSql = sql || "";
    $("#copy").hidden = !sql;
    if (err) {
      const e = el("div", "err");
      e.append(el("b", "", "Could not build a query"), el("span", "", err));
      box.append(e);
    }
    if (sql) {
      const pre = el("pre", "sql");
      pre.append(highlight(sql, true));
      box.append(pre);
    } else if (!err) {
      box.append(el("p", "empty", "Your SQL appears here after you run a question."));
    }
    if (alts && alts.length) {
      const w = el("div", "alts");
      w.append(el("span", "", "Other reading:"));
      alts.forEach((a) => {
        const b = el("button", "chip", a.label);
        b.type = "button";
        b.addEventListener("click", () => runSqlText(a.sql));
        w.append(b);
      });
      box.append(w);
    }
    if (notes && notes.length) {
      const ul = el("ul", "notes");
      notes.forEach((n) => ul.append(el("li", "", "Assumed: " + n)));
      box.append(ul);
    }
  }

  function showResult(r) {
    const box = $("#result");
    const meta = $("#meta");
    box.replaceChildren();
    box.classList.remove("blank");
    if (!r) {
      box.classList.add("blank");
      box.append(el("p", "empty", "Rows from the database show up here."));
      meta.textContent = "";
      return;
    }
    meta.textContent = r.count + (r.count === 1 ? " row" : " rows") + " \u00b7 " + r.ms + " ms" + (r.truncated ? " \u00b7 showing first " + r.count : "");
    if (!r.rows.length) { box.classList.add("blank"); box.append(el("p", "empty", "The query ran but matched no rows.")); return; }
    const isNum = (v) => /^-?\d+(\.\d+)?$/.test(v);
    const numeric = r.cols.map((_, i) => r.rows.every((row) => row[i] === "NULL" || isNum(row[i])));
    const table = el("table");
    const thead = el("thead"), hr = el("tr");
    r.cols.forEach((c, i) => hr.append(el("th", numeric[i] ? "num" : "", c)));
    thead.append(hr);
    const tbody = el("tbody");
    r.rows.forEach((row) => {
      const tr = el("tr");
      row.forEach((v, i) => tr.append(el("td", v === "NULL" ? "null" : numeric[i] ? "num" : "", v)));
      tbody.append(tr);
    });
    table.append(thead, tbody);
    box.append(table);
  }

  // ---------- actions ----------
  async function run() {
    const text = $("#q").value.trim();
    const btn = $("#run");
    if (!text) { $("#q").focus(); return; }
    btn.disabled = true; btn.textContent = "Running\u2026";
    try {
      const r = await api("/api/query", { text, mode: state.mode });
      state.stages = r.stages || null;
      renderPipeline();
      if (r.ok) { showSql(r.sql, r.alts, r.notes); showResult(r.result); }
      else { showSql(r.sql || "", [], [], r.error); showResult(null); }
    } catch (e) {
      showSql("", [], [], "Cannot reach the NL2SQL server. Is the program still running?");
    } finally { btn.disabled = false; btn.textContent = "Run query"; }
  }

  async function runSqlText(sql) {
    const r = await api("/api/sql", { sql, mode: state.mode });
    if (r.ok) { showSql(r.sql, [], []); showResult(r.result); }
    else showSql(sql, [], [], r.error);
  }

  async function loadTable(text) {
    const st = $("#loadStatus");
    st.className = "status";
    st.textContent = "Loading\u2026";
    const r = await api("/api/load", { data: text });
    if (!r.ok) { st.className = "status bad"; st.textContent = r.error; return; }
    st.className = "status ok";
    st.textContent = "Loaded " + r.rows + " rows and " + r.columns.length + " columns into user_data.";
    await refreshSchema();
  }

  function setMode(mode) {
    state.mode = mode;
    document.querySelectorAll(".seg button").forEach((b) => b.setAttribute("aria-pressed", b.dataset.mode === mode ? "true" : "false"));
    $("#dataCard").hidden = mode !== "user";
    $("#q").placeholder = mode === "user" ? "Example: top 5 by marks" : "Example: show students with marks greater than 80 in computer department";
    state.stages = null;
    renderPipeline(); showSql("", [], []); showResult(null);
    refreshSchema();
  }

  // ---------- wiring ----------
  $("#run").addEventListener("click", run);
  $("#q").addEventListener("keydown", (e) => { if (e.key === "Enter" && (e.ctrlKey || e.metaKey)) { e.preventDefault(); run(); } });
  $("#pipeBtn").addEventListener("click", () => {
    state.pipelineOn = !state.pipelineOn;
    try { localStorage.setItem("nl2sql.pipeline", state.pipelineOn ? "1" : "0"); } catch (e) { /* ignore */ }
    renderPipeline();
  });
  $("#copy").addEventListener("click", async () => {
    const b = $("#copy");
    try { await navigator.clipboard.writeText(state.lastSql); b.textContent = "Copied"; }
    catch (e) { b.textContent = "Press Ctrl + C"; }
    setTimeout(() => { b.textContent = "Copy"; }, 1400);
  });
  document.querySelectorAll(".seg button").forEach((b) => b.addEventListener("click", () => setMode(b.dataset.mode)));
  $("#load").addEventListener("click", () => loadTable($("#paste").value));
  $("#example").addEventListener("click", () => { $("#paste").value = EXAMPLE_DATA; loadTable(EXAMPLE_DATA); });
  $("#file").addEventListener("change", (e) => {
    const f = e.target.files[0];
    if (!f) return;
    const rd = new FileReader();
    rd.onload = () => { $("#paste").value = rd.result; loadTable(rd.result); };
    rd.readAsText(f);
    e.target.value = "";
  });

  setMode("sample");
})();
