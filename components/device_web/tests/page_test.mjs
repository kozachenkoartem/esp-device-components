import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

const html = fs.readFileSync(new URL('../web/device_management.html', import.meta.url), 'utf8');
const source = html.match(/<script>([\s\S]*?)<\/script>/)?.[1];
assert.ok(source, 'embedded page script');

function makeBrowser(passwordChange = false, extension = undefined, deferInitialSession = false) {
  const nodes = new Map();
  class Element {
    constructor(id, hidden = false) { this.id = id; this.hidden = hidden; this.textContent = ''; this.value = ''; this.children = []; this.disabled = false; }
    appendChild(child) { this.children.push(child); return child; }
    replaceChildren(...children) { this.children = children; }
    querySelector() { if (!this.button) this.button = new Element('button'); return this.button; }
    set innerHTML(_) { throw Error('untrusted content must not be interpreted as HTML'); }
  }
  for (const match of html.matchAll(/<[^>]*\bid="([^"]+)"[^>]*>/g))
    nodes.set(match[1], new Element(match[1], /\shidden(?:\s|>|=)/.test(match[0])));
  const calls = [];
  let expired = false;
  let networkResult = null;
  let mqttRestart = false;
  let reversePages = false;
  let networkStatus = {state: 'connected', message: 'Connected to the local network', ssid: 'home', sta_ip: '192.0.2.1', hostname: 'device', ap_active: false, ap_ssid: '', ap_ip: '', recovery: false, trial: false, ap_closing: false, maintenance: false, maintenance_entering: false, last_trial: '', network_command: networkResult};
  let statusFailure = false;
  let wifiResponseFailure = false;
  let wifiResponseStatus = null;
  let deferredWifi = false, releaseWifi;
  const timers = [];
  let deferredJournal = false, releaseJournal;
  let deferredSession = deferInitialSession, releaseSession;
  let deferredLogin = false, releaseLogin;
  let lastXhr;
  class XMLHttpRequest {
    constructor() { lastXhr=this;this.upload={};this.headers={}; }
    open(method,path) { this.method=method;this.path=path; }
    setRequestHeader(name,value) { this.headers[name]=value; }
    send(body) { this.body=body; }
  }
  const document = {getElementById: id => { assert.ok(nodes.has(id), `missing element ${id}`); return nodes.get(id); },
                    createElement: tag => new Element(tag)};
  const fetch = async (path, options = {}) => {
    calls.push([path, options]);
    if (path === '/api/session' && deferredSession) {
      deferredSession = false;
      await new Promise(resolve => { releaseSession = resolve; });
    }
    if (path === '/api/login' && deferredLogin) {
      deferredLogin = false;
      await new Promise(resolve => { releaseLogin = resolve; });
    }
    if (path.startsWith('/api/device/events') && deferredJournal) {
      deferredJournal = false;
      await new Promise(resolve => { releaseJournal = resolve; });
    }
    let status = 200, body = {};
    if (path === '/api/session' || expired) status = 401;
    else if (path === '/api/login') body = {csrf: 'token', password_change_required: passwordChange};
    else if (path === '/api/status') {
      if (statusFailure) { statusFailure = false; throw Error('device temporarily unreachable'); }
      body = {...networkStatus, network_command: networkResult ?? networkStatus.network_command};
    }
    else if (path === '/api/wifi') {
      if (wifiResponseFailure) { wifiResponseFailure = false; throw Error('device temporarily unreachable'); }
      if (deferredWifi) { deferredWifi = false; await new Promise(resolve => { releaseWifi = resolve; }); }
      if (wifiResponseStatus) { status = wifiResponseStatus; body = {error: 'Network operation busy or unavailable in current state'}; wifiResponseStatus = null; }
      else body = {command_id: 44};
    }
    else if (path === '/api/network/recovery') body = {command_id: 42};
    else if (path === '/api/maintenance') body = {command_id: 43};
    else if (path === '/api/ota') body = {status: 'idle', version: 'test'};
    else if (path === '/api/mqtt' && options.method === 'POST' && mqttRestart) { status = 202; body = {reboot_required:true}; }
    else if (path === '/api/time') body = {server:'clock.example',available:true,synchronized:false,attempt_age_ms:31000,utc_ms:null,last_sync_age_ms:null};
    else if (reversePages && path === '/api/device/events?before=0:0') body = {events:[{id:'1:3',event_code:257},{id:'1:2',event_code:257}],next_before:'1:2',has_more:true};
    else if (reversePages && path === '/api/device/events?before=1:2') body = {events:[{id:'1:1',event_code:257}],next_before:'1:1',has_more:false};
    else if (path.startsWith('/api/device/events')) body = {events: [
      {id:'1:1',event_code:0x0203,reason_code:4,elapsed_ms:'2500',timestamp_ms:null},
      {id:'1:2',event_code:0x8001,slot:0,subject:'<img src=x onerror=alert(1)>',timestamp_ms:1700000000000},
      {id:'1:3',event_code:65000,timestamp_ms:null},
      {id:'1:4',event_code:0x0104,reason_code:9,timestamp_ms:null},
      {id:'1:5',event_code:0x0104,reason_code:0,timestamp_ms:null},
      {id:'1:6',event_code:0x0202,elapsed_ms:null,timestamp_ms:null}], next_after:'1:6', has_more:false};
    return {ok: status >= 200 && status < 300, status, json: async () => body};
  };
  const context = vm.createContext({document, fetch, XMLHttpRequest, setTimeout: callback => { timers.push(callback); return timers.length; }, clearTimeout: () => {}, console, deviceExtension: extension});
  vm.runInContext(source, context);
  return {nodes, calls, expire: () => { expired = true; }, networkResult: value => { networkResult = value; }, networkStatus: value => { networkStatus = value; }, mqttRestart: () => { mqttRestart = true; }, reversePages: () => { reversePages = true; }, xhr: () => lastXhr,
          deferJournal: () => { deferredJournal = true; }, releaseJournal: () => releaseJournal(), deferSession: () => { deferredSession = true; }, releaseSession: () => releaseSession(), deferLogin: () => { deferredLogin = true; }, releaseLogin: () => releaseLogin(), failNextStatus: () => { statusFailure = true; }, failWifiResponse: () => { wifiResponseFailure = true; }, failWifiStatus: status => { wifiResponseStatus = status; }, deferWifi: () => { deferredWifi = true; }, releaseWifi: () => releaseWifi(), runTimer: async () => { await timers.shift()?.(); }};
}

