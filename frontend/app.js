'use strict';

const $ = (id) => document.getElementById(id);
const els = {
  auth: $('auth-view'), workspace: $('workspace-view'), loginForm: $('login-form'), loginButton: $('login-button'), loginError: $('login-error'),
  logout: $('logout-button'), userName: $('user-name'), userAvatar: $('user-avatar'), userRole: $('user-role'),
  projectSelect: $('project-select'), newProject: $('new-project'), projectSettings: $('project-settings'), projectName: $('project-name'),
  projectDescription: $('project-description'), roleBadge: $('role-badge'), projectCreateDialog: $('project-create-dialog'),
  projectForm: $('project-form'), projectNameInput: $('project-name-input'), projectDescriptionInput: $('project-description-input'),
  projectError: $('project-error'), projectSubmit: $('project-submit'), projectSettingsDialog: $('project-settings-dialog'),
  settingsProjectName: $('settings-project-name'), memberList: $('member-list'), projectAgentList: $('project-agent-list'),
  showMemberForm: $('show-member-form'), memberForm: $('member-form'), memberUserId: $('member-user-id'), memberRole: $('member-role'),
  ownedAgentSelect: $('owned-agent-select'), addAgentControls: $('add-agent-controls'), addOwnedAgent: $('add-owned-agent'),
  settingsError: $('settings-error'), agentSelect: $('agent-select'), newAgent: $('new-agent'), newConversation: $('new-conversation'),
  conversationList: $('conversation-list'), conversationCount: $('conversation-count'), conversationTitle: $('conversation-title'),
  conversationSubtitle: $('conversation-subtitle'), runState: $('run-state'), runStateText: $('run-state-text'), messages: $('messages'),
  emptyState: $('empty-state'), emptyAction: $('empty-action'), messageForm: $('message-form'), messageInput: $('message-input'),
  sendButton: $('send-button'), cancelButton: $('cancel-button'), inlineError: $('inline-error'), inlineErrorText: $('inline-error-text'),
  retryButton: $('retry-button'), composerHint: $('composer-hint'), readonlyNote: $('readonly-note'), agentDialog: $('agent-dialog'),
  agentForm: $('agent-form'), agentName: $('agent-name'), agentPrompt: $('agent-prompt'), agentError: $('agent-error'),
  agentSubmit: $('agent-submit'), archiveProject: $('archive-project'), auditSection: $('audit-section'),
  auditEvents: $('audit-events'), refreshAudit: $('refresh-audit'), newCapabilityGap: $('new-capability-gap'),
  capabilityGapForm: $('capability-gap-form'), capabilityGapList: $('capability-gap-list'),
  gapCapability: $('gap-capability'), gapDeliverable: $('gap-deliverable'), gapTimeframe: $('gap-timeframe'),
  gapPriority: $('gap-priority'), gapCriteria: $('gap-criteria'), cancelCapabilityGap: $('cancel-capability-gap'),
  toast: $('toast')
};

let state = {
  user: null, projects: [], project: null, role: null, members: [], projectAgents: [], ownedAgents: [],
  conversations: [], activeConversation: null, messages: [], targetAgentId: null, run: null, eventSource: null,
  conversationEventSource: null, conversationStreamOpen: false, conversationEventCursor: 0, conversationEventCursorTrusted: false, conversationEventResyncingId: null,
  lastRunId: null, lastRunOwnerId: null, terminalRuns: new Set(), retrying: false, sending: false,
  cancelling: false, retryVisible: false, pollTimer: null, messageLoadSeq: 0, toastTimer: null,
  capabilityGaps: [], capabilityGapError: '', capabilityGapLoadSeq: 0, projectLoadSeq: 0
};

function domainReducer(current, action) {
  switch (action.type) {
    case 'messages.snapshot':
      return {...current, messages: [...(action.items || [])]};
    case 'messages.merge': {
      const messages = [...current.messages];
      for (const message of action.items || []) {
        const index = messages.findIndex((item) => item.id === message.id);
        if (index >= 0) messages[index] = message; else messages.push(message);
      }
      messages.sort((a, b) => (Number(a.seq) || 0) - (Number(b.seq) || 0));
      return {...current, messages};
    }
    case 'messages.upsert': {
      if (!action.message?.id) return current;
      const messages = [...current.messages];
      const index = messages.findIndex((message) => message.id === action.message.id);
      if (index >= 0) messages[index] = action.message; else messages.push(action.message);
      return {...current, messages};
    }
    case 'conversations.snapshot':
      return {...current, conversations: [...(action.items || [])]};
    case 'conversation.upsert': {
      if (!action.conversation?.id) return current;
      const conversations = [...current.conversations];
      const index = conversations.findIndex((conversation) => conversation.id === action.conversation.id);
      if (index >= 0) conversations[index] = action.conversation; else conversations.unshift(action.conversation);
      return {...current, conversations};
    }
    case 'agents.snapshot':
      return {...current, projectAgents: [...(action.items || [])]};
    case 'targetAgent.set':
      return {...current, targetAgentId: action.agentId || null};
    case 'run.begin':
      return {...current, run: {...action.run, lastEventId: Number(action.run?.lastEventId) || 0, partial: action.run?.partial || ''}};
    case 'run.patch':
      return current.run ? {...current, run: {...current.run, ...(action.patch || {})}} : current;
    case 'run.clear':
      return {...current, run: null};
    case 'conversationCursor.set':
      return {...current, conversationEventCursor: Number(action.cursor) || 0,
        conversationEventCursorTrusted: action.trusted !== false};
    default:
      return current;
  }
}

function dispatch(action) {
  state = domainReducer(state, action);
  return state;
}

class ApiError extends Error {
  constructor(code, message, status, retryable = false) { super(message); this.code = code; this.status = status; this.retryable = retryable; }
}

function uuid() {
  if (crypto.randomUUID) return crypto.randomUUID();
  return 'xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx'.replace(/[xy]/g, (character) => {
    const random = Math.random() * 16 | 0;
    return (character === 'x' ? random : (random & 3 | 8)).toString(16);
  });
}

async function api(path, options = {}) {
  const requestId = options.requestId || `web-${uuid()}`;
  const headers = new Headers(options.headers || {});
  headers.set('X-Request-ID', requestId);
  if (options.body && !headers.has('Content-Type')) headers.set('Content-Type', 'application/json');
  let response;
  try { response = await fetch(path, {...options, headers, credentials: 'same-origin'}); }
  catch { throw new ApiError('NETWORK_ERROR', '无法连接服务，请检查网络后重试', 0, true); }
  if (response.status === 204) return null;
  let data = null;
  try { data = await response.json(); } catch {}
  if (!response.ok) throw new ApiError(data?.code || 'INTERNAL', data?.message || '请求失败，请稍后重试', response.status, Boolean(data?.retryable));
  return data;
}

function projectActive() { return state.project?.status === 'active'; }
function canWrite() { return projectActive() && (state.role === 'owner' || state.role === 'editor'); }
function canWriteRoom() { return canWrite() && state.activeConversation?.room_role !== 'viewer'; }
function canManage() { return projectActive() && state.role === 'owner'; }
function canCancelRun(run = state.run) { return canWriteRoom() && Boolean(run) && (state.role === 'owner' || run.ownerId === state.user?.id); }
function canRetryLast() { return canWriteRoom() && Boolean(state.lastRunId) && (state.role === 'owner' || state.lastRunOwnerId === state.user?.id); }
function activeRun() { return state.run && state.run.conversationId === state.activeConversation?.id ? state.run : null; }
function currentMember() { return state.members.find((member) => member.user_id === state.user?.id) || null; }

function showAuth() { $('candidate-dialog')?.close?.(); stopPolling(); closeRunStream(); closeConversationStream(); els.workspace.classList.add('hidden'); els.auth.classList.remove('hidden'); els.loginButton.disabled = false; setTimeout(() => $('username').focus(), 20); void refreshAccountBootstrap(); }
function showWorkspace() { els.auth.classList.add('hidden'); els.workspace.classList.remove('hidden'); }
function toast(message) { clearTimeout(state.toastTimer); els.toast.textContent = message; els.toast.classList.remove('hidden'); state.toastTimer = setTimeout(() => els.toast.classList.add('hidden'), 2600); }
function formatTime(value) { if (!value) return ''; const date = new Date(value); if (Number.isNaN(date.getTime())) return ''; return new Intl.DateTimeFormat('zh-CN', {hour: '2-digit', minute: '2-digit'}).format(date); }
function setRunState(kind, text) { els.runState.className = `run-state ${kind || ''}`.trim(); els.runStateText.textContent = text; }
function setError(message, retryable = false) { els.inlineErrorText.textContent = message || ''; els.inlineError.classList.toggle('hidden', !message); state.retryVisible = Boolean(message && retryable && canRetryLast()); applyPermissions(); }
function clearError() { els.inlineErrorText.textContent = ''; els.inlineError.classList.add('hidden'); state.retryVisible = false; applyPermissions(); }

function applyPermissions() {
  const hasProject = Boolean(state.project);
  const hasConversation = Boolean(state.activeConversation);
  const hasAgents = state.projectAgents.length > 0;
  const viewer = hasProject && (state.role === 'viewer' || state.activeConversation?.room_role === 'viewer');
  const archived = hasProject && !projectActive();
  const locked = Boolean(state.run) || state.sending || state.cancelling;
  els.projectSelect.disabled = state.projects.length === 0;
  els.projectSettings.disabled = !hasProject;
  els.newConversation.disabled = !canWrite() || !hasAgents || locked;
  els.agentSelect.disabled = !hasProject || !hasAgents || archived;
  els.messageInput.disabled = !canWriteRoom() || !hasConversation || state.sending;
  els.sendButton.disabled = els.messageInput.disabled;
  if ($('mention-agent-button')) $('mention-agent-button').disabled = els.sendButton.disabled || !state.targetAgentId;
  if ($('start-run-button')) $('start-run-button').disabled = els.sendButton.disabled || locked || !state.targetAgentId;
  els.cancelButton.classList.toggle('hidden', !canCancelRun());
  els.cancelButton.disabled = state.cancelling;
  els.retryButton.classList.toggle('hidden', !state.retryVisible);
  els.retryButton.disabled = state.retrying;
  els.readonlyNote.classList.toggle('hidden', !viewer && !archived);
  els.readonlyNote.textContent = archived ? 'Project 已归档，当前为只读历史。' : '当前为 viewer，只读查看共享消息与 SSE 运行状态。';
  $('save-intake').classList.toggle('hidden', !canManage());
  els.showMemberForm.classList.toggle('hidden', !canManage());
  els.addAgentControls.classList.toggle('hidden', !canWrite());
  els.auditSection.classList.toggle('hidden', !hasProject || state.role !== 'owner');
  els.archiveProject.hidden = !hasProject || state.role !== 'owner';
  els.archiveProject.disabled = !projectActive();
  els.newCapabilityGap.disabled = !canManage();
  els.archiveProject.textContent = archived ? 'Project 已归档' : '归档 Project';
  els.messageInput.placeholder = archived ? 'Project 已归档，只读查看历史' : viewer ? '当前为 viewer，只读查看共享会话' : '输入消息，用 @ 点名 Agent';
  if (archived) els.composerHint.textContent = 'Project 已归档 · 只读历史';
  else if (viewer) els.composerHint.textContent = 'viewer 只读 · SSE 实时查看';
  else if (state.role) els.composerHint.textContent = 'Enter 发送 · Shift + Enter 换行';
}
function setSending(busy) { state.sending = Boolean(busy); applyPermissions(); }

async function login(event) {
  event.preventDefault(); els.loginError.textContent = ''; els.loginButton.disabled = true;
  try {
    await api('/api/v1/auth/login', {method: 'POST', body: JSON.stringify({username: $('username').value.trim(), password: $('password').value})});
    await bootstrap();
  } catch (error) { els.loginError.textContent = error.code === 'AUTH_INVALID' ? '用户名或密码错误' : error.message; }
  finally { els.loginButton.disabled = false; }
}
async function refreshAccountBootstrap() {
  const button = $('show-account-bootstrap');
  if (!button) return;
  button.classList.add('hidden');
  try {
    const {available} = await api('/api/v1/auth/bootstrap');
    button.classList.toggle('hidden', !available);
  } catch { /* Existing login stays usable if bootstrap status is unavailable. */ }
}
function showAccountSetup(mode) {
  const form = $('account-setup-form');
  form.reset(); form.dataset.mode = mode;
  const setup = mode === 'bootstrap';
  $('account-setup-title').textContent = setup ? '初始化工作台' : '凭账号邀请码开户';
  $('account-setup-code-label').textContent = setup ? '运维初始化密钥' : '账号邀请码';
  $('account-setup-project').classList.toggle('hidden', !setup);
  form.elements.project_name.disabled = !setup;
  form.elements.project_name.required = setup;
  $('account-setup-error').textContent = '';
  $('account-setup-dialog').showModal();
}
async function submitAccountSetup(event) {
  event.preventDefault();
  const form = event.currentTarget;
  const button = form.querySelector('[type="submit"]');
  const errorText = $('account-setup-error');
  const request = Object.fromEntries(new FormData(form));
  if (!request.display_name.trim()) delete request.display_name;
  button.disabled = true; errorText.textContent = '';
  try {
    const suffix = form.dataset.mode === 'bootstrap' ? 'bootstrap' : 'account-invitations/redeem';
    const {project_id: projectId} = await api(`/api/v1/auth/${suffix}`, {method: 'POST', body: JSON.stringify(request)});
    localStorage.setItem('workspace.projectId', projectId);
    $('account-setup-dialog').close();
    await bootstrap();
  } catch (error) {
    if ($('account-setup-dialog').open) errorText.textContent = error.message;
    else els.loginError.textContent = error.message;
  } finally { button.disabled = false; }
}
async function logout() {
  try { await api('/api/v1/auth/logout', {method: 'POST'}); } catch {}
  stopPolling(); closeRunStream(); closeConversationStream(); localStorage.removeItem('workspace.activeRun'); localStorage.removeItem('workspace.projectId');
  state.user = null; state.projects = []; state.project = null; state.role = null; state.members = []; dispatch({type:'agents.snapshot', items:[]});
  state.ownedAgents = []; dispatch({type:'conversations.snapshot', items:[]}); dispatch({type:'messages.snapshot', items:[]}); state.activeConversation = null; dispatch({type:'run.clear'});
  dispatch({type:'conversationCursor.set', cursor:0, trusted:false}); state.conversationEventResyncingId = null; state.lastRunId = null; state.lastRunOwnerId = null; showAuth();
}
async function bootstrap() {
  try {
    state.user = await api('/api/v1/me'); els.userName.textContent = state.user.display_name;
    els.userAvatar.textContent = (state.user.display_name || 'U').slice(0, 1).toUpperCase();
    showWorkspace(); await loadWorkspace(); await restoreActiveRun();
    const contact = sessionStorage.getItem('workspace.contact.' + state.user.id);
    if (contact && /^[0-9a-f-]{36}$/.test(contact)) showCandidateCenter(contact);
  } catch (error) { if (error.status === 401) { showAuth(); return; } throw error; }
}

