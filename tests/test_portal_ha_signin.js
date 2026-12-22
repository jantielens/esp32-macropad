const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');

const storage = new Map();
let now = 1700000000000;
const FakeDate = class extends Date {
    static now() { return now; }
};
const location = {
    origin: 'http://macropad.local',
    pathname: '/',
    href: 'http://macropad.local/'
};
const context = vm.createContext({
    URL,
    Date: FakeDate,
    setTimeout,
    clearTimeout,
    window: {location},
    document: {},
    sessionStorage: {
        getItem(key) { return storage.has(key) ? storage.get(key) : null; },
        setItem(key, value) { storage.set(key, value); },
        removeItem(key) { storage.delete(key); }
    }
});
context.FormData = class {
    constructor() { this.values = []; }
    append(key, value) { this.values.push([key, value]); }
    get(key) {
        const entry = this.values.find(([name]) => name === key);
        return entry && entry[1];
    }
};
context.fetch = async function (url, options) {
    context.lastFetch = {url, options};
    return {
        ok: context.fetchOk !== false,
        async json() {
            return {access_token: 'temporary-access', refresh_token: 'temporary-refresh'};
        }
    };
};

for (const file of ['portal_fragment_init.js']) {
    vm.runInContext(fs.readFileSync('src/app/web/' + file, 'utf8'), context);
}

function expectValidUrl(input, expected) {
    const result = context.normalizeHaUrl(input);
    assert.equal(result.valid, true, input);
    assert.equal(result.value, expected);
}

function expectInvalidUrl(input) {
    assert.equal(context.normalizeHaUrl(input).valid, false, input);
}

expectValidUrl('http://ha.local:8123/', 'http://ha.local:8123');
expectValidUrl('https://example.com/ha/', 'https://example.com/ha');
expectValidUrl('http://x/' + 'a'.repeat(118), 'http://x/' + 'a'.repeat(118));
expectInvalidUrl('http://x/' + 'a'.repeat(119));
expectInvalidUrl('ftp://ha.local');
expectInvalidUrl('http://user:pass@ha.local');
expectInvalidUrl('http://ha.local/?token=value');
expectInvalidUrl('not a URL');
assert.equal(context.normalizeHaUrl('').valid, true);

const firstTokenName = context.haTokenClientName('desk', 'a'.repeat(64));
assert.equal(firstTokenName, 'ESP32 Macropad (desk) 2023-11-14T22-13-20-000Z aaaaaaaaaaaa');
assert.notEqual(context.haTokenClientName('desk', 'b'.repeat(64)), firstTokenName);

const state = 'a'.repeat(64);
const record = {
    state,
    hassUrl: 'http://ha.local:8123',
    clientId: location.origin + '/',
    redirectUrl: context.haOAuthRedirectUrl(),
    createdAt: now
};
storage.set('ha-oauth-' + state, JSON.stringify(record));
assert.equal(context.consumeHaOAuthState(state).hassUrl, record.hassUrl);
assert.equal(storage.has('ha-oauth-' + state), false);
assert.throws(() => context.consumeHaOAuthState(state), /invalid or expired/);

const expiredState = 'b'.repeat(64);
storage.set('ha-oauth-' + expiredState, JSON.stringify({
    ...record,
    state: expiredState,
    createdAt: now - 600001
}));
assert.throws(() => context.consumeHaOAuthState(expiredState), /invalid or expired/);
assert.equal(storage.has('ha-oauth-' + expiredState), false);

const wrongOriginState = 'c'.repeat(64);
storage.set('ha-oauth-' + wrongOriginState, JSON.stringify({
    ...record,
    state: wrongOriginState,
    clientId: 'http://other.local/'
}));
assert.throws(() => context.consumeHaOAuthState(wrongOriginState), /invalid or expired/);

const callbackLocation = new URL('http://macropad.local/?ha_signin=1&code=one-time-code&state=' +
    state + '&keep=this');
