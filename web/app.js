'use strict';
/* iRabbit LEDCLOCK 公共脚本：主题、状态轮询（同时作为设备活跃保活）、toast、工具函数 */

const $ = id => document.getElementById(id);
const DAY_NAMES = ['日', '一', '二', '三', '四', '五', '六'];
const RULE_NAMES = ['常在线', '每半点校时', '每整点校时', '每 6 小时校时', '每天 03:00 校时'];
const STATE_NAMES = { off: 'Wi-Fi 已关闭', boot: '上电/重启窗口', sync: '定时校时窗口', service: '服务窗口', hold: '保持在线', portal: '配网热点' };

function pad2(n){ return String(n).padStart(2, '0'); }
function esc(s){ return String(s).replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c])); }
function fmtDur(sec){
  if (sec === null || sec === undefined || sec < 0) return '—';
  sec = Math.floor(sec);
  const d = Math.floor(sec / 86400), h = Math.floor(sec % 86400 / 3600), m = Math.floor(sec % 3600 / 60), s = sec % 60;
  if (d > 0) return d + ' 天 ' + h + ' 小时';
  if (h > 0) return h + ' 小时 ' + m + ' 分';
  if (m > 0) return m + ' 分 ' + s + ' 秒';
  return s + ' 秒';
}
function tzLabel(min){
  const a = Math.abs(min);
  return 'UTC' + (min < 0 ? '-' : '+') + Math.floor(a / 60) + ':' + pad2(a % 60);
}
function ruleLabel(r){ return RULE_NAMES[r] || ('规则 ' + r); }
function stateLabel(s){ return STATE_NAMES[s] || s; }
function ago(utcSec){
  if (!utcSec || !st) return '—';
  return fmtDur(Math.max(0, Math.floor(st.utc - utcSec))) + '前';
}

/* ---------------- toast ---------------- */
let toastTimer = null;
function toast(msg, cls){
  const t = $('toast');
  if (!t) return;
  t.textContent = msg;
  t.className = 'show ' + (cls || '');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => { t.className = ''; }, 3400);
}

/* ---------------- 主题：跟随系统 / 浅色 / 深色 ---------------- */
const THEME_MODES = ['auto', 'light', 'dark'];
const THEME_LABELS = { auto: '跟随系统', light: '浅色', dark: '深色' };
let themeMode = 'auto';
function applyTheme(mode){
  themeMode = THEME_MODES.includes(mode) ? mode : 'auto';
  if (themeMode === 'auto') document.documentElement.removeAttribute('data-theme');
  else document.documentElement.setAttribute('data-theme', themeMode);
  $('btnTheme').textContent = '主题：' + THEME_LABELS[themeMode];
  try { localStorage.setItem('ledclock-theme', themeMode); } catch (e) {}
  const dark = themeMode === 'dark' || (themeMode === 'auto' && window.matchMedia && window.matchMedia('(prefers-color-scheme: dark)').matches);
  const mt = document.querySelector('meta[name="theme-color"]');
  if (mt) mt.setAttribute('content', dark ? '#0e1116' : '#f2f5fa');
}
/* 初始主题/颜色以服务端写入 <html data-theme/data-accent>（来自芯片 NVS）为准 */
const htmlRoot = document.documentElement;
let initTheme = htmlRoot.getAttribute('data-theme');
if (initTheme !== 'light' && initTheme !== 'dark'){
  initTheme = 'auto';
  try { const lt = localStorage.getItem('ledclock-theme'); if (lt === 'light' || lt === 'dark') initTheme = lt; } catch (e) {}
}
applyTheme(initTheme);
$('btnTheme').addEventListener('click', () => {
  applyTheme(THEME_MODES[(THEME_MODES.indexOf(themeMode) + 1) % THEME_MODES.length]);
  saveUi();
});
if (window.matchMedia) {
  try { window.matchMedia('(prefers-color-scheme: dark)').addEventListener('change', () => applyTheme(themeMode)); } catch (e) {}
}

/* ---------------- 强调色：默认蓝色，点击循环切换（蓝/青/绿/紫/橙/玫红/琥珀） ---------------- */
const ACCENTS = [
  { id: 'blue', name: '蓝色' },
  { id: 'teal', name: '青色' },
  { id: 'green', name: '绿色' },
  { id: 'purple', name: '紫色' },
  { id: 'orange', name: '橙色' },
  { id: 'rose', name: '玫红' },
  { id: 'amber', name: '琥珀' }
];
let accentId = 'blue';
function applyAccent(id){
  const a = ACCENTS.find(x => x.id === id) || ACCENTS[0];
  accentId = a.id;
  document.documentElement.setAttribute('data-accent', accentId);
  const btn = $('btnAccent');
  if (btn) btn.textContent = '颜色：' + a.name;
  try { localStorage.setItem('ledclock-accent', accentId); } catch (e) {}
}
let initAccent = htmlRoot.getAttribute('data-accent') || '';
if (!ACCENTS.some(x => x.id === initAccent)){
  initAccent = '';
  try { initAccent = localStorage.getItem('ledclock-accent') || ''; } catch (e) {}
}
applyAccent(initAccent || 'blue');
$('btnAccent').addEventListener('click', () => {
  const i = ACCENTS.findIndex(x => x.id === accentId);
  applyAccent(ACCENTS[(i + 1) % ACCENTS.length].id);
  saveUi();
});