async function loadWorkspace() {
  const [projectsResponse, agentsResponse] = await Promise.all([api('/api/v1/projects'), api('/api/v1/agents')]);
  state.projects = projectsResponse.items || []; state.ownedAgents = agentsResponse.items || []; renderProjectSelect();
  if (!state.projects.length) { resetProjectSelection(); updateEmptyState(); applyPermissions(); return; }
  const remembered = localStorage.getItem('workspace.projectId');
  const projectId = state.projects.some((project) => project.id === remembered) ? remembered : state.projects[0].id;
  await selectProject(projectId);
}
function renderProjectSelect() {
  els.projectSelect.replaceChildren();
  for (const project of state.projects) { const option = document.createElement('option'); option.value = project.id; option.textContent = project.name; els.projectSelect.append(option); }
  if (state.project) els.projectSelect.value = state.project.id;
}
function resetProjectSelection() {
  closeConversationStream();
  closeRunStream(); dispatch({type:'run.clear'});
  state.projectLoadSeq++;
  state.project = null; state.role = null; state.members = []; state.capabilityGaps = []; state.capabilityGapError = ''; dispatch({type:'agents.snapshot', items:[]}); dispatch({type:'conversations.snapshot', items:[]}); dispatch({type:'messages.snapshot', items:[]});
  state.activeConversation = null; dispatch({type:'targetAgent.set', agentId:null}); els.projectName.textContent = '未选择 Project';
  els.projectDescription.textContent = '创建或加入 Project 后开始协作'; els.roleBadge.textContent = '—'; els.roleBadge.className = 'role-badge';
  els.userRole.textContent = '未加入 Project'; renderConversations(); renderAgents(); renderMembers(); renderProjectAgents(); renderCapabilityGaps(); clearConversationView(); applyPermissions();
}
async function selectProject(projectId) {
  if (!projectId) return;
  $('candidate-dialog')?.close?.();
  const loadSeq = ++state.projectLoadSeq;
  closeConversationStream();
  closeRunStream(); dispatch({type:'run.clear'});
  const encoded = encodeURIComponent(projectId);
  const [project, members, agents, conversations] = await Promise.all([
    api(`/api/v1/projects/${encoded}`), api(`/api/v1/projects/${encoded}/members`),
    api(`/api/v1/projects/${encoded}/agents`), api(`/api/v1/projects/${encoded}/conversations`)
  ]);
  if (loadSeq !== state.projectLoadSeq) return;
  state.project = project; state.members = members.items || []; state.capabilityGaps = []; state.capabilityGapError = '';
  dispatch({type:'agents.snapshot', items:agents.items || []}); dispatch({type:'conversations.snapshot', items:conversations.items || []});
  state.role = currentMember()?.role || null; localStorage.setItem('workspace.projectId', project.id);
  renderProjectSelect(); renderProjectHeader(); renderMembers(); renderProjectAgents(); renderCapabilityGaps(); renderAgents(); renderConversations(); applyPermissions(); startPolling();
  void reloadCapabilityGaps(true);
  const rememberedConversation = localStorage.getItem(`workspace.conversation.${project.id}`);
  const conversation = state.conversations.find((item) => item.id === rememberedConversation) || state.conversations[0];
  if (conversation) await selectConversation(conversation.id); else clearConversationView();
}

function renderProjectHeader() {
  els.projectName.textContent = state.project?.name || '未选择 Project';
  els.projectDescription.textContent = state.project?.status === 'archived' ? 'Project 已归档 · 只读历史' : state.project?.description || 'Project 成员共享成员、Agent 与会话';
  els.roleBadge.textContent = state.role || '非成员'; els.roleBadge.className = `role-badge ${state.role || ''}`.trim();
  els.userRole.textContent = state.role ? `${state.role} · Project 成员` : '未加入 Project';
  els.settingsProjectName.textContent = state.project?.name || 'Project 详情';
}
function renderMembers() {
  els.memberList.replaceChildren();
  for (const member of state.members) {
    const row = document.createElement('div'); row.className = 'settings-row';
    const main = document.createElement('div'); main.className = 'settings-row-main';
    const name = document.createElement('strong'); name.textContent = member.display_name || member.username || member.user_id;
    const detail = document.createElement('small'); detail.textContent = `${member.role} · ${member.user_id}`; main.append(name, detail);
    const actions = document.createElement('div'); actions.className = 'settings-row-actions';
    if (canManage()) {
      const role = document.createElement('select'); role.setAttribute('aria-label', `修改 ${name.textContent} 的角色`);
      for (const value of ['owner', 'editor', 'viewer']) { const option = document.createElement('option'); option.value = value; option.textContent = value; option.selected = value === member.role; role.append(option); }
      role.addEventListener('change', () => updateMemberRole(member.user_id, role.value));
      const remove = document.createElement('button'); remove.type = 'button'; remove.className = 'text-button'; remove.textContent = '移除'; remove.addEventListener('click', () => removeMember(member.user_id));
      actions.append(role, remove);
    } else { const badge = document.createElement('span'); badge.className = `role-badge ${member.role}`; badge.textContent = member.role; actions.append(badge); }
    row.append(main, actions); els.memberList.append(row);
  }
}
function renderProjectAgents() {
  els.projectAgentList.replaceChildren();
  for (const item of state.projectAgents) {
    const row = document.createElement('div'); row.className = 'settings-row';
    const main = document.createElement('div'); main.className = 'settings-row-main';
    const name = document.createElement('strong'); name.textContent = item.agent?.name || item.agent_id;
    const detail = document.createElement('small'); detail.textContent = `${item.agent?.model_provider?.model_name || 'mock'} · ${item.agent_id}`; main.append(name, detail);
    const actions = document.createElement('div'); actions.className = 'settings-row-actions';
    if (canManage() || (canWrite() && item.added_by_user_id === state.user?.id)) {
      const remove = document.createElement('button'); remove.type = 'button'; remove.className = 'text-button'; remove.textContent = '移出 Project'; remove.addEventListener('click', () => removeProjectAgent(item.agent_id)); actions.append(remove);
    }
    row.append(main, actions); els.projectAgentList.append(row);
  }
  renderOwnedAgentOptions();
}
function capabilityGapControl(labelText, name, value, kind = 'input') {
  const label = document.createElement('label'); label.textContent = labelText;
  let control;
  if (kind === 'select') {
    control = document.createElement('select');
    for (const [optionValue, text] of [['low', '低'], ['medium', '中'], ['high', '高'], ['critical', '紧急']]) {
      const option = document.createElement('option'); option.value = optionValue; option.textContent = text;
      option.selected = optionValue === value; control.append(option);
    }
  } else control = document.createElement(kind);
  control.name = name; control.value = value || ''; control.disabled = !canManage();
  if (name === 'capability') control.maxLength = 200;
  if (name === 'related_deliverable') control.maxLength = 500;
  if (name === 'timeframe') control.maxLength = 200;
  if (name === 'acceptance_criteria') { control.maxLength = 4000; label.className = 'gap-wide'; }
  label.append(control); return label;
}
function capabilityGapPayload(form) {
  return {
    capability: form.querySelector('[name="capability"]').value.trim(),
    related_deliverable: form.querySelector('[name="related_deliverable"]').value.trim() || null,
    timeframe: form.querySelector('[name="timeframe"]').value.trim() || null,
    priority: form.querySelector('[name="priority"]').value,
    acceptance_criteria: form.querySelector('[name="acceptance_criteria"]').value.trim()
  };
}
function renderCapabilityGaps() {
  els.capabilityGapList.replaceChildren();
  if (state.capabilityGapError) {
    const error = document.createElement('p');
    error.className = 'form-error';
    error.setAttribute('role', 'alert');
    error.textContent = state.capabilityGapError;
    els.capabilityGapList.append(error);
    return;
  }
  if (!state.capabilityGaps.length) {
    const empty = document.createElement('div'); empty.className = 'gap-empty'; empty.textContent = '暂无能力缺口。owner 可以先人工补录一张草稿。';
    els.capabilityGapList.append(empty); return;
  }
  for (const gap of state.capabilityGaps) {
    const form = document.createElement('form'); form.className = 'gap-card';
    const head = document.createElement('div'); head.className = 'gap-card-head';
    const title = document.createElement('strong'); title.textContent = gap.capability;
    const status = document.createElement('small'); status.textContent = gap.state === 'confirmed'
      ? `已确认 V${gap.confirmed_version}` : `草稿 r${gap.draft_revision}${gap.confirmed_version ? ` · 最近确认 V${gap.confirmed_version}` : ''}`;
    head.append(title, status);
    form.append(head,
      capabilityGapControl('所缺能力', 'capability', gap.capability),
      capabilityGapControl('关联交付或任务', 'related_deliverable', gap.related_deliverable),
      capabilityGapControl('时间要求', 'timeframe', gap.timeframe),
      capabilityGapControl('优先级', 'priority', gap.priority, 'select'),
      capabilityGapControl('验收标准', 'acceptance_criteria', gap.acceptance_criteria, 'textarea'));
    const actions = document.createElement('div'); actions.className = 'gap-actions';
    const match = document.createElement('button'); match.type = 'button'; match.className = 'button ghost small'; match.textContent = '找协作者';
    match.disabled = !canManage() || gap.state !== 'confirmed'; match.addEventListener('click', () => selectGapForMatching(gap));
    const confirm = document.createElement('button'); confirm.type = 'button'; confirm.className = 'button ghost small'; confirm.textContent = gap.state === 'confirmed' ? '已确认' : '确认版本';
    confirm.disabled = !canManage() || gap.state === 'confirmed'; confirm.addEventListener('click', () => confirmCapabilityGap(gap));
    const save = document.createElement('button'); save.type = 'submit'; save.className = 'button primary small'; save.textContent = '保存草稿'; save.disabled = !canManage();
    actions.append(match, confirm, save); form.append(actions);
    form.addEventListener('submit', (event) => updateCapabilityGap(event, gap, form));
    els.capabilityGapList.append(form);
  }
}
function renderOwnedAgentOptions() {
  els.ownedAgentSelect.replaceChildren();
  const projectIds = new Set(state.projectAgents.map((item) => item.agent_id));
  const available = state.ownedAgents.filter((agent) => agent.status !== 'disabled' && !projectIds.has(agent.id));
  if (!available.length) {
    const option = document.createElement('option'); option.value = ''; option.textContent = '没有可加入的 Agent'; els.ownedAgentSelect.append(option);
    els.ownedAgentSelect.disabled = true; els.addOwnedAgent.disabled = true; return;
  }
  for (const agent of available) { const option = document.createElement('option'); option.value = agent.id; option.textContent = agent.name; els.ownedAgentSelect.append(option); }
  els.ownedAgentSelect.disabled = false; els.addOwnedAgent.disabled = false;
}
function renderAgents() {
  els.agentSelect.replaceChildren();
  for (const item of state.projectAgents) { const option = document.createElement('option'); option.value = item.agent_id; option.textContent = item.agent?.name || item.agent_id; els.agentSelect.append(option); }
  const remembered = state.project ? localStorage.getItem(`workspace.targetAgent.${state.project.id}`) : null;
  const valid = state.projectAgents.some((item) => item.agent_id === remembered);
  dispatch({type:'targetAgent.set', agentId: valid ? remembered : state.projectAgents[0]?.agent_id || null});
  if (state.targetAgentId) els.agentSelect.value = state.targetAgentId;
  applyPermissions();
}
function renderConversations() {
  els.conversationList.replaceChildren(); els.conversationCount.textContent = String(state.conversations.length);
  for (const conversation of state.conversations) {
    const button = document.createElement('button'); button.type = 'button'; button.className = 'conversation-item';
    if (state.activeConversation?.id === conversation.id) button.classList.add('active');
    const title = document.createElement('strong'); title.textContent = conversation.title;
    const meta = document.createElement('span'); meta.textContent = `默认 ${conversation.agent_name || 'Agent'} · ${formatTime(conversation.updated_at)}`;
    button.append(title, meta); button.addEventListener('click', () => selectConversation(conversation.id)); els.conversationList.append(button);
  }
}
function updateEmptyState() {
  els.emptyState.classList.remove('hidden'); els.messages.classList.add('hidden');
  const heading = els.emptyState.querySelector('h3'); const copy = els.emptyState.querySelector('p');
  if (!state.project) { heading.textContent = '先创建一个 Project'; copy.textContent = 'Project 是成员、Agent、共享会话与权限的统一边界。'; els.emptyAction.textContent = '创建 Project'; }
  else if (!state.projectAgents.length) { heading.textContent = '向 Project 加入 Agent'; copy.textContent = 'owner/editor 可以在 Project 详情中加入自己拥有的 Agent。'; els.emptyAction.textContent = '管理 Project'; }
  else if (!canWrite()) { heading.textContent = '当前为只读成员'; copy.textContent = 'viewer 可以查看共享历史与 SSE 运行状态，但不能发送、取消或重试。'; els.emptyAction.textContent = '查看 Project 详情'; }
  else if (state.activeConversation) { heading.textContent = '这个共享会话还没有消息'; copy.textContent = '选择 Project Agent 发送第一条消息，其他成员会看到同一份历史与流式回复。'; els.emptyAction.textContent = '发送消息'; }
  else if (!state.conversations.length) { heading.textContent = '创建第一个共享会话'; copy.textContent = 'Project 成员会看到同一份消息历史，并可选择不同 Agent 回复。'; els.emptyAction.textContent = '创建共享会话'; }
  else { heading.textContent = '选择一个共享会话'; copy.textContent = '与会成员共享完整历史，运行事件通过既有 SSE 序列发布。'; els.emptyAction.textContent = '创建共享会话'; }
  els.emptyAction.disabled = !state.project && !state.user; els.emptyAction.classList.toggle('hidden', Boolean(state.activeConversation)); applyPermissions();
}
function clearConversationView() {
  state.activeConversation = null; dispatch({type:'messages.snapshot', items:[]}); els.messages.replaceChildren();
  $('open-room-workspace')?.classList.add('hidden');
  els.conversationTitle.textContent = state.project ? '选择一个共享会话' : '选择一个 Project';
  els.conversationSubtitle.textContent = 'Project 成员共享完整消息历史'; updateEmptyState();
}
async function selectConversation(id) {
  const conversation = state.conversations.find((item) => item.id === id); if (!conversation) return;
  if (state.activeConversation?.id !== id) state.pendingConversationRun = null;
  document.querySelector?.('.sidebar')?.classList.remove('open');
  state.activeConversation = conversation; dispatch({type:'messages.snapshot', items:[]}); localStorage.setItem(`workspace.conversation.${state.project.id}`, conversation.id);
  const workspaceButton = $('open-room-workspace');
  if (workspaceButton) {
    workspaceButton.classList.remove('hidden');
    workspaceButton.textContent = '房间协作';
  }
  renderConversations(); els.emptyState.classList.add('hidden'); els.messages.classList.remove('hidden');
  els.conversationTitle.textContent = conversation.title;
  const accessLabel = conversation.visibility === 'invited' ? '仅受邀成员' : 'Project 共享';
  els.conversationSubtitle.textContent = `${state.project.name} · ${accessLabel} · ${state.role}`;
  clearError(); connectConversationStream(); await loadMessages(true); if (state.run?.conversationId === id && !state.eventSource) connectRun(); startPolling();
}
function messageSenderName(message) {
  if (message.sender_type === 'agent') { const projectAgent = state.projectAgents.find((item) => item.agent_id === message.sender_id); return projectAgent?.agent?.name || state.activeConversation?.agent_name || 'Agent'; }
  if (message.sender_id === state.user?.id) return state.user.display_name || '你';
  const member = state.members.find((item) => item.user_id === message.sender_id); return member?.display_name || member?.username || '协作者';
}
function buildMessage(message, streaming = false) {
  const article = document.createElement('article'); article.className = `message ${message.sender_type || 'agent'}${streaming ? ' streaming' : ''}`;
  if (message.id) article.dataset.messageId = message.id;
  const avatar = document.createElement('div'); avatar.className = 'message-avatar'; avatar.textContent = message.sender_type === 'user' ? 'YOU' : 'AI';
  const body = document.createElement('div'); body.className = 'message-body'; const meta = document.createElement('div'); meta.className = 'message-meta';
  const sender = document.createElement('strong'); sender.textContent = messageSenderName(message); const time = document.createElement('span'); time.textContent = formatTime(message.created_at) || '刚刚'; meta.append(sender, time);
  const content = document.createElement('div'); content.className = 'message-content'; content.textContent = message.content || ''; body.append(meta, content); article.append(avatar, body); return article;
}
function renderMessages() {
  updateEmptyState(); els.messages.replaceChildren(); for (const message of state.messages) els.messages.append(buildMessage(message));
  if (state.run?.conversationId === state.activeConversation?.id) { const pending = buildMessage({sender_type: 'agent', sender_id: state.run.targetAgentId, content: state.run.partial || ''}, true); pending.id = 'streaming-message'; els.messages.append(pending); }
  const showEmpty = state.messages.length === 0 && !state.run; els.emptyState.classList.toggle('hidden', !showEmpty); els.messages.classList.toggle('hidden', showEmpty); scrollToBottom();
}
function scrollToBottom() { requestAnimationFrame(() => { const stage = $('message-stage'); stage.scrollTop = stage.scrollHeight; }); }