location.href = callbackLocation.href;
location.search = callbackLocation.search;
location.hash = callbackLocation.hash;
let cleanedUrl;
const navContext = vm.createContext({
    URL,
    window: {
        location,
        addEventListener() {}
    },
    document: {
        readyState: 'loading',
        getElementById() { return null; },
        addEventListener() {}
    },
    history: {replaceState(_state, _title, url) { cleanedUrl = url; }},
    matchMedia() { return {addEventListener() {}}; }
});
vm.runInContext(fs.readFileSync('src/app/web/portal_nav.js', 'utf8'), navContext);
assert.equal(navContext.window.__haSignInCallback.code, 'one-time-code');
assert.equal(navContext.window.__haSignInCallback.state, state);
assert.equal(cleanedUrl, '/?keep=this');

class FakeWebSocket {
    constructor(url) {
        this.url = url;
        this.listeners = {};
        this.closed = false;
        this.mode = FakeWebSocket.nextMode;
        FakeWebSocket.nextMode = 'success';
        FakeWebSocket.instances.push(this);
        setImmediate(() => this.emit('message', {data: JSON.stringify({type: 'auth_required'})}));
    }
    addEventListener(type, callback) {
        (this.listeners[type] || (this.listeners[type] = [])).push(callback);
    }
    removeEventListener(type, callback) {
        this.listeners[type] = (this.listeners[type] || []).filter((handler) => handler !== callback);
    }
    emit(type, event) {
        (this.listeners[type] || []).slice().forEach((callback) => callback(event));
    }
    send(payload) {
        const message = JSON.parse(payload);
        FakeWebSocket.messages.push(message);
        if (message.type === 'auth') {
            const type = this.mode === 'auth-invalid' ? 'auth_invalid' : 'auth_ok';
            setImmediate(() => this.emit('message', {data: JSON.stringify({type})}));
        } else if (message.type === 'auth/long_lived_access_token') {
            setImmediate(() => this.emit('message', {data: JSON.stringify({
                id: message.id,
                type: 'result',
                success: this.mode !== 'duplicate',
                result: this.mode === 'duplicate' ? undefined : 'created-token',
                error: this.mode === 'duplicate' ? {message: 'Token already exists'} : undefined
            })}));
        }
    }
    close() { this.closed = true; }
}
FakeWebSocket.instances = [];
FakeWebSocket.messages = [];
context.WebSocket = FakeWebSocket;