const tick = () => new Promise(resolve => setImmediate(resolve));
const delayedSession = makeBrowser(false, undefined, true);
await tick();
await delayedSession.nodes.get('login').onsubmit({preventDefault() {}});
delayedSession.releaseSession();
await tick();
assert.equal(delayedSession.nodes.get('portal').hidden, false, 'a stale initial session response cannot hide a completed login');

const serializedLogin = makeBrowser();
await tick();
serializedLogin.deferLogin();
const firstLogin = serializedLogin.nodes.get('login').onsubmit({preventDefault() {}});
await tick();
await serializedLogin.nodes.get('login').onsubmit({preventDefault() {}});
assert.equal(serializedLogin.calls.filter(([path]) => path === '/api/login').length, 1, 'a second login submit cannot replace the active session token');
serializedLogin.releaseLogin();
await firstLogin;

const browser = makeBrowser();
await tick();
assert.equal(browser.nodes.get('loginSection').hidden, false, 'login is visible without session');
assert.equal(browser.nodes.get('portal').hidden, true, 'menu remains hidden without session');
browser.nodes.get('username').value = 'operator';
browser.nodes.get('password').value = 'password';
await browser.nodes.get('login').onsubmit({preventDefault() {}});
assert.equal(browser.nodes.get('portal').hidden, false, 'menu appears after login');
browser.networkStatus({state:'connected', ssid:'home', rssi_dbm:-55});
await browser.nodes.get('refresh').onclick();
assert.match(browser.nodes.get('networkStatus').textContent, /Signal: -55 dBm/);
assert.match(browser.nodes.get('networkStatus').textContent, /Signal quality: Strong/);
for (const [rssi,quality] of [[-60,'Strong'],[-61,'Weak'],[-75,'Weak'],[-76,'Very weak']]) {
  browser.networkStatus({state:'connected', ssid:'home', rssi_dbm:rssi});
  await browser.nodes.get('refresh').onclick();
  assert.ok(browser.nodes.get('networkStatus').textContent.includes('Signal quality: '+quality), `RSSI ${rssi}`);
}
browser.networkStatus({state:'connected', ssid:'home', rssi_dbm:null});
await browser.nodes.get('refresh').onclick();
assert.doesNotMatch(browser.nodes.get('networkStatus').textContent, /Signal:/);
assert.doesNotMatch(browser.nodes.get('networkStatus').textContent, /Signal quality:/);
browser.mqttRestart();
browser.nodes.get('mqttHost').value='new-broker';
browser.nodes.get('mqttPassword').value='secret';
browser.nodes.get('mqttPassword').oninput();
await browser.nodes.get('mqttForm').onsubmit({preventDefault(){}});
assert.match(browser.nodes.get('message').textContent, /reboot required/i);
assert.equal(browser.nodes.get('mqttHost').value,'new-broker','pending settings remain visible until reboot');
assert.equal(browser.nodes.get('mqttPassword').value,'','password is cleared after save');
await tick();
assert.equal(browser.nodes.get('navTime').hidden, false, 'time page is available when supported');
await browser.nodes.get('navTime').onclick();
assert.match(browser.nodes.get('timeStatus').textContent, /no response yet/, 'a timeout is not shown as synchronization');
browser.nodes.get('timeServer').value='new.example';
await browser.nodes.get('timeForm').onsubmit({preventDefault() {}});
assert.ok(browser.calls.some(([path,options])=>path==='/api/time'&&options.method==='POST'&&JSON.parse(options.body).server==='new.example'));
await browser.nodes.get('navNetwork').onclick();
await browser.nodes.get('recovery').onclick();
assert.match(browser.nodes.get('message').textContent, /queued/, 'a queued command is not reported as completed');
browser.networkResult({id:42,result:'queued'});
await browser.nodes.get('refresh').onclick();
assert.match(browser.nodes.get('message').textContent, /queued/, 'queued owner receipt is not a terminal failure');
assert.doesNotMatch(browser.nodes.get('message').textContent, /failed/, 'queued owner receipt is not a failure');
browser.networkResult({id:42,result:'driver_failed'});
await browser.nodes.get('refresh').onclick();
assert.match(browser.nodes.get('message').textContent, /failed: driver_failed/, 'command failure is visible');
await browser.nodes.get('maintenanceStop').onclick();
const deleteCall=browser.calls.find(([path,options])=>path==='/api/maintenance'&&options.method==='DELETE');
assert.ok(deleteCall && deleteCall[1].body===undefined, 'DELETE does not leave an unread body on the connection');