/* 主题/颜色保存到芯片 NVS（断电重启后网页自动从设备读取恢复） */
function saveUi(){
  try {
    const body = new URLSearchParams({
      theme: String(THEME_MODES.indexOf(themeMode)),
      accent: String(ACCENTS.findIndex(x => x.id === accentId))
    }).toString();
    // keepalive：点完颜色立刻切换页面，请求也不会被浏览器取消
    fetch('/api/ui', { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded' }, body, keepalive: true }).catch(() => {});
  } catch (e) {}
}
let uiSynced = false;
window.addEventListener('clockstatus', (ev) => {
  const ui = ev.detail && ev.detail.ui;
  if (!ui || uiSynced) return;
  uiSynced = true;   // 页面打开后第一次拿到设备状态：以芯片里保存的主题/颜色为准
  applyTheme(THEME_MODES[ui.theme] || 'auto');
  applyAccent(ACCENTS[ui.accent] ? ACCENTS[ui.accent].id : 'blue');
});

/* ---------------- 状态轮询 ---------------- */
let st = null;            // /api/status
let everOnline = false;
let stOnline = false;     // 最近一次轮询是否成功（设备休眠/不可达时为 false）

function renderPill(){
  const pill = $('pill');
  if (!pill) return;
  if (!st){ pill.textContent = '连接中…'; pill.className = 'pill'; return; }
  if (st.mode === 'sta'){ pill.textContent = '在线'; pill.className = 'pill ok'; }
  else if (st.mode === 'portal'){ pill.textContent = '配网热点'; pill.className = 'pill warn'; }
  else { pill.textContent = '连接中…'; pill.className = 'pill'; }
}

async function pollStatus(){
  const t0 = Date.now();
  try {
    const r = await fetch('/api/status', { cache: 'no-store' });
    if (!r.ok) throw new Error('HTTP ' + r.status);
    const j = await r.json();
    const t1 = Date.now();
    j._t0 = t0; j._t1 = t1;
    st = j;
    everOnline = true;
    stOnline = true;
    // 页脚：LED Clock · FW Version x · MAC xx（放在版权信息上方居中）
    const ff = $('footFw'), fm = $('footMac');
    if (ff) ff.textContent = j.fw;
    if (fm) fm.textContent = j.wifi.mac;
    renderPill();
    window.dispatchEvent(new CustomEvent('clockstatus', { detail: j }));
  } catch (e) {
    stOnline = false;
    const pill = $('pill');
    if (pill){
      pill.textContent = everOnline ? '连接中断，重试中…' : '连接中…';
      pill.className = 'pill err';
    }
    window.dispatchEvent(new Event('clockoffline'));
  }
}
pollStatus();
setInterval(pollStatus, 2000);

/* ---------------- 接口辅助 ---------------- */
async function fetchSettings(){
  const r = await fetch('/api/settings', { cache: 'no-store' });
  if (!r.ok) throw new Error('HTTP ' + r.status);
  return r.json();
}
async function postForm(url, obj){
  const p = new URLSearchParams();
  for (const k in obj) p.set(k, obj[k]);
  const r = await fetch(url, { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded' }, body: p.toString() });
  return r.json();
}
function waitReboot(okMsg){
  let tries = 0;
  const timer = setInterval(async () => {
    tries++;
    try {
      const r = await fetch('/api/status', { cache: 'no-store' });
      const j = await r.json();
      if (j && j.uptime < 60){
        clearInterval(timer);
        toast(okMsg, 'ok');
        window.dispatchEvent(new Event('devicereborn'));
      }
    } catch (e) { /* 设备重启中 */ }
    if (tries > 45) clearInterval(timer);
  }, 2000);
}

/* ---------------- 说明文字 -> 卡片标题右侧 ? 圆圈，悬浮/聚焦显示提示 ---------------- */
function initHints(){
  for (const card of document.querySelectorAll('.card')){
    const hints = Array.from(card.querySelectorAll('p.hint'));
    if (!hints.length) continue;
    const h2 = card.querySelector('h2');
    if (!h2) continue;
    const text = hints.map(h => h.textContent.trim()).filter(Boolean).join('\n');
    if (!text) continue;
    hints.forEach(h => h.remove());
    const q = document.createElement('span');
    q.className = 'qmark';
    q.textContent = '?';
    q.tabIndex = 0;
    q.setAttribute('role', 'img');
    q.setAttribute('aria-label', text);
    q.setAttribute('data-tip', text);
    const first = h2.firstChild;
    if (first && first.nodeType === 3){
      const t = document.createElement('span');
      t.className = 'h2-title';
      h2.insertBefore(t, first);
      t.appendChild(first);
      t.appendChild(q);
    } else {
      h2.insertBefore(q, first);
    }
  }
}
initHints();

/* ---------------- 手机端交互 ---------------- */
// 触摸屏没有悬停：点击 ? 展开说明，点其它位置或再点一次关闭
if (window.matchMedia && window.matchMedia('(hover: none)').matches){
  document.addEventListener('click', (ev) => {
    const q = ev.target && ev.target.closest ? ev.target.closest('.qmark') : null;
    for (const el of document.querySelectorAll('.qmark.open')) if (el !== q) el.classList.remove('open');
    if (q) q.classList.toggle('open');
  });
}