async function fetchMessagePages(conversationId, startAfter = 0) {
  const items = [];
  let after = Number(startAfter) || 0;
  for (;;) {
    const response = await api(`/api/v1/conversations/${encodeURIComponent(conversationId)}/messages?after_seq=${after}&limit=200`);
    items.push(...(response.items || []));
    if (!response.has_more) return items;
    const next = Number(response.next_after_seq);
    if (!Number.isSafeInteger(next) || next <= after) throw new Error('消息分页游标无效');
    after = next;
  }
}
async function fetchMessageSnapshot(conversationId) { return fetchMessagePages(conversationId, 0); }
function sameMessageSnapshot(previous, next) {
  return previous.length === next.length && previous.every((message, index) => {
    const other = next[index] || {};
    return message.id === other.id && message.seq === other.seq && message.run_id === other.run_id &&
      message.content === other.content && message.sender_type === other.sender_type &&
      message.sender_id === other.sender_id && message.created_at === other.created_at;
  });
}
async function loadMessages(showError = true, forceRender = false) {
  const conversationId = state.activeConversation?.id; if (!conversationId) return false;
  const loadSeq = ++state.messageLoadSeq;
  const previousMessages = state.messages;
  const lastSeq = state.messages.reduce((max, message) => Math.max(max, Number(message.seq) || 0), 0);
  // Retry updates an existing message's run_id without changing seq. If Conversation SSE is unavailable,
  // use a snapshot so polling can still rediscover the retried Run.
  const incremental = state.conversationStreamOpen && state.messages.length > 0 && lastSeq > 0;
  try {
    const items = await fetchMessagePages(conversationId, incremental ? lastSeq : 0);
    if (loadSeq !== state.messageLoadSeq || state.activeConversation?.id !== conversationId) return false;
    const changed = incremental ? items.length > 0 : previousMessages.length === 0 || !sameMessageSnapshot(previousMessages, items);
    dispatch(incremental ? {type:'messages.merge', items} : {type:'messages.snapshot', items});
    const discovered = await discoverRunFromMessages();
    if (!discovered && (forceRender || changed || previousMessages.length === 0)) renderMessages();
    return discovered;
  } catch (error) { if (loadSeq === state.messageLoadSeq && showError && state.activeConversation?.id === conversationId) setError(error.message, error.retryable); return false; }
}
async function discoverRunFromMessages() {
  if (state.run || !state.activeConversation) return false;
  const conversationId = state.activeConversation.id;
  const completed = new Set(state.messages.filter((message) => message.sender_type === 'agent' && message.run_id).map((message) => message.run_id));
  const deferred = state.pendingConversationRun;
  state.pendingConversationRun = null;
  const pending = (deferred?.conversationId === conversationId && !completed.has(deferred.run_id) &&
    !state.terminalRuns.has(deferred.run_id) && deferred) || [...state.messages].reverse()
    .find((message) => message.sender_type === 'user' && message.run_id && !completed.has(message.run_id) && !state.terminalRuns.has(message.run_id));
  if (!pending) return false;
  try {
    const run = await api(`/api/v1/runs/${encodeURIComponent(pending.run_id)}`);
    if (state.run || state.activeConversation?.id !== conversationId) return false;
    if (!['queued', 'running'].includes(run.status)) { state.terminalRuns.add(pending.run_id); return false; }
    beginRun(pending.run_id, conversationId, 0, '', run.initiated_by_user_id, run.agent_id); return true;
  } catch { return false; }
}
function persistRun() {
  if (!state.run) { localStorage.removeItem('workspace.activeRun'); return; }
  localStorage.setItem('workspace.activeRun', JSON.stringify({runId: state.run.runId, conversationId: state.run.conversationId,
    projectId: state.project?.id || null, ownerId: state.run.ownerId || null, targetAgentId: state.run.targetAgentId || null,
    lastEventId: state.run.lastEventId, partial: state.run.partial}));
}
function closeRunStream() { if (state.eventSource) { state.eventSource.close(); state.eventSource = null; } }
function conversationCursorKey(conversationId) { return `workspace.conversationEventCursor.${conversationId}`; }
function closeConversationStream() { state.conversationStreamOpen = false; if (state.conversationEventSource) { state.conversationEventSource.close(); state.conversationEventSource = null; } }
function connectConversationStream() {
  if (!state.activeConversation || state.conversationEventResyncingId === state.activeConversation.id) return;
  closeConversationStream();
  const conversation = state.activeConversation;
  const savedCursor = Number(localStorage.getItem(conversationCursorKey(conversation.id))) || 0;
  dispatch({type:'conversationCursor.set', cursor:savedCursor, trusted:savedCursor > 0});
  const requestId = `web-conversation-sse-${uuid()}`;
  const after = savedCursor > 0 ? `&after=${savedCursor}` : '';
  const source = new EventSource(`/api/v1/conversations/${encodeURIComponent(conversation.id)}/events?request_id=${encodeURIComponent(requestId)}${after}`);
  state.conversationEventSource = source;
  source.onopen = () => {
    if (state.activeConversation?.id !== conversation.id || state.conversationEventSource !== source) return;
    state.conversationStreamOpen = true;
    queueRoomWorkspaceRefresh(conversation.id);
  };
  source.addEventListener('run.available', (event) => handleConversationEvent(event, conversation.id));
  source.addEventListener('room.workspace.changed', (event) => handleConversationEvent(event, conversation.id));
  source.addEventListener('chat.message.created', (event) => handleConversationEvent(event, conversation.id));
  source.onerror = () => {
    if (state.activeConversation?.id !== conversation.id || state.conversationEventSource !== source) return;
    state.conversationStreamOpen = false;
    if (source.readyState === 2) {
      queueRoomWorkspaceRefresh(conversation.id);
      source.close(); state.conversationEventSource = null;
      setTimeout(() => { if (state.activeConversation?.id === conversation.id && !state.conversationEventSource && state.conversationEventResyncingId !== conversation.id) connectConversationStream(); }, 1800);
    }
  };
}
async function recoverConversationGap(seq) {
  const conversationId = state.activeConversation?.id;
  if (!conversationId || state.conversationEventResyncingId === conversationId) return;
  state.conversationEventResyncingId = conversationId;
  closeConversationStream();
  try {
    const snapshot = await fetchMessageSnapshot(conversationId);
    if (state.activeConversation?.id !== conversationId) return;
    dispatch({type:'messages.snapshot', items: snapshot});
    await discoverRunFromMessages();
    renderMessages();
    queueRoomWorkspaceRefresh(conversationId);
    dispatch({type:'conversationCursor.set', cursor:seq, trusted:true});
    localStorage.setItem(conversationCursorKey(conversationId), String(seq));
    if (state.conversationEventResyncingId === conversationId) state.conversationEventResyncingId = null;
    connectConversationStream();
  } catch (error) {
    if (state.activeConversation?.id === conversationId) setError(error.message, error.retryable);
  } finally {
    if (state.conversationEventResyncingId === conversationId) state.conversationEventResyncingId = null;
  }
}
async function handleConversationEvent(event, conversationId) {
  if (state.activeConversation?.id !== conversationId || state.conversationEventResyncingId === conversationId) return;
  let envelope; try { envelope = JSON.parse(event.data); } catch { return; }
  const seq = Number(envelope.seq) || 0; if (!seq) return;
  if (seq <= state.conversationEventCursor) return;
  if (state.conversationEventCursorTrusted && seq > state.conversationEventCursor + 1) {
    await recoverConversationGap(seq);
    return;
  }
  dispatch({type:'conversationCursor.set', cursor:seq, trusted:true});
  localStorage.setItem(conversationCursorKey(conversationId), String(seq));
  if (envelope.type === 'room.workspace.changed') {
    queueRoomWorkspaceRefresh(conversationId);
    void refreshRoomReminderBadge();
    return;
  }
  if (envelope.type === 'chat.message.created') { await loadMessages(false); return; }
  const payload = envelope.payload || {};
  if (envelope.type !== 'run.available' || !payload.run_id || !payload.target_agent_id || !payload.initiated_by_user_id) return;
  if (!['queued', 'running'].includes(payload.status) || state.terminalRuns.has(payload.run_id)) return;
  if (state.messages.some((message) => message.sender_type === 'agent' && message.run_id === payload.run_id)) {
    state.terminalRuns.add(payload.run_id); return;
  }
  if (state.run?.runId === payload.run_id) {
    dispatch({type:'run.patch', patch:{targetAgentId:payload.target_agent_id, ownerId:payload.initiated_by_user_id}});
    persistRun(); renderMessages(); applyPermissions(); return;
  }
  if (state.run?.conversationId === conversationId) {
    state.pendingConversationRun = {conversationId, run_id: payload.run_id};
    return;
  }
  beginRun(payload.run_id, conversationId, 0, '', payload.initiated_by_user_id, payload.target_agent_id);
}
function mentionedAgents(content, members = state.projectAgents) {
  const names = members.filter((item) => item.agent?.name).slice()
    .sort((first, second) => second.agent.name.length - first.agent.name.length);
  const pattern = /(?:^|[\s\p{P}])@/gu;
  const boundary = /[\s\p{P}\p{S}]/u;
  const ids = new Set();
  let match;
  while ((match = pattern.exec(content)) !== null) {
    const start = pattern.lastIndex;
    const tail = content.slice(start);
    const explicit = tail.match(/^\{([0-9a-f-]{36})\}/i);
    if (explicit) {
      const id = explicit[1].toLowerCase();
      if (members.some((item) => item.agent_id === id)) ids.add(id);
      pattern.lastIndex += explicit[0].length;
      continue;
    }
    const candidate = names.find(({agent}) => tail.startsWith(agent.name) &&
      (tail.length === agent.name.length || boundary.test([...tail.slice(agent.name.length)][0])));
    if (!candidate) continue;
    if (names.some((item) => item !== candidate && item.agent.name === candidate.agent.name))
      throw new Error(`有多个 Agent 叫 ${candidate.agent.name}，请从列表选择后点名。`);
    ids.add(candidate.agent_id);
    pattern.lastIndex += candidate.agent.name.length;
  }
  return [...ids];
}

function insertSelectedMention() {
  const item = state.projectAgents.find(({agent_id}) => agent_id === state.targetAgentId);
  if (!item?.agent?.name) return;
  const name = item.agent.name;
  const duplicate = state.projectAgents.some((candidate) => candidate !== item && candidate.agent?.name === name);
  const mention = duplicate ? `@{${item.agent_id}}` : `@${name}`;
  const input = els.messageInput;
  input.setRangeText(`${input.selectionStart > 0 ? ' ' : ''}${mention} `, input.selectionStart, input.selectionEnd, 'end');
  input.focus();
  autoResize();
}

async function sendMessage(event) {
  event?.preventDefault(); const content = els.messageInput.value.trim();
  if (!content || !state.activeConversation || state.sending || !canWriteRoom()) return;
  const standalone = event?.submitter?.id === 'start-run-button';
  if (standalone && (state.run || !state.targetAgentId)) return;
  const conversationId = state.activeConversation.id;
  const targetAgentId = state.targetAgentId;
  const requestId = `web-${uuid()}`;
  clearError(); setSending(true);
  if (standalone) setRunState('active', '正在创建 Run');
  try {
    const body = standalone ? {prompt: content, target_agent_id: targetAgentId} : {content, mentioned_agent_ids: mentionedAgents(content)};
    const response = await api(`/api/v1/conversations/${encodeURIComponent(conversationId)}/${standalone ? 'runs' : 'chat'}`, {
      method: 'POST', requestId, headers: {'Idempotency-Key': requestId},
      body: JSON.stringify({...body, client_request_id: requestId})
    });
    if (state.activeConversation?.id !== conversationId) return;
    els.messageInput.value = ''; els.messageInput.style.height = 'auto';
    const activeTarget = standalone ? {run_id: response.run_id, agent_id: response.target_agent_id || targetAgentId} :
      response.targets?.find((target) => ['queued', 'running'].includes(target.status));
    if (!state.run && activeTarget?.run_id)
      beginRun(activeTarget.run_id, conversationId, 0, '', state.user.id, activeTarget.agent_id);
    // Read in sequence so a local chat response cannot skip an older unseen reply.
    if (response.message) await loadMessages(false);
  } catch (error) {
    if (state.activeConversation?.id !== conversationId) return;
    state.sending = false;
    if (standalone) setRunState('error', error.status === 409 ? '运行冲突' : '创建失败');
    setError(error.message, error.retryable);
    await loadMessages(false);
  } finally { setSending(false); }
}
async function createConversation() {
  if (!state.project) { openProjectDialog(); return; }
  if (!canWrite()) { toast('viewer 不能创建共享会话'); return; }
  if (!state.projectAgents.length || !state.targetAgentId) { openProjectSettings(); return; }
  const visibility = $('room-visibility')?.value || 'project';
  const projectId = state.project.id;
  try {
    const roomName = visibility === 'invited' ? '受邀房间' : '共享对话';
    const conversation = await api(`/api/v1/projects/${encodeURIComponent(projectId)}/conversations`, {
      method: 'POST', body: JSON.stringify({agent_id: state.targetAgentId, visibility, title: `${roomName} ${new Date().toLocaleDateString('zh-CN')}`})
    });
    if (state.project?.id !== projectId) return;
    dispatch({type:'conversation.upsert', conversation}); renderConversations(); await selectConversation(conversation.id); toast(`${roomName}已创建`);
  } catch (error) { toast(error.message); }
}

