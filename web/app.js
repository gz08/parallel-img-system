// Job colors remain inside their priority color family.
function jobColor(id, priority = 'normal', generation = 0) {
  // Stay within the priority family: orange/yellow or blue.
  const n = Math.abs(Number(id)) + Number(generation) * 7;
  const variation = (n * 0.61803398875) % 1;
  const hue = priority === 'high' ? 28 + variation * 22 : 202 + variation * 22;
  const light = 52 + ((n * 0.38196601125) % 1) * 23;
  return `hsl(${hue.toFixed(2)} 88% ${light.toFixed(2)}%)`;
}

function recoveredLabel(tile) {
  return statusLabel(tile.status) + (tile.retry_count > 0 ? (state.lang === 'zh' ? '\uff08\u6545\u969c\u6062\u590d\uff09' : ' (Recovered)') : '');
}
function readView() {
  try { return JSON.parse(sessionStorage.getItem('os_view') || '{}'); } catch { return {}; }
}
const savedView = readView();
let enteringApp = false;
/* ParallelImgOS Console — Bilingual (ZH/EN) + Taste-Skill UI Logic */

const I18N = {
  zh: {
    pageTitle: "ParallelImgOS · 图像处理",
    skipToContent: '跳到主内容',
    logout: '退出登录',
    loginTitle: "登录",
    canvasEmpty: '提交图片后查看结果',
    advancedSettings: "高级设置",
    tileSelectLabel: "图块",
    cancelJob: "取消作业",
    cancelConfirm: "取消此作业？未完成的图块将停止计算。",
    cancelled: "作业已取消",
    selectImageFirst: "请选择图片或使用示例图片",
    runningExperiment: "实验运行中…",
    experimentSummary: "4 进程 · 42 图块 · 无演示延时 · 像素校验通过",
    confirmRestore: "恢复备份会替换当前磁盘内容，是否继续？",
    confirmKill: "终止此进程并重派图块？",
    busy: "处理中…",
    username: '用户名',
    password: '密码',
    signIn: "登录",
    registerUser: "注册",
    quickAccounts: "演示账号",
    roleUser: '普通用户',
    roleAdmin: '管理员',
    registerSuccess: '注册成功，请登录',


    tabWorkspace: "图像处理",
    tabScheduler: "进程调度",
    tabOsfs: "存储与实验",

    submitTitle: "新建作业",
    selectImageLabel: "图片",
    dropzoneClick: "选择图片或拖入此处",
    noFileSelected: "未选择图片",
    loadedFile: (name, kb) => `已加载: ${name} (${kb} KB)`,
    genSampleBtn: "使用示例图片",
    generatedSample: "示例图片 · 384×256",
    opLabel: "处理操作",
    prioLabel: "优先级",
    tileSizeLabel: '图块大小 (px)',
    delayLabel: "演示延时 (ms/块)",
    submitBtn: "提交作业",
    submitting: "提交中…",
    submittedMsg: (id) => `已提交 #${id}`,
    submitFail: (msg) => `提交失败: ${msg}`,

    ops: {
      grayscale: "灰度化",
      invert: "反色",
      gaussian_blur: "高斯模糊",
      box_blur: "均值模糊",
      sharpen: "锐化",
      sobel_edge: "边缘检测",
      sepia: "复古色",
      brightness_contrast: "亮度与对比度",
    },
    prios: {
      normal: "普通",
      high: "高",
    },
    policies: {
      priority_fifo: 'Priority FIFO (高优优先)',
      fcfs: 'FCFS (先来先服务)',
      sjf: 'SJF (最少剩余图块优先)',
      aging_priority: 'Aging Priority (防饥饿老化)',
    },

    jobsListTitle: "作业",
    refresh: '刷新',
    noJobsYet: "暂无作业",
    jobUser: '用户',
    jobTiles: '图块',
    jobRetry: '重试',

    canvasDefaultTitle: "处理结果",
    canvasDefaultMeta: "",
    canvasJobTitle: (id, name) => `#${id} · ${name}`,
    canvasJobMeta: (st, done, total) => `${statusLabel(st)} · ${done}/${total} 图块`,
    viewProcessed: "处理结果",
    viewInput: "原图",
    downloadPng: "下载图片",
    legPending: "等待",
    legRunning: "运行",
    legDone: "完成",
    legRetry: "重试",
    hoverTileInfo: (t) => `Tile #${t.tile_id} · (${t.x}, ${t.y}) ${t.w}×${t.h} · ${t.status}${t.retry_count ? ` · R×${t.retry_count}` : ''}`,

    tileHistDefaultTitle: "执行历史",
    tileHistDefaultBody: "选择图块查看记录",
    tileHistTitleFmt: (h) => `执行历史 · 图块 #${h.tile_id}`,
    tileHistBadgeFmt: (h) => `${h.status} · 重试 ${h.retry_count}`,
    thAttempt: '尝试',
    thWorkerPid: 'Worker PID',
    thSlot: '槽位',
    thDispatchTime: '派发时间',
    thEndTime: '结束时间',
    thDuration: '耗时',
    thStatus: '状态',
    thNote: '说明',
    runningText: '运行中',
    tileEventsHeading: '关联事件',

    schedControlTitle: "调度设置",
    schedNowFmt: (pol, delay) => `策略: ${pol} · 延时: ${delay}ms`,
    curPolicyLabel: "调度策略",
    applyBtn: '应用',
    globalDelayLabel: "默认延时 (ms)",
    updateBtn: '更新',
    workerPoolTitle: "工作进程",
    thSlot: '槽位',
    thPid: 'PID',
    thState: '状态',
    thCurrentTask: '当前任务',
    thDoneCount: '已完成块',
    thAction: '操作',
    killBtn: "终止进程",
    readyQueuesTitle: "就绪队列",
    highQueueTitle: "高优先级",
    normalQueueTitle: "普通优先级",
    queueEmpty: '空',
    ganttTitle: "进程时间线",
    legHigh: "高优先级",
    legNormal: "普通优先级",
    legFault: "故障",
    eventsTitle: "调度事件",
    evAll: '全部',
    evFault: '故障与重派',
    evDispatch: '派发与提交',
    thTime: '时间',
    thEventType: '事件类型',
    thDetail: '详情',
    toastPolicy: (p) => `调度策略已切换为 ${p}`,
    toastDelay: (d) => `全局演示延时已更新为 ${d} ms`,
    toastKill: (pid) => `已向工作进程 PID ${pid} 发送 SIGKILL`,

    osfsTitle: "文件系统",
    statBlockSize: '块大小',
    statFreeBlocks: '可用数据块',
    statFreeInodes: '可用 Inode',
    statHitRate: 'LRU 命中率',
    fsGoBtn: '进入目录',
    fsUpBtn: '上级',
    thFsName: '名称',
    thFsType: '类型',
    thFsSize: '大小 (B)',
    thFsBlocks: '占用块',
    fsCatDefault: "选择文件预览",

    extCacheTitle: "LRU 缓存",
    runCacheBenchBtn: "比较容量",
    cacheCapLabel: "缓存容量 (块)",
    setBtn: '设置',
    toastCacheCap: (c) => `LRU 缓存容量已调整为 ${c} 块`,
    cacheTraceLen: (n) => `${n} 次块访问`,
    cacheEmptyHint: "暂无实验结果",
    thCapBlocks: '容量(块)',
    thHitRate: '命中率',

    extBackupTitle: "磁盘备份",
    createBackupBtn: "创建备份",
    thBackupName: '备份文件名',
    thBackupSize: '大小',
    restoreBtn: "恢复",
    noBackups: '暂无备份',
    backupCreating: "备份中…",
    backupCreated: () => "备份已创建",
    backupRestoring: "恢复中…",
    backupRestored: () => "备份已恢复",

    extPolicyTitle: "调度策略实测",
    runPolicyBenchBtn: "运行实验",
    policyEmptyHint: "暂无实验结果",
    thPolicy: '策略',
    thHighWait: '高优等待(ms)',
    thNormalWait: '普通等待(ms)',
    thHighTurn: '高优周转',
    thNormalTurn: '普通周转',
    chartAxisCap: '容量 (4KB 块)',
    chartAxisHit: '命中率 (%)',
    chartAxisWait: '平均等待时间 (ms)',
    chartLegendHighWait: '高优平均等待',
    chartLegendNormWait: '普通平均等待',
  },
  en: {
    pageTitle: "ParallelImgOS · Image Processing",
    skipToContent: 'Skip to main content',
    logout: 'Sign Out',
    loginTitle: "Sign In",
    canvasEmpty: 'Submit an Image to See the Result',
    advancedSettings: "Advanced Settings",
    tileSelectLabel: "Tile",
    cancelJob: "Cancel Job",
    cancelConfirm: "Cancel this job? Unfinished tiles will stop processing.",
    cancelled: "Job Cancelled",
    selectImageFirst: "Choose an Image or Use the Sample",
    runningExperiment: "Running Experiment\u2026",
    experimentSummary: "4 Workers \u00b7 42 Tiles \u00b7 No Demo Delay \u00b7 Pixels Verified",
    confirmRestore: "Restore this backup and replace the current disk contents?",
    confirmKill: "Stop this worker and reassign its tile?",
    busy: "Working\u2026",
    username: 'Username',
    password: 'Password',
    signIn: "Sign In",
    registerUser: "Register",
    quickAccounts: "Demo Accounts",
    roleUser: 'User',
    roleAdmin: 'Admin',
    registerSuccess: 'Account created. Click Sign In to continue.',


    tabWorkspace: "Images",
    tabScheduler: "Scheduler",
    tabOsfs: "Storage & Experiments",

    submitTitle: "New Job",
    selectImageLabel: "Image",
    dropzoneClick: "Choose or Drop an Image",
    noFileSelected: "No Image Selected",
    loadedFile: (name, kb) => `Loaded: ${name} (${kb} KB)`,
    genSampleBtn: "Use Sample Image",
    generatedSample: "Sample Image · 384×256",
    opLabel: "Operation",
    prioLabel: "Priority",
    tileSizeLabel: 'Tile Size (px)',
    delayLabel: "Demo Delay (ms/tile)",
    submitBtn: "Submit Job",
    submitting: "Submitting…",
    submittedMsg: (id) => `Job #${id} submitted to scheduler`,
    submitFail: (msg) => `Submit failed: ${msg}`,

    ops: {
      grayscale: "Grayscale",
      invert: "Invert",
      gaussian_blur: "Gaussian Blur",
      box_blur: "Box Blur",
      sharpen: "Sharpen",
      sobel_edge: "Sobel Edges",
      sepia: "Sepia",
      brightness_contrast: "Brightness & Contrast",
    },
    prios: {
      normal: "Normal",
      high: "High",
    },
    policies: {
      priority_fifo: 'Priority FIFO (High First)',
      fcfs: 'FCFS (First-Come First-Served)',
      sjf: 'SJF (Shortest Remaining Tiles)',
      aging_priority: 'Aging Priority (Anti-Starvation)',
    },

    jobsListTitle: "Jobs",
    refresh: 'Refresh',
    noJobsYet: "No Jobs Yet",
    jobUser: 'Owner',
    jobTiles: 'Tiles',
    jobRetry: 'Retries',

    canvasDefaultTitle: "Result",
    canvasDefaultMeta: "",
    canvasJobTitle: (id, name) => `#${id} · ${name}`,
    canvasJobMeta: (st, done, total) => `${statusLabel(st)} · ${done}/${total} Tiles`,
    viewProcessed: "Result",
    viewInput: "Original",
    downloadPng: "Download Image",
    legPending: "Pending",
    legRunning: "Running",
    legDone: "Complete",
    legRetry: "Retried",
    hoverTileInfo: (t) => `Tile #${t.tile_id} · (${t.x}, ${t.y}) ${t.w}×${t.h} · ${t.status}${t.retry_count ? ` · R×${t.retry_count}` : ''}`,

    tileHistDefaultTitle: "Execution History",
    tileHistDefaultBody: "Select a Tile",
    tileHistTitleFmt: (h) => `History · Tile #${h.tile_id}`,
    tileHistBadgeFmt: (h) => `${h.status} · Retries ${h.retry_count}`,
    thAttempt: 'Attempt',
    thWorkerPid: 'Worker PID',
    thSlot: 'Slot',
    thDispatchTime: 'Dispatched',
    thEndTime: 'Ended',
    thDuration: 'Duration',
    thStatus: 'Status',
    thNote: 'Note',
    runningText: 'Running',
    tileEventsHeading: 'Correlated Scheduler & Fault Recovery Events',

    schedControlTitle: "Scheduler Settings",
    schedNowFmt: (pol, delay) => `Policy: ${pol} · Delay: ${delay}ms`,
    curPolicyLabel: "Policy",
    applyBtn: 'Apply',
    globalDelayLabel: "Default Delay (ms)",
    updateBtn: 'Update',
    workerPoolTitle: "Workers",
    thPid: 'PID',
    thState: 'State',
    thCurrentTask: 'Current Task',
    thDoneCount: 'Completed',
    thAction: 'Action',
    killBtn: "Stop Worker",
    readyQueuesTitle: "Ready Queues",
    highQueueTitle: "High Priority",
    normalQueueTitle: "Normal Priority",
    queueEmpty: 'Empty',
    ganttTitle: "Worker Timeline",
    legHigh: "High",
    legNormal: "Normal",
    legFault: "Fault",
    eventsTitle: "Scheduler Events",
    evAll: 'All',
    evFault: 'Faults & Requeues',
    evDispatch: 'Dispatch & Commit',
    thTime: 'Time',
    thEventType: 'Event Type',
    thDetail: 'Detail',
    toastPolicy: (p) => `Scheduler policy switched to ${p}`,
    toastDelay: (d) => `Global demo delay updated to ${d} ms`,
    toastKill: (pid) => `Sent SIGKILL to worker PID ${pid}`,

    osfsTitle: "File System",
    statBlockSize: 'Block Size',
    statFreeBlocks: 'Free Blocks',
    statFreeInodes: 'Free Inodes',
    statHitRate: 'LRU Hit Rate',
    fsGoBtn: 'Open',
    fsUpBtn: 'Up',
    thFsName: 'Name',
    thFsType: 'Type',
    thFsSize: 'Size (B)',
    thFsBlocks: 'Blocks',
    fsCatDefault: "Select a File",

    extCacheTitle: "LRU Cache",
    runCacheBenchBtn: "Compare Capacities",
    cacheCapLabel: "Cache Capacity (blocks)",
    setBtn: 'Set',
    toastCacheCap: (c) => `LRU cache capacity set to ${c} blocks`,
    cacheTraceLen: (n) => `${n} Block Accesses`,
    cacheEmptyHint: "No Results Yet",
    thCapBlocks: 'Capacity (blk)',
    thHitRate: 'Hit Rate',

    extBackupTitle: "Disk Backups",
    createBackupBtn: "Create Backup",
    thBackupName: 'Backup File',
    thBackupSize: 'Size',
    restoreBtn: "Restore",
    noBackups: 'No backups found',
    backupCreating: "Creating Backup…",
    backupCreated: () => "Backup Created",
    backupRestoring: "Restoring…",
    backupRestored: () => "Backup Restored",

    extPolicyTitle: "Scheduling Experiment",
    runPolicyBenchBtn: "Run Experiment",
    policyEmptyHint: "No Results Yet",
    thPolicy: 'Policy',
    thHighWait: 'High Wait (ms)',
    thNormalWait: 'Norm Wait (ms)',
    thHighTurn: 'High Turnaround',
    thNormalTurn: 'Norm Turnaround',
    chartAxisCap: 'Capacity (4KB blocks)',
    chartAxisHit: 'Hit Rate (%)',
    chartAxisWait: 'Avg Wait Latency (ms)',
    chartLegendHighWait: 'High Avg Wait',
    chartLegendNormWait: 'Normal Avg Wait',
  }
};