function setupFragment(fragment = 'ha-overview', config = {}) {
    const nodes = {};
    const timers = new Map();
    const listeners = new Map();
    const messages = [];
    const stages = [];
    const requests = [];
    const indicator = {};
    for (const match of fs.readFileSync('src/app/web/' + fragment + '.fragment.html', 'utf8')
        .matchAll(/<[^>]+\bid="([^"]+)"[^>]*>/g)) {
        nodes[match[1]] = {
            id: match[1], value: '', hidden: /\bhidden\b/.test(match[0]),
            disabled: false, isConnected: true, dataset: {}, listeners: {},
            classList: {toggle() {}},
            parentElement: {querySelector() { return indicator; }},
            addEventListener(name, callback) { this.listeners[name] = callback; },
            setAttribute() {}, removeAttribute() {}, closest() { return {}; }
        };
    }
    const root = nodes[fragment + '-root'];
    const steps = Array.from({length: 3}, () => ({
        marker: {}, state: {}, attributes: {}, classList: {toggle() {}},
        querySelector(selector) {
            return selector === '.ha-setup-step-marker' ? this.marker : this.state;
        },
        setAttribute(name, value) { this.attributes[name] = value; },
        removeAttribute(name) { delete this.attributes[name]; }
    }));
    const progress = {querySelectorAll() { return steps; }};
    root.querySelector = selector => selector === '.ha-setup-steps' ? progress :
        selector === '[data-ha-api-status]' ? nodes['ha-connection-api-status'] :
            nodes[selector.slice(1)] || null;
    root.querySelectorAll = selector => selector.startsWith('[data-ha-') ? [] :
        selector.split(', ').map(id => nodes[id.slice(1)]).filter(Boolean);
    let timerId = 0;
    const state = {
        config: {ha_url: '', ha_token_set: false, ha_api_key_set: false,
            ha_api_status: 'Ready to add in Home Assistant.', device_name: 'Kitchen Pad', ...config},
        saveFailure: false, offline: false
    };
    const ctx = vm.createContext({
        URL, Date: FakeDate, FormData: context.FormData, WebSocket: FakeWebSocket,
        AbortController, Uint8Array, crypto: require('node:crypto').webcrypto, console,
        window: {
            location: {...location, assign(url) { this.assigned = url; }},
            addEventListener(name, callback) {
                if (!listeners.has(name)) listeners.set(name, new Set());
                listeners.get(name).add(callback);
            },
            removeEventListener(name, callback) { listeners.get(name)?.delete(callback); }
        },
        document: {
            getElementById(id) { return nodes[id] || null; },
            querySelectorAll() { return []; },
            querySelector(selector) {
                const match = selector.match(/^\[name="([^"]+)"\]$/);
                return match ? nodes[match[1]] : null;
            }
        },
        sessionStorage: context.sessionStorage,
        setTimeout(callback, delay) {
            timers.set(++timerId, {callback, delay});
            return timerId;
        },
        clearTimeout(id) { timers.delete(id); },
        registerConfigFields() {},
        validateConfig() { return {valid: true}; },
        updateWriteOnlySecretField(id) { nodes[id].value = ''; },
        showMessage(message) { messages.push(message); },
        async loadConfig() {
            ctx.window.deviceConfig = {...state.config};
            nodes.ha_url.value = state.config.ha_url;
            return ctx.window.deviceConfig;
        },
        async fetch(url, options) {
            requests.push({url, options});
            if (url === '/api/config') {
                if (state.offline) throw new Error('Device offline');
                return {ok: true, json: async () => ({...state.config})};
            }
            if (url.startsWith('/api/config?')) {
                const body = JSON.parse(options.body);
                if (!state.saveFailure) {
                    if (body.ha_url !== undefined) state.config.ha_url = body.ha_url;
                    if (body.ha_token) state.config.ha_token_set = true;
                }
                return {ok: !state.saveFailure, json: async () => ({
                    success: !state.saveFailure, message: 'Save failed'
                })};
            }
            return {ok: true, json: async () => ({
                access_token: 'temporary-access', refresh_token: 'temporary-refresh'
            })};
        },
        portalOperation: {
            active: false,
            async run(options, action) {
                this.active = true;
                try {
                    return await action({stage(message) { stages.push(message); }});
                } catch (error) {
                    messages.push(error.message);
                } finally {
                    this.active = false;
                }
            }
        }
    });
    vm.runInContext(fs.readFileSync('src/app/web/portal_fragment_init.js', 'utf8'), ctx);
    return {ctx, nodes, timers, listeners, state, requests, messages, stages, steps};
}

async function settle() {
    for (let i = 0; i < 5; ++i) await new Promise(resolve => setImmediate(resolve));
}

function authorize(fixture, callback = {code: 'one-time-code', state}) {
    storage.set('ha-oauth-' + state, JSON.stringify(record));
    fixture.ctx.window.__haSignInCallback = callback;
}