const wifiTrial = makeBrowser();
await tick();
await wifiTrial.nodes.get('login').onsubmit({preventDefault() {}});
wifiTrial.networkStatus({state: 'connecting', message: 'Connecting to new Wi-Fi', ssid: 'new-network', sta_ip: '', hostname: 'device', ap_active: true, ap_ssid: 'Device-AP', ap_ip: '192.168.4.1', recovery: true, trial: true, ap_closing: false, maintenance: false, maintenance_entering: false, last_trial: 'connecting', network_command: {id: 44, result: 'ok'}});
wifiTrial.nodes.get('ssid').value = 'new-network';
await wifiTrial.nodes.get('wifi').onsubmit({preventDefault() {}});
assert.match(wifiTrial.nodes.get('message').textContent, /Connecting to new-network/, 'a started trial reports that connection is still pending');
wifiTrial.networkStatus({state: 'connected', message: 'Connected to the local network', ssid: 'new-network', sta_ip: '192.0.2.44', hostname: 'device', ap_active: true, ap_ssid: 'Device-AP', ap_ip: '192.168.4.1', recovery: true, trial: false, ap_closing: false, maintenance: false, maintenance_entering: false, last_trial: 'success', network_command: {id: 44, result: 'ok'}});
await wifiTrial.nodes.get('refresh').onclick();
assert.match(wifiTrial.nodes.get('message').textContent, /Connected to new-network at 192\.0\.2\.44/, 'a completed trial reports the saved network and address');

const failedTrial = makeBrowser();
await tick();
await failedTrial.nodes.get('login').onsubmit({preventDefault() {}});
failedTrial.networkStatus({state: 'reconnecting', message: 'Previous Wi-Fi restored; new settings were not saved', ssid: 'old-network', sta_ip: '', hostname: 'device', ap_active: true, ap_ssid: 'Device-AP', ap_ip: '192.168.4.1', recovery: true, trial: false, ap_closing: false, maintenance: false, maintenance_entering: false, last_trial: 'failed', network_command: {id: 44, result: 'ok'}});
failedTrial.nodes.get('ssid').value = 'new-network';
await failedTrial.nodes.get('wifi').onsubmit({preventDefault() {}});
assert.match(failedTrial.nodes.get('message').textContent, /Could not connect to new-network; previous Wi-Fi was restored/, 'a failed trial reports the failed target and recovery');