const roomPluginLabels = {'doc-stats': '文档统计', 'review-reminder': '待审变更提醒', 'room-digest': '房间速览'};
const proposalLabels = {pending: '待审阅', accepted: '已接受', rejected: '已拒绝'};

function documentLineDiff(before, after) {
  const lines = (text) => text ? text.replace(/\r\n?/g, '\n').split('\n') : [];
  const oldLines = lines(before);
  const newLines = lines(after);
  const limit = 4000;
  const oldSize = Math.min(oldLines.length, limit);
  const newSize = Math.min(newLines.length, limit);
  const width = newSize + 1;
  // ponytail: bounded LCS for room documents. Use a linear-space diff if the line limit increases.
  const lengths = new Uint16Array((oldSize + 1) * width);
  for (let old = oldSize - 1; old >= 0; old--) {
    for (let next = newSize - 1; next >= 0; next--) {
      const index = old * width + next;
      lengths[index] = oldLines[old] === newLines[next]
        ? lengths[index + width + 1] + 1
        : Math.max(lengths[index + width], lengths[index + 1]);
    }
  }
  const rows = [];
  const visible = new Set();
  let old = 0, next = 0, added = 0, removed = 0;
  while (old < oldSize || next < newSize) {
    if (old < oldSize && next < newSize && oldLines[old] === newLines[next]) {
      rows.push([' ', old + 1, next + 1, oldLines[old]]);
      old++;
      next++;
      continue;
    }
    for (let index = Math.max(0, rows.length - 3); index <= rows.length + 3; index++) visible.add(index);
    if (old < oldSize && (next === newSize || lengths[(old + 1) * width + next] >= lengths[old * width + next + 1])) {
      rows.push(['-', old + 1, null, oldLines[old++]]);
      removed++;
    } else {
      rows.push(['+', null, next + 1, newLines[next++]]);
      added++;
    }
  }
  const contextRows = rows.filter((_, index) => visible.has(index));
  return {
    rows: contextRows.slice(0, 600), added, removed,
    truncated: oldSize < oldLines.length || newSize < newLines.length || contextRows.length > 600,
  };
}

function roomElement(tag, text, className = '') {
  const element = document.createElement(tag);
  element.textContent = text;
  element.className = className;
  return element;
}

function roomButton(text, run) {
  const button = roomElement('button', text, 'button ghost small');
  button.type = 'button';
  button.addEventListener('click', run);
  return button;
}

function roomSection(root, title) {
  const section = roomElement('section', '', 'settings-section');
  section.append(roomElement('h3', title));
  root.append(section);
  return section;
}

function roomWorkspacePath(id) {
  return `/api/v1/conversations/${encodeURIComponent(id)}/workspace`;
}

let roomWorkspaceRefreshTimer;
let roomWorkspaceLoad = 0;

function queueRoomWorkspaceRefresh(conversationId) {
  const dialog = $('room-workspace-dialog');
  if (!dialog?.open || dialog.dataset.conversationId !== conversationId) return;
  clearTimeout(roomWorkspaceRefreshTimer);
  roomWorkspaceRefreshTimer = setTimeout(() => {
    if (!dialog.open || dialog.dataset.conversationId !== conversationId || state.activeConversation?.id !== conversationId) return;
    const root = $('room-workspace-content');
    if (root.inert || root.getAttribute('aria-busy') === 'true') return queueRoomWorkspaceRefresh(conversationId);
    void openRoomWorkspace(state.activeConversation, true);
  }, 250);
}

async function openRoomWorkspace(conversation = null, realtime = false) {
  const project = state.project;
  if (!project) return;
  const dialog = $('room-workspace-dialog');
  const root = $('room-workspace-content');
  const errorText = $('room-workspace-error');
  const load = ++roomWorkspaceLoad;
  dialog.dataset.conversationId = conversation?.id || '';
  const projectPath = `/api/v1/projects/${encodeURIComponent(project.id)}`;
  const roomPath = conversation && roomWorkspacePath(conversation.id);
  const current = () => dialog.open && state.project?.id === project.id &&
    (!conversation || state.activeConversation?.id === conversation.id);
  $('room-workspace-title').textContent = conversation?.title || '房间邀请与插件';
  errorText.textContent = '';
  if (!realtime) root.replaceChildren();
  if (!dialog.open) dialog.showModal();
  root.setAttribute('aria-busy', 'true');
  const post = async (path, action, fields = {}) => {
    if (!current() || root.inert) return;
    root.inert = true;
    errorText.textContent = '';
    try {
      const result = await api(path, {method: 'POST', body: JSON.stringify(action ? {action, ...fields} : fields)});
      if (!current()) return;
      if (action === 'accept_invitation' || action === null) await refreshProjectData();
      if (current()) await openRoomWorkspace(conversation);
      if (current() && action === 'issue_invitation_code') {
        const label = roomElement('label', `本次邀请码 · ${new Date(result.code_expires_at).toLocaleString()} 到期`);
        label.dataset.issuedRoomCode = '';
        const output = roomElement('input', '');
        output.readOnly = true;
        output.setAttribute('aria-label', '本次邀请码');
        output.value = result.code;
        label.append(output);
        root.prepend(label);
        output.focus();
        output.select();
      }
    } catch (error) { if (current()) errorText.textContent = error.message; }
    finally { root.inert = false; }
  };
  try {
    const [plugins, data] = await Promise.all([
      api(`${projectPath}/room-plugins`),
      api(roomPath || `${projectPath}/room-invitations`)
    ]);
    if (!current() || load !== roomWorkspaceLoad) return;
    const priorEditor = realtime && root.querySelector('textarea[data-base-version]');
    const draft = priorEditor && priorEditor.value !== priorEditor.defaultValue
      ? {content: priorEditor.value, baseVersion: Number(priorEditor.dataset.baseVersion)} : null;
    const selection = priorEditor && document.activeElement === priorEditor
      ? [priorEditor.selectionStart, priorEditor.selectionEnd] : null;
    const auditPanel = realtime && root.querySelector('[data-room-audit]');
    const issuedCode = realtime && root.querySelector('[data-issued-room-code]');
    root.replaceChildren();
    if (issuedCode) root.append(issuedCode);
    if (!conversation) {
      const inbox = roomSection(root, '待接受邀请');
      if (!data.items.length) inbox.append(roomElement('p', '暂无房间邀请', 'muted'));
      for (const invite of data.items) {
        const row = roomElement('div', invite.title, 'settings-row');
        if (projectActive()) row.append(roomButton('接受邀请', () => post(roomWorkspacePath(invite.conversation_id), 'accept_invitation')));
        inbox.append(row);
      }
      if (projectActive()) {
        const code = roomElement('input', '');
        code.autocomplete = 'off';
        code.setAttribute('aria-label', '房间邀请码');
        const label = roomElement('label', '房间邀请码');
        label.append(code);
        inbox.append(label, roomButton('兑换邀请码', () => {
          const value = code.value.trim();
          if (value) return post(`${projectPath}/room-invitations`, null, {code: value});
        }));
      }
      const catalog = roomSection(root, '项目插件');
      for (const plugin of plugins.items) {
        const status = plugin.enabled ? '已启用' : plugin.installed ? '已停用' : '未安装';
        const row = roomElement('div', `${plugin.name || roomPluginLabels[plugin.id]} · ${status}`, 'settings-row');
        if (canManage()) {
          const [label, action] = !plugin.installed ? ['安装', 'install'] : plugin.enabled ? ['停用', 'disable'] : ['启用', 'enable'];
          row.append(roomButton(label, () => post(`${projectPath}/room-plugins/${plugin.id}`, action)));
        }
        catalog.append(row);
      }
      return;
    }

    const active = projectActive() && conversation.status === 'active';
    const edit = active && canWrite() && data.room_role !== 'viewer';
    const manage = active && data.can_manage;
    const editDocument = active && (data.can_write_document ?? edit);
    const reviewDocument = active && (data.can_review ?? manage);
    const act = (action, fields) => post(roomPath, action, fields);
    const callablePlugins = plugins.items.filter(({id}) => data.callable_plugins?.includes(id));
    const invokePlugin = (plugin) => api(roomPath, {
      method: 'POST', body: JSON.stringify({action: 'invoke_plugin', plugin_id: plugin.id}),
    });
    const deployedPlugins = callablePlugins.filter(({handler}) => handler === 'python');
    if (deployedPlugins.length) {
      const pluginsSection = roomSection(root, '部署插件');
      for (const plugin of deployedPlugins) {
        const output = roomElement('pre', '', 'room-document-preview');
        output.setAttribute('aria-live', 'polite');
        const run = roomButton(plugin.name, async () => {
          run.disabled = true;
          try {
            const {plugin_output: result} = await invokePlugin(plugin);
            if (current()) output.textContent = JSON.stringify(result, null, 2);
          } catch (error) { if (current()) errorText.textContent = error.message; }
          finally { run.disabled = false; }
        });
        pluginsSection.append(run, output);
      }
    }
    for (const plugin of callablePlugins.filter(({handler}) => handler === 'room-digest')) {
      const digest = roomSection(root, plugin.name);
      const output = roomElement('div', '');
      output.setAttribute('aria-live', 'polite');
      const refresh = roomButton('生成速览', async () => {
        refresh.disabled = true;
        try {
          const {room_digest: summary} = await invokePlugin(plugin);
          if (!current()) return;
          output.replaceChildren(roomElement('p', `近期 ${summary.messages} 条消息 · ${summary.pending_proposals} 条待审变更`));
          for (const participant of summary.participants)
            output.append(roomElement('p', `${participant.name} · ${participant.messages} 条 · ${participant.excerpt}`));
        } catch (error) { if (current()) errorText.textContent = error.message; }
        finally { refresh.disabled = false; }
      });
      digest.append(refresh, output);
    }
    if (data.tool_agents?.length) {
      const tools = roomSection(root, 'Agent 房间工具委托');
      const scopes = [['doc.read', '读取共享文档'], ['change.propose', '提交变更审阅'], ['room.read', '查阅与搜索房间消息']];
      const pluginScopes = new Map(callablePlugins.filter((plugin) => plugin.agent_tool)
        .map((plugin) => [`plugin.${plugin.id}`, `调用${plugin.name}`]));
      for (const agent of data.tool_agents) {
        tools.append(roomElement('h4', agent.name));
        const choices = new Map([...scopes, ...pluginScopes]);
        for (const {scope} of agent.grants) {
          if (scope.startsWith('plugin.') && !choices.has(scope)) choices.set(scope, `调用插件 ${scope.slice(7)}`);
        }
        for (const [scope, label] of choices) {
          const fields = {agent_id: agent.agent_id, scope};
          const grant = agent.grants.find((item) => item.scope === scope);
          if (!grant && !agent.can_grant) continue;
          const expires = grant?.expires_at_unix_ms;
          const status = !grant ? '未授权' : !grant.active ? '已到期' :
            expires === null ? '长期有效' : `到期 ${new Date(expires).toLocaleString()}`;
          const row = roomElement('div', `${label} · ${status}`, 'settings-row');
          if (edit && agent.can_grant && (!scope.startsWith('plugin.') || pluginScopes.has(scope))) {
            const hours = roomElement('input', '');
            hours.type = 'number';
            hours.min = 1;
            hours.max = 8760;
            hours.placeholder = '留空表示长期';
            hours.setAttribute('aria-label', `${agent.name} ${label}授权时长（小时）`);
            const duration = roomElement('label', '有效期（小时）');
            duration.append(hours);
            row.append(duration, roomButton(grant?.active ? '更新授权' : '授权', () => {
              if (!hours.reportValidity()) return;
              const request = hours.value === '' ? fields : {...fields, ttl_seconds: hours.valueAsNumber * 3600};
              return act('grant_agent_tool', request);
            }));
          }
          if (edit && grant) row.append(roomButton('撤销', () => act('revoke_agent_tool', fields)));
          tools.append(row);
        }
      }
    }
    const doc = roomSection(root, `共享文档 · 版本 ${data.document.version}`);
    const editor = roomElement('textarea', '');
    const baseVersion = draft?.baseVersion ?? data.document.version;
    editor.defaultValue = data.document.content;
    editor.value = draft?.content ?? data.document.content;
    editor.dataset.baseVersion = String(baseVersion);
    editor.rows = 8;
    editor.maxLength = 32000;
    editor.readOnly = !editDocument;
    editor.setAttribute('aria-label', '共享文档正文');
    doc.append(editor);
    if (selection) { editor.focus(); editor.setSelectionRange(...selection); }
    for (const plugin of callablePlugins.filter(({handler}) => handler === 'doc-stats')) {
      const result = roomElement('p', '', 'muted');
      result.setAttribute('role', 'status');
      const statsButton = roomButton(plugin.id === 'doc-stats' ? '统计已保存的文档' : plugin.name, async () => {
        statsButton.disabled = true;
        result.textContent = '';
        errorText.textContent = '';
        try {
          const response = await invokePlugin(plugin);
          if (!current()) return;
          const stats = response.document_stats;
          result.textContent = `${stats.characters} 字符 · ${stats.lines} 行`;
          if (stats.body_characters !== undefined) {
            result.textContent += ` · 正文 ${stats.body_characters} 字符 · ${stats.heading_count} 个标题 · ${stats.todo_count} 项待办`;
            for (const [label, items] of [['标题', stats.headings], ['待办', stats.open_markers]]) {
              if (items.length) result.append(roomElement('span', `\n${label}（最多 20 项）\n${items.join('\n')}`, 'room-stat-list'));
            }
          }
        } catch (error) { if (current()) errorText.textContent = error.message; }
        finally { statsButton.disabled = false; }
      });
      doc.append(statsButton, result);
    }
    if (editDocument) {
      const actions = roomElement('div', '', 'dialog-actions');
      const change = (action) => act(action, {base_version: baseVersion, content: editor.value});
      actions.append(roomButton('提交变更审阅', () => change('propose')), roomButton('直接保存', () => change('save_document')));
      doc.append(actions);
      if (baseVersion !== data.document.version) {
        actions.querySelectorAll('button').forEach((button) => { button.disabled = true; });
        doc.append(roomElement('p', `文档已更新到版本 ${data.document.version}，已保留基于版本 ${baseVersion} 的草稿。复制需要的内容后，可载入已保存版本。`, 'muted'),
          roomButton('载入已保存版本', () => openRoomWorkspace(conversation)));
      }
    }
    if (data.versions.length) {
      const history = roomSection(root, '历史版本');
      for (const version of data.versions) {
        const entry = roomElement('details', '');
        entry.append(roomElement('summary', `版本 ${version.version}`), roomElement('pre', version.content, 'room-document-preview'));
        if (editDocument && version.version !== data.document.version)
          entry.append(roomButton('恢复为新版本', () => act('restore_document', {base_version: data.document.version, version: version.version})));
        history.append(entry);
      }
    }
    const review = roomSection(root, '变更审阅');
    if (manage && data.review_reminder_quiet_seconds !== undefined) {
      const seconds = roomElement('input', '');
      seconds.type = 'number';
      seconds.min = 0;
      seconds.max = 86400;
      seconds.value = data.review_reminder_quiet_seconds;
      seconds.setAttribute('aria-label', '聊天提醒静默窗口（秒）');
      const label = roomElement('label', '聊天提醒间隔（秒）');
      label.append(seconds);
      review.append(label, roomButton('保存提醒间隔', () => {
        if (seconds.value === '' || !seconds.reportValidity()) return;
        return act('set_review_quiet_window', {quiet_seconds: Number(seconds.value)});
      }));
    }
    if (edit && data.can_authorize_review_agent) {
      review.append(roomButton(data.review_reminder_in_chat ? '撤销 Agent 聊天提醒授权' : '授权我的 Agent 在聊天中提醒',
        () => act('authorize_review_agent', {enabled: !data.review_reminder_in_chat})));
    }
    for (const reminder of data.reminders) review.append(roomElement('p', reminder.message, 'muted'));
    if (!data.proposals.length) review.append(roomElement('p', '暂无变更提案', 'muted'));
    for (const proposal of data.proposals) {
      const entry = roomElement('details', '');
      const base = data.versions.find((version) => version.version === proposal.base_version);
      const original = proposal.base_version === 0 ? '' : base?.content ?? proposal.base_content;
      const author = proposal.agent_name ? ` · Agent ${proposal.agent_name}` : '';
      entry.append(roomElement('summary', `${proposalLabels[proposal.status]} · 基于版本 ${proposal.base_version}${author}`));
      if (original !== undefined) {
        const changes = roomElement('div', '');
        entry.append(changes);
        entry.addEventListener('toggle', () => {
          if (!entry.open || changes.hasChildNodes()) return;
          const diff = documentLineDiff(original, proposal.content);
          changes.append(roomElement('h4', !diff.rows.length && !diff.truncated
            ? '无逐行变更' : `逐行变更 · 新增 ${diff.added} 行 · 删除 ${diff.removed} 行`));
          if (diff.truncated) changes.append(roomElement('p', '差异预览已截断，可查看下方完整原文与提案。', 'muted'));
          if (!diff.rows.length) return;
          const preview = roomElement('div', '', 'room-document-preview');
          for (const [op, old, next, text] of diff.rows) {
            preview.append(roomElement('div', `${op} ${old ?? '·'} → ${next ?? '·'}  ${text}`,
              op === '+' ? 'room-diff-added' : op === '-' ? 'room-diff-removed' : ''));
          }
          changes.append(preview);
        });
        entry.append(roomElement('h4', '原文'), roomElement('pre', original, 'room-document-preview'));
      }
      entry.append(roomElement('h4', '提案正文'), roomElement('pre', proposal.content, 'room-document-preview'));
      if (reviewDocument && proposal.status === 'pending') {
        if (proposal.agent_id || proposal.author_id !== state.user?.id)
          entry.append(roomButton('接受', () => act('accept_proposal', {proposal_id: proposal.id})));
        entry.append(roomButton('拒绝', () => act('reject_proposal', {proposal_id: proposal.id})));
      }
      review.append(entry);
    }
    if (manage && data.member_permissions?.length) {
      const permissions = roomSection(root, '房间角色与资源授权');
      const roles = {inherit:'继承 Project', owner:'Project Owner', manager:'房间管理者', editor:'协作者', viewer:'只读成员'};
      const scopes = {'room.read':'进入并查看房间', 'doc.write':'编辑共享文档', 'doc.review':'审阅共享文档提案'};
      for (const member of data.member_permissions) {
        const name = state.members.find(({user_id: id}) => id === member.user_id)?.user?.display_name || member.user_id;
        permissions.append(roomElement('h4', `${name} · ${roles[member.effective_role] || '尚无房间访问权'}`));
        if (member.can_set_role) {
          const picker = roomElement('select', '');
          picker.setAttribute('aria-label', `${name} 的房间角色`);
          for (const role of member.project_role === 'viewer' ? ['inherit', 'viewer'] : ['inherit', 'manager', 'editor', 'viewer']) {
            const option = roomElement('option', roles[role]);
            option.value = role;
            picker.append(option);
          }
          picker.value = member.room_role;
          permissions.append(picker, roomButton('保存房间角色', () => act('set_room_role', {user_id: member.user_id, room_role: picker.value})));
        }
        for (const [scope, label] of Object.entries(scopes)) {
          const granted = member.resource_grants.includes(scope);
          const grantable = scope === 'room.read' ? !member.effective_role : member.effective_role && member.project_role !== 'viewer';
          if (granted || grantable) permissions.append(roomButton(`${granted ? '撤销' : '授权'}${label}`,
            () => act(granted ? 'revoke_resource' : 'grant_resource', {user_id: member.user_id, resource_scope: scope})));
        }
      }
    }
    if (manage && conversation.visibility === 'invited') {
      const invitations = roomSection(root, '房间成员与邀请');
      const picker = roomElement('select', '');
      picker.setAttribute('aria-label', '邀请 Project 成员');
      const nameOf = (id) => state.members.find((member) => member.user_id === id)?.user?.display_name || id;
      for (const member of state.members) {
        if (member.user_id === conversation.owner_id || data.invitations.some((invite) => invite.user_id === member.user_id)) continue;
        const option = roomElement('option', nameOf(member.user_id));
        option.value = member.user_id;
        picker.append(option);
      }
      if (picker.options.length)
        invitations.append(picker, roomButton('发送邀请', () => act('invite', {user_id: picker.value})),
          roomButton('生成邀请码', () => act('issue_invitation_code', {user_id: picker.value})));
      for (const invite of data.invitations) {
        const status = invite.accepted ? '已加入' : invite.code_expires_at
          ? `邀请码到期时间 ${new Date(invite.code_expires_at).toLocaleString()}` : '待接受';
        const row = roomElement('div', `${nameOf(invite.user_id)} · ${status}`, 'settings-row');
        if (invite.code_expires_at)
          row.append(roomButton('重新生成邀请码', () => act('issue_invitation_code', {user_id: invite.user_id})));
        row.append(roomButton('撤销', () => act('revoke_invitation', {user_id: invite.user_id})));
        invitations.append(row);
      }
    }
    if (manage && plugins.items.some((plugin) => plugin.installed)) {
      const grants = roomSection(root, '房间插件授权');
      const nameOf = (id) => state.members.find((member) => member.user_id === id)?.user?.display_name || id;
      const roomMembers = state.members.filter(({user_id: id}) => conversation.visibility !== 'invited' ||
        id === conversation.owner_id || data.invitations.some((invite) => invite.user_id === id && invite.accepted));
      for (const plugin of plugins.items.filter((item) => item.installed)) {
        if (plugin.id !== 'review-reminder') {
          const grantees = data.plugin_member_grants?.[plugin.id] ?? [];
          const picker = roomElement('select', '');
          picker.setAttribute('aria-label', `${plugin.name}授权对象`);
          for (const {user_id: id} of roomMembers) {
            if (grantees.includes(id)) continue;
            const option = roomElement('option', nameOf(id));
            option.value = id;
            picker.append(option);
          }
          grants.append(roomElement('h4', plugin.name));
          if (picker.options.length)
            grants.append(picker, roomButton('授权成员', () => act('grant_plugin', {plugin_id: plugin.id, user_id: picker.value})));
          for (const id of grantees) {
            const row = roomElement('div', nameOf(id), 'settings-row');
            row.append(roomButton(`撤销${plugin.name}授权`, () => act('revoke_plugin', {plugin_id: plugin.id, user_id: id})));
            grants.append(row);
          }
          continue;
        }
        const granted = data.plugin_grants.includes(plugin.id);
        const row = roomElement('div', plugin.name || roomPluginLabels[plugin.id], 'settings-row');
        row.append(roomButton(granted ? '撤销授权' : '授权', () => act(granted ? 'revoke_plugin' : 'grant_plugin', {plugin_id: plugin.id})));
        grants.append(row);
      }
    }
    if (state.role === 'owner') {
      if (auditPanel) root.append(auditPanel);
      else appendRoomAudit(root, conversation.id);
    }
  } catch (error) {
    if (!current() || load !== roomWorkspaceLoad) return;
    if (error.status === 401 || error.status === 403) root.replaceChildren();
    errorText.textContent = error.message;
  }
  finally { if (current() && load === roomWorkspaceLoad) root.setAttribute('aria-busy', 'false'); }
}