async function testGuidedSetup() {
    const fresh = setupFragment();
    fresh.ctx.window.init_ha_overview_fragment();
    await settle();
    assert.equal(fresh.nodes['ha-setup-signin'].hidden, false);
    assert.equal(fresh.steps[0].attributes['aria-current'], 'step');
    assert.equal(fresh.nodes.ha_url.listeners.input, undefined, 'The wizard must not validate URL edits live');
    fresh.nodes.ha_url.value = 'not a URL';
    await fresh.nodes['ha-signin-btn'].listeners.click();
    assert.equal(fresh.ctx.window.location.assigned, undefined, 'An invalid URL must fail on submission');
    assert.match(fresh.nodes['ha-signin-status'].textContent, /URL/);
    fresh.nodes.ha_url.value = 'http://ha.example.test/';
    await fresh.nodes['ha-signin-btn'].listeners.click();
    const destination = new URL(fresh.ctx.window.location.assigned);
    assert.equal(destination.pathname, '/auth/authorize');
    assert.equal(destination.searchParams.get('redirect_uri'), context.haOAuthRedirectUrl());
    const savedState = JSON.parse(storage.get('ha-oauth-' + destination.searchParams.get('state')));
    assert.equal(savedState.hassUrl, 'http://ha.example.test');

    const fixture = setupFragment();
    const {ctx, nodes, state: device, listeners, timers, stages} = fixture;
    authorize(fixture);
    ctx.window.init_ha_overview_fragment();
    await settle();
    assert.equal(device.config.ha_token_set, true);
    assert.equal(nodes['ha-setup-pairing'].hidden, false);
    assert.equal(nodes['ha-setup-signin'].hidden, true);
    assert.equal(nodes['ha-setup-complete'].hidden, true);
    assert.equal(fixture.steps[0].marker.textContent, '\u2713');
    assert.equal(fixture.steps[1].attributes['aria-current'], 'step');
    assert.equal(nodes['ha-setup-status'].hidden, true, 'Pairing needs no redundant waiting message');
    assert(stages.every(message => !/token|key/i.test(message)), 'Guided progress must not expose credentials');

    nodes['ha-setup-open'].listeners.click();
    assert.equal(ctx.portalOperation.active, false, 'Opening HA must not immediately block the portal');
    device.offline = true;
    for (const callback of listeners.get('focus')) callback();
    await settle();
    assert.equal(ctx.portalOperation.active, true, 'Pairing outages use the existing operation dialog');
    device.offline = false;
    device.config.ha_api_key_set = true;
    device.config.ha_api_status = 'Connected to Home Assistant.';
    for (const callback of listeners.get('focus')) callback();
    await settle();
    assert.equal(ctx.portalOperation.active, false);
    assert.equal(nodes['ha-setup-complete'].hidden, false);
    assert.equal(nodes['ha-setup-pairing'].hidden, true);
    assert(fixture.steps.every(step => step.marker.textContent === '\u2713'));
    assert(fixture.steps.every(step => !step.attributes['aria-current']));
    assert.equal(nodes['ha-setup-success-icon'].hidden, false);
    assert.equal(nodes['ha-setup-complete-title'].textContent, 'This device is connected to Home Assistant.');
    assert.match(nodes['ha-overview-status'].textContent, /Kitchen Pad is connected/);
    device.offline = true;
    for (const callback of listeners.get('focus')) callback();
    await settle();
    assert.equal(ctx.portalOperation.active, false, 'Later outages must not reopen the pairing dialog');
    assert.equal(nodes['ha-setup-complete'].hidden, false);
    assert.equal(nodes['ha-setup-success-icon'].hidden, true, 'An unavailable device must not show a success icon');
    assert.match(nodes['ha-overview-status'].textContent, /unavailable/i);
    device.offline = false;
    device.config.ha_api_status = 'Ready to add in Home Assistant.';
    for (const callback of listeners.get('focus')) callback();
    await settle();
    assert.equal(nodes['ha-setup-success-icon'].hidden, true, 'An ESPHome disconnection must not show a success icon');
    device.config.ha_api_status = 'Connected to Home Assistant.';
    for (const callback of listeners.get('focus')) callback();
    await settle();
    assert.equal(nodes['ha-setup-success-icon'].hidden, false, 'The success icon returns after reconnection');
    for (const callback of [...listeners.get('portal-fragment-leave')]) callback();
    assert.equal(timers.size, 0, 'Leaving must release pairing and polling timers');

    const connected = setupFragment('ha-overview', {
        ha_url: record.hassUrl, ha_token_set: true, ha_api_key_set: true,
        ha_api_status: 'Connected to Home Assistant.'
    });
    connected.ctx.window.init_ha_overview_fragment();
    await settle();
    assert.equal(connected.nodes['ha-setup-complete'].hidden, false,
        'An existing connection must complete setup without witnessing a reboot or signing in again');
    assert.equal(connected.requests.length, 0);

    const failure = setupFragment();
    authorize(failure);
    failure.state.saveFailure = true;
    const socketsBefore = FakeWebSocket.instances.length;
    failure.ctx.window.init_ha_overview_fragment();
    await settle();
    assert.equal(failure.state.config.ha_token_set, false);
    assert.equal(failure.nodes['ha-setup-pairing'].hidden, true);
    assert.equal(failure.nodes['ha-signin-retry-btn'].hidden, false);
    assert.equal(failure.steps[0].attributes['aria-current'], 'step', 'Failed saving must not advance progress');
    assert(failure.ctx.window.__haPendingSignIn);
    failure.state.saveFailure = false;
    await failure.nodes['ha-signin-retry-btn'].listeners.click();
    assert.equal(FakeWebSocket.instances.length, socketsBefore + 1, 'Retry must reuse the created credential');
    assert.equal(failure.state.config.ha_token_set, true);
    assert.equal(failure.ctx.window.__haPendingSignIn, null);
    assert.equal(failure.nodes['ha-setup-pairing'].hidden, false);

    const replacement = setupFragment('ha-overview', {
        ha_url: record.hassUrl, ha_token_set: true, ha_api_key_set: true,
        ha_api_status: 'Connected to Home Assistant.'
    });
    authorize(replacement);
    replacement.state.saveFailure = true;
    replacement.ctx.window.init_ha_overview_fragment();
    await settle();
    assert.equal(replacement.nodes['ha-setup-signin'].hidden, false,
        'Replacing an existing connection must show the retry after a failed save');
    assert.equal(replacement.nodes['ha-signin-retry-btn'].hidden, false);
    replacement.state.saveFailure = false;
    await replacement.nodes['ha-signin-retry-btn'].listeners.click();
    assert.equal(replacement.nodes['ha-setup-complete'].hidden, false);

    const automaticPairing = setupFragment('ha-overview', {
        ha_url: record.hassUrl, ha_token_set: true
    });
    automaticPairing.ctx.pendingRebootFlag = false;
    automaticPairing.ctx.setPendingReboot = () => { automaticPairing.ctx.pendingRebootFlag = true; };
    automaticPairing.ctx.window.init_ha_overview_fragment();
    await settle();
    automaticPairing.nodes['ha-setup-open'].listeners.click();
    const pairingTimeout = [...automaticPairing.timers.values()].find(timer => timer.delay === 120000);
    pairingTimeout.callback();
    automaticPairing.state.config.ha_api_key_set = true;
    for (const callback of automaticPairing.listeners.get('focus')) callback();
    await settle();
    automaticPairing.state.config.ha_api_status = 'Connected to Home Assistant.';
    for (const callback of automaticPairing.listeners.get('focus')) callback();
    await settle();
    assert.equal(automaticPairing.ctx.pendingRebootFlag, false,
        'Automatic pairing must not leave a reboot reminder after the device reconnects');
    assert.equal(automaticPairing.nodes['ha-setup-complete'].hidden, false);

    const manualReboot = setupFragment('ha-overview', {
        ha_url: record.hassUrl, ha_token_set: true, ha_api_key_set: true
    });
    manualReboot.ctx.pendingRebootFlag = false;
    manualReboot.ctx.setPendingReboot = () => { manualReboot.ctx.pendingRebootFlag = true; };
    manualReboot.ctx.window.init_ha_overview_fragment();
    await settle();
    assert.equal(manualReboot.ctx.pendingRebootFlag, true,
        'A key saved outside automatic pairing still needs a reboot reminder');

    const otherPendingReboot = setupFragment('ha-overview', {
        ha_url: record.hassUrl, ha_token_set: true
    });
    otherPendingReboot.ctx.pendingRebootFlag = true;
    otherPendingReboot.ctx.setPendingReboot = () => { otherPendingReboot.ctx.pendingRebootFlag = true; };
    otherPendingReboot.ctx.window.init_ha_overview_fragment();
    await settle();
    otherPendingReboot.nodes['ha-setup-open'].listeners.click();
    otherPendingReboot.state.config.ha_api_key_set = true;
    otherPendingReboot.state.config.ha_api_status = 'Connected to Home Assistant.';
    for (const callback of otherPendingReboot.listeners.get('focus')) callback();
    await settle();
    assert.equal(otherPendingReboot.ctx.pendingRebootFlag, true,
        'Pairing must not clear an unrelated reboot reminder');

    const cancelled = setupFragment();
    authorize(cancelled, {error: 'access_denied', state});
    cancelled.ctx.window.init_ha_overview_fragment();
    await settle();
    assert.equal(cancelled.nodes.ha_url.value, record.hassUrl, 'Cancellation must preserve the entered URL');
    assert.equal(cancelled.nodes['ha-setup-signin'].hidden, false);
    assert.equal(cancelled.nodes['ha-signin-btn'].disabled, false);
    assert.equal(cancelled.requests.length, 0);

    const simpleBoard = setupFragment();
    simpleBoard.ctx.haServerFeatures = () => [];
    authorize(simpleBoard);
    const beforeSimple = FakeWebSocket.instances.length;
    simpleBoard.ctx.window.init_ha_overview_fragment();
    await settle();
    assert.equal(FakeWebSocket.instances.length, beforeSimple, 'Boards without API features need no long-lived credential');
    assert.equal(simpleBoard.state.config.ha_url, record.hassUrl);
    assert.equal(simpleBoard.nodes['ha-setup-pairing'].hidden, false);
    simpleBoard.nodes['ha-setup-open'].listeners.click();
    const timeout = [...simpleBoard.timers.values()].find(timer => timer.delay === 120000);
    timeout.callback();
    assert.equal(simpleBoard.nodes['ha-setup-retry'].hidden, false, 'Pairing waits must offer retry after timeout');

    const manual = setupFragment('ha-connection', {ha_api_key_set: true});
    manual.ctx.window.init_ha_connection_fragment();
    await settle();
    manual.nodes.ha_url.value = record.hassUrl;
    manual.nodes.ha_token.value = 'manual-access';
    await manual.nodes['ha-server-save-btn'].listeners.click();
    assert.equal(manual.state.config.ha_token_set, true, 'Manual configuration must remain functional');
}