const lostAdmission = makeBrowser();
await tick();
await lostAdmission.nodes.get('login').onsubmit({preventDefault() {}});
lostAdmission.networkStatus({state: 'connecting', message: 'Connecting to new Wi-Fi', ssid: 'new-network', sta_ip: '', hostname: 'device', ap_active: true, ap_ssid: 'Device-AP', ap_ip: '192.168.4.1', recovery: true, trial: true, ap_closing: false, maintenance: false, maintenance_entering: false, last_trial: 'connecting', network_command: {id: 44, result: 'ok'}});
lostAdmission.nodes.get('ssid').value = 'new-network';
lostAdmission.failWifiResponse();
await lostAdmission.nodes.get('wifi').onsubmit({preventDefault() {}});
assert.match(lostAdmission.nodes.get('message').textContent, /Retrying status/, 'a lost Wi-Fi admission response starts outcome recovery');
await lostAdmission.runTimer();
assert.match(lostAdmission.nodes.get('message').textContent, /Retrying status/, 'status recovery does not attribute an uncorrelated receipt to a lost Wi-Fi request');

const rejectedAdmission = makeBrowser();
await tick();
await rejectedAdmission.nodes.get('login').onsubmit({preventDefault() {}});
rejectedAdmission.networkResult({id: 12, result: 'ok'});
rejectedAdmission.nodes.get('ssid').value = 'new-network';
rejectedAdmission.failWifiStatus(503);
await rejectedAdmission.nodes.get('wifi').onsubmit({preventDefault() {}});
assert.match(rejectedAdmission.nodes.get('message').textContent, /Network operation busy/, 'a rejected Wi-Fi request is shown directly');
assert.equal(rejectedAdmission.nodes.get('recovery').disabled, false, 'a rejected Wi-Fi request does not adopt an old command receipt');

const serializedAdmission = makeBrowser();
await tick();
await serializedAdmission.nodes.get('login').onsubmit({preventDefault() {}});
serializedAdmission.networkStatus({state: 'connecting', message: 'Connecting to new Wi-Fi', ssid: 'new-network', sta_ip: '', hostname: 'device', ap_active: true, ap_ssid: 'Device-AP', ap_ip: '192.168.4.1', recovery: true, trial: true, ap_closing: false, maintenance: false, maintenance_entering: false, last_trial: 'connecting', network_command: {id: 44, result: 'ok'}});
serializedAdmission.nodes.get('ssid').value = 'new-network';
serializedAdmission.deferWifi();
const firstAdmission = serializedAdmission.nodes.get('wifi').onsubmit({preventDefault() {}});
await tick();
await serializedAdmission.nodes.get('wifi').onsubmit({preventDefault() {}});
assert.equal(serializedAdmission.calls.filter(([path]) => path === '/api/wifi').length, 1, 'a second Wi-Fi submit cannot race an unresolved admission');
serializedAdmission.releaseWifi();
await firstAdmission;

const reconnectingTrial = makeBrowser();
await tick();
await reconnectingTrial.nodes.get('login').onsubmit({preventDefault() {}});
reconnectingTrial.networkStatus({state: 'connected', message: 'Connected to the local network', ssid: 'new-network', sta_ip: '192.0.2.44', hostname: 'device', ap_active: true, ap_ssid: 'Device-AP', ap_ip: '192.168.4.1', recovery: true, trial: false, ap_closing: false, maintenance: false, maintenance_entering: false, last_trial: 'success', network_command: {id: 44, result: 'ok'}});
reconnectingTrial.failNextStatus();
await reconnectingTrial.nodes.get('wifi').onsubmit({preventDefault() {}});
assert.match(reconnectingTrial.nodes.get('message').textContent, /Retrying status/, 'a temporary connection loss schedules status recovery');
await reconnectingTrial.runTimer();
assert.match(reconnectingTrial.nodes.get('message').textContent, /Connected to new-network at 192\.0\.2\.44/, 'status polling resumes after reconnection');
await browser.nodes.get('navJournal').onclick();
assert.ok(browser.calls.some(([path])=>path==='/api/device/events?before=0:0'),'journal starts at the newest entry');
const journal = browser.nodes.get('journalEntries');
assert.equal(journal.children.length, 6);
assert.match(journal.children[0].textContent, /size mismatch/i, 'OTA failure reason is displayed');
assert.match(journal.children[0].textContent, /uptime/i, 'unknown UTC is not presented as a date');
assert.match(journal.children[1].textContent, /<img src=x onerror=alert\(1\)>/, 'event rendered as text');
assert.match(journal.children[1].textContent, /slot 0/i, 'fingerprint slot zero is displayed');
assert.match(journal.children[1].textContent, /2023-11-14/, 'known timestamp is displayed');
assert.match(journal.children[1].textContent, /ID: 1:2/, 'event ID is labeled separately from time');
assert.match(journal.children[2].textContent, /65000/, 'unknown event code is displayed');
assert.match(journal.children[3].textContent, /brownout/i, 'reported brownout is displayed');
assert.match(journal.children[4].textContent, /unknown/i, 'unknown reset cause remains unknown');
assert.match(journal.children[5].textContent, /time unknown/i, 'missing uptime is not invented');