const state = {
  lang: localStorage.getItem('os_lang') || (navigator.language.startsWith('zh') ? 'zh' : 'en'),
  token: localStorage.getItem('os_token') || '',
  user: null,
  activeTab: 'workspace',
  selectedJobId: Number(new URL(location.href).searchParams.get('job')) || savedView.job || null,
  selectedTileId: savedView.tile ?? null,
  hoverTileId: null,
  canvasMode: 'tiles', // 'tiles' | 'input'
  eventFilter: 'all',  // 'all' | 'fault' | 'dispatch'
  sampleBase64: null,
  sampleName: 'sample_pattern.png',
  inputImgCache: {},
  tileImgCache: {},
  lastJobs: [],
  lastJobData: null,
  lastTileHistory: null,
  lastOverview: null,
  lastOsfsInfo: null,
  lastOsfsEntries: [],
  lastBackups: [],
  lastCacheBench: null,
  lastPolicyBench: null,
  fsPath: '/',
};

const $ = (id) => document.getElementById(id);
const t = (key, ...args) => {
  const dict = I18N[state.lang] || I18N.zh;
  const val = dict[key];
  if (typeof val === 'function') return val(...args);
  return val !== undefined ? val : key;
};

function statusLabel(status) {
  const labels = state.lang === 'zh' ? {PENDING:'等待', RUNNING:'运行中', COMPLETED:'已完成', FAILED:'失败', CANCELLED:'已取消', SUCCEEDED:'成功'} : {PENDING:'Pending', RUNNING:'Running', COMPLETED:'Complete', FAILED:'Failed', CANCELLED:'Cancelled', SUCCEEDED:'Succeeded'};
  return labels[status] || status;
}
function escapeHtml(value) {
  return String(value).replace(/[&<>"']/g, ch => ({'&':'&amp;', '<':'&lt;', '>':'&gt;', '"':'&quot;', "'":'&#39;'}[ch]));
}


function showToast(msg, kind = 'info') {
  const root = $('toastRoot');
  const el = document.createElement('div');
  el.className = `toast ${kind}`;
  el.textContent = msg;
  root.appendChild(el);
  setTimeout(() => {
    el.style.opacity = '0';
    el.style.transition = 'opacity 180ms ease';
    setTimeout(() => el.remove(), 200);
  }, 2800);
}

async function api(path, opts = {}) {
  const headers = Object.assign({}, opts.headers || {});
  if (state.token) headers['X-Auth-Token'] = state.token;
  if (opts.body && typeof opts.body === 'object' && !(opts.body instanceof ArrayBuffer)) {
    headers['Content-Type'] = 'application/json';
    opts.body = JSON.stringify(opts.body);
  }
  const resp = await fetch(path, Object.assign({}, opts, { headers }));
  const txt = await resp.text();
  let data = {};
  try { data = JSON.parse(txt); } catch { data = { raw: txt }; }
  if (!resp.ok) { const error = new Error(data.error || `HTTP ${resp.status}`); error.status = resp.status; throw error; }
  return data;
}

function fmtTime(ms) {
  if (!ms) return '-';
  const d = new Date(ms);
  const locale = state.lang === 'en' ? 'en-GB' : 'zh-CN';
  return new Intl.DateTimeFormat(locale, { hour: '2-digit', minute: '2-digit', second: '2-digit', fractionalSecondDigits: 3, hour12: false }).format(d);
}

// --- Bilingual Engine ---
function applyLanguage(lang) {
  state.lang = lang === 'en' ? 'en' : 'zh';
  localStorage.setItem('os_lang', state.lang);
  document.documentElement.lang = state.lang === 'en' ? 'en' : 'zh-CN';
  document.title = t('pageTitle');

  const sw = document.querySelector('.lang-switch');
  if (sw) sw.dataset.active = state.lang;
  document.querySelectorAll('.lang-btn').forEach(btn => {
    btn.classList.toggle('active', btn.dataset.lang === state.lang);
  });

  document.querySelectorAll('[data-i18n]').forEach(el => {
    const key = el.dataset.i18n;
    if (el.id === 'sampleInfo' && state.sampleBase64) return;
    el.textContent = t(key);
  });

  // Translate select options cleanly while preserving selected values
  const opSel = $('opSelect');
  if (opSel) {
    const ops = t('ops');
    Array.from(opSel.options).forEach(opt => { if (ops[opt.value]) opt.textContent = ops[opt.value]; });
  }
  const prioSel = $('prioSelect');
  if (prioSel) {
    const prios = t('prios');
    Array.from(prioSel.options).forEach(opt => { if (prios[opt.value]) opt.textContent = prios[opt.value]; });
  }
  const polSel = $('policySelect');
  if (polSel) {
    const pols = t('policies');
    Array.from(polSel.options).forEach(opt => { if (pols[opt.value]) opt.textContent = pols[opt.value]; });
  }

  // Re-render live views in the new language
  if (state.user) {
    renderJobsList(state.lastJobs);
    if (state.lastJobData) renderSelectedJob(state.lastJobData);
    if (state.lastTileHistory) renderTileHistory(state.lastTileHistory);
    if (state.lastOverview) renderAdminOverview(state.lastOverview);
    if (state.lastOsfsInfo) renderOsfsStats(state.lastOsfsInfo);
    if (state.lastOsfsEntries.length) renderOsfsList(state.lastOsfsEntries);
    renderBackups(state.lastBackups);
    if (state.lastCacheBench) renderCacheBench(state.lastCacheBench);
    else drawEmptyChart($('cacheBenchCanvas'), t('cacheEmptyHint'));
    if (state.lastPolicyBench) renderPolicyBench(state.lastPolicyBench);
    else drawEmptyChart($('policyBenchCanvas'), t('policyEmptyHint'));
  }

}

document.querySelectorAll('.lang-btn').forEach(btn => {
  btn.addEventListener('click', () => applyLanguage(btn.dataset.lang));
});

window.addEventListener('resize', () => {
  if (state.lastJobData) drawTileCanvas(state.lastJobData);
  if (state.lastOverview) drawTimeline(state.lastOverview.timeline || [], state.lastOverview.workers || [], state.lastOverview.now_ms);
});

// --- Auth ---
document.querySelectorAll('.chip-btn').forEach(b => {
  b.addEventListener('click', () => {
    $('loginUser').value = b.dataset.u;
    $('loginPass').value = b.dataset.p;
  });
});

$('loginForm').addEventListener('submit', async (event) => {
  event.preventDefault();
  const msgEl = $('loginMsg');
  const loginButton = $('loginBtn');
  loginButton.disabled = true;
  loginButton.textContent = t('busy');
  msgEl.textContent = '';
  msgEl.className = 'status-msg';
  try {
    const res = await api('/api/login', {
      method: 'POST',
      body: { username: $('loginUser').value.trim(), password: $('loginPass').value }
    });
    state.token = res.token;
    localStorage.setItem('os_token', state.token);
    await enterApp();
  } catch (e) {
    msgEl.className = 'status-msg err';
    msgEl.textContent = e.message;
    $('loginUser').focus();
  } finally {
    loginButton.disabled = false;
    loginButton.textContent = t('signIn');
  }
});

$('registerBtn').addEventListener('click', async () => {
  const msgEl = $('loginMsg');
  msgEl.textContent = '';
  try {
    await api('/api/register', {
      method: 'POST',
      body: { username: $('loginUser').value.trim(), password: $('loginPass').value }
    });
    msgEl.className = 'status-msg ok';
    msgEl.textContent = t('registerSuccess');
  } catch (e) {
    msgEl.className = 'status-msg err';
    msgEl.textContent = e.message;
  }
});

$('logoutBtn').addEventListener('click', async () => {
  try { await api('/api/logout', { method: 'POST' }); } catch {}
  state.token = '';
  state.user = null;
  localStorage.removeItem('os_token');
  sessionStorage.removeItem('os_view');
  state.selectedJobId = null; state.selectedTileId = null; state.lastJobData = null; state.lastTileHistory = null;
  state.inputImgCache = {}; state.tileImgCache = {};
  $('nav-workspace').click();
  $('appView').classList.add('hidden');
  $('loginView').classList.remove('hidden');
  $('userBadge').classList.add('hidden');
  $('logoutBtn').classList.add('hidden');
});

async function enterApp() {
  if (!state.token || enteringApp) return;
  enteringApp = true;
  try {
    const me = await api('/api/me');
    state.user = me;
    $('loginView').classList.add('hidden');
    $('userBadge').classList.remove('hidden');
    $('logoutBtn').classList.remove('hidden');
    $('userBadge').textContent = `${me.username} (${me.role})`;
    $('userBadge').className = `badge ${me.role === 'admin' ? 'badge-high' : 'badge-normal'}`;

    document.querySelectorAll('.admin-only').forEach(el => {
      if (me.role === 'admin') el.classList.remove('hidden');
      else el.classList.add('hidden');
    });

    const requestedTab = location.hash.slice(1) || savedView.tab;
    const tab = document.querySelector(`.tab[data-tab="${['workspace','scheduler','osfs'].includes(requestedTab) ? requestedTab : 'workspace'}"]`);
    (tab && !tab.classList.contains('hidden') ? tab : $('nav-workspace')).click();
    $('appView').classList.remove('hidden');
    drawEmptyChart($('cacheBenchCanvas'), t('cacheEmptyHint'));
    drawEmptyChart($('policyBenchCanvas'), t('policyEmptyHint'));
    await refreshJobs();
    if (me.role === 'admin') {
      await Promise.all([refreshAdminOverview(), refreshOsfs(), refreshBackups()]);
    }
    if (savedView.historyOpen) $('tileHistory').open = true;
    requestAnimationFrame(() => window.scrollTo(0, savedView.scroll || 0));
  } catch (error) {
    if (error.status === 401) {
      state.token = ''; state.user = null; localStorage.removeItem('os_token');
      $('appView').classList.add('hidden'); $('loginView').classList.remove('hidden');
    }
  } finally { enteringApp = false; }
}

// --- Tabs ---
document.querySelectorAll('.tab').forEach(btn => {
  btn.addEventListener('keydown', event => {
    if (!['ArrowLeft', 'ArrowRight', 'Home', 'End'].includes(event.key)) return;
    event.preventDefault();
    const tabs = [...document.querySelectorAll('.tab:not(.hidden)')];
    const index = tabs.indexOf(btn);
    const next = event.key === 'Home' ? 0 : event.key === 'End' ? tabs.length - 1 : (index + (event.key === 'ArrowRight' ? 1 : -1) + tabs.length) % tabs.length;
    tabs[next].click(); tabs[next].focus();
  });
  btn.addEventListener('click', () => {
    if (btn.dataset.tab !== 'workspace' && state.user?.role !== 'admin') return;
    document.querySelectorAll('.tab').forEach(tbtn => {
      tbtn.classList.remove('active');
      tbtn.setAttribute('aria-selected', 'false');
      tbtn.tabIndex = -1;
    });
    document.querySelectorAll('.tab-panel').forEach(p => p.classList.remove('active'));
    btn.classList.add('active');
    btn.setAttribute('aria-selected', 'true');
    btn.tabIndex = 0;
    $(`tab-${btn.dataset.tab}`).classList.add('active');
    state.activeTab = btn.dataset.tab;
    const url = new URL(location.href); url.hash = state.activeTab; history.replaceState(null, '', url);
    if (state.activeTab === 'scheduler') refreshAdminOverview();
    if (state.activeTab === 'osfs') { refreshOsfs(); refreshBackups(); }
  });
});

// --- KPI Strip ---
// --- Sample Image & Dropzone Upload ---
function loadImageFile(f) {
  if (!f) return;
  const reader = new FileReader();
  reader.onload = () => {
    state.sampleBase64 = reader.result.split(',')[1];
    state.sampleName = f.name;
    $('sampleInfo').textContent = t('loadedFile', f.name, Math.max(1, Math.round(f.size / 1024)));
  };
  reader.readAsDataURL(f);
}

$('fileInput').addEventListener('change', (e) => loadImageFile(e.target.files[0]));
const dz = $('fileDropzone');
['dragenter', 'dragover'].forEach(ev => dz.addEventListener(ev, (e) => { e.preventDefault(); dz.classList.add('dragover'); }));
['dragleave', 'drop'].forEach(ev => dz.addEventListener(ev, (e) => { e.preventDefault(); dz.classList.remove('dragover'); }));
dz.addEventListener('drop', (e) => {
  if (e.dataTransfer.files && e.dataTransfer.files[0]) loadImageFile(e.dataTransfer.files[0]);
});

$('genSampleBtn').addEventListener('click', () => {
  const c = document.createElement('canvas');
  c.width = 384; c.height = 256;
  const ctx = c.getContext('2d');
  const g = ctx.createLinearGradient(0, 0, 384, 256);
  g.addColorStop(0, '#0284c7');
  g.addColorStop(0.5, '#0ea5e9');
  g.addColorStop(1, '#f59e0b');
  ctx.fillStyle = g;
  ctx.fillRect(0, 0, 384, 256);

  // Checker & geometric edges for crisp Sobel / Blur contrast
  ctx.fillStyle = 'rgba(10, 13, 20, 0.25)';
  for (let y = 0; y < 256; y += 32) {
    for (let x = 0; x < 384; x += 32) {
      if (((x + y) / 32) % 2 === 0) ctx.fillRect(x, y, 32, 32);
    }
  }
  for (let i = 0; i < 8; i++) {
    ctx.strokeStyle = 'rgba(255,255,255,0.65)';
    ctx.lineWidth = 2.5;
    ctx.strokeRect(18 + i * 14, 16 + i * 8, 170, 120);
  }
  ctx.beginPath();
  ctx.arc(300, 82, 48, 0, Math.PI * 2);
  ctx.fillStyle = '#f59e0b';
  ctx.fill();
  ctx.lineWidth = 3;
  ctx.strokeStyle = '#ffffff';
  ctx.stroke();

  ctx.fillStyle = '#0a0d14';
  ctx.fillRect(28, 174, 328, 54);
  ctx.strokeStyle = '#5ab9fc';
  ctx.lineWidth = 1.5;
  ctx.strokeRect(28, 174, 328, 54);
  ctx.fillStyle = '#e9edf3';
  ctx.font = 'bold 20px monospace';
  ctx.fillText('PARALLEL IMG OS 2026', 44, 208);

  state.sampleBase64 = c.toDataURL('image/png').split(',')[1];
  state.sampleName = 'test_pattern_384x256.png';
  $('sampleInfo').textContent = t('generatedSample');
});

$('submitJobBtn').addEventListener('click', async () => {
  if (!state.sampleBase64) { $('submitStatus').textContent = t('selectImageFirst'); $('fileInput').focus(); return; }
  $('submitStatus').className = 'status-msg small mt-xs';
  $('submitStatus').textContent = t('submitting');
  $('submitJobBtn').disabled = true;
  $('submitJobBtn').textContent = t('submitting');
  try {
    const res = await api('/api/jobs', {
      method: 'POST',
      body: {
        filename: state.sampleName,
        op: $('opSelect').value,
        priority: $('prioSelect').value,
        tile_size: parseInt($('tileSizeSelect').value, 10),
        demo_delay_ms: parseInt($('delayInput').value || '0', 10),
        image_base64: state.sampleBase64,
      }
    });
    const msg = t('submittedMsg', res.job_id);
    $('submitStatus').className = 'status-msg ok small mt-xs';
    $('submitStatus').textContent = msg;
    state.selectedJobId = res.job_id;
    const url = new URL(location.href); url.searchParams.set('job', res.job_id); history.replaceState(null, '', url);
    state.selectedTileId = null;
    state.lastTileHistory = null;
    await refreshJobs();
    if (state.user && state.user.role === 'admin') refreshAdminOverview();
  } catch (e) {
    $('submitStatus').className = 'status-msg err small mt-xs';
    $('submitStatus').textContent = t('submitFail', e.message);
    showToast(e.message, 'err');
  } finally {
    $('submitJobBtn').disabled = false;
    $('submitJobBtn').textContent = t('submitBtn');
  }
});

$('refreshJobsBtn').addEventListener('click', () => refreshJobs());

// View Mode Toggle on Tile Canvas
document.querySelectorAll('.vt-btn').forEach(btn => {
  btn.addEventListener('click', () => {
    document.querySelectorAll('.vt-btn').forEach(b => b.classList.remove('active'));
    btn.classList.add('active');
    state.canvasMode = btn.dataset.mode;
    if (state.lastJobData) drawTileCanvas(state.lastJobData);
  });
});

function renderJobsList(list) {
  const el = $('jobsList');
  const focusedJob = el.contains(document.activeElement) ? document.activeElement.dataset.jobId : null;
  el.innerHTML = '';
  if (!list || list.length === 0) {
    el.innerHTML = `<div class="muted small">${t('noJobsYet')}</div>`;
    return;
  }

  list.forEach(j => {
    const pct = j.total_tiles > 0 ? Math.round((j.completed_tiles / j.total_tiles) * 100) : 0;
    const div = document.createElement('button');
    div.type = 'button';
    div.dataset.jobId = j.job_id;
    div.setAttribute('aria-pressed', String(j.job_id === state.selectedJobId));
    div.className = 'job-item' + (j.job_id === state.selectedJobId ? ' active' : '');
    div.innerHTML = `
      <div class="row between gap">
        <strong>#${j.job_id} · ${escapeHtml(j.filename)}</strong>
        <div class="row gap" style="gap:5px">
          <span class="badge ${j.priority === 'high' ? 'badge-high' : 'badge-normal'}">${escapeHtml(t("prios")[j.priority])}</span>
          <span class="badge ${j.status === 'COMPLETED' ? 'badge-ok' : ''}">${statusLabel(j.status)}</span>
        </div>
      </div>
      <div class="muted small mono mt-xs">
        ${escapeHtml(j.owner)} · ${j.width}×${j.height} · ${t('jobTiles')}: ${j.completed_tiles}/${j.total_tiles} (${pct}%)
        ${j.total_retries > 0 ? ` · <span class="badge badge-retry">R×${j.total_retries}</span>` : ''}
      </div>
      <div class="pbar"><div style="width:${pct}%"></div></div>
    `;
    div.addEventListener('click', () => {
      state.selectedJobId = j.job_id;
      const url = new URL(location.href); url.searchParams.set('job', j.job_id); history.replaceState(null, '', url);
      state.selectedTileId = null;
      state.lastTileHistory = null;
      $('tileHistTitle').textContent = t('tileHistDefaultTitle');
      $('tileHistBadge').classList.add('hidden');
      $('tileHistBody').textContent = t('tileHistDefaultBody');
      refreshJobs();
    });
    el.appendChild(div);
  });
  if (focusedJob) el.querySelector(`[data-job-id="${focusedJob}"]`)?.focus({preventScroll: true});
}

async function refreshJobs() {
  if (!state.token) return;
  const res = await api('/api/jobs');
  const list = res.jobs || [];
  state.lastJobs = list;
  if (!list.some(job => job.job_id === state.selectedJobId)) {
    state.selectedJobId = list[0]?.job_id || null;
    state.selectedTileId = null; state.lastTileHistory = null;
  }
  renderJobsList(list);
  if (state.selectedJobId) await loadAndDrawJob(state.selectedJobId);
  else {
    state.lastJobData = null;
    $('canvasTitle').textContent = t('canvasDefaultTitle');
    $('canvasMeta').textContent = '';
    $('canvasEmpty').classList.remove('hidden');
    $('downloadResultLink').classList.add('hidden');
    $('cancelJobBtn').classList.add('hidden');
    $('tileCanvas').getContext('2d').clearRect(0, 0, $('tileCanvas').width, $('tileCanvas').height);
    $('tileSelect').innerHTML = '<option value="">—</option>';
    $('tileHistTitle').textContent = t('tileHistDefaultTitle');
    $('tileHistBody').textContent = t('tileHistDefaultBody');
    $('tileHistBadge').classList.add('hidden');
  }
}

function getCachedInputImg(jobId) {
  if (state.inputImgCache[jobId]) return Promise.resolve(state.inputImgCache[jobId]);
  return new Promise((resolve) => {
    const img = new Image();
    img.onload = () => { state.inputImgCache[jobId] = img; resolve(img); };
    img.onerror = () => resolve(null);
    img.src = `/api/jobs/${jobId}/input.png?token=${encodeURIComponent(state.token)}`;
  });
}

function ensureTileImg(jobId, tileId) {
  const key = `${jobId}:${tileId}`;
  if (state.tileImgCache[key]) return state.tileImgCache[key];
  const img = new Image();
  img._loaded = false;
  img.onload = () => {
    img._loaded = true;
    if (state.lastJobData && state.lastJobData.job_id === jobId) drawTileCanvas(state.lastJobData);
  };
  img.src = `/api/jobs/${jobId}/tiles/${tileId}.png?token=${encodeURIComponent(state.token)}`;
  state.tileImgCache[key] = img;
  return img;
}

function renderSelectedJob(job) {
  $('canvasEmpty').classList.add('hidden');
  $('canvasTitle').textContent = t('canvasJobTitle', job.job_id, job.filename, job.op, job.width, job.height);
  $('canvasMeta').textContent = `${t('ops')[job.op]} · ${job.width}×${job.height} · ${t('canvasJobMeta', job.status, job.completed_tiles, job.total_tiles)}`;

  $('cancelJobBtn').classList.toggle('hidden', !['PENDING', 'RUNNING'].includes(job.status));
  const picker = $('tileSelect');
  picker.innerHTML = '<option value="">—</option>' + job.tiles.map(tile => `<option value="${tile.tile_id}">#${tile.tile_id} · ${recoveredLabel(tile)}</option>`).join('');
  picker.value = state.selectedTileId === null ? '' : String(state.selectedTileId);
  const dl = $('downloadResultLink');
  if (job.status === 'COMPLETED') {
    dl.classList.remove('hidden');
    dl.href = `/api/jobs/${job.job_id}/result.png?download=1&token=${encodeURIComponent(state.token)}`;
  } else {
    dl.classList.add('hidden');
  }
  drawTileCanvas(job);
}

async function loadAndDrawJob(jobId) {
  try {
    const job = await api(`/api/jobs/${jobId}`);
    state.lastJobData = job;
    await getCachedInputImg(job.job_id);
    renderSelectedJob(job);
    if (state.selectedTileId !== null) {
      await loadTileHistory(job.job_id, state.selectedTileId);
    }
  } catch {}
}

function drawTileCanvas(job) {
  const canvas = $('tileCanvas');
  const maxW = 780;
  const scale = Math.min(2, maxW / Math.max(job.width, 1));
  canvas.width = Math.max(1, Math.round(job.width * scale));
  canvas.height = Math.max(1, Math.round(job.height * scale));
  const ctx = canvas.getContext('2d');

  ctx.fillStyle = '#080b11';
  ctx.fillRect(0, 0, canvas.width, canvas.height);

  const bg = state.inputImgCache[job.job_id];
  if (bg) {
    ctx.save();
    ctx.globalAlpha = state.canvasMode === 'input' ? 1.0 : 0.28;
    ctx.drawImage(bg, 0, 0, canvas.width, canvas.height);
    ctx.restore();
  }

  (job.tiles || []).forEach(tile => {
    const x = tile.x * scale, y = tile.y * scale, w = tile.w * scale, h = tile.h * scale;
    if (state.canvasMode === 'tiles') {
      if (tile.status === 'COMPLETED') {
        const timg = ensureTileImg(job.job_id, tile.tile_id);
        if (timg && timg._loaded) ctx.drawImage(timg, x, y, w, h);
        ctx.strokeStyle = tile.retry_count > 0 ? '#f472b6' : 'rgba(34, 197, 94, 0.72)';
        ctx.lineWidth = tile.retry_count > 0 ? 2 : 1;
        ctx.strokeRect(x + 0.5, y + 0.5, w - 1, h - 1);
      } else if (tile.status === 'RUNNING') {
        ctx.fillStyle = 'rgba(245, 158, 11, 0.22)';
        ctx.fillRect(x, y, w, h);
        ctx.strokeStyle = '#f59e0b';
        ctx.lineWidth = 2;
        ctx.strokeRect(x + 1, y + 1, w - 2, h - 2);
        ctx.fillStyle = '#fef3c7';
        ctx.font = 'bold 11px monospace';
        ctx.fillText(`PID ${tile.current_worker_pid}`, x + 5, y + 15);
      } else {
        ctx.strokeStyle = 'rgba(136, 145, 161, 0.45)';
        ctx.setLineDash([4, 3]);
        ctx.strokeRect(x + 0.5, y + 0.5, w - 1, h - 1);
        ctx.setLineDash([]);
      }

      if (tile.retry_count > 0) {
        ctx.fillStyle = '#db2777';
        ctx.fillRect(x + 2, y + h - 16, Math.min(w - 4, 44), 14);
        ctx.fillStyle = '#ffffff';
        ctx.font = 'bold 10px monospace';
        ctx.fillText(`R×${tile.retry_count}`, x + 5, y + h - 5);
      }
    } else {
      ctx.strokeStyle = 'rgba(90, 185, 252, 0.35)';
      ctx.lineWidth = 1;
      ctx.strokeRect(x + 0.5, y + 0.5, w - 1, h - 1);
    }

    if (state.hoverTileId === tile.tile_id && state.selectedTileId !== tile.tile_id) {
      ctx.strokeStyle = 'rgba(233, 237, 243, 0.75)';
      ctx.lineWidth = 2;
      ctx.strokeRect(x + 1, y + 1, w - 2, h - 2);
    }
    if (state.selectedTileId === tile.tile_id) {
      ctx.strokeStyle = '#5ab9fc';
      ctx.lineWidth = 3;
      ctx.strokeRect(x + 1.5, y + 1.5, w - 3, h - 3);
    }
  });
}

function findTileAtPointer(e) {
  const job = state.lastJobData;
  if (!job) return null;
  const rect = e.target.getBoundingClientRect();
  const sx = (e.clientX - rect.left) * (e.target.width / rect.width);
  const sy = (e.clientY - rect.top) * (e.target.height / rect.height);
  const scale = e.target.width / job.width;
  const ix = sx / scale, iy = sy / scale;
  return (job.tiles || []).find(tile => ix >= tile.x && ix < tile.x + tile.w && iy >= tile.y && iy < tile.y + tile.h) || null;
}

$('tileCanvas').addEventListener('mousemove', (e) => {
  const hit = findTileAtPointer(e);
  if (hit) {
    $('tileHoverReadout').textContent = t('hoverTileInfo', hit);
    if (state.hoverTileId !== hit.tile_id) {
      state.hoverTileId = hit.tile_id;
      if (state.lastJobData) drawTileCanvas(state.lastJobData);
    }
  } else if (state.hoverTileId !== null) {
    state.hoverTileId = null;
    $('tileHoverReadout').textContent = '';
    if (state.lastJobData) drawTileCanvas(state.lastJobData);
  }
});

$('tileCanvas').addEventListener('mouseleave', () => {
  state.hoverTileId = null;
  $('tileHoverReadout').textContent = '';
  if (state.lastJobData) drawTileCanvas(state.lastJobData);
});

$('tileCanvas').addEventListener('click', (e) => {
  const hit = findTileAtPointer(e);
  if (hit && state.lastJobData) {
    $('tileHistory').open = true;
    $('tileSelect').value = String(hit.tile_id);
    state.selectedTileId = hit.tile_id;
    drawTileCanvas(state.lastJobData);
    loadTileHistory(state.lastJobData.job_id, hit.tile_id);
  }
});

function renderTileHistory(h) {
  $('tileHistTitle').textContent = t('tileHistTitleFmt', h);
  const b = $('tileHistBadge');
  b.classList.toggle('hidden', h.retry_count === 0);
  b.className = `badge ${h.retry_count > 0 ? 'badge-retry' : (h.status === 'COMPLETED' ? 'badge-ok' : 'badge-high')}`;
  b.classList.toggle('hidden', h.retry_count === 0);
  b.textContent = recoveredLabel(h);

  let html = `<div class="tbl-scroll"><table class="tbl"><thead><tr>
    <th>${t('thAttempt')}</th><th>${t('thWorkerPid')}</th><th>${t('thSlot')}</th>
    <th>${t('thDispatchTime')}</th><th>${t('thEndTime')}</th><th>${t('thDuration')}</th>
    <th>${t('thStatus')}</th>
  </tr></thead><tbody>`;
  (h.attempts || []).forEach(a => {
    const stCls = a.status === 'SUCCEEDED' ? 'badge-ok' : (a.status.startsWith('FAILED') ? 'badge-warn' : 'badge-high');
    html += `<tr>
      <td class="mono">#${a.attempt_id}</td>
      <td><code>${a.worker_pid}</code></td>
      <td class="mono">#${a.worker_slot}</td>
      <td class="mono">${fmtTime(a.dispatch_time_ms)}</td>
      <td class="mono">${a.end_time_ms ? fmtTime(a.end_time_ms) : t('runningText')}</td>
      <td class="mono">${a.duration_ms} ms</td>
      <td><span class="badge ${stCls}">${statusLabel(a.status)}</span></td>
    </tr>`;
  });
  html += `</tbody></table></div>`;
  if ((h.events || []).length > 0) {
    html += `<details class="event-details mt-sm"><summary>${t('tileEventsHeading')}</summary><pre class="code-box mt-xs">` +
      h.events.map(ev => `[${fmtTime(ev.timestamp_ms)}] #${ev.seq} ${ev.type} (PID=${ev.worker_pid}, att=${ev.attempt_id}): ${ev.detail}`).join('\n') +
      `</pre></details>`;
  }
  $('tileHistBody').innerHTML = html;
}

async function loadTileHistory(jobId, tileId) {
  try {
    const h = await api(`/api/jobs/${jobId}/tiles/${tileId}/history`);
    state.lastTileHistory = h;
    renderTileHistory(h);
  } catch (e) {
    $('tileHistBody').textContent = e.message;
  }
}

// --- Admin Scheduler & Timeline ---
document.querySelectorAll('.ev-filter-btn').forEach(btn => {
  btn.addEventListener('click', () => {
    document.querySelectorAll('.ev-filter-btn').forEach(b => b.classList.remove('active'));
    btn.classList.add('active');
    state.eventFilter = btn.dataset.filter;
    if (state.lastOverview) renderEventsTable(state.lastOverview.events || []);
  });
});

function renderEventsTable(events) {
  const et = $('eventsTbody');
  const filtered = (events || []).filter(ev => {
    if (state.eventFilter === 'fault') {
      return ev.type.includes('EXIT') || ev.type.includes('KILL') || ev.type.includes('REQUEUE') || ev.type.includes('SPAWN') || ev.type.includes('RESUME');
    }
    if (state.eventFilter === 'dispatch') {
      return ev.type.includes('DISPATCH') || ev.type.includes('COMMIT') || ev.type.includes('JOB_');
    }
    return true;
  });
  et.innerHTML = filtered.slice(0, 60).map(ev => {
    const cls = (ev.type.includes('EXIT') || ev.type.includes('KILL')) ? 'badge-warn'
      : (ev.type.includes('REQUEUE') ? 'badge-high' : (ev.type.includes('COMMIT') || ev.type.includes('COMPLETED') ? 'badge-ok' : ''));
    return `
      <tr>
        <td class="mono">${ev.seq}</td>
        <td class="mono">${fmtTime(ev.timestamp_ms)}</td>
        <td><span class="badge ${cls}">${ev.type}</span></td>
        <td class="mono">${ev.job_id || '-'}</td>
        <td class="mono">${ev.tile_id}</td>
        <td class="mono">${ev.attempt_id || '-'}</td>
        <td><code>${ev.worker_pid || '-'}</code></td>
        <td>${ev.detail}</td>
      </tr>
    `;
  }).join('');
}

function renderAdminOverview(ov) {
  $('schedNowBadge').textContent = t('schedNowFmt', ov.policy, ov.demo_delay_ms);
  if (document.activeElement !== $('policySelect')) $('policySelect').value = ov.policy;
  if (document.activeElement !== $('globalDelayInput')) $('globalDelayInput').value = ov.demo_delay_ms;

  const wt = $('workersTbody');
  wt.innerHTML = '';
  (ov.workers || []).forEach(w => {
    const tr = document.createElement('tr');
    tr.innerHTML = `
      <td class="mono">#${w.slot_id}</td>
      <td><code>${w.pid}</code></td>
      <td><span class="badge ${w.busy ? 'badge-high' : 'badge-ok'}">${state.lang === 'zh' ? (w.busy ? '运行' : '空闲') : (w.busy ? 'Busy' : 'Idle')}</span></td>
      <td class="mono">${w.busy ? `Job #${w.current_job_id} · T${w.current_tile_id} (att #${w.current_attempt_id})` : '-'}</td>
      <td class="mono">${w.completed_count}</td>
      <td><button type="button" class="btn btn-danger btn-sm kill-btn" data-pid="${w.pid}" ${w.busy ? "" : "disabled"}>${t('killBtn')}</button></td>
    `;
    wt.appendChild(tr);
  });
  wt.querySelectorAll('.kill-btn').forEach(btn => {
    btn.addEventListener('click', async () => {
      const pid = btn.dataset.pid;
      if (!window.confirm(t('confirmKill'))) return;
      try {
        await api(`/api/admin/workers/${pid}/kill`, { method: 'POST' });
        showToast(t('toastKill', pid), 'warn');
        refreshAdminOverview();
        refreshJobs();
      } catch (e) {
        showToast(e.message, 'err');
      }
    });
  });

  const hq = ov.high_queue || [], nq = ov.normal_queue || [];
  $('hqCount').textContent = hq.length;
  $('nqCount').textContent = nq.length;
  $('highQueueList').innerHTML = hq.length
    ? hq.slice(0, 48).map(q => {
        const job = (ov.jobs || []).find(job => job.job_id === q.job_id);
        const promoted = job && job.priority === 'normal';
        const label = state.lang === 'zh' ? '老化提升' : 'Aged promotion';
        const detail = state.lang === 'zh'
          ? '原始优先级为普通，当前位于高优先级队列'
          : 'Original priority is normal. Current queue is high.';
        return `<span style="color:${jobColor(q.job_id, job ? job.priority : 'high')}" class="q-chip${promoted ? ' q-chip-aged' : ''}"${promoted ? ` title="${detail}"` : ''}>J#${q.job_id}·T${q.tile_id}${promoted ? ` <span class="aged-label">${label}</span>` : ''}</span>`;
      }).join('')
    : `<span class="muted small">${t('queueEmpty')}</span>`;
  $('normalQueueList').innerHTML = nq.length
    ? nq.slice(0, 48).map(q => `<span style="color:${jobColor(q.job_id, 'normal')}" class="q-chip">J#${q.job_id}·T${q.tile_id}</span>`).join('')
    : `<span class="muted small">${t('queueEmpty')}</span>`;

  drawTimeline(ov.timeline || [], ov.workers || [], ov.now_ms);
  renderEventsTable(ov.events || []);
}

async function refreshAdminOverview() {
  if (!state.token || !state.user || state.user.role !== 'admin') return;
  try {
    const ov = await api('/api/admin/overview');
    state.lastOverview = ov;
    renderAdminOverview(ov);
  } catch {}
}

function setupHiDpiCanvas(canvas, cssW, cssH) {
  const dpr = Math.min(2, window.devicePixelRatio || 1);
  canvas.width = Math.round(cssW * dpr);
  canvas.height = Math.round(cssH * dpr);
  canvas.style.width = `${cssW}px`;
  canvas.style.height = `${cssH}px`;
  const ctx = canvas.getContext('2d');
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  return { ctx, w: cssW, h: cssH };
}

let timelineRegions = [];
let timelinePointer = null;

function showTimelineDetail() {
  const tooltip = $('timelineTooltip');
  const canvas = $('timelineCanvas');
  tooltip.hidden = true;
  if (!timelinePointer || !canvas.getClientRects().length) return;
  const rect = canvas.getBoundingClientRect();
  const x = (timelinePointer.x - rect.left) * parseFloat(canvas.style.width) / rect.width;
  const y = (timelinePointer.y - rect.top) * parseFloat(canvas.style.height) / rect.height;
  const hit = [...timelineRegions].reverse().find(region =>
    x >= region.x && x <= region.x + region.width &&
    y >= region.y && y <= region.y + region.height);
  if (!hit) return;
  const slice = hit.slice;
  const zh = state.lang === 'zh';
  const time = value => new Date(value).toLocaleTimeString(zh ? 'zh-CN' : 'en-US', {
    hour12: false, fractionalSecondDigits: 3
  });
  const finished = slice.end_ms > 0;
  const priority = slice.priority === 'high' ? (zh ? '高' : 'High') : (zh ? '普通' : 'Normal');
  tooltip.textContent = [
    `Job #${slice.job_id} · Tile #${slice.tile_id}`,
    `PID ${slice.worker_pid} · ${zh ? '执行尝试' : 'Attempt'} #${slice.attempt_id}`,
    `${zh ? '原始优先级' : 'Original priority'}  ${priority}`,
    `${zh ? '开始' : 'Start'}  ${time(slice.start_ms)}`,
    `${zh ? '结束' : 'End'}  ${finished ? time(slice.end_ms) : (zh ? '运行中' : 'Running')}`,
    `${zh ? '耗时' : 'Duration'}  ${Math.max(0, (finished ? slice.end_ms : hit.nowMs) - slice.start_ms)} ms`,
    `${zh ? '状态' : 'Status'}  ${slice.status}`
  ].join('\n');
  tooltip.hidden = false;
  tooltip.style.left = `${Math.max(8, Math.min(timelinePointer.x + 14, window.innerWidth - tooltip.offsetWidth - 8))}px`;
  tooltip.style.top = `${Math.max(8, Math.min(timelinePointer.y + 14, window.innerHeight - tooltip.offsetHeight - 8))}px`;
}

$('timelineCanvas').addEventListener('pointermove', event => {
  timelinePointer = { x: event.clientX, y: event.clientY };
  showTimelineDetail();
});
$('timelineCanvas').addEventListener('pointerleave', () => {
  timelinePointer = null;
  $('timelineTooltip').hidden = true;
});
window.addEventListener('scroll', () => {
  timelinePointer = null;
  $('timelineTooltip').hidden = true;
}, true);

function drawTimeline(slices, workers, nowMs) {
  const c = $('timelineCanvas');
  const cssW = Math.max(640, (c.parentElement ? c.parentElement.clientWidth - 26 : 1140));
  const slots = Math.max(4, workers.length);
  const cssH = 44 + slots * 44;
  const { ctx, w, h } = setupHiDpiCanvas(c, cssW, cssH);

  ctx.fillStyle = '#080b11';
  ctx.fillRect(0, 0, w, h);

  const padL = 112, padT = 18, padR = 20, padB = 26;
  const plotW = w - padL - padR;
  const rowH = (h - padT - padB) / slots;

  let minT = nowMs - 15000;
  if (slices.length > 0) minT = Math.max(slices[0].start_ms, nowMs - 20000);
  const span = Math.max(1000, nowMs - minT);

  // Time grid lines
  ctx.strokeStyle = '#1b2436';
  ctx.lineWidth = 1;
  ctx.fillStyle = '#8891a1';
  ctx.font = '11px monospace';
  for (let i = 0; i <= 4; i++) {
    const gx = padL + (i / 4) * plotW;
    ctx.beginPath(); ctx.moveTo(gx, padT); ctx.lineTo(gx, h - padB); ctx.stroke();
    const secAgo = ((1 - i / 4) * (span / 1000)).toFixed(1);
    const lbl = i === 4 ? 'now' : `-${secAgo}s`;
    ctx.fillText(lbl, gx - (i === 4 ? 22 : 14), h - 8);
  }

  for (let s = 0; s < slots; s++) {
    const y = padT + s * rowH;
    ctx.fillStyle = s % 2 === 0 ? 'rgba(19, 24, 36, 0.8)' : 'rgba(24, 32, 48, 0.55)';
    ctx.fillRect(padL, y + 2, plotW, rowH - 6);
    const wk = workers.find(x => x.slot_id === s);
    ctx.fillStyle = '#e9edf3';
    ctx.font = '600 11.5px monospace';
    ctx.fillText(`Slot #${s}`, 10, y + rowH / 2 - 1);
    ctx.fillStyle = '#8891a1';
    ctx.font = '11px monospace';
    ctx.fillText(`PID ${wk ? wk.pid : '-'}`, 10, y + rowH / 2 + 13);
  }

  timelineRegions = [];
  slices.forEach(sl => {
    const endT = sl.end_ms > 0 ? sl.end_ms : nowMs;
    if (endT < minT) return;
    const x0 = padL + Math.max(0, (sl.start_ms - minT) / span) * plotW;
    const x1 = padL + Math.min(1, (endT - minT) / span) * plotW;
    const bw = Math.max(4, x1 - x0);
    const y = padT + sl.worker_slot * rowH + 6;
    const bh = Math.max(16, rowH - 14);

    if (sl.status === 'CANCELLED') ctx.fillStyle = '#8891a1';
    else if (sl.status === 'FAILED') ctx.fillStyle = '#ef4444';
    else ctx.fillStyle = jobColor(sl.job_id, sl.priority, sl.recovery_generation || 0);

    ctx.fillRect(x0, y, bw, bh);
    timelineRegions.push({ x: x0, y, width: bw, height: bh, slice: sl, nowMs });
    if (bw > 36) {
      ctx.fillStyle = sl.status === 'FAILED' ? '#ffffff' : '#0a0d14';
      ctx.font = 'bold 10.5px monospace';
      ctx.fillText(`J${sl.job_id}:T${sl.tile_id}${sl.recovery_generation ? " R" + sl.recovery_generation : ""}`, x0 + 4, y + bh / 2 + 3.5);
    }
  });
  showTimelineDetail();
}

$('applyPolicyBtn').addEventListener('click', async () => {
  const pol = $('policySelect').value;
  await api('/api/admin/policy', { method: 'POST', body: { policy: pol } });
  showToast(t('toastPolicy', pol), 'ok');
  refreshAdminOverview();
});

$('applyDelayBtn').addEventListener('click', async () => {
  const d = parseInt($('globalDelayInput').value || '0', 10);
  await api('/api/admin/demo_delay', { method: 'POST', body: { demo_delay_ms: d } });
  showToast(t('toastDelay', d), 'ok');
  refreshAdminOverview();
});

// --- Tab 3: OSFS & Extensions ---
function renderOsfsStats(fi) {
  $('fsStatsGrid').innerHTML = `
    <div class="stat-box"><div class="k">${t('statBlockSize')}</div><div class="v">${fi.block_size} B</div></div>
    <div class="stat-box"><div class="k">${t('statFreeBlocks')}</div><div class="v">${fi.free_blocks} / ${fi.total_blocks}</div></div>
    <div class="stat-box"><div class="k">${t('statFreeInodes')}</div><div class="v">${fi.free_inodes} / ${fi.total_inodes}</div></div>
    <div class="stat-box"><div class="k">${t('statHitRate')}</div><div class="v">${(fi.cache.hit_rate * 100).toFixed(1)}%</div></div>
  `;
}

function renderOsfsList(entries) {
  const tb = $('fsListTbody');
  tb.innerHTML = '';
  (entries || []).forEach(e => {
    const tr = document.createElement('tr');
    const icon = e.type === 'dir' ? '▸ ' : '  ';
    tr.innerHTML = `
      <td class="mono"><button type="button" class="fs-entry">${icon}${escapeHtml(e.name)}</button></td>
      <td class="mono">${e.inode_id}</td>
      <td><span class="badge ${e.type === 'dir' ? 'badge-normal' : ''}">${e.type}</span></td>
      <td class="mono">${e.size}</td>
      <td class="mono">${e.blocks_used}</td>
    `;
    tr.querySelector('.fs-entry').addEventListener('click', async () => {
      if (e.name === '.') return;
      if (e.name === '..') {
        const parts = state.fsPath.split('/').filter(Boolean);
        parts.pop();
        state.fsPath = '/' + parts.join('/');
        refreshOsfs();
        return;
      }
      const next = (state.fsPath === '/' ? '' : state.fsPath) + '/' + e.name;
      if (e.type === 'dir') {
        state.fsPath = next;
        refreshOsfs();
      } else {
        const cat = await api(`/api/fs/cat?path=${encodeURIComponent(next)}`);
        $('fsCatPreview').textContent = `[${cat.path}] (${cat.size} bytes)\n` + cat.content;
      }
    });
    tb.appendChild(tr);
  });
}

async function refreshOsfs() {
  if (!state.token || !state.user || state.user.role !== 'admin') return;
  try {
    const fi = await api('/api/fs/info');
    state.lastOsfsInfo = fi;
    renderOsfsStats(fi);
    const ls = await api(`/api/fs/ls?path=${encodeURIComponent(state.fsPath)}`);
    state.lastOsfsEntries = ls.entries || [];
    $('fsPathInput').value = state.fsPath;
    renderOsfsList(state.lastOsfsEntries);
  } catch {}
}

$('refreshFsBtn').addEventListener('click', refreshOsfs);
$('fsGoBtn').addEventListener('click', () => { state.fsPath = $('fsPathInput').value || '/'; refreshOsfs(); });
$('fsUpBtn').addEventListener('click', () => {
  const parts = state.fsPath.split('/').filter(Boolean);
  parts.pop();
  state.fsPath = '/' + parts.join('/');
  refreshOsfs();
});

$('applyCacheCapBtn').addEventListener('click', async () => {
  const cap = parseInt($('cacheCapInput').value || '256', 10);
  await api('/api/admin/cache/capacity', { method: 'POST', body: { capacity: cap } });
  showToast(t('toastCacheCap', cap), 'ok');
  refreshOsfs();
});

function drawEmptyChart(canvas, msg) {
  if (!canvas) return;
  const { ctx, w, h } = setupHiDpiCanvas(canvas, 540, 200);
  ctx.fillStyle = '#080b11';
  ctx.fillRect(0, 0, w, h);
  ctx.strokeStyle = '#1b2436';
  ctx.strokeRect(0.5, 0.5, w - 1, h - 1);
  ctx.fillStyle = '#8891a1';
  ctx.font = '12px sans-serif';
  ctx.textAlign = 'center';
  ctx.fillText(msg, w / 2, h / 2 + 4);
  ctx.textAlign = 'left';
}

function renderCacheBench(res) {
  const pts = res.points || [];
  const { ctx, w, h } = setupHiDpiCanvas($('cacheBenchCanvas'), 540, 200);
  ctx.fillStyle = '#080b11';
  ctx.fillRect(0, 0, w, h);

  const padL = 52, padB = 34, padT = 28, padR = 28;
  const W = w - padL - padR, H = h - padT - padB;

  ctx.strokeStyle = '#1b2436';
  ctx.fillStyle = '#8891a1';
  ctx.font = '10.5px monospace';
  [0, 0.25, 0.5, 0.75, 1].forEach(frac => {
    const gy = padT + (1 - frac) * H;
    ctx.beginPath(); ctx.moveTo(padL, gy); ctx.lineTo(padL + W, gy); ctx.stroke();
    ctx.fillText(`${Math.round(frac * 100)}%`, 8, gy + 3.5);
  });

  ctx.strokeStyle = '#334361';
  ctx.beginPath(); ctx.moveTo(padL, padT); ctx.lineTo(padL, padT + H); ctx.lineTo(padL + W, padT + H); ctx.stroke();

  ctx.strokeStyle = '#5ab9fc';
  ctx.lineWidth = 2.5;
  ctx.beginPath();
  pts.forEach((p, idx) => {
    const x = padL + (idx / Math.max(1, pts.length - 1)) * W;
    const y = padT + (1 - p.hit_rate) * H;
    if (idx === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
  });
  ctx.stroke();

  pts.forEach((p, idx) => {
    const x = padL + (idx / Math.max(1, pts.length - 1)) * W;
    const y = padT + (1 - p.hit_rate) * H;
    ctx.fillStyle = '#5ab9fc';
    ctx.beginPath(); ctx.arc(x, y, 4, 0, Math.PI * 2); ctx.fill();
    ctx.fillStyle = '#e9edf3';
    ctx.font = '10.5px monospace';
    ctx.textAlign = 'center';
    ctx.fillText(String(p.capacity_blocks), x, padT + H + 15);
    ctx.fillText(`${(p.hit_rate * 100).toFixed(0)}%`, x, y - 8);
  });
  ctx.textAlign = 'left';

  $('cacheBenchTable').innerHTML = `<div class="muted small mono">${t('cacheTraceLen', res.trace_length)}</div>` +
    `<div class="tbl-scroll"><table class="tbl mt-xs"><thead><tr><th>${t('thCapBlocks')}</th><th>Hits</th><th>Misses</th><th>Evictions</th><th>${t('thHitRate')}</th></tr></thead><tbody>` +
    pts.map(p => `<tr><td class="mono">${p.capacity_blocks}</td><td class="mono">${p.hits}</td><td class="mono">${p.misses}</td><td class="mono">${p.evictions}</td><td class="mono"><strong>${(p.hit_rate * 100).toFixed(2)}%</strong></td></tr>`).join('') +
    `</tbody></table></div>`;
}

$('runCacheBenchBtn').addEventListener('click', async () => {
  const res = await api('/api/admin/cache/benchmark', { method: 'POST' });
  state.lastCacheBench = res;
  renderCacheBench(res);
});

function renderBackups(backups) {
  const tb = $('backupsTbody');
  tb.innerHTML = (backups || []).map(b => `
    <tr>
      <td><code>${b.name}</code></td>
      <td class="mono">${Math.round(b.size_bytes / 1024)} KB</td>
      <td><button type="button" class="btn btn-ghost btn-sm restore-btn" data-name="${b.name}">${t('restoreBtn')}</button></td>
    </tr>
  `).join('') || `<tr><td colspan="3" class="muted">${t('noBackups')}</td></tr>`;

  tb.querySelectorAll('.restore-btn').forEach(btn => {
    btn.addEventListener('click', async () => {
      if (!window.confirm(t('confirmRestore'))) return;
      $('backupStatus').className = 'status-msg small mt-xs';
      $('backupStatus').textContent = t('backupRestoring');
      try {
        const r = await api('/api/admin/fs/restore', { method: 'POST', body: { name: btn.dataset.name } });
        const msg = t('backupRestored', r.restored);
        $('backupStatus').className = 'status-msg ok small mt-xs';
        $('backupStatus').textContent = msg;
            refreshJobs(); refreshOsfs();
      } catch (e) {
        $('backupStatus').className = 'status-msg err small mt-xs';
        $('backupStatus').textContent = e.message;
      }
    });
  });
}

async function refreshBackups() {
  if (!state.token || !state.user || state.user.role !== 'admin') return;
  try {
    const res = await api('/api/admin/fs/backups');
    state.lastBackups = res.backups || [];
    renderBackups(state.lastBackups);
  } catch {}
}

$('createBackupBtn').addEventListener('click', async () => {
  $('backupStatus').className = 'status-msg small mt-xs';
  $('backupStatus').textContent = t('backupCreating');
  try {
    const r = await api('/api/admin/fs/backup', { method: 'POST' });
    const msg = t('backupCreated', r.name, r.crc32);
    $('backupStatus').className = 'status-msg ok small mt-xs';
    $('backupStatus').textContent = msg;
    refreshBackups();
  } catch (e) {
    $('backupStatus').className = 'status-msg err small mt-xs';
    $('backupStatus').textContent = e.message;
  }
});

function renderPolicyBench(res) {
  const rows = res.results || [];
  const { ctx, w, h } = setupHiDpiCanvas($('policyBenchCanvas'), 540, 200);
  ctx.fillStyle = '#080b11';
  ctx.fillRect(0, 0, w, h);

  const maxV = Math.max(10, ...rows.map(r => Math.max(r.high_avg_wait_ms, r.normal_avg_wait_ms)));
  const padL = 48, padB = 34, padT = 26, padR = 20;
  const W = w - padL - padR, H = h - padT - padB;
  const grpW = W / Math.max(1, rows.length);

  ctx.strokeStyle = '#1b2436';
  ctx.fillStyle = '#8891a1';
  ctx.font = '10px monospace';
  [0, 0.5, 1].forEach(frac => {
    const gy = padT + (1 - frac) * H;
    ctx.beginPath(); ctx.moveTo(padL, gy); ctx.lineTo(padL + W, gy); ctx.stroke();
    ctx.fillText(`${Math.round(frac * maxV)}ms`, 4, gy + 3.5);
  });

  // Legend top-right
  ctx.fillStyle = '#f59e0b'; ctx.fillRect(w - 205, 8, 9, 9);
  ctx.fillStyle = '#e9edf3'; ctx.font = '10.5px sans-serif'; ctx.fillText(t('chartLegendHighWait'), w - 192, 16);
  ctx.fillStyle = '#38bdf8'; ctx.fillRect(w - 102, 8, 9, 9);
  ctx.fillStyle = '#e9edf3'; ctx.fillText(t('chartLegendNormWait'), w - 89, 16);

  rows.forEach((r, i) => {
    const cx = padL + i * grpW + grpW / 2;
    const bw = 22;
    const gx = cx - bw - 3;
    const hh = (r.high_avg_wait_ms / maxV) * H;
    const nh = (r.normal_avg_wait_ms / maxV) * H;

    ctx.fillStyle = '#f59e0b';
    ctx.fillRect(gx, padT + H - hh, bw, hh);
    ctx.fillStyle = '#38bdf8';
    ctx.fillRect(cx + 3, padT + H - nh, bw, nh);

    ctx.fillStyle = '#e9edf3';
    ctx.font = '10.5px monospace';
    ctx.textAlign = 'center';
    ctx.fillText(r.policy, cx, padT + H + 16);
    ctx.fillText(r.high_avg_wait_ms.toFixed(0), gx + bw / 2, padT + H - hh - 4);
    ctx.fillText(r.normal_avg_wait_ms.toFixed(0), cx + 3 + bw / 2, padT + H - nh - 4);
  });
  ctx.textAlign = 'left';

  $('policyBenchTable').innerHTML = `<p class="muted small">${t('experimentSummary')}</p><div class="tbl-scroll"><table class="tbl mt-xs"><thead><tr>
    <th>${t('thPolicy')}</th><th>${t('thHighWait')}</th><th>${t('thNormalWait')}</th>
    <th>${t('thHighTurn')}</th><th>${t('thNormalTurn')}</th><th>Makespan</th>
  </tr></thead><tbody>` +
    rows.map(r => `<tr>
      <td><strong>${r.policy}</strong></td>
      <td class="mono">${r.high_avg_wait_ms.toFixed(1)}</td>
      <td class="mono">${r.normal_avg_wait_ms.toFixed(1)}</td>
      <td class="mono">${r.high_avg_turnaround_ms.toFixed(1)}</td>
      <td class="mono">${r.normal_avg_turnaround_ms.toFixed(1)}</td>
      <td class="mono">${r.makespan_ms.toFixed(0)}</td>
    </tr>`).join('') + `</tbody></table></div>`;
}

$('runPolicyBenchBtn').addEventListener('click', async () => {
  const button = $('runPolicyBenchBtn');
  button.disabled = true;
  button.setAttribute('aria-busy', 'true');
  button.textContent = t('runningExperiment');
  $('policyBenchStatus').textContent = t('runningExperiment');
  try {
    const res = await api('/api/admin/scheduler/benchmark', { method: 'POST' });
    state.lastPolicyBench = res;
    renderPolicyBench(res);
    $('policyBenchStatus').textContent = '';
  } catch (error) {
    $('policyBenchStatus').textContent = error.message;
  } finally {
    button.disabled = false;
    button.removeAttribute('aria-busy');
    button.textContent = t('runPolicyBenchBtn');
  }
});

// Auto-poll live state
setInterval(() => {
  if (!state.token) return;
  if (!state.user) { enterApp(); return; }
  if (state.activeTab === 'workspace') refreshJobs();
  if (state.activeTab === 'scheduler') refreshAdminOverview();
  if (state.activeTab === 'osfs') { refreshOsfs(); refreshBackups(); }
}, 700);

applyLanguage(state.lang);
enterApp();

$('tileSelect').addEventListener('change', () => {
  if ($('tileSelect').value === '' || !state.lastJobData) return;
  state.selectedTileId = Number($('tileSelect').value);
  $('tileHistory').open = true;
  loadTileHistory(state.lastJobData.job_id, state.selectedTileId);
  drawTileCanvas(state.lastJobData);
});
$('cancelJobBtn').addEventListener('click', async () => {
  if (!state.selectedJobId || !window.confirm(t('cancelConfirm'))) return;
  const button = $('cancelJobBtn');
  button.disabled = true;
  try {
    await api(`/api/jobs/${state.selectedJobId}/cancel`, {method: 'POST'});
    showToast(t('cancelled'), 'ok');
    await refreshJobs();
    if (state.user.role === 'admin') await refreshAdminOverview();
  } catch (error) {
    showToast(error.message, 'err');
  } finally {
    button.disabled = false;
  }
});

window.addEventListener('pagehide', () => {
  sessionStorage.setItem('os_view', JSON.stringify({job: state.selectedJobId, tile: state.selectedTileId, tab: state.activeTab, scroll: window.scrollY, historyOpen: $('tileHistory').open}));
});