async function refreshRoomReminderBadge() {
  const id = state.activeConversation?.id;
  if (!id || document.hidden) return;
  try {
    const data = await api(`${roomWorkspacePath(id)}?reminders=1`);
    if (state.activeConversation?.id !== id) return;
    if (data.room_role && data.room_role !== state.activeConversation.room_role) {
      state.activeConversation = {...state.activeConversation, room_role: data.room_role};
      dispatch({type:'conversation.upsert', conversation:state.activeConversation});
      applyPermissions();
    }
    $('open-room-workspace').textContent = data.reminders.length ? `房间协作 · ${data.reminders.length} 待审` : '房间协作';
  } catch (error) {
    if (error.status !== 403 || state.activeConversation?.id !== id) return;
    closeConversationStream(); closeRunStream(); dispatch({type:'run.clear'});
    dispatch({type:'conversations.snapshot', items:state.conversations.filter((room) => room.id !== id)});
    clearConversationView(); renderConversations();
  }
}
async function createAgent(event) {
  event.preventDefault(); els.agentError.textContent = ''; els.agentSubmit.disabled = true;
  try {
    const agent = await api('/api/v1/agents', {method: 'POST', body: JSON.stringify({name: els.agentName.value.trim(), system_prompt: els.agentPrompt.value.trim()})});
    state.ownedAgents.unshift(agent);
    if (state.project && canWrite()) {
      await api(`/api/v1/projects/${encodeURIComponent(state.project.id)}/agents`, {method: 'POST', body: JSON.stringify({agent_id: agent.id})});
      await refreshProjectData(); dispatch({type:'targetAgent.set', agentId:agent.id}); localStorage.setItem(`workspace.targetAgent.${state.project.id}`, agent.id); renderAgents(); updateEmptyState();
    }
    els.agentDialog.close(); toast(state.project && canWrite() ? 'Agent 已创建并加入 Project' : 'Agent 已创建');
  } catch (error) { els.agentError.textContent = error.message; } finally { els.agentSubmit.disabled = false; }
}
async function cancelRun() {
  if (!state.run || !canCancelRun()) return; state.cancelling = true; applyPermissions(); setRunState('active', '正在取消');
  try { await api(`/api/v1/runs/${encodeURIComponent(state.run.runId)}/cancel`, {method: 'POST'}); }
  catch (error) { setError(error.message, false); } finally { state.cancelling = false; applyPermissions(); }
}
async function retryRun() {
  if (!state.lastRunId || state.retrying || !canRetryLast()) return;
  state.retrying = true; els.retryButton.disabled = true; clearError(); setRunState('active', '正在重试'); setSending(true);
  try {
    const response = await api(`/api/v1/runs/${encodeURIComponent(state.lastRunId)}/retry`, {method: 'POST', headers: {'Idempotency-Key': `retry-${uuid()}`}});
    if (response.message) dispatch({type:'messages.upsert', message:response.message});
    renderMessages(); state.lastRunOwnerId = state.user.id;
    beginRun(response.run_id, state.activeConversation.id, 0, '', state.user.id, response.target_agent_id || response.message?.target_agent_id || state.targetAgentId);
  } catch (error) { state.sending = false; setRunState('error', '重试失败'); setError(error.message, error.retryable); }
  finally { state.retrying = false; if (!state.run) setSending(false); }
}
function beginRun(runId, conversationId, lastEventId = 0, partial = '', ownerId = null, targetAgentId = null) {
  const existing = state.run?.runId === runId ? state.run : null;
  if (!existing) closeRunStream();
  dispatch({type:'run.begin', run:{
    runId, conversationId,
    ownerId: existing?.ownerId || ownerId || null,
    targetAgentId: existing?.targetAgentId || targetAgentId || null,
    lastEventId: existing ? existing.lastEventId : Number(lastEventId) || 0,
    partial: existing ? existing.partial : partial || '',
    reconnecting: false, resyncing: false,
  }});
  state.lastRunId = runId; state.lastRunOwnerId = state.run.ownerId; state.sending = false; persistRun();
  setRunState('active', state.run.ownerId && state.run.ownerId !== state.user?.id ? '协作者运行中' : 'Run 已排队'); clearError();
  if (state.activeConversation?.id === conversationId) {
    renderMessages(); applyPermissions();
    if (!state.eventSource) connectRun();
  }
}
function connectRun() {
  if (!state.run) return; closeRunStream(); const run = state.run; const requestId = `web-sse-${uuid()}`;
  const source = new EventSource(`/api/v1/runs/${encodeURIComponent(run.runId)}/events?request_id=${encodeURIComponent(requestId)}&after=${run.lastEventId}`); state.eventSource = source;
  source.onopen = () => { if (state.run?.runId === run.runId && state.eventSource === source) { dispatch({type:'run.patch', patch:{reconnecting:false}}); setRunState('active', run.ownerId && run.ownerId !== state.user?.id ? '协作者运行中' : '流式接收中'); } };
  for (const name of ['run.started', 'message.delta', 'message.completed', 'run.failed', 'run.cancelled']) source.addEventListener(name, (event) => handleRunEvent(name, event, run.runId));
  source.onerror = () => {
    if (!state.run || state.run.runId !== run.runId || state.eventSource !== source) return;
    if (source.readyState === 0) { dispatch({type:'run.patch', patch:{reconnecting:true}}); setRunState('active', '连接中断，正在按 Last-Event-ID 回放'); }
    else if (source.readyState === 2) { source.close(); if (state.eventSource === source) state.eventSource = null; setRunState('error', '事件连接失败'); setError('SSE 连接失败，将使用已保存游标重连', true); setTimeout(() => { if (state.run?.runId === run.runId && !state.eventSource) connectRun(); }, 1800); }
  };
}
async function recoverRunGap(seq) {
  const run = state.run;
  if (!run || run.resyncing) return;
  const {runId, conversationId} = run;
  dispatch({type:'run.patch', patch:{resyncing:true}});
  closeRunStream();
  try {
    const [runSnapshot, messageSnapshot] = await Promise.all([
      api(`/api/v1/runs/${encodeURIComponent(runId)}`),
      fetchMessageSnapshot(conversationId)
    ]);
    if (state.run?.runId !== runId) return;
    const activeConversation = state.activeConversation?.id === conversationId;
    if (activeConversation) {
      dispatch({type:'messages.snapshot', items: messageSnapshot});
      renderMessages();
    }
    const ownerId = runSnapshot.initiated_by_user_id || run.ownerId || null;
    const targetAgentId = runSnapshot.agent_id || run.targetAgentId || null;
    if (['queued', 'running'].includes(runSnapshot.status)) {
      dispatch({type:'run.patch', patch:{ownerId, targetAgentId, resyncing:false}});
      persistRun(); connectRun();
      return;
    }
    state.terminalRuns.add(runId); state.lastRunId = runId; state.lastRunOwnerId = ownerId;
    dispatch({type:'run.clear'}); localStorage.removeItem('workspace.activeRun'); setSending(false);
    if (activeConversation) renderMessages();
    if (runSnapshot.status === 'succeeded') { setRunState('success', '已完成'); clearError(); }
    else if (runSnapshot.status === 'failed') { setRunState('error', '运行失败'); setError('运行失败。可以重新运行。', true); }
    else { setRunState('error', '已取消'); setError('运行已取消。可以重新运行。', true); }
    applyPermissions();
  } catch (error) {
    if (state.run?.runId !== runId) return;
    dispatch({type:'run.patch', patch:{resyncing:false}});
    setRunState('error', '事件恢复失败');
    setError('事件序列中断，请刷新页面恢复。', false);
    persistRun();
  }
}
async function handleRunEvent(name, event, runId) {
  if (!state.run || state.run.runId !== runId || state.run.resyncing) return; let envelope; try { envelope = JSON.parse(event.data); } catch { return; }
  const seq = Number(envelope.seq) || 0; if (!seq) return;
  if (seq <= state.run.lastEventId) return;
  if (seq > state.run.lastEventId + 1) { await recoverRunGap(seq); return; }
  const patch = {lastEventId: seq || state.run.lastEventId};
  if (name === 'run.started') setRunState('active', state.run.ownerId && state.run.ownerId !== state.user?.id ? '协作者运行中' : 'Worker 执行中');
  if (name === 'message.delta') { patch.partial = state.run.partial + (envelope.payload?.delta || ''); dispatch({type:'run.patch', patch}); updateStreamingNode(); }
  else if (name === 'message.completed') { patch.partial = envelope.payload?.content || state.run.partial; dispatch({type:'run.patch', patch}); updateStreamingNode(); }
  else dispatch({type:'run.patch', patch});
  persistRun();
  if (name === 'message.completed') finishRun('succeeded', envelope);
  if (name === 'run.failed') finishRun('failed', envelope);
  if (name === 'run.cancelled') finishRun('cancelled', envelope);
}
function updateStreamingNode() {
  let node = $('streaming-message'); if (!node) { renderMessages(); node = $('streaming-message'); }
  if (node) { const content = node.querySelector('.message-content'); if (content) content.textContent = state.run?.partial || ''; scrollToBottom(); }
}