const overlappingJournal = makeBrowser();
await tick();
await overlappingJournal.nodes.get('login').onsubmit({preventDefault() {}});
overlappingJournal.deferJournal();
const firstJournalLoad = overlappingJournal.nodes.get('navJournal').onclick();
await tick();
await overlappingJournal.nodes.get('journalRefresh').onclick();
overlappingJournal.releaseJournal();
await firstJournalLoad;
assert.equal(overlappingJournal.nodes.get('journalEntries').children.length, 6, 'a stale journal page cannot append after a newer refresh');

const newestJournal = makeBrowser();
newestJournal.reversePages();
await tick();
await newestJournal.nodes.get('login').onsubmit({preventDefault() {}});
await newestJournal.nodes.get('navJournal').onclick();
assert.deepEqual(newestJournal.nodes.get('journalEntries').children.map(row=>row.textContent.match(/ID: (\S+)/)[1]),['1:3','1:2']);
assert.equal(newestJournal.nodes.get('journalMore').hidden, false);
await newestJournal.nodes.get('journalMore').onclick();
assert.deepEqual(newestJournal.nodes.get('journalEntries').children.map(row=>row.textContent.match(/ID: (\S+)/)[1]),['1:3','1:2','1:1']);
assert.equal(newestJournal.nodes.get('journalMore').hidden, true);

const firmware={name:'release.bin',size:4096};
browser.nodes.get('image').files=[firmware];
browser.nodes.get('ota').onsubmit({preventDefault(){}});
assert.equal(browser.xhr().path,'/api/ota/upload');
assert.equal(browser.xhr().headers['X-CSRF-Token'],'token');
assert.equal(browser.xhr().body,firmware,'OTA uses raw firmware bytes');
browser.xhr().status=202;browser.xhr().onload();
assert.match(browser.nodes.get('otaProgress').textContent,/not confirmed/i);
browser.nodes.get('ota').onsubmit({preventDefault(){}});
browser.xhr().status=400;browser.xhr().responseText=JSON.stringify({error:'Firmware validation failed'});browser.xhr().onload();
assert.match(browser.nodes.get('otaProgress').textContent,/validation failed/i);
browser.expire();
await browser.nodes.get('journalRefresh').onclick();
assert.equal(browser.nodes.get('portal').hidden, true, 'expired session hides the menu');

const bootstrap = makeBrowser(true);
await tick();
await bootstrap.nodes.get('login').onsubmit({preventDefault() {}});
assert.equal(bootstrap.nodes.get('portal').hidden, true, 'initial password cannot access menu');
assert.equal(bootstrap.nodes.get('passwordSection').hidden, false, 'password change remains available');

let extensionCalls = 0;
let cleanupCalls = 0;
const withExtension = makeBrowser(false, root => { extensionCalls++; root.textContent = 'project'; return () => { cleanupCalls++; }; });
await tick();
assert.equal(extensionCalls, 0, 'project extension is not initialized before login');
await withExtension.nodes.get('login').onsubmit({preventDefault() {}});
assert.equal(extensionCalls, 1, 'project extension starts after login');
assert.equal(withExtension.nodes.get('navApplication').hidden, false);
await withExtension.nodes.get('logout').onclick();
assert.equal(cleanupCalls, 1, 'project extension is stopped on logout');
assert.equal(withExtension.nodes.get('networkStatus').textContent, '', 'network details are cleared on logout');

const stale = makeBrowser();
await tick();
await stale.nodes.get('login').onsubmit({preventDefault() {}});
stale.deferJournal();
const pending = stale.nodes.get('navJournal').onclick();
await tick();
await stale.nodes.get('logout').onclick();
stale.releaseJournal();
await pending;
assert.equal(stale.nodes.get('journalEntries').children.length, 0, 'old responses cannot restore private data after logout');
