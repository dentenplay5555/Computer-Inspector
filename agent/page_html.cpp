#include "page.hpp"
// the student's page (agent/page.cpp). colours and sizes as in dashboard/index.html
const char*const PAGE_HTML=R"HTML(<!DOCTYPE html>
<html lang="th">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>สอบถามคุณครู</title>
<link rel="icon" href="data:image/svg+xml,<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 64 64'><rect x='2' y='2' width='60' height='60' rx='14' fill='%230f766e'/><path d='M20 13h24a9 9 0 0 1 9 9v12a9 9 0 0 1-9 9H33L21 54V43h-1a9 9 0 0 1-9-9V22a9 9 0 0 1 9-9z' fill='%23fff'/><g fill='%230f766e'><circle cx='21.5' cy='28' r='4'/><circle cx='32' cy='28' r='4'/><circle cx='42.5' cy='28' r='4'/></g></svg>">
<style>
  :root {
    --bg: #f5f6f6; --panel: #ffffff; --text: #1d2527; --muted: #56625f; --line: #d7dcdd; --edge: #7a8689;
    --accent: #0f766e; --on-accent: #ffffff; --accent-soft: #e7f3f1; --crit: #b91c1c;
    color-scheme: light dark;
  }
  @media (prefers-color-scheme: dark) {
    :root { --bg: #111617; --panel: #192022; --text: #e5ecec; --muted: #9aa8aa; --line: #2b3537; --edge: #6b787b;
      --accent: #2dd4bf; --on-accent: #062b27; --accent-soft: #12302d; --crit: #f87171; }
  }
  [hidden] { display: none !important; }
  * { box-sizing: border-box; }
  body { margin: 0; background: var(--bg); color: var(--text); font: 16px/1.5 "Noto Sans Thai", "Noto Sans", "Sarabun", "Leelawadee UI", "Thonburi", system-ui, sans-serif; }
  main { max-width: 640px; min-height: 100vh; min-height: 100dvh; margin: 0 auto; padding: 16px; display: flex; flex-direction: column; gap: 12px; }
  header { display: flex; align-items: center; gap: 12px; }
  h1 { font-size: 22px; line-height: 1.3; margin: 0; flex: 1; }
  .btn { min-height: 44px; padding: 8px 16px; font: inherit; font-weight: 600; color: var(--text); background: var(--panel); border: 1px solid var(--edge); border-radius: 8px; cursor: pointer; }
  .btn:hover { background: var(--accent-soft); }
  .btn.primary, .btn[aria-pressed="true"] { background: var(--accent); border-color: var(--accent); color: var(--on-accent); }
  .btn:disabled { opacity: .55; cursor: default; }
  :focus-visible { outline: 3px solid var(--accent); outline-offset: 2px; }
  #hand { width: 100%; min-height: 56px; }
  #help { display: flex; flex-direction: column; gap: 8px; }
  #help input { width: 100%; min-height: 44px; margin-top: 4px; padding: 8px 12px; font: inherit; color: var(--text); background: var(--panel); border: 1px solid var(--edge); border-radius: 8px; }
  #hstat { margin: 0; font-weight: 600; overflow-wrap: anywhere; } #hstat:empty { display: none; }
  #list { flex: 1; min-height: 200px; margin: 0; padding: 12px; list-style: none; display: flex; flex-direction: column; gap: 10px; background: var(--panel); border: 1px solid var(--line); border-radius: 8px; overflow: auto; max-height: 60vh; }
  #list li { max-width: 85%; padding: 8px 12px; border-radius: 8px; background: var(--bg); align-self: flex-start; white-space: pre-wrap; overflow-wrap: anywhere; }
  #list li.me { align-self: flex-end; background: var(--accent-soft); }
  #list li.none { align-self: center; background: none; color: var(--muted); text-align: center; }
  #poll { padding: 16px; background: var(--panel); border: 1px solid var(--line); border-radius: 8px; }
  #poll h2 { margin: 0 0 12px; font-size: 20px; line-height: 1.4; white-space: pre-wrap; overflow-wrap: anywhere; }
  #opts { display: flex; flex-direction: column; gap: 8px; }
  #opts .btn { width: 100%; min-height: 52px; text-align: start; overflow-wrap: anywhere; }
  #opts .btn[aria-pressed="true"]::before { content: "✓ "; }
  #opts .btn:disabled[aria-pressed="true"] { opacity: 1; }
  #opts .bar { height: 10px; margin: 4px 0 8px; background: var(--bg); border: 1px solid var(--line); border-radius: 5px; overflow: hidden; }
  #opts .bar i { display: block; height: 100%; background: var(--accent); }
  #opts p { margin: 0; overflow-wrap: anywhere; }
  #pstat { margin: 12px 0 0; }
  #pstat.bad { color: var(--crit); }
  #works { padding: 16px; background: var(--panel); border: 1px solid var(--line); border-radius: 8px; }
  #works h2 { margin: 0 0 12px; font-size: 20px; line-height: 1.4; }
  #works h3 { margin: 0; font-size: 17px; overflow-wrap: anywhere; }
  #works input[type="text"] { width: 100%; min-height: 44px; margin-top: 4px; padding: 8px 12px; font: inherit; color: var(--text); background: var(--panel); border: 1px solid var(--edge); border-radius: 8px; }
  #works input[aria-invalid="true"] { border-color: var(--crit); }
  .work { margin-top: 16px; padding-top: 16px; border-top: 1px solid var(--line); display: flex; flex-direction: column; gap: 8px; align-items: flex-start; }
  .work p { margin: 0; white-space: pre-wrap; overflow-wrap: anywhere; }
  .work ul { margin: 0; padding: 0; list-style: none; overflow-wrap: anywhere; }
  .work .late, #wstat.bad { color: var(--crit); }
  #wstat { margin: 12px 0 0; }
  .small { display: block; font-size: 14px; color: var(--muted); }
  label { font-weight: 600; }
  textarea { width: 100%; min-height: 84px; margin-top: 4px; padding: 10px 12px; font: inherit; color: var(--text); background: var(--panel); border: 1px solid var(--edge); border-radius: 8px; resize: vertical; }
  .acts { display: flex; flex-wrap: wrap; gap: 8px; align-items: center; }
  .acts .grow { flex: 1; }
  #say { margin: 0; min-height: 24px; }
  #say.bad { color: var(--crit); }
</style>
</head>
<body>
<main>
  <header><h1 id="h"></h1><button type="button" class="btn" id="lang"></button></header>
  <section id="poll" aria-labelledby="pq" hidden>
    <h2 id="pq"></h2>
    <div id="opts" role="group" aria-labelledby="pq"></div>
    <p id="pstat" role="status"></p>
  </section>
  <section id="works" aria-labelledby="wh" hidden>
    <h2 id="wh"></h2>
    <label for="student" id="studentl"></label>
    <input type="text" id="student" maxlength="60" autocomplete="off" aria-describedby="wnote">
    <span class="small" id="wnote"></span>
    <div id="wlist"></div>
    <p id="wstat" role="status"></p>
    <input type="file" id="wpick" multiple hidden>
  </section>
  <section id="help" aria-labelledby="hand">
    <div id="aboutbox"><label for="about" id="aboutl"></label><input type="text" id="about" maxlength="200" autocomplete="off"></div>
    <button type="button" class="btn" id="hand" aria-pressed="false"></button>
    <p id="hstat" role="status"></p>
  </section>
  <ul id="list" tabindex="0" aria-live="polite"></ul>
  <form id="form">
    <label for="text" id="textl"></label>
    <textarea id="text" maxlength="500"></textarea>
    <p id="say" role="status"></p>
    <div class="acts">
      <button type="button" class="btn" id="file"></button>
      <input type="file" id="pick" multiple hidden>
      <span class="grow"></span>
      <button type="submit" class="btn primary" id="send"></button>
    </div>
  </form>
  <p class="small" id="hint"></p>
</main>
)HTML"
R"HTML(<script>
"use strict";
const TXT = {
  th: { title: "สอบถามคุณครู", ask: "คำถามจากคุณครู", pick: "กรุณาเลือกหนึ่งคำตอบ คุณครูสามารถดูคำตอบของเครื่องนี้ได้", got: "คุณครูได้รับคำตอบแล้ว สามารถเปลี่ยนคำตอบได้จนกว่าจะปิดรับคำตอบ", over: "ปิดรับคำตอบแล้ว", res: (n, p) => `${n} คน (${p}%)`, mine: "คำตอบของคุณ", lang: "EN", langL: "Change to English",
    work: "งานที่ได้รับมอบหมาย", name: "ชื่อและนามสกุลของนักเรียน", note: "คุณครูจะได้รับชื่อ ไฟล์ และเวลาที่ส่ง ผู้ใช้เครื่องคนถัดไปจะเห็นชื่อและชื่อไฟล์ที่ส่งแล้วจนกว่าจะปิดรับงาน", due: d => `กำหนดส่ง ${d}`, hard: "ไม่รับงานหลังกำหนด", past: "เลยกำหนดส่งแล้ว งานที่ส่งขณะนี้จะถูกบันทึกว่าส่งช้า", hand: "เลือกไฟล์และส่งงาน", again: "ส่งไฟล์เพิ่มเติมหรือส่งใหม่", re: "ไฟล์ชื่อเดิมจะแทนที่ไฟล์ที่ส่งไว้ก่อนหน้า", done: "ส่งแล้ว", late: "ส่งช้า", up: "ยกมือ", down: "กำลังยกมืออยู่ กดเพื่อนำมือลง", about: "ต้องการความช่วยเหลือเรื่องใด (ไม่บังคับ)", hq: n => n ? `กำลังรอ มีผู้รออยู่ก่อนหน้า ${n} เครื่อง` : "กำลังรอ เป็นลำดับถัดไป", hqTook: n => n ? `${n} จะมาช่วยเหลือ` : "คุณครูจะมาช่วยเหลือ", hqNow: n => n ? `${n} กำลังช่วยเหลือ` : "คุณครูกำลังช่วยเหลือ", write: "ส่งข้อความถึงคุณครู", send: "ส่ง", file: "ส่งไฟล์", teacher: "คุณครู", you: "คุณ", none: "ยังไม่มีข้อความ",
    hint: "คุณครูทุกท่านที่ดูแลห้องนี้สามารถอ่านข้อความและทราบว่าส่งจากเครื่องนี้ ผู้ใช้เครื่องคนถัดไปจะเห็นข้อความเช่นกัน กรุณาอย่าระบุรหัสผ่าน", offline: "ไม่ได้เชื่อมต่อกับคุณครู", gone: "คุณครูปิดหน้านี้แล้ว หรือโปรแกรมหยุดทำงาน", sending: (n, p) => `กำลังส่ง ${n} ${p}%`, sent: "ส่งเรียบร้อยแล้ว", sentFile: n => `ส่ง ${n} เรียบร้อยแล้ว`,
    why: { "work closed": "ปิดรับงานนี้แล้ว", student: "กรุณาระบุชื่อและนามสกุลก่อนส่งงาน", "too many files": "เครื่องนี้ส่งไฟล์ครบจำนวนสูงสุดแล้ว (20 ไฟล์)", offline: "ไม่ได้เชื่อมต่อกับคุณครู", "no answer": "คุณครูไม่ได้รับข้อมูล กรุณาลองอีกครั้ง", closed: "ปิดรับคำตอบแล้ว", off: "คุณครูปิดรับข้อความแล้ว", "too many": "ส่งบ่อยเกินไป กรุณารอสักครู่", "empty message": "กรุณาระบุข้อความ", size: "ไฟล์ว่างเปล่าหรือมีขนาดเกิน 200 MB", name: "ชื่อไฟล์ไม่ถูกต้อง", disk: "พื้นที่จัดเก็บบนเครื่องของคุณครูเต็ม", read: "ไม่สามารถอ่านไฟล์ได้", "": "ส่งไม่สำเร็จ" } },
  en: { title: "Ask the teacher", ask: "A question from your teacher", pick: "Please choose one answer. Your teacher can see the answer of this computer.", got: "Your teacher has received your answer. You may change it until the question is closed.", over: "The question is closed", res: (n, p) => `${n} (${p}%)`, mine: "your answer", lang: "ไทย", langL: "เปลี่ยนเป็นภาษาไทย",
    work: "Assignments", name: "Student's full name", note: "Your teacher receives your name, the files and the time. Until the assignment is closed, the next user of this computer also sees the name and the names of the files.", due: d => `Due ${d}`, hard: "nothing is accepted after the deadline", past: "The deadline has passed. Work submitted now is marked as late.", hand: "Choose files and submit", again: "Submit more files or submit again", re: "A file with the same name replaces the one submitted before.", done: "Submitted", late: "late", up: "Raise hand", down: "Your hand is raised. Press to lower it", about: "What do you need help with? (optional)", hq: n => n ? `Waiting, ${n} ${n === 1 ? "computer is" : "computers are"} before you` : "Waiting, you are next", hqTook: n => n ? `${n} will come to help you` : "A teacher will come to help you", hqNow: n => n ? `${n} is helping you` : "A teacher is helping you", write: "Send a message to your teacher", send: "Send", file: "Send a file", teacher: "Teacher", you: "You", none: "No messages yet",
    hint: "All teachers of this room can read these messages and see that they come from this computer. The next user of this computer will also see them. Please do not enter passwords.", offline: "Not connected to the teacher", gone: "The teacher has closed this page, or the program has stopped", sending: (n, p) => `Sending ${n} ${p}%`, sent: "Sent", sentFile: (n, k) => `${n} ${k === 1 ? "was" : "were"} sent`,
    why: { "work closed": "this assignment is closed", student: "please enter your name before submitting", "too many files": "this computer has submitted the most files that are possible (20)", offline: "not connected to the teacher", "no answer": "the teacher did not receive it, please try again", closed: "the question is closed", off: "the teacher is no longer receiving messages", "too many": "sent too frequently, please wait a moment", "empty message": "please enter a message", size: "the file is empty or larger than 200 MB", name: "this file name cannot be used", disk: "the storage on the teacher's computer is full", read: "the file cannot be read", "": "it was not sent" } },
};
)HTML"
R"HTML(const $ = id => document.getElementById(id);
let lang = "th", state = null, busy = false, shown = "", asked = "", pbad = "";
try { lang = localStorage.getItem("ci-lang") || (navigator.language.startsWith("th") ? "th" : "en"); } catch (e) {}
const t = () => TXT[lang];
function say(text, bad) { $("say").textContent = text; $("say").className = bad ? "bad" : ""; }
const why = w => { const s = t().why[w] || t().why[""]; return s[0].toUpperCase() + s.slice(1); };
function drawPoll(on) {
  const T = t(), p = state && state.poll;
  $("poll").hidden = !p;
  if (!p) { asked = ""; pbad = ""; return; }
  const bad = pbad ? why(pbad) : "", say = bad || (p.open ? (p.mine < 0 ? T.pick : T.got) : T.over);
  if ($("pstat").textContent !== say) $("pstat").textContent = say;
  $("pstat").className = bad ? "bad" : "";
  const key = lang + on + busy + JSON.stringify(p);
  if (key === asked) return;
  asked = key;
  $("pq").textContent = p.q;
  const back = document.activeElement && document.activeElement.dataset.i, all = p.sums ? p.sums.reduce((a, b) => a + b, 0) : 0;
  $("opts").replaceChildren(...p.opts.map((o, i) => {
    if (p.sums) {
      const d = document.createElement("div"), n = document.createElement("p"), b = document.createElement("div"), f = document.createElement("i"), pc = all ? Math.round(p.sums[i] / all * 100) : 0;
      n.textContent = `${o} · ${T.res(p.sums[i], pc)}${i === p.mine ? ` · ${T.mine}` : ""}`;
      b.className = "bar"; b.setAttribute("aria-hidden", "true"); f.style.width = pc + "%"; b.append(f); d.append(n, b);
      return d;
    }
    const b = document.createElement("button");
    b.type = "button"; b.className = "btn"; b.dataset.i = i; b.textContent = o;
    b.setAttribute("aria-pressed", String(i === p.mine)); b.disabled = !p.open || !on || busy;
    return b;
  }));
  if (back !== undefined) { const b = $("opts").querySelector(`[data-i="${back}"]`); if (b) b.focus(); }
}
const when = ms => new Date(ms).toLocaleString(lang === "th" ? "th-TH" : "en-GB", { day: "numeric", month: "short", hour: "2-digit", minute: "2-digit" });
let given = "";
function drawWorks(on) {
  const T = t(), l = (state && state.works) || [];
  $("works").hidden = !l.length;
  $("wh").textContent = T.work; $("studentl").textContent = T.name; $("wnote").textContent = T.note;
  const past = w => w.due && Date.now() >= w.due, key = lang + on + busy + l.map(past) + JSON.stringify(l);
  if (key === given) return;
  given = key;
  const el = (tag, text, cls) => { const e = document.createElement(tag); e.textContent = text; if (cls) e.className = cls; return e; };
  const back = document.activeElement && document.activeElement.dataset.w;
  $("wlist").replaceChildren(...l.map(w => {
    const d = el("div", "", "work"), b = el("button", w.files.length ? T.again : T.hand, w.files.length ? "btn" : "btn primary");
    d.append(el("h3", w.title));
    if (w.text) d.append(el("p", w.text));
    if (w.due) d.append(el("p", past(w) ? T.past : T.due(when(w.due)) + (w.hard ? ` · ${T.hard}` : ""), past(w) ? "late" : ""));
    if (w.files.length) {
      const u = document.createElement("ul");
      u.append(...w.files.map(f => el("li", `✓ ${T.done} ${when(f.at)}${f.late ? ` (${T.late})` : ""}: ${f.student} · ${f.name}`)));
      d.append(u);
    }
    b.type = "button"; b.dataset.w = w.id; b.disabled = !on || busy; b.setAttribute("aria-label", `${b.textContent}: ${w.title}`);
    d.append(b);
    if (w.files.length) d.append(el("span", T.re, "small"));
    return d;
  }));
  if (back) { const b = $("wlist").querySelector(`[data-w="${back}"]`); if (b) b.focus(); }
}
function draw() {
  const T = t(), on = !!state && state.online, chat = !state || state.chat, title = state && state.poll ? T.ask : chat ? T.title : state.works.length ? T.work : T.ask;
  document.documentElement.lang = lang; document.title = title;
  drawPoll(on); drawWorks(on);
  for (const id of ["help", "list", "form"]) $(id).hidden = !chat || !state;
  $("h").textContent = title; $("wh").hidden = title === T.work; $("lang").textContent = T.lang; $("lang").setAttribute("aria-label", T.langL);
  $("textl").textContent = T.write; $("send").textContent = T.send; $("file").textContent = T.file;
  $("hint").textContent = !state ? T.gone : !on ? T.offline : chat ? T.hint : "";
  const up = !!state && state.hand, q = up && state.help, say1 = !q ? "" : q.st === "wait" ? T.hq(q.before) : q.st === "helping" ? T.hqNow(q.owner) : T.hqTook(q.owner);
  $("aboutl").textContent = T.about; $("aboutbox").hidden = up; $("about").disabled = !on;
  if ($("hstat").textContent !== say1) $("hstat").textContent = say1;      // read out only when it changes
  $("hand").textContent = up ? T.down : T.up; $("hand").setAttribute("aria-pressed", String(up));
  for (const id of ["hand", "send", "file"]) $(id).disabled = !on || busy;
  const msgs = state ? state.msgs : [], key = lang + JSON.stringify(msgs);
  if (key === shown) return;
  shown = key;
  const l = $("list"), end = l.scrollHeight - l.scrollTop - l.clientHeight < 60;
  l.replaceChildren(...(msgs.length ? msgs.map(m => {
    const li = document.createElement("li"), s = document.createElement("span");
    li.className = m.me ? "me" : ""; s.className = "small";
    s.textContent = `${m.me ? T.you : T.teacher} · ${new Date(m.at).toLocaleTimeString(lang === "th" ? "th-TH" : "en-GB", { hour: "2-digit", minute: "2-digit" })}`;
    li.append(s, m.name ? `📎 ${m.name}` : m.text);
    return li;
  }) : [Object.assign(document.createElement("li"), { className: "none", textContent: T.none })]));
  if (end) l.scrollTop = l.scrollHeight;
}
async function post(path, body, head) {
  try {
    const r = await fetch(path, { method: "POST", headers: head || { "Content-Type": "application/json" }, body: head ? body : JSON.stringify(body) });
    return await r.json();
  } catch (e) { return { why: "offline" }; }
}
async function load() {
  try { const r = await fetch(document.hidden ? "/state" : "/state?front", { cache: "no-store" }); state = r.ok ? await r.json() : null; } catch (e) { state = null; }
  draw();
}
async function loop() { await load(); setTimeout(loop, 1500); }
$("lang").addEventListener("click", () => { lang = lang === "th" ? "en" : "th"; try { localStorage.setItem("ci-lang", lang); } catch (e) {} say(""); $("wstat").textContent = ""; draw(); });
$("opts").addEventListener("click", async e => {
  const b = e.target.closest("button"), p = state && state.poll;
  if (!b || !p || busy) return;
  busy = true;
  const r = await post("/vote", { p: p.id, i: +b.dataset.i });
  busy = false; pbad = r.why || "";
  if (!r.why) p.mine = +b.dataset.i;
  draw(); load();
});
$("hand").addEventListener("click", async () => {
  const r = await post("/hand", { on: !state.hand, text: state.hand ? "" : $("about").value.trim() });
  if (r.why) say(why(r.why), true); else { say(""); $("about").value = ""; }
  load();
});
$("form").addEventListener("submit", async e => {
  e.preventDefault();
  if (busy) return;
  const text = $("text").value;
  if (!text.trim()) { say(why("empty message"), true); $("text").focus(); return; }
  busy = true; draw();
  const r = await post("/say", { text });
  busy = false;
  if (r.why) say(why(r.why), true); else { $("text").value = ""; say(t().sent); }
  await load(); $("text").focus(); $("list").scrollTop = $("list").scrollHeight;
});
$("text").addEventListener("keydown", e => { if (e.key === "Enter" && !e.shiftKey && !e.isComposing) { e.preventDefault(); $("form").requestSubmit(); } });
// to the chat, or for an assignment (w) with the student's name
async function files(list, w, student) {
  if (busy) return;
  const say = (text, bad) => { const e = $(w ? "wstat" : "say"); e.textContent = text; e.className = bad ? "bad" : ""; };
  busy = true; draw();
  let bad = "", n = "";
  for (const f of list) {
    n = f.name;
    const r = await post(w ? "/hand-in" : "/file", { name: f.name, size: f.size, ...(w ? { w, student } : {}) });
    if (r.why) { bad = r.why; break; }
    for (let at = 0, tries = 0; at < f.size && !bad;) {
      let d;
      say(t().sending(f.name, Math.floor(at / f.size * 100)));
      try { d = await f.slice(at, at + 1048576).arrayBuffer(); } catch (e) { bad = "read"; break; }
      const a = await post("/piece", d, { "Content-Type": "application/octet-stream", "X-File": r.f, "X-At": String(at) });
      if (!a.why || a.why === "at") { at = a.have; tries = 0; }
      else if (a.why === "no answer" && ++tries < 4) continue;
      else bad = a.why;
    }
    if (bad) break;
  }
  busy = false;
  say(bad ? `${n}: ${why(bad)}` : t().sentFile(list.length === 1 ? n : list.length + " " + (lang === "th" ? "ไฟล์" : "files"), list.length), !!bad);
  await load(); const b = w ? $("wlist").querySelector(`[data-w="${w}"]`) : $("file"); if (b) b.focus();
}
let forWork = "";
try { $("student").value = sessionStorage.getItem("ci-student") || ""; } catch (e) {}
$("student").addEventListener("input", () => { $("student").removeAttribute("aria-invalid"); $("wstat").textContent = ""; try { sessionStorage.setItem("ci-student", $("student").value); } catch (e) {} });
$("wlist").addEventListener("click", e => {
  const b = e.target.closest("button[data-w]");
  if (!b || busy) return;
  if (!$("student").value.trim()) { $("wstat").textContent = why("student"); $("wstat").className = "bad"; $("student").setAttribute("aria-invalid", "true"); $("student").focus(); return; }
  forWork = b.dataset.w; $("wpick").click();
});
$("wpick").addEventListener("change", () => { const l = [...$("wpick").files]; $("wpick").value = ""; if (l.length) files(l, forWork, $("student").value); });
$("file").addEventListener("click", () => $("pick").click());
$("pick").addEventListener("change", () => { const l = [...$("pick").files]; $("pick").value = ""; if (l.length) files(l); });
document.addEventListener("dragover", e => e.preventDefault());
document.addEventListener("drop", e => { e.preventDefault(); if (e.dataTransfer.files.length && state && state.online && state.chat) files([...e.dataTransfer.files]); });
draw(); loop();
</script>
</body>
</html>
)HTML";