async function finishRun(kind, envelope) {
  if (!state.run) return; const conversationId = state.run.conversationId; const finishedRunId = state.run.runId;
  state.terminalRuns.add(finishedRunId); closeRunStream(); dispatch({type:'run.clear'}); state.lastRunId = finishedRunId;
  localStorage.removeItem('workspace.activeRun'); setSending(false);
  if (state.activeConversation?.id === conversationId) {
    if (kind === 'succeeded') { setRunState('success', '已完成'); clearError(); }
    if (kind === 'failed') { const code = envelope.payload?.error_code || 'MODEL_PROVIDER_ERROR'; setRunState('error', '运行失败'); setError(`运行失败（${code}）。可以重新运行。`, true); }
    if (kind === 'cancelled') { setRunState('error', '已取消'); setError('运行已取消。可以重新运行。', true); }
    await loadMessages(false, true);
  }
  const conversation = state.conversations.find((item) => item.id === conversationId);
  if (conversation) { conversation.updated_at = new Date().toISOString(); renderConversations(); }
  applyPermissions();
}
async function restoreActiveRun() {
  const raw = localStorage.getItem('workspace.activeRun'); if (!raw) return; let saved;
  try { saved = JSON.parse(raw); } catch { localStorage.removeItem('workspace.activeRun'); return; }
  if (saved.projectId && state.project?.id !== saved.projectId && state.projects.some((project) => project.id === saved.projectId)) await selectProject(saved.projectId);
  const conversation = state.conversations.find((item) => item.id === saved.conversationId);
  if (!conversation) { localStorage.removeItem('workspace.activeRun'); return; }
  if (state.activeConversation?.id !== conversation.id) await selectConversation(conversation.id);
  const finalMessage = state.messages.find((message) => message.sender_type === 'agent' && message.run_id === saved.runId);
  if (finalMessage) { localStorage.removeItem('workspace.activeRun'); state.lastRunId = saved.runId; state.lastRunOwnerId = saved.ownerId || null; state.terminalRuns.add(saved.runId); setRunState('success', '已完成'); applyPermissions(); return; }
  state.lastRunId = saved.runId; state.lastRunOwnerId = saved.ownerId || null;
  beginRun(saved.runId, saved.conversationId, saved.lastEventId || 0, saved.partial || '', saved.ownerId || null, saved.targetAgentId || null);
}
function startPolling() {
  stopPolling(); state.pollTimer = setInterval(async () => { if (!state.activeConversation) return; await loadMessages(false); }, 2500);
}
function stopPolling() { if (state.pollTimer) clearInterval(state.pollTimer); state.pollTimer = null; }

function openProjectDialog() {
  els.projectError.textContent = ''; els.projectForm.reset(); $('create-intake').open = false;
  els.projectCreateDialog.showModal(); setTimeout(() => els.projectNameInput.focus(), 30);
}
async function createProject(event) {
  event.preventDefault(); els.projectError.textContent = ''; els.projectSubmit.disabled = true;
  try {
    const body = {name: els.projectNameInput.value.trim(), description: els.projectDescriptionInput.value.trim() || null};
    const intake = intakeValues(els.projectForm);
    if (Object.values(intake).some(Boolean)) body.intake = intake;
    const project = await api('/api/v1/projects', {method: 'POST', body: JSON.stringify(body)});
    state.projects.unshift(project); renderProjectSelect(); els.projectCreateDialog.close(); await selectProject(project.id); toast('Project 已创建');
  } catch (error) { els.projectError.textContent = error.message; } finally { els.projectSubmit.disabled = false; }
}
function intakeValues(form) {
  return Object.fromEntries(Array.from(new FormData(form), ([key, value]) => [key, value.trim() || null]));
}
function renderIntake() {
  const project = state.project;
  const form = $('intake-form');
  const missing = [];
  for (const field of form.querySelectorAll('[name]')) {
    field.value = project.intake[field.name] ?? '';
    field.readOnly = !canManage() || $('save-intake').disabled;
    if (!field.value) missing.push(field.labels[0].firstChild.textContent);
  }
  $('intake-progress').textContent = project.intake_complete ? '已填齐 5/5' : '已填 ' + (5 - missing.length) + '/5';
  $('intake-note').textContent = (canManage() ? '项目全体成员可见。' : '当前只读。') +
    (missing.length ? '诊断前还需补充' + missing.join('、') + '。' : '已满足诊断所需的资料要求。');
  $('intake-error').textContent = '';
}
async function saveIntake(event) {
  event.preventDefault();
  if (!canManage()) return;
  const project = state.project;
  const button = $('save-intake');
  const error = $('intake-error');
  button.disabled = true;
  const inputs = event.target.querySelectorAll('[name]');
  inputs.forEach(field => { field.readOnly = true; });
  error.textContent = '';
  try {
    const saved = await api('/api/v1/projects/' + encodeURIComponent(project.id), {
      method: 'PATCH', body: JSON.stringify({intake: intakeValues(event.target), expected_intake_revision: project.intake_revision})
    });
    if (state.project !== project) return;
    state.project = saved;
    renderIntake();
    toast('项目发起资料已保存');
    void loadAuditEvents();
  } catch (err) {
    if (state.project === project) error.textContent = err.status === 409
      ? '资料已更新或项目已归档。请先复制未保存的内容，再刷新页面核对。' : err.message;
  } finally {
    button.disabled = false;
    inputs.forEach(field => { field.readOnly = !canManage(); });
  }
}
function openProjectSettings() {
  if (!state.project) return; els.settingsError.textContent = ''; els.memberForm.classList.add('hidden');
  els.capabilityGapForm.classList.add('hidden'); renderMembers(); renderProjectAgents(); renderCapabilityGaps();
  if (state.role === 'owner') loadAuditEvents();
  const accountInvites = $('project-account-invitations');
  if (accountInvites) {
    accountInvites.open = false;
    accountInvites.classList.toggle('hidden', !canManage());
    $('project-account-invite-form').reset();
    clearIssuedAccountInvitation();
  }
  renderIntake();
  $('project-intake').open = false;
  els.projectSettingsDialog.showModal();
}
function clearIssuedAccountInvitation() {
  const label = $('project-account-invite-code');
  if (!label) return;
  label.querySelector('input').value = '';
  label.classList.add('hidden');
  $('project-account-invite-error').textContent = '';
}
function accountInvitationsPath(projectId) {
  return `/api/v1/projects/${encodeURIComponent(projectId)}/account-invitations`;
}
async function loadAccountInvitations() {
  if (!canManage() || !$('project-account-invitations').open || !els.projectSettingsDialog.open) return;
  const projectId = state.project.id;
  const container = $('project-account-invite-list');
  const errorText = $('project-account-invite-error');
  const current = () => els.projectSettingsDialog.open && state.project?.id === projectId && canManage();
  try {
    const path = accountInvitationsPath(projectId);
    const {items} = await api(path);
    if (!current()) return;
    container.replaceChildren();
    if (!items.length) container.append(roomElement('p', '暂无有效邀请码', 'muted'));
    for (const invitation of items) {
      const row = roomElement('div', '', 'settings-row');
      const expires = formatTime(invitation.expires_at);
      row.append(roomElement('span', `${invitation.username} · ${invitation.role} · ${expires} 到期`),
        roomButton('撤销', async () => {
          if (!current()) return;
          try {
            await api(`${path}/${encodeURIComponent(invitation.id)}`, {method: 'DELETE'});
            if (current()) clearIssuedAccountInvitation();
            await loadAccountInvitations();
          } catch (error) { if (current()) errorText.textContent = error.message; }
        }));
      container.append(row);
    }
  } catch (error) { if (current()) errorText.textContent = error.message; }
}
async function issueAccountInvitation(event) {
  event.preventDefault();
  if (!canManage()) return;
  const projectId = state.project.id;
  const form = event.currentTarget;
  const button = form.querySelector('[type="submit"]');
  const current = () => els.projectSettingsDialog.open && state.project?.id === projectId && canManage();
  clearIssuedAccountInvitation();
  button.disabled = true;
  try {
    const request = Object.fromEntries(new FormData(form));
    const {code} = await api(accountInvitationsPath(projectId), {method: 'POST', body: JSON.stringify(request)});
    if (!current()) return;
    const label = $('project-account-invite-code');
    const input = label.querySelector('input');
    input.value = code; label.classList.remove('hidden'); input.focus(); input.select();
    form.reset();
    await loadAccountInvitations();
  } catch (error) { if (current()) $('project-account-invite-error').textContent = error.message; }
  finally { button.disabled = false; }
}
function openCapabilityGapForm() {
  if (!canManage()) return;
  els.gapCapability.value = ''; els.gapDeliverable.value = ''; els.gapTimeframe.value = '';
  els.gapPriority.value = 'medium'; els.gapCriteria.value = ''; els.capabilityGapForm.classList.remove('hidden');
  els.gapCapability.focus();
}
async function reloadCapabilityGaps(background = false) {
  if (!state.project) return;
  const projectId = state.project.id;
  const loadSeq = ++state.capabilityGapLoadSeq;
  try {
    const data = await api(`/api/v1/projects/${encodeURIComponent(projectId)}/capability-gaps`);
    if (state.project?.id !== projectId || loadSeq !== state.capabilityGapLoadSeq) return;
    state.capabilityGaps = data.items || [];
    state.capabilityGapError = '';
  } catch (error) {
    if (state.project?.id !== projectId || loadSeq !== state.capabilityGapLoadSeq) return;
    if (!background) throw error;
    state.capabilityGapError = `能力缺口加载失败：${error.message}`;
  }
  renderCapabilityGaps(); applyPermissions();
}
async function createCapabilityGap(event) {
  event.preventDefault(); if (!canManage()) return; els.settingsError.textContent = '';
  try {
    await api(`/api/v1/projects/${encodeURIComponent(state.project.id)}/capability-gaps`, {
      method: 'POST', body: JSON.stringify({
        capability: els.gapCapability.value.trim(), related_deliverable: els.gapDeliverable.value.trim() || null,
        timeframe: els.gapTimeframe.value.trim() || null, priority: els.gapPriority.value,
        acceptance_criteria: els.gapCriteria.value.trim()
      })
    });
    els.capabilityGapForm.classList.add('hidden'); await reloadCapabilityGaps(); toast('缺口草稿已保存');
  } catch (error) { els.settingsError.textContent = error.message; }
}
async function updateCapabilityGap(event, gap, form) {
  event.preventDefault(); if (!canManage()) return; els.settingsError.textContent = '';
  try {
    await api(`/api/v1/projects/${encodeURIComponent(state.project.id)}/capability-gaps/${encodeURIComponent(gap.id)}`, {
      method: 'PATCH', body: JSON.stringify({...capabilityGapPayload(form), expected_draft_revision: gap.draft_revision})
    });
    await reloadCapabilityGaps(); toast('缺口草稿已更新');
  } catch (error) { els.settingsError.textContent = error.message; await reloadCapabilityGaps(); }
}
async function confirmCapabilityGap(gap) {
  if (!canManage()) return; els.settingsError.textContent = '';
  try {
    await api(`/api/v1/projects/${encodeURIComponent(state.project.id)}/capability-gaps/${encodeURIComponent(gap.id)}/confirm`, {
      method: 'POST', body: JSON.stringify({expected_draft_revision: gap.draft_revision})
    });
    await reloadCapabilityGaps(); if (state.role === 'owner') await loadAuditEvents(); toast('缺口版本已确认');
  } catch (error) { els.settingsError.textContent = error.message; await reloadCapabilityGaps(); }
}
let stopCandidateUpdates;
function candidatePanel(title) {
  stopCandidateUpdates?.();
  stopCandidateUpdates = null;
  const dialog = $('candidate-dialog'), root = $('candidate-content'), error = $('candidate-error');
  const user = state.user?.id, project = state.project?.id, token = uuid();
  dialog.dataset.token = token;
  $('candidate-title').textContent = title;
  root.replaceChildren();
  error.textContent = '';
  if (!dialog.open) dialog.showModal();
  const current = () => dialog.open && dialog.dataset.token === token && state.user?.id === user && state.project?.id === project;
  async function run(operation, button) {
    if (!current() || button?.disabled) return;
    if (button) button.disabled = true;
    error.textContent = '';
    try { await operation(); }
    catch (e) {
      if (!current()) return;
      if ([401,403].includes(e.status)) {
        stopCandidateUpdates?.();
        dialog.dataset.token = '';
        root.replaceChildren();
        if (e.status === 401) return showAuth();
      }
      error.textContent = e.status === 409 ? '状态已变化或已发起联系。请重新查询或查看候选沟通。' :
        e.status === 403 ? '当前没有访问权限。' : e.message;
      error.scrollIntoView({block:'nearest'});
    } finally { if (button) button.disabled = false; }
  }
  function button(text, operation) {
    return roomButton(text, event => run(operation, event.currentTarget));
  }
  return {root, current, run, button};
}