(async function testHomeAssistantAuthRequests() {
    const auth = await context.haExchangeAuthCode(record, 'one-time-code');
    assert.equal(context.lastFetch.url, record.hassUrl + '/auth/token');
    assert.equal(context.lastFetch.options.method, 'POST');
    assert.equal(context.lastFetch.options.credentials, 'same-origin');
    assert.equal(context.lastFetch.options.body.get('grant_type'), 'authorization_code');
    assert.equal(context.lastFetch.options.body.get('code'), 'one-time-code');
    assert.equal(context.lastFetch.options.body.get('client_id'), record.clientId);
    assert.equal(auth.data.access_token, 'temporary-access');
    assert.equal(auth.data.refresh_token, 'temporary-refresh');
    assert.equal(auth.data.hassUrl, record.hassUrl);

    context.fetchOk = false;
    await assert.rejects(
        context.haExchangeAuthCode(record, 'rejected-code'),
        /Unable to exchange/
    );
    context.fetchOk = true;

    let authenticated = false;
    const token = await context.haRequestLongLivedToken(
        {data: {...auth.data, hassUrl: 'https://ha.example/instance'}},
        'desk',
        state,
        () => { authenticated = true; }
    );
    assert.equal(token, 'created-token');
    assert.equal(authenticated, true);
    assert.equal(FakeWebSocket.instances[0].url, 'wss://ha.example/instance/api/websocket');
    assert.equal(FakeWebSocket.instances[0].closed, true);
    assert.deepEqual(FakeWebSocket.messages[0], {
        type: 'auth',
        access_token: 'temporary-access'
    });
    assert.equal(FakeWebSocket.messages[1].type, 'auth/long_lived_access_token');
    assert.equal(FakeWebSocket.messages[1].client_name.includes(state.slice(0, 12)), true);
    assert.equal(FakeWebSocket.messages[1].lifespan, 3650);

    FakeWebSocket.nextMode = 'duplicate';
    await assert.rejects(
        context.haRequestLongLivedToken(auth, 'desk', state),
        /Token already exists/
    );
    assert.equal(FakeWebSocket.instances[1].closed, true);

    FakeWebSocket.nextMode = 'auth-invalid';
    const sentBeforeInvalidAuth = FakeWebSocket.messages.length;
    await assert.rejects(
        context.haRequestLongLivedToken(auth, 'desk', state),
        /rejected the temporary authorization/
    );
    assert.equal(FakeWebSocket.messages.length, sentBeforeInvalidAuth + 1);
    assert.equal(FakeWebSocket.instances[2].closed, true);

    await testGuidedSetup();
    console.log('portal_ha_signin: PASS');
})().catch((error) => {
    console.error(error);
    process.exitCode = 1;
});