const candidateModes = {either:'不限', remote:'远程', onsite:'线下'};
function candidateCard(c) {
  const card = roomElement('article', '', 'candidate-card');
  const kind = {human:'真人', agent:'用户 Agent', resource:'资源'}[c.kind];
  const verified = c.verification === 'campus' ? '校园' : '社群';
  card.append(roomElement('small', [kind, verified + '身份已核验', c.school, c.city].filter(Boolean).join(' · ')),
    roomElement('h4', c.label + ' · ' + c.tag),
    roomElement('p', '能力证据：' + (c.evidence || '暂未提供，能力待确认')),
    roomElement('p', [c.hours ? '每周可投入 ' + c.hours + ' 小时' : '时间待确认', candidateModes[c.mode], c.terms].join(' · ')));
  if (c.contact) card.append(roomElement('p', '资源联系入口：' + c.contact));
  return card;
}

function candidateText(title, max) {
  const label = roomElement('label', title);
  const input = document.createElement('textarea');
  input.required = true;
  input.maxLength = max;
  input.rows = 2;
  label.append(input);
  return label;
}

const gapShareFields = {related_deliverable:'关联交付物', timeframe:'时间要求', priority:'优先级', acceptance_criteria:'验收标准'};
const gapPriorities = {low:'低', medium:'中', high:'高', critical:'紧急'};
function gapFieldText(key, value) {
  return gapShareFields[key] + ' · ' + (key === 'priority' ? gapPriorities[value] || value : value);
}

function showCandidateCenter(initial = '') {
  const {root, current, run, button} = candidatePanel('候选档案与沟通');
  const storageKey = 'workspace.contact.' + state.user.id;
  const path = '/api/v1/candidate-contacts';
  const inbox = roomSection(root, '候选沟通');
  const layout = roomElement('div','','contact-layout');
  const list = roomElement('div','','contact-list');
  const detail = roomElement('article','','candidate-card contact-detail');
  const status = roomElement('small','正在连接…','muted');
  const tools = roomElement('div','','contact-tools');
  const history = roomElement('div','','contact-history');
  const header = roomElement('div'), actions = roomElement('div','','settings-list');
  history.setAttribute('role','log');
  detail.append(button('返回列表', () => select('')), header, history, actions);
  layout.append(list,detail);
  tools.append(status,button('刷新记录', () => refresh()));
  inbox.append(tools,layout);
  let selected = '', epoch = 0, source, timer, retry, expiry, loaded, lastPage, contacts = [];
  let previous = [], editorId, seen = 0, retryRefresh = false;

  function clearDetail() {
    previous = []; loaded = null; editorId = null;
    header.replaceChildren(); history.replaceChildren(); actions.replaceChildren();
  }
  function select(id) {
    if (selected !== id) clearDetail();
    selected = id;
    layout.classList.toggle('has-detail', Boolean(id));
    if (id) sessionStorage.setItem(storageKey,id);
    else sessionStorage.removeItem(storageKey);
    return refresh();
  }
  function title(t) {
    return [t.as_owner ? t.candidate_label || '我发起的联系' : '收到的联系',t.capability].join(' · ');
  }
  function renderList(thread) {
    list.replaceChildren();
    if (!contacts.length) list.append(roomElement('p','暂无沟通。收到联系后可在这里回复。','muted'));
    const rows = thread && !contacts.some(item => item.id === selected) ? [thread,...contacts] : contacts;
    for (const t of rows) {
      const item = button(title(t), () => select(t.id));
      item.className = 'contact-link';
      item.setAttribute('aria-current',String(t.id === selected));
      const note = t.notes.at(-1);
      item.append(roomElement('small', t.ended ? '已结束' : t.read_only ? '只读' :
        note ? (note.mine ? '我 · ' : '对方 · ') + note.message : t.brief));
      list.append(item);
    }
    if (lastPage?.has_more) list.append(button('更早的沟通', () => refresh(lastPage.next_before)));
  }
  async function act(id, body) {
    try { await api(path + '/' + id,{method:'POST',body:JSON.stringify(body)}); }
    catch (e) {
      if (!current() || selected !== id) return false;
      if ([403,409].includes(e.status)) await refresh();
      if (e.status !== 403) throw e;
      return false;
    }
    if (!current() || selected !== id) return false;
    if (body.action === 'exit') await select('');
    else await refresh();
    return true;
  }
  function renderThread(t, older = false) {
    const id = t.id;
    const bottom = history.scrollHeight - history.clientHeight - history.scrollTop < 36;
    const oldHeight = history.scrollHeight, oldTop = history.scrollTop;
    if (older) {
      previous = [...t.notes, ...previous];
      loaded = t;
    } else {
      // If a reconnect skipped more than one page, start a fresh contiguous window.
      const overlap = previous.findIndex(n => n.seq === t.notes[0]?.seq);
      previous = [...(overlap > 0 ? previous.slice(0,overlap) : []), ...t.notes];
      if (overlap <= 0) loaded = t;
    }
    const until = t.read_until ? ' · 可回看到 ' + new Date(t.read_until).toLocaleString() : '';
    header.replaceChildren(roomElement('h4',title(t)),
      roomElement('small',(t.ended ? '已结束 · 只读' : t.read_only ? '仅可回看历史' : '沟通中') + until),
      roomElement('p',t.brief));
    for (const [key,value] of Object.entries(t.gap_snapshot)) header.append(roomElement('p',gapFieldText(key,value)));
    history.replaceChildren();
    if (loaded.has_more) history.append(button('加载更早消息',async () => {
      const ticket = epoch;
      try {
        const page = await api(path + '/' + id + '?before=' + loaded.next_before);
        if (current() && ticket === epoch) renderThread(page,true);
      } catch (e) {
        if (!current() || ticket !== epoch) return;
        if (e.status === 403) return refresh();
        throw e;
      }
    }));
    for (const note of previous) history.append(roomElement('p',(note.mine ? '我' : '对方') + ' · ' +
      new Date(note.created_at).toLocaleString() + '\n' + note.message, note.mine ? 'candidate-mine' : 'candidate-note'));
    history.scrollTop = older ? oldTop + history.scrollHeight - oldHeight : bottom ? history.scrollHeight : oldTop;
    if (editorId === id && !t.read_only) return;
    actions.replaceChildren();
    editorId = null;
    if (!t.read_only) {
      editorId = id;
      const text = candidateText('回复',2000), input = text.lastChild;
      let key = uuid();
      input.addEventListener('input', () => { key = uuid(); });
      actions.append(text,button('发送回复',async () => {
        const message = input.value.trim(), sent = key;
        if (!message) throw new Error('请填写回复内容。');
        if (await act(id,{action:'reply',message,client_request_id:sent}) && key === sent) {
          input.value = ''; key = uuid(); history.scrollTop = history.scrollHeight;
        }
      }),button('结束沟通',() => {
        if (window.confirm('结束后双方不能再回复，仍可回看已授权的记录。确定结束？')) return act(id,{action:'end'});
      }));
    }
    actions.append(button('退出沟通',() => {
      if (window.confirm('退出后双方都无法再阅读这段沟通，确定退出？')) return act(id,{action:'exit'});
    }));
  }
  async function refresh(before = 0) {
    if (!current()) return;
    const ticket = ++epoch, id = selected;
    let page, thread;
    try {
      [page,thread] = await Promise.all([
        api(path + '?summary=1' + (before ? '&before=' + before : '')),
        id ? api(path + '/' + id) : null
      ]);
    } catch (e) {
      if (!current() || ticket !== epoch) return;
      retryRefresh = e.retryable || !e.status;
      if (e.status === 403 && id) {
        clearDetail(); list.replaceChildren();
        await select('');
        $('candidate-error').textContent = '沟通已退出、已到期或访问权限已收回。';
        return;
      }
      throw e;
    }
    if (!current() || ticket !== epoch) return;
    retryRefresh = false;
    lastPage = page;
    contacts = before ? contacts.concat(page.items) : page.items;
    renderList(thread);
    if (thread) renderThread(thread);
    clearTimeout(expiry);
    const deadlines = [...contacts,thread].filter(t => t?.read_until).map(t => Date.parse(t.read_until));
    if (deadlines.length) expiry = setTimeout(() => {
      if (!current()) return;
      list.replaceChildren();
      if (thread?.read_until && Date.parse(thread.read_until) <= Date.now()) clearDetail();
      run(() => refresh());
    },Math.min(2147483647,Math.max(1000,Math.min(...deadlines) - Date.now() + 100)));
  }
  function connect() {
    if (!current()) return;
    source = new EventSource('/api/v1/candidate-inbox/events?request_id=' + uuid());
    source.onopen = () => {
      if (!current()) return;
      status.textContent = '实时更新';
      run(() => refresh());
    };
    source.addEventListener('candidate.inbox.changed', event => {
      if (!current() || Number(event.lastEventId) === seen) return;
      seen = Number(event.lastEventId);
      run(() => refresh());
    });
    source.onerror = () => {
      if (!current()) return;
      status.textContent = '正在重连 · 定时刷新中';
      run(() => refresh());
      if (source.readyState === EventSource.CLOSED) retry = setTimeout(connect,3000);
    };
  }
  stopCandidateUpdates = () => {
    source?.close(); clearTimeout(retry); clearTimeout(expiry); clearInterval(timer);
    sessionStorage.removeItem(storageKey);
  };
  run(() => select(initial));
  connect();
  timer = setInterval(() => {
    if (retryRefresh || source.readyState !== EventSource.OPEN) run(() => refresh());
  },5000);
  run(async () => {
    const profiles = await api('/api/v1/candidate-profiles');
    if (!current()) return;
    const list = roomSection(root,'我的候选档案');
    list.append(roomElement('p','核验仅说明校园或社群身份。发布后，获准项目的发起人可以查看档案并联系你。学校和城市可分别授权用于筛选和展示。','muted'));
    if (!profiles.items.length) list.append(roomElement('p','暂无定向邀请。','gap-empty'));
    for (const c of profiles.items) {
      const card = candidateCard(c);
      const status = {published:'已发布', invited:'待同意', withdrawn:'已撤回', disabled:'已停用'};
      card.prepend(roomElement('strong',c.pool + ' · ' + status[c.status]));
      const flags = {};
      for (const [key,name] of [['school','学校'],['city','城市']]) {
        const input = document.createElement('input');
        input.type = 'checkbox'; input.checked = c['share_' + key];
        flags[key] = input;
        if (c[key] && c.status !== 'disabled') {
          const label = roomElement('label','允许筛选并展示' + name + ' · ' + c[key],'candidate-choice');
          label.prepend(input); card.append(label);
        }
      }
      async function consent(publish) {
        if (!publish && !window.confirm('撤回后立即停止匹配和回复，仍获授权的历史最多可回看 30 天。确定撤回？')) return;
        await api('/api/v1/candidate-profiles/' + c.id,{method:'PATCH',body:JSON.stringify({
          revision:c.revision,publish,share_school:flags.school.checked,share_city:flags.city.checked
        })});
        if (current()) showCandidateCenter(selected);
      }
      if (c.status !== 'disabled') card.append(button(c.status === 'published' ? '更新发布授权' : '同意并发布',() => consent(true)));
      if (c.status === 'published') card.append(button('撤回发布',() => consent(false)));
      list.append(card);
    }
  });
}

function selectGapForMatching(gap) {
  if (!canManage() || gap.state !== 'confirmed') return;
  const {root,current,run,button} = candidatePanel('找协作者');
  const base = '/api/v1/projects/' + state.project.id;
  const key = 'workspace.match.' + state.user.id + '.' + gap.id;
  const reasons = {skill:'能力标签一致', evidence:'有能力证据', no_evidence:'缺少能力证据', time_unknown:'时间待确认',
    time_match:'满足每周时间要求',time_listed:'已提供可用时间',school:'学校符合',city:'城市符合',mode:'协作方式符合'};
  run(async () => {
    const options = await api(base + '/matching-options');
    if (!current()) return;
    root.append(roomElement('h3',gap.capability + ' · 已确认 V' + gap.confirmed_version));
    if (gap.timeframe) root.append(roomElement('p','时间要求：' + gap.timeframe,'muted'));
    if (!options.pools.length) return root.append(roomElement('p','该项目尚未获得候选池授权。','gap-empty'));
    const form = roomElement('form','','gap-form'), results = roomElement('div','','settings-list');
    function control(name,label,choices) {
      const wrap = roomElement('label',label);
      const input = document.createElement(choices ? 'select' : 'input');
      input.name = name;
      if (choices) for (const [value,text] of choices) input.add(new Option(text,value));
      else input.maxLength = 80;
      wrap.append(input); form.append(wrap);
      return input;
    }
    control('pool','获准候选池',options.pools.map(x => [x,x]));
    const tag = control('tag','所需能力',[['','选择标准标签'],...options.tags.map(x => [x,x])]);
    tag.required = true;
    if (options.tags.includes(gap.capability)) tag.value = gap.capability;
    control('school','学校（可选）'); control('city','城市（可选）');
    const hours = control('min_hours','每周至少可投入的小时数');
    hours.type = 'number'; hours.min = 0; hours.max = 168; hours.placeholder = '不限';
    control('mode','协作方式',Object.entries(candidateModes));
    const submit = roomElement('button','查找候选','button primary gap-wide');
    form.append(submit); root.append(form,results);
    let sequence = 0;
    async function load(path,request) {
      const seq = ++sequence;
      results.replaceChildren();
      const page = await api(path,request);
      if (!current() || seq !== sequence) return;
      sessionStorage.setItem(key,page.id);
      const matchPath = base + '/matches/' + page.id;
      results.append(roomElement('small','匹配于 ' + new Date(page.created_at).toLocaleString() + ' · 规则 V' + page.rule_version));
      if (page.expired) results.append(roomElement('p','部分或全部结果已过期，失效档案已隐藏。请重新查询。','gap-empty'));
      else if (!page.items.length) results.append(roomElement('p','当前条件下没有可联系的候选人。可放宽地区或时间要求。','gap-empty'));
      for (const c of page.items) {
        const card = candidateCard(c);
        card.append(roomElement('p','匹配理由：' + c.reasons.map(x => reasons[x]).join('、'),'candidate-reasons'));
        if (c.contact_id) card.append(button('查看沟通',() => showCandidateCenter(c.contact_id)));
        else if (c.kind !== 'resource') {
          const details = roomElement('details','');
          const brief = candidateText('获准公开的项目简介',500), text = candidateText('第一条消息',2000);
          const requestId = uuid();
          const choices = roomElement('div','','settings-list');
          const fields = [];
          for (const key of Object.keys(gapShareFields)) {
            if (!gap[key]) continue;
            const label = roomElement('label',gapFieldText(key,gap[key]),'candidate-choice');
            const input = document.createElement('input');
            input.type = 'checkbox'; input.value = key;
            label.prepend(input); choices.append(label); fields.push(input);
          }
          details.append(roomElement('summary',c.kind === 'agent' ? '联系 Agent 所有者' : '联系本人'),
            roomElement('p','发送前请核对。对方将看到能力名称、你勾选的内容、简介和消息。请勿填写私密资料。'),
            roomElement('strong',gap.capability),choices,brief,text,button('确认并发送',async () => {
              if (!brief.lastChild.reportValidity() || !text.lastChild.reportValidity()) return;
              const contact = await api(matchPath + '/contacts',{method:'POST',body:JSON.stringify({
                share_fields:fields.filter(input => input.checked).map(input => input.value),
                profile_id:c.id,client_request_id:requestId,brief:brief.lastChild.value,message:text.lastChild.value
              })});
              if (current()) showCandidateCenter(contact.id);
            }));
          card.append(details);
        }
        results.append(card);
      }
      if (page.has_more) results.append(button('下一页',() => load(matchPath + '?after=' + page.next_after)));
      if (page.items[0]?.position > 10) results.append(button('回到第一页',() => load(matchPath)));
    }
    form.onsubmit = event => {
      event.preventDefault();
      const filters = Object.fromEntries(new FormData(form));
      filters.min_hours = Number(filters.min_hours);
      run(() => load(base + '/matches',{method:'POST',body:JSON.stringify({...filters,gap_id:gap.id,
        version:gap.confirmed_version,client_request_id:uuid()})}),submit);
    };
    form.oninput = () => { ++sequence; results.replaceChildren(); };
    const previous = sessionStorage.getItem(key);
    if (previous) root.append(button('查看上次结果',() => load(base + '/matches/' + previous)));
  });
}

async function loadAuditEvents() {
  if (!state.project || state.role !== 'owner') return;
  try {
    const data = await api(`/api/v1/projects/${encodeURIComponent(state.project.id)}/audit-events?limit=20`);
    renderAuditEvents(data.items || []);
  } catch (error) { els.settingsError.textContent = error.message; }
}
function appendRoomAudit(root, conversationId) {
  const panel = roomElement('details', '');
  panel.dataset.roomAudit = '';
  const status = roomElement('p', '', 'muted');
  status.setAttribute('role', 'status');
  const list = roomElement('div', '');
  const refresh = roomButton('刷新审计', load);
  panel.append(roomElement('summary', '房间审计'), status, refresh, list);
  root.append(panel);
  async function load() {
    if (refresh.disabled) return;
    refresh.disabled = true;
    status.textContent = '正在读取房间审计…';
    list.replaceChildren();
    try {
      const {items, chain} = await api(`/api/v1/conversations/${encodeURIComponent(conversationId)}/audit-events?limit=20`);
      const reasons = {sequence_gap:'记录序号断开', hash_mismatch:'记录哈希不匹配', head_missing:'链头缺失',
        tail_missing:'尾部记录缺失', head_mismatch:'链头与记录不匹配'};
      status.textContent = chain.ok ? '全局审计链校验通过' : `全局审计链校验失败 · ${reasons[chain.reason] || chain.reason}` +
        (chain.break_at_event_id ? ` · 本房间断点记录 ${chain.break_at_event_id}` : '');
      renderAuditEvents(items || [], list);
    } catch (error) { status.textContent = error.message; }
    finally { refresh.disabled = false; }
  }
  panel.addEventListener('toggle', () => { if (panel.open && !status.textContent) void load(); });
}

function renderAuditEvents(items, root = els.auditEvents) {
  root.replaceChildren();
  if (!items.length) {
    const empty = document.createElement('div'); empty.className = 'settings-row-main'; empty.textContent = '暂无审计记录';
    root.append(empty); return;
  }
  for (const item of items) {
    const row = document.createElement('div'); row.className = 'settings-row';
    const main = document.createElement('div'); main.className = 'settings-row-main';
    const action = document.createElement('strong'); action.textContent = item.action || 'audit';
    const metadata = Object.entries(item.metadata || {}).map(([key, value]) => `${key}=${value}`).join(' · ');
    const detail = document.createElement('small'); detail.textContent = `${item.result} · ${item.resource_type} · ${item.created_at}${metadata ? ` · ${metadata}` : ''}`;
    main.append(action, detail); row.append(main); root.append(row);
  }
}
async function archiveCurrentProject() {
  if (!state.project || state.role !== 'owner' || !projectActive()) return;
  if (!window.confirm('归档后 Project 将只读，历史数据会保留。确认归档？')) return;
  els.settingsError.textContent = '';
  try {
    const project = await api(`/api/v1/projects/${encodeURIComponent(state.project.id)}/archive`, {method: 'POST'});
    if (state.project?.id !== project.id) return;
    state.project = {...state.project, ...project}; renderIntake();
    state.projects = state.projects.map((item) => item.id === project.id ? project : item);
    renderProjectHeader(); applyPermissions(); await refreshProjectData(); await loadAuditEvents(); toast('Project 已归档');
  } catch (error) { els.settingsError.textContent = error.message; }
}
async function refreshProjectData() {
  if (!state.project) return;
  const projectId = state.project.id;
  const encoded = encodeURIComponent(projectId);
  const loadSeq = state.projectLoadSeq;
  const [members, agents, conversations] = await Promise.all([api(`/api/v1/projects/${encoded}/members`), api(`/api/v1/projects/${encoded}/agents`), api(`/api/v1/projects/${encoded}/conversations`)]);
  if (state.project?.id !== projectId || loadSeq !== state.projectLoadSeq) return;
  state.members = members.items || []; dispatch({type:'agents.snapshot', items:agents.items || []}); dispatch({type:'conversations.snapshot', items:conversations.items || []}); state.role = currentMember()?.role || null;
  renderProjectHeader(); renderMembers(); renderProjectAgents(); renderCapabilityGaps(); renderAgents(); renderConversations(); applyPermissions();
  void reloadCapabilityGaps(true);
}
async function addMember(event) {
  event.preventDefault(); els.settingsError.textContent = '';
  try {
    await api(`/api/v1/projects/${encodeURIComponent(state.project.id)}/members`, {method: 'POST', body: JSON.stringify({user_id: els.memberUserId.value.trim(), role: els.memberRole.value})});
    els.memberUserId.value = ''; await refreshProjectData(); toast('成员已添加');
  } catch (error) {
    els.settingsError.textContent = error.message === 'direct membership is unavailable, use bilateral invitation'
      ? '无法直接添加该用户。候选人入组需要双方确认并接受定向邀请。' : error.message;
  }
}
async function updateMemberRole(userId, role) {
  els.settingsError.textContent = '';
  try { await api(`/api/v1/projects/${encodeURIComponent(state.project.id)}/members/${encodeURIComponent(userId)}`, {method: 'PATCH', body: JSON.stringify({role})}); await refreshProjectData(); toast('成员角色已更新'); }
  catch (error) { els.settingsError.textContent = error.message; await refreshProjectData(); }
}
async function removeMember(userId) {
  if (!canManage()) return; els.settingsError.textContent = '';
  try { await api(`/api/v1/projects/${encodeURIComponent(state.project.id)}/members/${encodeURIComponent(userId)}`, {method: 'DELETE'}); await refreshProjectData(); toast('成员已移除'); }
  catch (error) { els.settingsError.textContent = error.message; }
}
async function addOwnedAgent() {
  const agentId = els.ownedAgentSelect.value; if (!agentId || !canWrite()) return; els.settingsError.textContent = '';
  try {
    await api(`/api/v1/projects/${encodeURIComponent(state.project.id)}/agents`, {method: 'POST', body: JSON.stringify({agent_id: agentId})});
    await refreshProjectData(); dispatch({type:'targetAgent.set', agentId}); localStorage.setItem(`workspace.targetAgent.${state.project.id}`, agentId); renderAgents(); toast('Agent 已加入 Project');
  } catch (error) { els.settingsError.textContent = error.message; }
}
async function removeProjectAgent(agentId) {
  els.settingsError.textContent = '';
  try { await api(`/api/v1/projects/${encodeURIComponent(state.project.id)}/agents/${encodeURIComponent(agentId)}`, {method: 'DELETE'}); await refreshProjectData(); toast('Agent 已移出 Project'); }
  catch (error) { els.settingsError.textContent = error.message; }
}

function showAgentDialog() { els.agentError.textContent = ''; els.agentName.value = ''; els.agentPrompt.value = ''; els.agentDialog.showModal(); setTimeout(() => els.agentName.focus(), 30); }
function autoResize() { els.messageInput.style.height = 'auto'; els.messageInput.style.height = `${Math.min(els.messageInput.scrollHeight, 180)}px`; }
function bindEvents() {
  $('room-project-tools')?.addEventListener('click', () => openRoomWorkspace());
  $('open-room-workspace')?.addEventListener('click', () => openRoomWorkspace(state.activeConversation));
  $('room-visibility')?.addEventListener('change', (event) => {
    els.newConversation.textContent = event.target.value === 'invited' ? '＋ 新建受邀房间' : '＋ 新建共享对话';
  });
  setInterval(refreshRoomReminderBadge, 15000);
  $('candidate-center')?.addEventListener('click', () => showCandidateCenter());
  $('candidate-dialog')?.addEventListener('close', () => {
    if ($('candidate-dialog').open) return;
    stopCandidateUpdates?.();
    stopCandidateUpdates = null;
    $('candidate-content').replaceChildren();
  });
  els.loginForm.addEventListener('submit', login); els.logout.addEventListener('click', logout); els.messageForm.addEventListener('submit', sendMessage);
  $('show-account-signup')?.addEventListener('click', () => showAccountSetup('signup'));
  $('show-account-bootstrap')?.addEventListener('click', () => showAccountSetup('bootstrap'));
  $('account-setup-form')?.addEventListener('submit', submitAccountSetup);
  $('account-setup-dialog')?.addEventListener('close', () => $('account-setup-form').reset());
  els.newConversation.addEventListener('click', createConversation); els.newAgent.addEventListener('click', showAgentDialog);
  $('create-intake').append($('intake-fields').content.cloneNode(true));
  $('intake-form').prepend($('intake-fields').content.cloneNode(true));
  $('intake-form').addEventListener('submit', saveIntake);
  els.newProject.addEventListener('click', openProjectDialog); els.projectSettings.addEventListener('click', openProjectSettings);
  els.projectSelect.addEventListener('change', () => selectProject(els.projectSelect.value)); els.projectForm.addEventListener('submit', createProject);
  els.agentForm.addEventListener('submit', createAgent); els.memberForm.addEventListener('submit', addMember);
  $('project-account-invitations')?.addEventListener('toggle', () => void loadAccountInvitations());
  $('project-account-invite-form')?.addEventListener('submit', issueAccountInvitation);
  els.projectSettingsDialog.addEventListener('close', () => {
    clearIssuedAccountInvitation();
    $('intake-form').reset();
  });
  els.projectCreateDialog.addEventListener('close', () => els.projectForm.reset());
  els.showMemberForm.addEventListener('click', () => els.memberForm.classList.toggle('hidden')); els.addOwnedAgent.addEventListener('click', addOwnedAgent);
  els.archiveProject.addEventListener('click', archiveCurrentProject); els.refreshAudit.addEventListener('click', loadAuditEvents);
  els.newCapabilityGap.addEventListener('click', openCapabilityGapForm); els.capabilityGapForm.addEventListener('submit', createCapabilityGap);
  els.cancelCapabilityGap.addEventListener('click', () => els.capabilityGapForm.classList.add('hidden'));
  els.cancelButton.addEventListener('click', cancelRun); els.retryButton.addEventListener('click', retryRun);
  els.emptyAction.addEventListener('click', () => { if (!state.project) openProjectDialog(); else if (!state.projectAgents.length || !canWrite()) openProjectSettings(); else createConversation(); });
  els.agentSelect.addEventListener('change', () => { dispatch({type:'targetAgent.set', agentId:els.agentSelect.value}); if (state.project) localStorage.setItem(`workspace.targetAgent.${state.project.id}`, state.targetAgentId); applyPermissions(); });
  $('mention-agent-button')?.addEventListener('click', insertSelectedMention);
  els.messageInput.addEventListener('input', autoResize);
  els.messageInput.addEventListener('keydown', (event) => { if (event.key === 'Enter' && !event.shiftKey && !event.isComposing) { event.preventDefault(); els.messageForm.requestSubmit(); } });
  document.querySelectorAll('[data-close-dialog]').forEach((button) => { button.addEventListener('click', () => $(button.dataset.closeDialog)?.close()); });
  const sidebarToggle = $('sidebar-toggle'); if (sidebarToggle) sidebarToggle.addEventListener('click', () => document.querySelector('.sidebar').classList.toggle('open'));
  document.addEventListener?.('visibilitychange', () => { if (!document.hidden && state.activeConversation) loadMessages(false); });
}
window.addEventListener('DOMContentLoaded', async () => {
  bindEvents();
  try { await bootstrap(); } catch (error) { showAuth(); els.loginError.textContent = error.message || '服务启动中，请稍后重试'; }
});
